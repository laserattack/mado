#!/usr/bin/env python3

"""Build with Clang, run all tests, and enforce coverage thresholds.

Requires meson, ninja, clang, clang++, llvm-cov and llvm-profdata.
Use --cc, --cxx, --llvm-cov and --llvm-profdata to select a matching
LLVM toolchain. On macOS, tools are also discovered through xcrun.
Temporary builds and profiles are automatically removed, even on failure.
Each invocation writes a fresh build/coverage.json report, including when
tests or coverage thresholds fail. Unexecuted regions and branch outcomes
are printed; use scripts/coverage-report.py to inspect the JSON again separately.
"""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

PROJECT_ROOT = Path(__file__).resolve().parent.parent
BUILD_ROOT = PROJECT_ROOT / "build"
COVERAGE_FLAGS = ["-fprofile-instr-generate", "-fcoverage-mapping"]
PROFILE_PATTERN = "%m-%p.profraw"
REPORT_PATH = BUILD_ROOT / "coverage.json"


def find_tool(name):
    path = shutil.which(name)
    if path:
        return path
    if sys.platform == "darwin":
        result = subprocess.run(["xcrun", "--find", name], capture_output=True, text=True)
        if result.returncode == 0:
            return result.stdout.strip()
    raise ValueError(f"Cannot find {name}; install LLVM or specify its path explicitly")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for option, tool in (("cc", "clang"), ("cxx", "clang++"),
                         ("llvm-cov", "llvm-cov"), ("llvm-profdata", "llvm-profdata")):
        parser.add_argument(f"--{option}", default=tool)
    parser.add_argument("--strict", action="store_true", help="require complete coverage for every metric")
    args = parser.parse_args()

    try:
        REPORT_PATH.unlink(missing_ok=True)
        cc, cxx, cov, profdata = (find_tool(tool) for tool in
                                (args.cc, args.cxx, args.llvm_cov, args.llvm_profdata))
        BUILD_ROOT.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="coverage-", dir=BUILD_ROOT) as temporary:
            work = Path(temporary)
            build = work / "build"
            profiles = work / "profiles"
            profiles.mkdir()
            environment = os.environ.copy()
            environment.update(CC=cc, CXX=cxx, TMPDIR=str(work), TMP=str(work), TEMP=str(work),
                               LLVM_PROFILE_FILE=str(profiles / PROFILE_PATTERN))

            def run(command, **kwargs):
                return subprocess.run(command, cwd=PROJECT_ROOT, env=environment, check=True, **kwargs)

            flags = json.dumps(COVERAGE_FLAGS)
            run(["meson", "setup", str(build), str(PROJECT_ROOT), "--buildtype=debug",
                 "-Doptimization=0", f"-Dc_args={flags}", f"-Dcpp_args={flags}",
                 f"-Dc_link_args={flags}", f"-Dcpp_link_args={flags}"])
            tests = subprocess.run(["meson", "test", "-C", str(build), "--print-errorlogs"],
                                   cwd=PROJECT_ROOT, env=environment)
            raw_profiles = sorted(profiles.glob("*.profraw"))
            if not raw_profiles:
                raise ValueError("Tests produced no LLVM profiles")
            profile = work / "coverage.profdata"
            profile_list = work / "profiles.txt"
            profile_list.write_text("".join(f"{path}\n" for path in raw_profiles), encoding="utf-8")
            run([profdata, "merge", "-sparse", "-f", str(profile_list), "-o", str(profile)])

            targets = json.loads(run(["meson", "introspect", "--targets", str(build)],
                                     capture_output=True, text=True).stdout)
            binaries = [filename for target in targets if target["type"] == "executable"
                        for filename in target["filename"]]
            if not binaries:
                raise ValueError("No instrumented executables found")
            objects = [binaries[0]]
            for binary in binaries[1:]:
                objects.extend(["-object", binary])
            sources = sorted(str(path) for root in
                             (PROJECT_ROOT / "code/libmado/src", PROJECT_ROOT / "code/libmado/include",
                              PROJECT_ROOT / "code/cli")
                             for path in root.rglob("*")
                             if path.suffix in (".c", ".cpp", ".h", ".hpp")
                             and "3rdparty" not in path.parts)
            run([cov, "report", *objects, f"-instr-profile={profile}", *sources])
            report = work / "coverage.json"
            with report.open("w", encoding="utf-8") as output:
                run([cov, "export", *objects, f"-instr-profile={profile}",
                     *sources], stdout=output)
            report.replace(REPORT_PATH)
            print(f"Coverage report: {REPORT_PATH}", flush=True)
            check = subprocess.run([sys.executable, str(PROJECT_ROOT / "scripts/coverage-report.py"), str(REPORT_PATH),
                                    "--show-uncovered",
                                    *(["--strict"] if args.strict else [])],
                                   cwd=PROJECT_ROOT, env=environment)
            return 1 if tests.returncode or check.returncode else 0
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Coverage run failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
