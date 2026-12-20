#!/usr/bin/env python3
"""Send one local OpenDrip control request (including DEBUG live commands)."""
import argparse
import ctypes
from ctypes import wintypes as w
import json
import sys


kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
kernel32.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID, w.DWORD, w.DWORD, w.HANDLE]
kernel32.CreateFileW.restype = w.HANDLE
kernel32.WriteFile.argtypes = [w.HANDLE, w.LPCVOID, w.DWORD, ctypes.POINTER(w.DWORD), w.LPVOID]
kernel32.ReadFile.argtypes = [w.HANDLE, w.LPVOID, w.DWORD, ctypes.POINTER(w.DWORD), w.LPVOID]
kernel32.CloseHandle.argtypes = [w.HANDLE]
GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
INVALID_HANDLE = ctypes.c_void_p(-1).value


def request(pid, text):
    path = f"\\\\.\\pipe\\OpenDrip.Control.{pid}"
    handle = kernel32.CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, None, OPEN_EXISTING, 0, None)
    if handle == INVALID_HANDLE:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        payload = (text.rstrip("\r\n") + "\n").encode("utf-8")
        written = w.DWORD()
        if not kernel32.WriteFile(handle, payload, len(payload), ctypes.byref(written), None):
            raise ctypes.WinError(ctypes.get_last_error())
        buffer = ctypes.create_string_buffer(65536)
        read = w.DWORD()
        if not kernel32.ReadFile(handle, buffer, len(buffer) - 1, ctypes.byref(read), None):
            raise ctypes.WinError(ctypes.get_last_error())
        return buffer.raw[:read.value].decode("utf-8", "replace")
    finally:
        kernel32.CloseHandle(handle)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("request", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    text = " ".join(args.request)
    if not text:
        parser.error("request text required")
    try:
        reply = request(args.pid, text)
    except Exception as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 1
    print(reply, end="" if reply.endswith("\n") else "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
