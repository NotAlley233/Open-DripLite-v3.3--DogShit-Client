"""Exercise HTTP -> named pipe -> the running DLL, including WGL output."""

import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import subprocess
import tempfile
import time
import urllib.error
import urllib.request


def pipe(pid, message):
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    call = kernel.CallNamedPipeW
    call.argtypes = [wintypes.LPCWSTR, wintypes.LPVOID, wintypes.DWORD, wintypes.LPVOID,
                     wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.DWORD]
    call.restype = wintypes.BOOL
    request = ctypes.create_string_buffer(message.encode("ascii"))
    response = ctypes.create_string_buffer(32768)  # Match the control pipe's reply buffer.
    received = wintypes.DWORD()
    assert call(r"\\.\pipe\OpenDrip.Control." + str(pid), request, len(message), response,
                len(response), ctypes.byref(received), 2000), ctypes.get_last_error()
    return response.raw[:received.value].decode("ascii").split()


def check(version, version_id, command, control, present, executable, pid):
    process = None
    url = None

    def stop_console():
        nonlocal process
        if process:
            process.terminate()
            out, err = process.communicate(timeout=5)
            assert not err, err
            process = None

    def start_console(directory):
        nonlocal process, url
        process = subprocess.Popen([str(executable), "--webui", "--serve", "--port", "0", "--pid", str(pid),
                                    "--data-dir", str(directory)], stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True, creationflags=subprocess.CREATE_NO_WINDOW)
        url = process.stdout.readline().strip().rstrip("/")
        assert url.startswith("http://127.0.0.1:"), (url, process.stderr.read())

    def http(path="/api/state", body=None, *, origin=None, expected=200, headers=None):
        values = {} if body is None else {"Origin": url if origin is None else origin,
                                         "Content-Type": "text/plain"}
        values.update(headers or {})
        request = urllib.request.Request(url + path, None if body is None else body.encode("ascii"), values,
                                         method="GET" if body is None else "PUT")
        try:
            response = urllib.request.urlopen(request, timeout=5)
        except urllib.error.HTTPError as error:
            assert error.code == expected, (error.code, error.read())
            return None
        with response:
            assert response.status == expected
            assert response.headers["Cache-Control"] == "no-store"
            text = response.read().decode("utf-8")
            return text if path == "/" else json.loads(text)

    def wait_state(predicate):
        until = time.monotonic() + 5
        while True:
            current = http()
            if predicate(current):
                return current
            assert time.monotonic() < until, current
            time.sleep(0.02)

    def other_fields(state):
        return state["hud"]

    def expect_pixels(visible):
        until = time.monotonic() + 2
        while True:
            _, fps, _ = present("hud-frame")
            if (fps > 0) == visible:
                return
            assert time.monotonic() < until, (visible, fps)

    def settings(changes, *, selected=version_id, context=None, expected=200):
        if context is None:
            context = http()
        header = f"{context['pid']} {context['session']} {selected}"
        body = "\n".join((header, *(f"{name} {value}" for name, value in changes)))
        return http("/api/settings", body, expected=expected)

    def save(value, selected=version_id):
        return settings([("hud.show_fps", int(value))], selected=selected)

    with tempfile.TemporaryDirectory(prefix="opendrip-controls-") as temporary:
        directory = Path(temporary)
        try:
            start_console(directory)
            offline = http()
            assert not offline["connected"] and not offline["saved"] and not offline["applied"]
            assert offline["network_delay"] == "unknown"
            assert offline["host_selection"] == 0 and offline["host_mapping"] == "unknown"
            assert offline["host_selection_source"] == "unknown"
            assert "OpenDrip" in http("/") and "OFFLINE" in http("/")
            http(body="0 1", path="/api/settings", origin="https://example.invalid", expected=403)
            http(headers={"Host": "example.invalid"}, expected=403)
            http(body="0 1 extra", path="/api/settings", expected=400)
            assert not list(directory.glob("*.settings"))

            assert command("nio-open") == "1"
            control(f"start {version_id} false")
            control("hud-theme 14")
            control("hud-on")
            initial = wait_state(lambda state: state["connected"])
            assert initial["version"] == version_id and initial["version_name"] == version
            assert initial["host_selection"] == (15 if version_id == 0 else 54)
            assert initial["host_mapping"] in (
                ("legacy_notch", "legacy_mcp", "legacy_srg") if version_id == 0 else
                ("modern_notch", "modern_mojang", "modern_srg", "modern_intermediary"))
            assert initial["host_selection_source"] in ("signature", "shared", "requested")
            assert initial["network_delay"] == "filter_unset"
            assert not initial["saved"] and initial["fields"][0]["value"] is False
            assert http()["revision"] == initial["revision"], "reading state submitted settings"
            assert initial["hud"]["scale"] == 0.375 and initial["hud"]["notices"]
            assert initial["hud"]["blue"] == 1 and initial["hud"]["lowercase"]

            session = int(initial["session"])
            assert pipe(pid, f"FPS 1 {1-version_id} {session} 1\n")[2] == "1"
            assert pipe(pid, f"FPS 1 {version_id} {session+1} 1\n")[2] == "1"
            assert pipe(pid, f"FPS 1 {version_id} {session} 2\n")[2] == "1"
            assert pipe(pid, "GET 1 extra\n")[2] == "1"
            assert http()["revision"] == initial["revision"]
            settings([("hud.show_fps", 1), ("hud.mode", "invalid")], context=initial, expected=400)
            settings([("hud.show_fps", 1), ("hud.show_fps", 0)], context=initial, expected=400)
            settings([("hud.show_fps", 1)], context={**initial, "pid": pid + 1}, expected=409)
            settings([("hud.show_fps", 1)], context={**initial, "session": "0"}, expected=409)
            assert not list(directory.glob("*.settings"))
            assert http()["revision"] == initial["revision"]
            applied = save(True)
            assert applied["saved"] and applied["applied"] and applied["fields"][0]["value"]
            assert applied["network_delay"] == "filter_unset"
            assert other_fields(applied) == other_fields(initial), (initial, applied)

            graphics = command("graphics") == "true"
            if graphics:
                present("swap")
                expect_pixels(True)
            hidden = save(False)
            assert hidden["applied"] and not hidden["fields"][0]["value"]
            assert other_fields(hidden) == other_fields(initial)
            if graphics:
                expect_pixels(False)
            # A full host submission changes other HUD fields between patches.
            control("hud-theme 3")
            changed = http()
            assert changed["hud"]["rounded"] and changed["hud"]["scale"] == 0.75
            assert not changed["hud"]["notices"]
            applied = save(True)
            assert applied["applied"] and other_fields(applied) == other_fields(changed)
            if graphics:
                expect_pixels(True)

            # No open browser/HTTP connection is needed to retain DLL settings.
            before_close = pipe(pid, "GET 1\n")
            stop_console()
            assert pipe(pid, "GET 1\n") == before_close
            start_console(directory)
            restored = wait_state(lambda state: state["applied"])
            assert restored["desired"] is True and other_fields(restored) == other_fields(changed)
            assert http()["revision"] == restored["revision"], "polling resent an acknowledged edit"
            assert http("/api/client", str(pid))["revision"] == restored["revision"], "same PID replayed an acknowledged edit"

            control("stop")
            present("swap")
            disconnected = wait_state(lambda state: not state["connected"])
            assert disconnected["saved"] and not disconnected["applied"]
            assert disconnected["network_delay"] == "unknown"
            pending = save(False)
            assert pending["saved"] and not pending["applied"]
            # Store the other version independently, then reconnect this version.
            other = save(True, 1-version_id)
            assert other["version"] == 1-version_id and other["saved"] and not other["applied"]
            control(f"start {version_id} false")
            reconnected = wait_state(lambda state: state["connected"] and state["applied"])
            assert int(reconnected["session"]) != session and reconnected["version"] == version_id
            assert reconnected["network_delay"] == "filter_unset"
            assert reconnected["desired"] is False and reconnected["fields"][0]["value"] is False
            assert reconnected["hud"]["scale"] == 0.5 and reconnected["hud"]["notices"]
            assert not reconnected["hud"]["rounded"] and not reconnected["hud"]["enabled"]
            assert pipe(pid, f"FPS 1 {version_id} {session} 1\n")[2] == "1", "old session accepted"
            settings([("hud.show_fps", 1)], context=initial, expected=409)
            assert http()["revision"] == reconnected["revision"]
            assert (directory / f"{version}.settings").read_text().endswith("hud.show_fps=0\n")
            assert (directory / f"{('1.21.4' if version_id == 0 else '1.8.9')}.settings").read_text().endswith("hud.show_fps=1\n")

            stop_console()
            (directory / f"{version}.settings").write_text(
                "OpenDrip settings 2\nhud.show_fps=1\nhud.enabled=1\nhud.effects=1\n", encoding="ascii")
            start_console(directory)
            migrated = wait_state(lambda state: state["applied"])
            assert migrated["hud"]["rounded"] and migrated["hud"]["effects"]
            control("hud-theme 4")
            batch = settings([("hud.effects", 1), ("hud.rounded", 1), ("hud.mode", 1)])
            assert batch["applied"] and batch["hud"]["effects"] and batch["hud"]["rounded"]
            assert batch["hud"]["mode"] == 1

            def background_length():
                frames = [present("hud-frame") for _ in range(3)]
                return int(command("hud-background-run")), frames[-1][1]

            if graphics:
                rounded_length, rounded_pixels = background_length()
            plain = settings([("hud.rounded", 0)])
            assert not plain["hud"]["rounded"] and plain["hud"]["effects"]
            if graphics:
                plain_length, plain_pixels = background_length()
                assert rounded_length >= 20 and plain_length < 10, (
                    rounded_length, plain_length, rounded_pixels, plain_pixels)
            stop_console()
            start_console(directory)
            explicit = wait_state(lambda state: state["applied"])
            assert not explicit["hud"]["rounded"] and explicit["hud"]["effects"]

            print(version, "local HTTP, pipe session checks, atomic HUD patch, persistence and reconnect passed")
            assert command("nio-close") == "1"
            print(version, "FPS WGL toggle passed" if graphics else "FPS WGL toggle skipped: no context")
            return graphics
        finally:
            stop_console()
            control("stop")
            present("swap")
            if command("graphics-stop") != "ok":
                raise AssertionError("graphics stop failed")
