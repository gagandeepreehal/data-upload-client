# Data upload client

A standalone C++20 client for uploading a file or a directory tree to a [tus 1.0](https://tus.io/protocols/resumable-upload) endpoint, Amazon S3, or Azure Blob Storage. The client preserves each file's relative path under the destination and skips symlinks inside source directories.

## Build

Build on Linux or macOS with a C++20 compiler, CMake 3.20+, libcurl 7.62+, OpenSSL, and SQLite 3.24+. CMake uses a system installation of nlohmann/json 3.10 or newer, or downloads a pinned release. Python 3.8+ runs the tests and optional sample server. Pass `-DBUILD_TESTING=OFF` for a client-only build.

```bash
# Debian or Ubuntu
sudo apt install build-essential cmake libcurl4-openssl-dev libssl-dev libsqlite3-dev python3

./setup.sh
ctest --test-dir build --output-on-failure
./build/data-upload --help
cmake --install build --prefix "$HOME/.local"
```

On macOS, install CMake and OpenSSL with Homebrew and run `./setup.sh -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"`. The build and installation provide both `data-upload` and `data_upload`.

## Try the sample

Start the loopback tus fixture in one terminal and run the sample configuration in a second terminal from the repository root.

```bash
python3 tests/fixtures/tus_server.py
```

```bash
./build/data_upload params.json
./build/data-upload samples http://127.0.0.1:1080/files --allow-http --state-dir state
```

The sample has four synthetic files in two folders. Rerun the same command while the server is running to reuse the uploads. The fixture holds small payloads in memory for local testing. The [sample OpenAPI contract](upload/openapi3.yaml) describes its endpoints.

## Upload destinations

### tus

```bash
export DATA_UPLOAD_TOKEN='your-token' # Optional
data-upload /path/to/dataset https://uploads.example.com/files/ --chunk-size-mib 16
```

Use the server's creation URL. The client sends base64-encoded `filename` and `path` metadata. Storing that path is the server's responsibility. The client stores the upload URL, file size, and modification time in `~/.local/state/data-upload-client/` by default. On rerun it queries the server for the byte offset. Choose a different directory with `--state-dir` or a different bearer token variable with `--token-env`. The bearer token stays in memory. Relative and absolute `Location` values must resolve to the creation origin. HTTPS is required by default.

### Amazon S3

```bash
data-upload /path/to/dataset s3://my-bucket/datasets/run-1/
```

Install [AWS CLI v2](https://docs.aws.amazon.com/cli/latest/userguide/getting-started-install.html) on `PATH`. It uses the standard AWS credential chain, including AWS profiles and roles. The client starts multipart uploads at the configured chunk size, stages one part at a time in the system temp directory, and attempts to abort incomplete multipart uploads on failure. The minimum chunk size is 5 MiB. An interrupted file starts again on rerun.

### Azure Blob Storage

```bash
export AZURE_STORAGE_CONNECTION_STRING='your-connection-string'
data-upload /path/to/recording azure://my-container/recording/run-1/ --dry-run
data-upload /path/to/recording azure://my-container/recording/run-1/
```

Use an Azure Storage connection string with an account key or a shared access signature. Use `--azure-connection-string-env NAME` to choose another variable, such as `SOURCE_AZURE_CONNECTION_STRING`. The client checks each blob before uploading. It skips blobs of the same size and reports a conflict for blobs of a different size. Large blobs upload in blocks with up to four block requests in flight per file. `--dry-run` performs the existence checks without modifying blobs.

## Configuration and status

Use [params.json](params.json) as a template. Paths in JSON are relative to the JSON file. Set `ClientConfig.destination` to the creation URL, bucket, or container. The standard CLI uses 8 MiB chunks. The numeric `UploaderConfig.chunk_size` values `0` through `6` select 500, 250, 50, 10, 5, 2, or 1 decimal MB, respectively. Value `7` selects adaptive chunking based on file size. The AWS multipart limits apply to S3.

Set `ThreadPoolConfig.worker_thread_num` to upload multiple files at once. Use `--watch` or `ClientConfig.watch` to rescan for new and changed files at `ClientConfig.root_folder_scan_interval` milliseconds. Press Ctrl+C to stop. Put completed files into a watched directory with a rename to avoid uploading files while they are being written.

Specify `ClientConfig.local_db_path` for a SQLite status database. Set `ClientConfig.enable_file_status_dump` and `log_file_path` to append status, size, and duration as CSV. Keep client state and logs outside the source directory. To summarize the synthetic log or plot your own, run the optional helper under `python/plotter`.

```bash
python3 python/plotter/hist.py python/plotter/sample_upload.csv 10
python3 python/plotter/hist.py upload.log 0 --output histogram.png # Requires Matplotlib
```

Project-owned code is available under the [MIT License](LICENSE).
