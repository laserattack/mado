"""Exercise the CLI against a private Windows console instead of captured pipes."""

import ctypes
from ctypes import wintypes
import json
import msvcrt
import subprocess
import sys


LEGACY_CODE_PAGE = 866
UTF8_CODE_PAGE = 65001
SCREEN_CHARACTER_COUNT = 4096
COMMAND_TIMEOUT = 10


class Console_Position(ctypes.Structure):
    _fields_ = [("x", wintypes.SHORT), ("y", wintypes.SHORT)]


def main():
    executable, expected_name = sys.argv[1:]
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.SetConsoleCP.argtypes = [wintypes.UINT]
    kernel.SetConsoleCP.restype = wintypes.BOOL
    kernel.SetConsoleOutputCP.argtypes = [wintypes.UINT]
    kernel.SetConsoleOutputCP.restype = wintypes.BOOL
    kernel.GetConsoleCP.restype = wintypes.UINT
    kernel.GetConsoleOutputCP.restype = wintypes.UINT
    kernel.ReadConsoleOutputCharacterW.argtypes = [
        wintypes.HANDLE, wintypes.LPWSTR, wintypes.DWORD,
        Console_Position, ctypes.POINTER(wintypes.DWORD),
    ]
    kernel.ReadConsoleOutputCharacterW.restype = wintypes.BOOL

    def reset_encoding():
        if not kernel.SetConsoleCP(LEGACY_CODE_PAGE) or not kernel.SetConsoleOutputCP(LEGACY_CODE_PAGE):
            raise ctypes.WinError(ctypes.get_last_error())

    def read_screen(console):
        text = ctypes.create_unicode_buffer(SCREEN_CHARACTER_COUNT)
        count = wintypes.DWORD()
        handle = msvcrt.get_osfhandle(console.fileno())
        if not kernel.ReadConsoleOutputCharacterW(
                handle, text, SCREEN_CHARACTER_COUNT, Console_Position(0, 0), ctypes.byref(count)):
            raise ctypes.WinError(ctypes.get_last_error())
        return text[:count.value]

    with open("CONOUT$", "wb", buffering=0) as output, open("CONIN$", "rb", buffering=0) as input:
        reset_encoding()
        listed = subprocess.run(
            [executable, "ls", "-format", "jsonl", "-hide-path"],
            stdin=input, stdout=output, stderr=subprocess.PIPE, timeout=COMMAND_TIMEOUT,
        )
        console_output = (listed.returncode == 0 and listed.stderr == b"" and
                          expected_name in read_screen(output) and
                          kernel.GetConsoleCP() == UTF8_CODE_PAGE and
                          kernel.GetConsoleOutputCP() == UTF8_CODE_PAGE)

        reset_encoding()
        unknown_command = "unknown-" + expected_name
        failed = subprocess.run(
            [executable, unknown_command], input=b"", stdout=subprocess.PIPE,
            stderr=output, timeout=COMMAND_TIMEOUT,
        )
        console_error = (failed.returncode == 1 and failed.stdout == b"" and
                         unknown_command in read_screen(output) and
                         kernel.GetConsoleCP() == LEGACY_CODE_PAGE and
                         kernel.GetConsoleOutputCP() == UTF8_CODE_PAGE)

        reset_encoding()
        captured = subprocess.run(
            [executable, "ls", "-format", "jsonl", "-hide-path"],
            input=b"", capture_output=True, timeout=COMMAND_TIMEOUT,
        )
        redirected = (captured.returncode == 0 and captured.stderr == b"" and
                      json.loads(captured.stdout.decode("utf-8"))["name"] == expected_name and
                      kernel.GetConsoleCP() == LEGACY_CODE_PAGE and
                      kernel.GetConsoleOutputCP() == LEGACY_CODE_PAGE)

    print(json.dumps({"console_output": console_output, "console_error": console_error,
                      "redirected": redirected}))


if __name__ == "__main__":
    main()
