"""A local fixture for the AWS CLI process boundary."""
import json
import os
from pathlib import Path
import sys


def main():
    arguments = sys.argv[1:]
    operation = arguments[1]
    source = arguments[arguments.index("--cli-input-json") + 1]
    assert source.startswith("file://")
    request = json.loads(Path(source[len("file://"):]).read_text())
    if "--body" in arguments:
        path = Path(arguments[arguments.index("--body") + 1])
        request["BodyLength"] = path.stat().st_size
    with Path(os.environ["AWS_FIXTURE_LOG"]).open("a") as log:
        json.dump([operation, request], log)
        log.write("\n")
    if operation == "upload-part" and request["PartNumber"] == 2 and os.environ.get("AWS_FIXTURE_FAIL"):
        return 1
    response = {}
    if operation == "create-multipart-upload":
        response["UploadId"] = "fake-upload"
    if operation == "upload-part":
        response["ETag"] = f'part-{request["PartNumber"]}'
    print(json.dumps(response))
    return 0


if __name__ == "__main__":
    sys.exit(main())
