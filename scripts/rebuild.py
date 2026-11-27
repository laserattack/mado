#!/usr/bin/env python3

from pathlib import Path
import shutil
import subprocess
import sys

PROJECT_ROOT = Path(__file__).resolve().parent.parent
BUILD_DIR = "build"


def main():
    try:
        build_dir = PROJECT_ROOT / BUILD_DIR
        if build_dir.exists():
            shutil.rmtree(build_dir)

        for command in (["meson", "setup", BUILD_DIR],
                        ["meson", "compile", "-C", BUILD_DIR]):
            result = subprocess.run(command, cwd=PROJECT_ROOT)
            if result.returncode:
                return result.returncode
    except OSError as error:
        print(error, file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
