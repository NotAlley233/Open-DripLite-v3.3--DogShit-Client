#!/usr/bin/env python3
"""Inject a Windows x64 DLL into a running process with LoadLibraryW."""
import argparse
import ctypes
from ctypes import wintypes as w
import json
import sys
from pathlib import Path

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

PROCESS_CREATE_THREAD = 0x0002
PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_VM_OPERATION = 0x0008
PROCESS_VM_WRITE = 0x0020
PROCESS_VM_READ = 0x0010
MEM_COMMIT = 0x1000
MEM_RESERVE = 0x2000
PAGE_READWRITE = 0x04
WAIT_OBJECT_0 = 0

kernel32.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
kernel32.OpenProcess.restype = w.HANDLE
kernel32.VirtualAllocEx.argtypes = [w.HANDLE, w.LPVOID, ctypes.c_size_t, w.DWORD, w.DWORD]
kernel32.VirtualAllocEx.restype = w.LPVOID
kernel32.WriteProcessMemory.argtypes = [w.HANDLE, w.LPVOID, w.LPCVOID, ctypes.c_size_t,
                                        ctypes.POINTER(ctypes.c_size_t)]
kernel32.WriteProcessMemory.restype = w.BOOL
kernel32.GetModuleHandleW.argtypes = [w.LPCWSTR]
kernel32.GetModuleHandleW.restype = w.HMODULE
kernel32.GetProcAddress.argtypes = [w.HMODULE, w.LPCSTR]
kernel32.GetProcAddress.restype = w.LPVOID
kernel32.CreateRemoteThread.argtypes = [w.HANDLE, w.LPVOID, ctypes.c_size_t, w.LPVOID,
                                        w.LPVOID, w.DWORD, ctypes.POINTER(w.DWORD)]
kernel32.CreateRemoteThread.restype = w.HANDLE
kernel32.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
kernel32.WaitForSingleObject.restype = w.DWORD
kernel32.GetExitCodeThread.argtypes = [w.HANDLE, ctypes.POINTER(w.DWORD)]
kernel32.GetExitCodeThread.restype = w.BOOL
kernel32.VirtualFreeEx.argtypes = [w.HANDLE, w.LPVOID, ctypes.c_size_t, w.DWORD]
kernel32.CloseHandle.argtypes = [w.HANDLE]


def inject(pid, dll):
    path = str(Path(dll).resolve())
    if not Path(path).is_file():
        raise FileNotFoundError(path)
    access = (PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
              PROCESS_VM_WRITE | PROCESS_VM_READ)
    process = kernel32.OpenProcess(access, False, pid)
    if not process:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        payload = (path + "\0").encode("utf-16-le")
        remote = kernel32.VirtualAllocEx(process, None, len(payload), MEM_COMMIT | MEM_RESERVE,
                                         PAGE_READWRITE)
        if not remote:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            written = ctypes.c_size_t()
            if not kernel32.WriteProcessMemory(process, remote, payload, len(payload),
                                               ctypes.byref(written)) or written.value != len(payload):
                raise ctypes.WinError(ctypes.get_last_error())
            kernel32.GetModuleHandleW.restype = w.HMODULE
            local_kernel = kernel32.GetModuleHandleW("kernel32.dll")
            local_load = kernel32.GetProcAddress(local_kernel, b"LoadLibraryW")
            if not local_load:
                raise ctypes.WinError(ctypes.get_last_error())
            thread = kernel32.CreateRemoteThread(process, None, 0, local_load, remote, 0, None)
            if not thread:
                raise ctypes.WinError(ctypes.get_last_error())
            try:
                if kernel32.WaitForSingleObject(thread, 30000) != WAIT_OBJECT_0:
                    raise TimeoutError("LoadLibraryW did not finish")
                code = w.DWORD()
                if not kernel32.GetExitCodeThread(thread, ctypes.byref(code)):
                    raise ctypes.WinError(ctypes.get_last_error())
                return {"pid": pid, "dll": path, "load_library_result": code.value}
            finally:
                kernel32.CloseHandle(thread)
        finally:
            kernel32.VirtualFreeEx(process, remote, 0, 0x8000)
    finally:
        kernel32.CloseHandle(process)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--dll", required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(inject(args.pid, args.dll)))
    except Exception as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
