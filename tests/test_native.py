"""Black-box tests for the compiled client against local protocol fixtures."""
import argparse
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import signal
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import unittest

parser = argparse.ArgumentParser()
parser.add_argument("binary", type=Path)
args, remaining = parser.parse_known_args()
BINARY = args.binary.resolve()
MIB = 1024 * 1024


class TusServer(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        with self.server.lock:
            upload_id = str(len(self.server.uploads))
            self.server.uploads[upload_id] = {
                "data": bytearray(), "length": int(self.headers["Upload-Length"]),
                "metadata": self.headers["Upload-Metadata"],
                "token": self.headers.get("Authorization"),
            }
        self.send_response(201)
        self.send_header("Location", self.server.location or f"/files/{upload_id}")
        self.end_headers()

    def do_HEAD(self):
        self.server.heads += 1
        record = self.server.uploads.get(self.path.rsplit("/", 1)[-1])
        if record is None:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Upload-Offset", str(len(record["data"])))
        self.send_header("Upload-Length", str(record["length"]))
        self.end_headers()

    def do_PATCH(self):
        record = self.server.uploads[self.path.rsplit("/", 1)[-1]]
        if int(self.headers["Upload-Offset"]) != len(record["data"]):
            self.send_error(409)
            return
        record["data"].extend(self.rfile.read(int(self.headers["Content-Length"])))
        if self.server.drop_next_patch:
            self.server.drop_next_patch = False
            self.close_connection = True
            return
        self.send_response(204)
        self.send_header("Upload-Offset", str(len(record["data"])))
        self.end_headers()


class AzureServer(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_HEAD(self):
        self.server.calls.append(("HEAD", self.path, None))
        size = self.server.sizes.get(self.path)
        self.send_response(200 if size is not None else 404)
        if size is not None:
            self.send_header("Content-Length", str(size))
        self.end_headers()

    def do_PUT(self):
        size = int(self.headers["Content-Length"])
        data = self.rfile.read(size)
        self.server.calls.append(("PUT", self.path, data))
        self.server.conditions.append(self.headers.get("If-None-Match"))
        self.send_response(201)
        self.end_headers()


class UploadTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        self.source = self.root / "source"
        self.source.mkdir()

    def serve(self, handler):
        server = ThreadingHTTPServer(("127.0.0.1", 0), handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        self.addCleanup(thread.join)
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        thread.start()
        return server, f"http://127.0.0.1:{server.server_port}"

    def invoke(self, *arguments, env=None, success=True):
        self.assertTrue(BINARY.is_file(), f"Native uploader missing: {BINARY}")
        result = subprocess.run([str(BINARY), *map(str, arguments)], text=True,
                                capture_output=True, env=env, timeout=30)
        if success:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout)
        return result

    def tus(self):
        server, base = self.serve(TusServer)
        server.uploads, server.heads, server.location = {}, 0, None
        server.drop_next_patch = False
        server.lock = threading.Lock()
        return server, base + "/files"

    def test_tus_resume_uses_existing_json_record_and_recovers_lost_patch(self):
        server, url = self.tus()
        source = self.source / "fél.bin"
        content = b"x" * (MIB + 23)
        source.write_bytes(content)
        local_state = self.root / "state"
        local_state.mkdir()
        identity = json.dumps([url, str(source), source.name], separators=(",", ":"))
        record_name = hashlib.sha256(identity.encode()).hexdigest() + ".json"
        (local_state / record_name).write_text(json.dumps({
            "url": url + "/0", "size": source.stat().st_size,
            "mtime_ns": source.stat().st_mtime_ns,
        }))
        server.uploads["0"] = {"data": bytearray(content[:47]), "length": len(content)}
        server.drop_next_patch = True
        arguments = (source, url, "--state-dir", local_state, "--allow-http",
                     "--chunk-size-mib", 1)
        self.invoke(*arguments)
        self.invoke(*arguments)
        self.assertEqual(len(server.uploads), 1)
        self.assertEqual(server.uploads["0"]["data"], content)
        self.assertGreaterEqual(server.heads, 3)

    def test_tus_walks_sorted_regular_files_and_reuploads_changed_file(self):
        server, url = self.tus()
        nested = self.source / "nested"
        nested.mkdir()
        source = nested / "one.bin"
        source.write_bytes(b"one")
        (self.source / "x.bin").write_bytes(b"x")
        (self.source / "link.bin").symlink_to(source)
        (self.source / "linkdir").symlink_to(nested, target_is_directory=True)
        arguments = (self.source, url, "--state-dir", self.root / "state",
                     "--allow-http", "--token-env", "EXAMPLE_TOKEN")
        env = {**os.environ, "EXAMPLE_TOKEN": "test-token"}
        self.invoke(*arguments, env=env)
        self.assertEqual([record["data"] for record in server.uploads.values()], [b"one", b"x"])
        self.assertEqual(server.uploads["0"]["metadata"],
                         "filename b25lLmJpbg==,path bmVzdGVkL29uZS5iaW4=")
        self.assertEqual(server.uploads["0"]["token"], "Bearer test-token")
        source.write_bytes(b"updated")
        self.invoke(*arguments, env=env)
        self.assertEqual(len(server.uploads), 3)
        self.assertEqual(server.uploads["2"]["data"], b"updated")

    def test_tus_rejects_cross_origin_location_and_implicit_http(self):
        server, url = self.tus()
        source = self.source / "one"
        source.write_bytes(b"one")
        self.invoke(source, url, success=False)
        self.assertEqual(server.uploads, {})
        server.location = "http://example.invalid/files/0"
        result = self.invoke(source, url, "--allow-http",
                             "--state-dir", self.root / "state", success=False)
        self.assertIn("origin", result.stderr)
        self.assertEqual(server.heads, 0)

    def test_original_style_json_config(self):
        server, url = self.tus()
        (self.source / "one").write_bytes(b"one")
        (self.source / "two").write_bytes(b"two")
        config = self.root / "params.json"
        config.write_text(json.dumps({
            "ClientConfig": {"root_folder_path": "source", "destination": url,
                             "allow_http": True, "state_dir": "resume",
                             "log_file_path": "uploads.log",
                             "local_db_path": "uploads.db", "enable_file_status_dump": True},
            "UploaderConfig": {"chunk_size": 7},
            "ThreadPoolConfig": {"worker_thread_num": 2},
        }))
        self.invoke(config)
        self.assertCountEqual([record["data"] for record in server.uploads.values()], [b"one", b"two"])
        self.assertEqual(len(list((self.root / "resume").glob("*.json"))), 2)
        with sqlite3.connect(self.root / "uploads.db") as database:
            statuses = database.execute("SELECT relative_path, status FROM uploads ORDER BY relative_path").fetchall()
        self.assertEqual(statuses, [("one", "uploaded"), ("two", "uploaded")])
        self.assertIn("uploaded", (self.root / "uploads.log").read_text())

    def test_watch_uploads_new_files_and_stops_on_signal(self):
        server, url = self.tus()
        config = self.root / "watch.json"
        config.write_text(json.dumps({"ClientConfig": {
            "root_folder_path": "source", "destination": url, "allow_http": True,
            "root_folder_scan_interval": 10, "watch": True, "state_dir": "resume",
        }}))
        process = subprocess.Popen([str(BINARY), str(config)], stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True)
        try:
            staged = self.root / "next.bin"
            staged.write_bytes(b"video")
            staged.rename(self.source / staged.name)
            limit = time.monotonic() + 5
            while not any(record["data"] == b"video" for record in server.uploads.values()):
                self.assertIsNone(process.poll())
                self.assertLess(time.monotonic(), limit)
                time.sleep(0.02)
            time.sleep(0.06)
            self.assertEqual(len(server.uploads), 1)
            process.send_signal(signal.SIGINT)
            output, errors = process.communicate(timeout=5)
            self.assertEqual(process.returncode, 130, (output, errors))
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()

    def test_s3_multipart_and_abort_preserve_literal_object_keys(self):
        source = self.source / "leading #.bin"
        source.write_bytes(b"o" * (5 * MIB) + b"last")
        tools = self.root / "bin"
        tools.mkdir()
        aws = tools / "aws"
        fixture = Path(__file__).resolve().parent / "fixtures" / "aws_cli.py"
        aws.write_text(f"#!{sys.executable}\n" + fixture.read_text())
        aws.chmod(0o700)
        log = self.root / "aws.jsonl"
        env = {**os.environ, "PATH": str(tools) + os.pathsep + os.environ["PATH"],
               "AWS_FIXTURE_LOG": str(log)}
        arguments = (self.source, "s3://test-bucket/file://literal/", "--chunk-size-mib", 5)
        self.invoke(*arguments, env=env)
        calls = [json.loads(line) for line in log.read_text().splitlines()]
        self.assertEqual([name for name, _ in calls], [
            "create-multipart-upload", "upload-part", "upload-part", "complete-multipart-upload"
        ])
        self.assertTrue(all(call["Key"] == "file://literal/leading #.bin" for _, call in calls))
        self.assertEqual([calls[1][1]["BodyLength"], calls[2][1]["BodyLength"]], [5 * MIB, 4])
        self.assertEqual(calls[-1][1]["MultipartUpload"]["Parts"], [
            {"ETag": "part-1", "PartNumber": 1}, {"ETag": "part-2", "PartNumber": 2}
        ])

        log.unlink()
        self.invoke(*arguments, env={**env, "AWS_FIXTURE_FAIL": "1"}, success=False)
        calls = [json.loads(line) for line in log.read_text().splitlines()]
        self.assertEqual(calls[-1], ["abort-multipart-upload", {
            "Bucket": "test-bucket", "Key": "file://literal/leading #.bin", "UploadId": "fake-upload"
        }])

    def test_azure_checks_existence_and_dry_run(self):
        server, base = self.serve(AzureServer)
        server.sizes, server.calls, server.conditions = {}, [], []
        source = self.source / "file #.bin"
        source.write_bytes(b"sample")
        env = {**os.environ, "TEST_CONNECTION":
               f"BlobEndpoint={base};SharedAccessSignature=sig=fake-signature"}
        arguments = (self.source, "azure://container/prefix/", "--allow-http",
                     "--azure-connection-string-env", "TEST_CONNECTION")
        self.invoke(*arguments, "--dry-run", env=env)
        self.assertEqual(server.calls, [("HEAD", "/container/prefix/file%20%23.bin?sig=fake-signature", None)])
        self.invoke(*arguments, env=env)
        self.assertEqual(server.calls[-1][2], b"sample")
        self.assertEqual(server.conditions, ["*"])
        server.sizes[server.calls[-1][1]] = 6
        self.invoke(*arguments, env=env)
        self.assertEqual(server.calls[-1][0], "HEAD")
        server.sizes[server.calls[-1][1]] = 2
        result = self.invoke(*arguments, env=env, success=False)
        self.assertIn("different size", result.stderr)

    def test_azure_commits_multiple_blocks_without_overwriting(self):
        server, base = self.serve(AzureServer)
        server.sizes, server.calls, server.conditions = {}, [], []
        source = self.source / "sample.bin"
        source.write_bytes(b"A" * MIB + b"last")
        env = {**os.environ, "AZURE_STORAGE_CONNECTION_STRING":
               f"BlobEndpoint={base};SharedAccessSignature=sig=fake-signature"}
        self.invoke(source, "azure://container", "--allow-http", "--chunk-size-mib", 1, env=env)
        blocks = [data for method, path, data in server.calls if "comp=block&" in path]
        self.assertCountEqual(blocks, [b"A" * MIB, b"last"])
        self.assertIn("comp=blocklist", server.calls[-1][1])
        self.assertEqual(server.calls[-1][2].count(b"<Latest>"), 2)
        self.assertEqual(server.conditions[-1], "*")


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0], *remaining])
