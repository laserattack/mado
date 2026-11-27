#!/usr/bin/env python3

"""Inspect an llvm-cov JSON export and check the project's coverage policy."""

import argparse
import json
import math
from pathlib import Path
import sys

PROJECT_ROOT = Path(__file__).resolve().parent.parent
COMPONENTS = {
    "libmado": (PROJECT_ROOT / "code/libmado/src", PROJECT_ROOT / "code/libmado/include"),
    "cli": (PROJECT_ROOT / "code/cli",),
}
MINIMUM_COVERAGE = {"lines": 95, "functions": 95, "regions": 90, "branches": 90}
PERCENT_SCALE = 100


def show_uncovered(entry):
    segments = entry.get("segments", [])
    regions = []
    for start, end in zip(segments, segments[1:]):
        if start[3] and start[2] == 0 and not start[5]:
            regions.append(f"{start[0]}:{start[1]}-{end[0]}:{end[1]}")
    branch_outcomes = {}
    for branch in entry.get("branches", []):
        missing = branch_outcomes.setdefault(tuple(branch[:2]), set())
        missing.update(name for name, count in zip(("true", "false"), branch[4:6]) if count == 0)

    branches = []
    for position, outcomes in sorted(branch_outcomes.items()):
        missing = "/".join(name for name in ("true", "false") if name in outcomes)
        if missing:
            branches.append(f"{position[0]}:{position[1]} ({missing})")
    if regions or branches:
        path = Path(entry["filename"]).resolve().relative_to(PROJECT_ROOT)
        print(f"\n{path}")
        if regions:
            print("  Unexecuted regions (line:column-line:column): " + ", ".join(regions))
        if branches:
            print("  Branch outcomes missing in at least one instantiation (line:column): " + ", ".join(branches))


def check_coverage(report, thresholds, show_details=False):
    if report["type"] != "llvm.coverage.json.export":
        raise ValueError("expected an llvm-cov JSON export")
    totals = {name: {metric: [0, 0] for metric in thresholds} for name in COMPONENTS}
    seen = set()

    for data in report["data"]:
        for entry in data["files"]:
            path = Path(entry["filename"]).resolve()
            component = next((name for name, roots in COMPONENTS.items()
                              if any(root in path.parents for root in roots)
                              and "3rdparty" not in path.relative_to(PROJECT_ROOT).parts), None)
            if component is None:
                continue
            if path in seen:
                raise ValueError(f"duplicate coverage file: {path}")
            seen.add(path)

            if show_details:
                show_uncovered(entry)

            for metric in thresholds:
                summary = entry["summary"][metric]
                count, covered = summary["count"], summary["covered"]
                if not isinstance(count, int) or not isinstance(covered, int) or not 0 <= covered <= count:
                    raise ValueError(f"invalid {metric} counters: {path}")
                totals[component][metric][0] += count
                totals[component][metric][1] += covered

    passed = True
    for component, roots in COMPONENTS.items():
        for root in roots:
            for path in sorted(root.rglob("*")):
                if path.suffix in (".c", ".cpp") and "3rdparty" not in path.parts and path not in seen:
                    print(f"{component}: missing coverage for {path.relative_to(PROJECT_ROOT)}", file=sys.stderr)
                    passed = False

    for component, metrics in totals.items():
        for metric, (count, covered) in metrics.items():
            minimum = thresholds[metric]
            accepted = count > 0 and covered * PERCENT_SCALE >= minimum * count
            percent = f"{PERCENT_SCALE * covered / count:.2f}%" if count else "no coverage data"
            print(f"{component:8} {metric:9} {percent:>18} ({covered}/{count}), "
                  f"required {minimum:g}%: {'PASS' if accepted else 'FAIL'}")
            passed = passed and accepted
    return passed


def percentage(value):
    number = float(value)
    if not math.isfinite(number) or not 0 <= number <= PERCENT_SCALE:
        raise argparse.ArgumentTypeError(f"coverage must be between 0 and {PERCENT_SCALE}")
    return number


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path, help="llvm-cov export JSON file")
    parser.add_argument("--show-uncovered", action="store_true", help="list unexecuted regions and branch outcomes")
    parser.add_argument("--strict", action="store_true",
                        help=f"require {PERCENT_SCALE}%% for every metric")
    for metric, minimum in MINIMUM_COVERAGE.items():
        parser.add_argument(f"--min-{metric}", type=percentage, default=minimum,
                            help=f"minimum {metric} coverage (default: {minimum}%%)")
    args = parser.parse_args()

    try:
        with args.report.open(encoding="utf-8") as source:
            report = json.load(source)
        return 0 if check_coverage(report, {metric: PERCENT_SCALE if args.strict else getattr(args, f"min_{metric}")
                                          for metric in MINIMUM_COVERAGE}, args.show_uncovered) else 1
    except (OSError, ValueError, KeyError, TypeError, IndexError) as error:
        print(f"Coverage check failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
