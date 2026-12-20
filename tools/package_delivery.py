"""Publish the Windows x64 injector and client DLL from one Release build."""

import argparse
import ctypes
from ctypes import wintypes
from pathlib import Path
import re
import shutil
import struct
import tempfile
import zipfile


FILES = ("opendrip_injector.exe", "libdrip_lite.dll")


def check_pe(path, *, dll):
    with path.open("rb") as image:
        dos = image.read(64)
        if len(dos) != 64 or dos[:2] != b"MZ":
            raise ValueError(f"{path}: missing DOS header")
        image.seek(struct.unpack_from("<I", dos, 60)[0])
        header = image.read(26)
        if len(header) != 26 or header[:4] != b"PE\0\0":
            raise ValueError(f"{path}: missing PE header")
        machine = struct.unpack_from("<H", header, 4)[0]
        characteristics, magic = struct.unpack_from("<HH", header, 22)
        if machine != 0x8664 or magic != 0x20B or not characteristics & 0x0002:
            raise ValueError(f"{path}: expected a Windows x64 PE32+ image")
        if bool(characteristics & 0x2000) != dll:
            raise ValueError(f"{path}: expected a {'DLL' if dll else 'standalone executable'}")


def release_build_id(path):
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.LoadLibraryExW.argtypes = (wintypes.LPCWSTR, wintypes.HANDLE, wintypes.DWORD)
    kernel.LoadLibraryExW.restype = wintypes.HMODULE
    kernel.FindResourceW.argtypes = (wintypes.HMODULE, wintypes.LPCWSTR, ctypes.c_void_p)
    kernel.FindResourceW.restype = wintypes.HRSRC
    kernel.LoadResource.argtypes = (wintypes.HMODULE, wintypes.HRSRC)
    kernel.LoadResource.restype = wintypes.HGLOBAL
    kernel.LockResource.argtypes = (wintypes.HGLOBAL,)
    kernel.LockResource.restype = ctypes.c_void_p
    kernel.SizeofResource.argtypes = (wintypes.HMODULE, wintypes.HRSRC)
    kernel.SizeofResource.restype = wintypes.DWORD
    kernel.FreeLibrary.argtypes = (wintypes.HMODULE,)
    kernel.FreeLibrary.restype = wintypes.BOOL
    # Read PE resources without executing the DLL or resolving imports.
    load_as_datafile = 0x00000002
    rt_rcdata = 10
    module = kernel.LoadLibraryExW(str(path), None, load_as_datafile)
    if not module:
        raise ValueError(f"{path.name}: cannot read release resources")
    try:
        resource = kernel.FindResourceW(module, "OPENDRIP_RELEASE_BUILD_ID", rt_rcdata)
        size = kernel.SizeofResource(module, resource) if resource else 0
        if size in (32, 33):
            data = kernel.LoadResource(module, resource)
            address = kernel.LockResource(data) if data else None
            if address:
                value = ctypes.string_at(address, size)
                if re.fullmatch(rb"[0-9a-f]{32}\x00?", value):
                    return value[:32]
        raise ValueError(f"{path.name}: missing or invalid OpenDrip Release build ID")
    finally:
        kernel.FreeLibrary(module)


def check_existing_delivery(directory, destination):
    entries = {entry.name: entry for entry in directory.iterdir()}
    extra = sorted(entries.keys() - set(FILES))
    if extra:
        raise ValueError(f"{destination}: existing delivery contains extra entries: {', '.join(extra)}")
    if any(name not in entries or entries[name].is_symlink() or not entries[name].is_file() for name in FILES):
        raise ValueError(f"{destination}: existing directory is not an OpenDrip delivery")


def publish(build, package, archive):
    if package.exists():
        check_existing_delivery(package, package)
    package.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=".opendrip-delivery-", dir=package.parent))
    files = staging / "files"
    previous = staging / "previous"
    try:
        files.mkdir()
        for name in FILES:
            shutil.copy2(build / name, files / name)
            check_pe(files / name, dll=name.endswith(".dll"))
        if release_build_id(files / FILES[0]) != release_build_id(files / FILES[1]):
            raise ValueError("injector and DLL are from different Release builds")
        if archive:
            zip_path = staging / archive.name
            with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as bundle:
                for name in FILES:
                    bundle.write(files / name, Path(package.name) / name)
        if package.exists():
            package.rename(previous)
        try:
            if previous.exists():
                check_existing_delivery(previous, package)
            files.rename(package)
        except (OSError, ValueError):
            if previous.exists():
                previous.rename(package)
            raise
        if previous.exists():
            for name in FILES:
                (previous / name).unlink()
            previous.rmdir()
        if archive:
            zip_path.replace(archive)
    finally:
        if not previous.exists():
            shutil.rmtree(staging)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("out/windows-x64-release"))
    parser.add_argument("--output", type=Path, default=Path("out/release"))
    parser.add_argument("--name", default="driplite-win-x64")
    parser.add_argument("--zip", action="store_true", help="also archive the two files")
    args = parser.parse_args()

    build = args.build.resolve()
    output = args.output.resolve()
    if Path(args.name).name != args.name or args.name in ("", ".", ".."):
        parser.error("--name must be a single package directory name")
    package = output / args.name
    if package.resolve() != package or package == build or package in build.parents:
        parser.error("package must be a real child of --output outside the build tree source")
    archive = package.with_name(package.name + ".zip") if args.zip else None
    try:
        publish(build, package, archive)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    for name in FILES:
        print(package / name)
    if archive:
        print(archive)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
