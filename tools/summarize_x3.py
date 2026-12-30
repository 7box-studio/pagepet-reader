#!/usr/bin/env python3
"""Summarize one or more X3 serial captures as CSV, keeping each run separate."""
import argparse
import csv
from pathlib import Path
import re
from statistics import median
import sys


PAGE = re.compile(
    r"chapter \d+/\d+ page \d+/\d+ render=(\d+)ms free=(\d+) largest=(\d+)"
    r"(?: action=(open|resume|retry|next|previous|contents|reflow|render) total=(\d+)ms)?")
FINGERPRINT = re.compile(r"TXT fingerprint=(\d+)ms bytes=\d+")
BUILD = re.compile(r"(catalog|layout spine=\S+) status=(\w+) time=(\d+)ms "
                   r"(?:tables=\d+ parse=\d+|arena=\d+ index=\d+)")
HEADER = ("capture", "operation", "count", "median_ms", "max_ms", "max_render_ms",
          "min_free_bytes", "min_largest_bytes")


def summarize(path):
    durations = {}
    pages = {}
    with path.open(encoding="utf-8", errors="replace") as stream:
        for number, line in enumerate(stream, 1):
            _, marker, message = line.partition("[reader] ")
            if not marker:
                continue
            message = message.strip()
            if match := PAGE.fullmatch(message):
                render, free, largest = map(int, match.group(1, 2, 3))
                action = match[4] or "legacy-render"
                elapsed = int(match[5]) if match[5] else render
                if elapsed < render:
                    raise ValueError(f"{path}:{number}: total is shorter than render")
                pages.setdefault(action, []).append((render, free, largest))
            elif match := FINGERPRINT.fullmatch(message):
                action, elapsed = "fingerprint", int(match[1])
            elif match := BUILD.fullmatch(message):
                action = f"{match[1].split()[0]}-{match[2]}"
                elapsed = int(match[3])
            elif message.startswith(("chapter ", "TXT fingerprint", "catalog ", "layout ")):
                raise ValueError(f"{path}:{number}: incomplete or unsupported reader timing")
            else:
                continue
            durations.setdefault(action, []).append(elapsed)

    if not pages:
        raise ValueError(f"{path}: no rendered pages found")
    for action, times in durations.items():
        metrics = ("", "", "")
        if action in pages:
            renders, free, largest = zip(*pages[action])
            metrics = (max(renders), min(free), min(largest))
        yield (str(path), action, len(times), median(times), max(times), *metrics)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", type=Path, nargs="+", help="one serial log per run")
    args = parser.parse_args()
    try:
        rows = [row for path in args.captures for row in summarize(path)]
    except (OSError, ValueError) as error:
        parser.error(str(error))
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(HEADER)
    writer.writerows(rows)


if __name__ == "__main__":
    main()
