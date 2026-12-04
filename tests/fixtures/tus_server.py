"""Loopback tus fixture for small demo files. The payloads live in memory."""
from argparse import ArgumentParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Lock


class DemoHandler(BaseHTTPRequestHandler):
    def answer(self, status, **headers):
        self.send_response(status)
        self.send_header("Tus-Resumable", "1.0.0")
        for name, value in headers.items():
            self.send_header(name.replace("_", "-"), str(value))
        self.end_headers()

    def do_POST(self):
        if self.path != "/files":
            self.answer(404)
            return
        try:
            size = int(self.headers.get("Upload-Length", ""))
        except ValueError:
            self.answer(400)
            return
        if not 0 <= size <= 10 * 1024 * 1024:
            self.answer(413)
            return
        with self.server.lock:
            upload_id = str(len(self.server.uploads))
            self.server.uploads[upload_id] = (size, bytearray())
        self.answer(201, Location=f"/files/{upload_id}")

    def find_upload(self):
        prefix, _, name = self.path.rpartition("/")
        return self.server.uploads.get(name) if prefix == "/files" else None

    def do_HEAD(self):
        with self.server.lock:
            upload = self.find_upload()
            if upload is None:
                self.answer(404)
                return
            size, data = upload
            self.answer(200, Upload_Offset=len(data), Upload_Length=size)

    def do_PATCH(self):
        try:
            offset = int(self.headers.get("Upload-Offset", ""))
            amount = int(self.headers.get("Content-Length", ""))
        except ValueError:
            self.answer(400)
            return
        with self.server.lock:
            upload = self.find_upload()
            if upload is None:
                self.answer(404)
                return
            size, data = upload
            if offset != len(data):
                self.answer(409)
                return
            if not 0 <= amount <= size - offset:
                self.answer(413)
                return
            body = self.rfile.read(amount)
            if len(body) != amount:
                self.answer(400)
                return
            data.extend(body)
            self.answer(204, Upload_Offset=len(data))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=1080)
    options = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", options.port), DemoHandler) as server:
        server.lock = Lock()
        server.uploads = {}
        print(f"tus creation URL http://127.0.0.1:{server.server_port}/files", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
