#!/usr/bin/env python3

"""Run all tests under ASan/UBSan and bounded query fuzzing with Clang.

Requires meson, ninja, and a Clang distribution including sanitizer runtimes
and libFuzzer (Apple Clang may not include libFuzzer). Homebrew LLVM is selected
automatically on macOS. Select tool paths with --cc and --cxx.
Use --mode sanitizers or --mode fuzz to run one stage.
Builds and generated corpus are temporary; failing fuzz inputs are kept under
build/safety-artifacts for reproduction with a new fuzz build.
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
ARTIFACT_ROOT = BUILD_ROOT / "safety-artifacts"
DEFAULT_SECONDS = 60
DEFAULT_MAX_LENGTH = 4096
INPUT_TIMEOUT = 10
RSS_LIMIT_MB = 2048
TEST_TIMEOUT_MULTIPLIER = 3
FUZZ_EXIT_GRACE_SECONDS = 30


def default_compiler(name):
    # Apple's compiler may provide sanitizers without the libFuzzer runtime.
    if sys.platform == "darwin" and shutil.which("brew"):
        result = subprocess.run(["brew", "--prefix", "llvm"], capture_output=True, text=True)
        if result.returncode == 0:
            tool = Path(result.stdout.strip()) / "bin" / name
            if tool.is_file():
                return str(tool)
    return name


def positive_integer(value):
    number = int(value)
    if number <= 0:
        raise argparse.ArgumentTypeError("must be a positive integer")
    return number


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--mode", choices=("all", "sanitizers", "fuzz"), default="all")
    parser.add_argument("--cc", default=default_compiler("clang"))
    parser.add_argument("--cxx", default=default_compiler("clang++"))
    parser.add_argument("--seconds", type=positive_integer, default=DEFAULT_SECONDS)
    parser.add_argument("--max-length", type=positive_integer, default=DEFAULT_MAX_LENGTH)
    args = parser.parse_args()

    try:
        cc, cxx = (shutil.which(tool) for tool in (args.cc, args.cxx))
        if not cc or not cxx:
            raise ValueError("Cannot find Clang; specify --cc and --cxx")

        BUILD_ROOT.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="safety-", dir=BUILD_ROOT) as temporary:
            work = Path(temporary)
            environment = os.environ.copy()
            environment.update(CC=cc, CXX=cxx, TMPDIR=str(work), TMP=str(work), TEMP=str(work),
                               PATH=str(Path(cxx).parent) + os.pathsep + environment.get("PATH", ""),
                               ASAN_OPTIONS="halt_on_error=1:abort_on_error=1",
                               UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")

            def run(command, **kwargs):
                subprocess.run(command, cwd=PROJECT_ROOT, env=environment, check=True, **kwargs)

            def setup(build, fuzz=False):
                flags = ["-fno-omit-frame-pointer", "-fno-sanitize-recover=all"]
                run(["meson", "setup", str(build), str(PROJECT_ROOT), "--buildtype=debug",
                     "-Doptimization=1", "-Db_sanitize=address,undefined",
                     f"-Dc_args={json.dumps(flags)}", f"-Dcpp_args={json.dumps(flags)}",
                     *(["-Dfuzzing=true"] if fuzz else [])])

            if args.mode in ("all", "sanitizers"):
                build = work / "sanitizers"
                setup(build)
                run(["meson", "test", "-C", str(build), "--print-errorlogs",
                     "--timeout-multiplier", str(TEST_TIMEOUT_MULTIPLIER)])

            if args.mode in ("all", "fuzz"):
                build = work / "fuzz"
                setup(build, fuzz=True)
                run(["meson", "compile", "-C", str(build), "fuzz_query"])
                corpus = work / "corpus"
                shutil.copytree(PROJECT_ROOT / "scripts/fuzz/corpus", corpus)
                # Include byte sequences that cannot be represented in text seeds.
                (corpus / "binary").write_bytes(b'name == "a\x00b\xff"')
                ARTIFACT_ROOT.mkdir(exist_ok=True)
                executable = build / ("fuzz_query.exe" if os.name == "nt" else "fuzz_query")
                run([str(executable), str(corpus), f"-max_total_time={args.seconds}",
                     f"-max_len={args.max_length}", f"-timeout={INPUT_TIMEOUT}",
                     f"-dict={PROJECT_ROOT / 'scripts/fuzz/query.dict'}",
                     f"-rss_limit_mb={RSS_LIMIT_MB}",
                     f"-artifact_prefix={ARTIFACT_ROOT}{os.sep}"],
                    timeout=args.seconds + FUZZ_EXIT_GRACE_SECONDS)

        print("Safety checks passed", flush=True)
        return 0
    except (OSError, ValueError, subprocess.CalledProcessError, subprocess.TimeoutExpired) as error:
        print(f"Safety checks failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
