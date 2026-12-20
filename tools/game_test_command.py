#!/usr/bin/env python3
"""Send one acknowledged command to an isolated OpenDripGameTest session."""

import argparse
import json
import os
import sys
import tempfile
import time
import uuid
from pathlib import Path


def atomic_write(path: Path, data: str) -> None:
    with tempfile.NamedTemporaryFile(
        mode="w", encoding="utf-8", dir=path.parent, delete=False, newline="\n"
    ) as stream:
        temporary = Path(stream.name)
        stream.write(data)
        stream.flush()
        os.fsync(stream.fileno())
    try:
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def wait_ready(run_dir: Path, timeout: float) -> str:
    ready = run_dir / "acceptance-ready.txt"
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if ready.is_file():
            text = ready.read_text(encoding="utf-8")
            if text.startswith("READY"):
                return text.strip()
            if text.startswith("FAIL"):
                raise RuntimeError(f"Game test controller failed to initialize:\n{text}")
        time.sleep(0.1)
    launch_log = run_dir / "client.stdout.log"
    raise TimeoutError(f"Game controller did not become ready. Inspect {launch_log}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_dir", type=Path)
    parser.add_argument("command", nargs="+")
    parser.add_argument("--timeout", type=float, default=30.0)
    parser.add_argument("--record", type=Path, help="optional path relative to the run directory")
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")

    run_dir = args.run_dir.expanduser().resolve(strict=True)
    if not run_dir.is_dir() or not (run_dir / "launch.json").is_file():
        parser.error("run_dir must contain launch.json from tools/launch_game_189.py")
    command = " ".join(args.command).strip()
    if not command or "\n" in command or "\r" in command:
        parser.error("command must be a nonempty single line")
    try:
        launch = json.loads((run_dir / "launch.json").read_text(encoding="utf-8"))
        pid = int(launch["pid"])
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
        parser.error(f"invalid launch.json: {error}")

    try:
        wait_ready(run_dir, min(args.timeout, 90.0))
        request_id = uuid.uuid4().hex
        request = run_dir / "acceptance-command.txt"
        response = run_dir / "acceptance-result.txt"
        if request.exists():
            parser.error("a previous game command is still pending")
        atomic_write(request, request_id + "\n" + command + "\n")
        deadline = time.monotonic() + args.timeout
        while time.monotonic() < deadline:
            if response.is_file():
                text = response.read_text(encoding="utf-8")
                response_id, separator, body = text.partition("\n")
                if separator and response_id == request_id:
                    print(body.strip())
                    if args.record:
                        destination = (run_dir / args.record).resolve()
                        if not destination.is_relative_to(run_dir):
                            parser.error("--record must stay inside run_dir")
                        destination.parent.mkdir(parents=True, exist_ok=True)
                        destination.write_text(body, encoding="utf-8")
                    return 0 if body.startswith("PASS ") else 1
            time.sleep(0.1)
        raise TimeoutError(f"Timed out waiting for {command!r} in PID {pid}; inspect client.stdout.log")
    except (OSError, RuntimeError, TimeoutError) as error:
        print(f"game command failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
