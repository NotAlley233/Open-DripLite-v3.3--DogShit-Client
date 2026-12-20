#!/usr/bin/env python3
"""Start an isolated vanilla Minecraft 1.8.9 session with a file command controller."""

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time
import uuid
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
CONTROLLER = ROOT / "tools/java/OpenDripGameTest.java"


def existing_file(path: Path, label: str) -> Path:
    resolved = path.expanduser().resolve(strict=True)
    if not resolved.is_file():
        raise ValueError(f"{label} is not a file: {resolved}")
    return resolved


def existing_directory(path: Path, label: str) -> Path:
    resolved = path.expanduser().resolve(strict=True)
    if not resolved.is_dir():
        raise ValueError(f"{label} is not a directory: {resolved}")
    return resolved


def parse_classpath(client_dir: Path) -> list[Path]:
    classpath_file = client_dir / "classpath.txt"
    if not classpath_file.is_file():
        raise ValueError(f"Missing {classpath_file}")
    entries = [entry.strip() for entry in classpath_file.read_text(encoding="utf-8").split(os.pathsep)
               if entry.strip()]
    if not entries:
        raise ValueError(f"Empty classpath file: {classpath_file}")
    resolved = []
    for entry in entries:
        path = Path(entry)
        if not path.is_absolute():
            path = client_dir / path
        path = path.resolve()
        if not path.is_file():
            raise ValueError(f"Classpath entry is missing: {path}")
        resolved.append(path)
    client_jar = (client_dir / "client.jar").resolve()
    if client_jar not in resolved:
        raise ValueError(f"The classpath does not include {client_jar}")
    return resolved


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--java", type=Path, required=True, help="x64 JDK java.exe")
    parser.add_argument("--javac", type=Path, required=True, help="matching x64 JDK javac.exe")
    parser.add_argument("--client-dir", type=Path, required=True,
                        help="prepared official 1.8.9 directory with client.jar, classpath.txt and natives/")
    parser.add_argument("--assets", type=Path, required=True, help="existing official Minecraft assets directory")
    parser.add_argument("--run-dir", type=Path, required=True, help="new, unused directory for this game session")
    parser.add_argument("--username", default="OpenDripTest")
    parser.add_argument("--width", type=int, default=960)
    parser.add_argument("--height", type=int, default=640)
    parser.add_argument("--wait", action="store_true", help="wait for the game to exit")
    args = parser.parse_args()

    if not re.fullmatch(r"[A-Za-z0-9_]{1,16}", args.username):
        parser.error("username must contain 1–16 ASCII letters, digits or underscores")
    if args.width < 320 or args.height < 240:
        parser.error("window dimensions must be at least 320×240")

    java = existing_file(args.java, "Java executable")
    javac = existing_file(args.javac, "Java compiler")
    client_dir = existing_directory(args.client_dir, "client directory")
    assets = existing_directory(args.assets, "assets directory")
    classpath = parse_classpath(client_dir)
    natives = existing_directory(client_dir / "natives", "native library directory")
    if not (assets / "indexes/1.8.json").is_file():
        raise ValueError(f"Missing official asset index {assets / 'indexes/1.8.json'}")
    if not CONTROLLER.is_file():
        raise ValueError(f"Missing test controller source {CONTROLLER}")

    run_dir = args.run_dir.expanduser().resolve()
    run_dir.parent.mkdir(parents=True, exist_ok=True)
    run_dir.mkdir(exist_ok=False)
    game_dir = run_dir / "game"
    profile_dir = run_dir / "user-profile"
    classes_dir = run_dir / "controller-classes"
    game_dir.mkdir()
    classes_dir.mkdir()
    roaming = profile_dir / "AppData/Roaming"
    local = profile_dir / "AppData/Local"
    roaming.mkdir(parents=True)
    local.mkdir(parents=True)
    (game_dir / "options.txt").write_text(
        "renderDistance:4\nmaxFps:60\nenableVsync:false\nfancyGraphics:false\n"
        "clouds:0\npauseOnLostFocus:false\n", encoding="utf-8")

    classpath_text = os.pathsep.join(str(path) for path in classpath)
    compile_log = run_dir / "controller-compile.log"
    with compile_log.open("wb") as output:
        subprocess.run(
            [str(javac), "--release", "8", "-Xlint:-options", "-cp", classpath_text,
             "-d", str(classes_dir), str(CONTROLLER)],
            cwd=client_dir, stdout=output, stderr=subprocess.STDOUT, check=True)

    identifier = uuid.UUID(bytes=hashlib.md5(
        ("OfflinePlayer:" + args.username).encode("utf-8")).digest(), version=3).hex
    game_args = [
        "--username", args.username,
        "--version", "1.8.9",
        "--gameDir", str(game_dir),
        "--assetsDir", str(assets),
        "--assetIndex", "1.8",
        "--uuid", identifier,
        "--accessToken", "0",
        "--userProperties", "{}",
        "--userType", "legacy",
        "--width", str(args.width),
        "--height", str(args.height),
    ]
    runtime_classpath = os.pathsep.join([str(classes_dir), *[str(path) for path in classpath]])
    command = [
        str(java), "-Xmx1G", "-Duser.home=" + str(profile_dir),
        "-Djava.library.path=" + str(natives),
        "-Dopendrip.test.dir=" + str(run_dir),
        "-cp", runtime_classpath, "org.opendrip.gametests.OpenDripGameTest", *game_args,
    ]
    child_env = os.environ.copy()
    child_env["USERPROFILE"] = str(profile_dir)
    child_env["APPDATA"] = str(roaming)
    child_env["LOCALAPPDATA"] = str(local)
    child_env["HOME"] = str(profile_dir)
    child_env["OPENDRIP_WATERMARK"] = "1"
    child_env["OPENDRIP_SELF_STATUS"] = "1"
    child_env.pop("JAVA_TOOL_OPTIONS", None)
    child_env.pop("_JAVA_OPTIONS", None)

    log_path = run_dir / "client.stdout.log"
    with log_path.open("wb") as output:
        process = subprocess.Popen(
            command, cwd=run_dir, env=child_env, stdout=output, stderr=subprocess.STDOUT,
            creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.DETACHED_PROCESS)

    record = {
        "pid": process.pid,
        "started_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "version": "1.8.9",
        "username": args.username,
        "java": str(java),
        "client_dir": str(client_dir),
        "client_jar": str((client_dir / "client.jar").resolve()),
        "assets": str(assets),
        "game_dir": str(game_dir),
        "user_profile": str(profile_dir),
        "window": f"{args.width}x{args.height}",
        "controller": str(CONTROLLER),
        "client_log": str(log_path),
    }
    (run_dir / "launch.json").write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(record, indent=2))
    if args.wait:
        return process.wait()
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as error:
        print(f"game launch failed: {error}", file=sys.stderr)
        raise SystemExit(1)
