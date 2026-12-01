#!/usr/bin/env python3
"""Turn a Twister JSON report into a Markdown table.

    scripts/twister_summary.py build/twister/twister.json

Used by scripts/ci.sh; in GitHub Actions the output is appended to the job
summary. Exits with 1 if the report is missing.
"""

import json
import os
import sys

ICON = {"passed": "✅", "failed": "❌", "error": "❌", "skipped": "⏭️", "filtered": "⏭️"}


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        with open(sys.argv[1], encoding="utf-8") as f:
            report = json.load(f)
    except FileNotFoundError:
        print(f"no Twister report at {sys.argv[1]}", file=sys.stderr)
        return 1

    env = report.get("environment", {})
    suites = sorted(report.get("testsuites", []), key=lambda s: s["name"])
    cases_total = sum(len(s.get("testcases", [])) for s in suites)
    cases_passed = sum(
        1 for s in suites for c in s.get("testcases", []) if c.get("status") == "passed"
    )
    suites_passed = sum(1 for s in suites if s.get("status") == "passed")

    print("## Twister results (native_sim, simulation only)\n")
    # A shallow CI checkout has no tags, so Twister only knows the commit;
    # ci.sh passes the revision pinned in west.yml for readability.
    zephyr = os.environ.get("ZEPHYR_REVISION") or env.get("zephyr_version", "?")
    print(f"Zephyr `{zephyr}` (commit `{env.get('zephyr_version', '?')}`), "
          f"toolchain `{env.get('toolchain', '?')}`\n")
    print(f"**{suites_passed}/{len(suites)} scenarios passed, "
          f"{cases_passed}/{cases_total} test cases passed**\n")
    print("| Scenario | Result | Test cases | Time |")
    print("|---|---|---:|---:|")
    for s in suites:
        status = s.get("status", "?")
        name = s["name"].split("/")[-1]
        cases = s.get("testcases", [])
        ok = sum(1 for c in cases if c.get("status") == "passed")
        secs = float(s.get("execution_time", 0) or 0)
        print(f"| `{name}` | {ICON.get(status, '')} {status} | {ok}/{len(cases)} | {secs:.1f} s |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
