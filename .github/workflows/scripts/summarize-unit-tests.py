import os
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def main():
    report = Path(sys.argv[1])
    platform = os.environ.get("RUNNER_OS", "")
    lines = [f"## {platform + ' ' if platform else ''}unit tests", ""]
    if not report.is_file():
        lines.append("No test report was generated. Check the build and test logs.")
    else:
        root = ET.parse(report).getroot()
        cases = [case for case in root.iter("testcase") if case.get("status") != "notrun"]
        failed = [case for case in cases if case.find("failure") is not None or case.find("error") is not None]
        skipped = [case for case in cases if case.find("skipped") is not None and case not in failed]
        # ctest doesn't really have a concept of "passed" tests, which has always bugged me.
        # We gotta calculate it by subtracting the failed and skipped tests from the total number of test cases.
        passed = len(cases) - len(failed) - len(skipped)


        lines.extend([
            "| 🏃 Runs | ✅ Passed | ❌ Failed | ⏭️ Skipped |",
            "| ------: | --------: | --------: | ---------: |",
            f"| {len(cases):7} | {passed:9} | {len(failed):9} | {len(skipped):10} |",
        ])
        if failed:
            lines.extend(["", "**⚠️ Failed tests ⚠️**", ""])
            for case in failed:
                name = f"{case.get('classname', '')}.{case.get('name', '')}"
                lines.append(f"- `{name.replace('`', '')}`")
        lines.extend(["", "The complete XML report is available in the workflow artifacts."])

    summary = "\n".join(lines) + "\n"
    sys.stdout.reconfigure(encoding="utf-8")
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as output:
        output.write(summary)


if __name__ == "__main__":
    main()
