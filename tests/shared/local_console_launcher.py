"""Verify that a short-lived launcher reuses an independent local console."""

import argparse
import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import urllib.error
import urllib.request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("console", type=Path)
    args = parser.parse_args()
    with socket.socket() as reserved:
        reserved.bind(("127.0.0.1", 0))
        port = reserved.getsockname()[1]
    console_pid = 0
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    with tempfile.TemporaryDirectory(prefix="opendrip-console-launch-") as directory:
        url = f"http://127.0.0.1:{port}"

        def launch(pid):
            subprocess.run([str(args.console.resolve()), "--webui", "--port", str(port), "--pid", str(pid),
                            "--data-dir", directory, "--no-open"], check=True, capture_output=True,
                           timeout=10, creationflags=subprocess.CREATE_NO_WINDOW)

        def state():
            with urllib.request.urlopen(url + "/api/state", timeout=3) as response:
                return json.load(response)

        def expect_rejection(path, body, code):
            request = urllib.request.Request(url + path, body.encode("ascii"), method="PUT",
                                             headers={"Origin": url, "Content-Type": "text/plain"})
            try:
                with urllib.request.urlopen(request, timeout=3) as response:
                    raise AssertionError((response.status, response.read()))
            except urllib.error.HTTPError as error:
                with error:
                    assert error.code == code, (error.code, error.read())

        try:
            launch(123)
            first = state()
            console_pid = first["console_pid"]
            assert console_pid and first["pid"] == 123 and not first["connected"]
            launch(456)
            second = state()
            assert second["console_pid"] == console_pid and second["pid"] == 456
            assert second["application"] == "OpenDrip" and not second["saved"]
            for invalid in ("-1", "+456", "4294967296", "0", "456 123"):
                expect_rejection("/api/client", invalid, 400)
            assert state()["pid"] == 456

            expect_rejection("/api/settings", "123 0 0\nhud.show_fps 1", 409)
            blocked = Path(directory) / "1.8.9.settings"
            blocked.mkdir()
            expect_rejection("/api/settings", "456 0 0\nhud.show_fps 1\nhud.rounded 1", 500)
            assert not state()["saved"]
            assert not list(Path(directory).glob("*.tmp.*"))
            print("local console launcher: reuse, invalid PID and failed save handling passed")
        finally:
            if console_pid:
                handle = kernel.OpenProcess(0x00100001, False, console_pid)  # SYNCHRONIZE | PROCESS_TERMINATE
                assert handle, ctypes.get_last_error()
                try:
                    assert kernel.TerminateProcess(handle, 0), ctypes.get_last_error()
                    assert kernel.WaitForSingleObject(handle, 5000) == 0
                finally:
                    kernel.CloseHandle(handle)


if __name__ == "__main__":
    main()
