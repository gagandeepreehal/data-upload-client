"""Show upload latency statistics from a client CSV or an older chunk log."""
import argparse
import csv
from pathlib import Path
import re
from statistics import mean, median, pstdev


def durations(log, minimum_mb):
    with log.open(newline="", encoding="utf-8") as stream:
        first = stream.readline()
        stream.seek(0)
        if first.strip() == "file,status,bytes,seconds":
            return [
                float(row["seconds"]) * 1000 for row in csv.DictReader(stream)
                if row["status"] == "uploaded" and int(row["bytes"]) >= minimum_mb * 1_000_000
            ]
        legacy_entry = re.compile(r"\d+:\s*\[\d+\]\s*\[\d+\]\s*\[(\d+)\]\s*\((\d+(?:\.\d+)?)\)")
        values = []
        for line in stream:
            match = legacy_entry.match(line.strip())
            if match and float(match[2]) >= minimum_mb:
                values.append(float(match[1]))
        return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log_file", type=Path)
    parser.add_argument("threshold", type=float, help="Minimum size in MB")
    parser.add_argument("--output", "-o", type=Path, help="Save a histogram image (requires Matplotlib)")
    args = parser.parse_args()
    values = durations(args.log_file, args.threshold)
    if not values:
        print("No completed uploads match the threshold.")
        return
    print(f"{len(values)} uploads, mean {mean(values):.2f} ms, median {median(values):.2f} ms, "
          f"standard deviation {pstdev(values):.2f} ms")
    if args.output:
        import matplotlib.pyplot as plt

        figure, axis = plt.subplots()
        axis.hist(values, bins="auto", edgecolor="white")
        axis.set(xlabel="Duration (ms)", ylabel="Uploads")
        figure.tight_layout()
        figure.savefig(args.output, dpi=150)


if __name__ == "__main__":
    main()
