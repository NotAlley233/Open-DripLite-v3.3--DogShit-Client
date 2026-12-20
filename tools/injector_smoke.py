"""Inject the packaged DLL into an already-running offline fixture JVM.

Verifies --pid injection, delayed readiness, repeated injection, the hidden
interactive console, the control pipe, one HTTP/FPS round-trip, and restart.
The fixture classes come from a build directory. The DLL and injector with
its embedded WebUI come from the delivery directory.
"""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request


def read_line(process):
    line = process.stdout.readline()
    if not line:
        error = process.stderr.read()
        raise RuntimeError(f"fixture exited: {error}")
    return line.strip()


def command(process, text):
    process.stdin.write(text + "\n")
    process.stdin.flush()
    return read_line(process)


def pipe(pid, message, timeout=2.0):
    path = rf"\\.\pipe\OpenDrip.Control.{pid}"
    deadline = time.monotonic() + timeout
    while True:
        try:
            with open(path, "r+b", buffering=0) as handle:
                handle.write(message.encode("ascii") + b"\n")
                return handle.read(4096).decode("ascii").split()
        except (FileNotFoundError, PermissionError, OSError):
            if time.monotonic() >= deadline:
                raise
            time.sleep(0.05)


def wait_ready(process, version_id, timeout=15.0):
    deadline = time.monotonic() + timeout
    while True:
        state = json.loads(command(process, "bootstrap-status"))
        if state[0] == 3:
            assert state[1] == 0 and state[2] == version_id, state
            return state
        assert state[0] != 4, state
        assert time.monotonic() < deadline, state
        time.sleep(0.05)


def http_json(url):
    with urllib.request.urlopen(url, timeout=5) as response:
        return json.loads(response.read().decode("utf-8"))


def save_settings(url, state, fields, expected=200):
    body = f"{state['pid']} {state['session']} {state['version']}\n" + fields
    request = urllib.request.Request(url + "/api/settings", body.encode("ascii"), method="PUT",
                                     headers={"Origin": url, "Content-Type": "text/plain"})
    try:
        with urllib.request.urlopen(request, timeout=5) as response:
            assert response.status == expected
            return json.load(response)
    except urllib.error.HTTPError as error:
        with error:
            assert error.code == expected, (error.code, error.read())


def run_version(version, version_id, jdk, fixture, package):
    classes = fixture / "classes"
    dll = package / "libdrip_lite.dll"
    injector = package / "opendrip_injector.exe"
    for path in (dll, injector):
        if not path.is_file():
            raise RuntimeError(f"package file missing: {path}")

    java = jdk / "bin" / "java.exe"
    process = subprocess.Popen(
        [str(java), "-Xcheck:jni", "-XX:+DisableAttachMechanism", "-XX:-EnableDynamicAgentLoading",
         "-cp", str(classes), "Fixture", version, str(fixture), str(dll)],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    console_process = None
    try:
        assert read_line(process) == "ready 0.5"
        injected = subprocess.run([str(injector), "--pid", str(process.pid), "--wait"],
                                  capture_output=True, text=True, timeout=60)
        assert injected.returncode == 0, (injected.returncode, injected.stdout, injected.stderr)
        assert "LoadLibraryW loaded" in injected.stdout, injected.stdout
        assert "Client ready" in injected.stdout, injected.stdout
        print(version, "injector --pid --wait", injected.stdout.strip().splitlines()[-1])
        listed = subprocess.run([str(injector), "--list"], capture_output=True, text=True, timeout=10)
        assert listed.returncode == 0 and str(process.pid) in listed.stdout, listed
        repeated = subprocess.run([str(injector), "--pid", str(process.pid), "--wait"],
                                  capture_output=True, text=True, timeout=60)
        assert repeated.returncode == 0 and "already loaded" in repeated.stdout, repeated
        assert "LoadLibraryW loaded" not in repeated.stdout and "Client ready" in repeated.stdout, repeated
        print(version, "repeated injection reused the existing module and ready session")

        # The injected DLL opens the pipe by itself; prove READY before the
        # fixture binds its exported API.
        deadline = time.monotonic() + 15
        while True:
            try:
                reply = pipe(process.pid, "GET 1")
                break
            except OSError:
                assert time.monotonic() < deadline, "control pipe did not open"
                time.sleep(0.05)
        assert reply[:4] == ["STATE", "1", "0", str(version_id)], reply
        session = int(reply[4])
        assert session > 0, reply

        # Bind the fixture's exported API to the already-loaded module so its
        # bootstrap/stop commands address the injected instance. The fixture
        # uses the DLL path passed on its own command line.
        assert command(process, "load") == "0"
        first = wait_ready(process, version_id)
        print(version, "bootstrap READY", first, "pipe session", session)

        # Console process must connect to the same pipe and expose the state.
        data_dir = tempfile.mkdtemp(prefix="opendrip-console-")
        console_process = subprocess.Popen(
            [str(injector), "--webui", "--serve", "--port", "0", "--pid", str(process.pid), "--data-dir", data_dir],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            creationflags=subprocess.CREATE_NO_WINDOW)
        url = console_process.stdout.readline().strip().rstrip("/")
        assert url.startswith("http://127.0.0.1:"), (url, console_process.stderr.read())
        deadline = time.monotonic() + 5
        while True:
            state = http_json(url + "/api/state")
            if state["connected"]:
                break
            assert time.monotonic() < deadline, state
            time.sleep(0.05)
        assert state["version"] == version_id and int(state["session"]) == session, state
        print(version, "console state", {"version": state["version"], "session": state["session"]})

        # Patch show_fps through the pipe and read it back.
        patched = pipe(process.pid, f"FPS 1 {version_id} {session} 1")
        assert patched[:3] == ["STATE", "1", "0"] and patched[11] == "1", patched
        readback = pipe(process.pid, "GET 1")
        assert readback[11] == "1", readback
        restored = pipe(process.pid, f"FPS 1 {version_id} {session} 0")
        assert restored[11] == "0", restored
        print(version, "show_fps patch 1 -> read-back -> restore 0 passed")

        saved = save_settings(url, state, "hud.show_fps 1\nhud.rounded 1")
        assert saved["applied"] and saved["hud"]["rounded"]
        assert pipe(process.pid, "GET 1")[11] == "1"
        save_settings(url, state, "hud.show_fps 0")
        assert pipe(process.pid, "GET 1")[11] == "0"
        print(version, "packaged HTTP batch saved and applied")

        # Stop and restart from the fixture thread; a swap completes teardown.
        assert command(process, "stop") == "0"
        command(process, "swap")
        assert command(process, f"start {version_id} false") == "0"
        second = wait_ready(process, version_id)
        new_session = int(pipe(process.pid, "GET 1")[4])
        assert new_session != session, (session, new_session)
        save_settings(url, state, "hud.show_fps 1", expected=409)
        assert pipe(process.pid, "GET 1")[11] == "0"
        print(version, "stop and restart passed", second, "new session", new_session)
        assert command(process, "stop") == "0"
        return {"version": version, "session": session, "restart_session": new_session}
    finally:
        if console_process is not None:
            console_process.terminate()
            try:
                console_process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                console_process.kill()
        try:
            process.stdin.close()
        except Exception:
            pass
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()


def run_delayed(version, version_id, jdk, fixture, package):
    process = subprocess.Popen(
        [str(jdk / "bin/java.exe"), "-XX:+DisableAttachMechanism", "-XX:-EnableDynamicAgentLoading",
         "-cp", str(fixture / "classes"), "Fixture", version, str(fixture),
         str(package / "libdrip_lite.dll"), "bootstrap-delayed"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    injected = None
    try:
        assert read_line(process) == "ready delayed"
        injected = subprocess.Popen(
            [str(package / "opendrip_injector.exe"), "--pid", str(process.pid), "--wait"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        while True:
            line = read_line(injected)
            if "LoadLibraryW loaded" in line:
                break
        assert command(process, "load") == "0"
        deadline = time.monotonic() + 5
        while True:
            status = json.loads(command(process, "bootstrap-status"))
            if status[0] == 2:
                break
            assert time.monotonic() < deadline, status
            time.sleep(0.02)
        assert injected.poll() is None, "injector reported success before the client was ready"
        assert command(process, "initialize-host") == "0.5"
        stdout, stderr = injected.communicate(timeout=45)
        assert injected.returncode == 0 and "Client ready" in stdout, (injected.returncode, stdout, stderr)
        assert pipe(process.pid, "GET 1")[:4] == ["STATE", "1", "0", str(version_id)]
        print(version, "delayed host: injector stayed waiting until the client control pipe became ready")
    finally:
        if injected is not None and injected.poll() is None:
            injected.kill()
            injected.wait(timeout=5)
        process.kill()
        process.wait(timeout=5)


def run_console(version, version_id, jdk, fixture, package):
    process = subprocess.Popen(
        [str(jdk / "bin/java.exe"), "-XX:+DisableAttachMechanism", "-XX:-EnableDynamicAgentLoading",
         "-cp", str(fixture / "classes"), "Fixture", version, str(fixture), str(package / "libdrip_lite.dll")],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    injected = None
    try:
        assert read_line(process) == "ready 0.5"
        with tempfile.TemporaryDirectory(prefix="opendrip-injector-ui-") as directory:
            startup = subprocess.STARTUPINFO()
            startup.dwFlags = subprocess.STARTF_USESHOWWINDOW
            startup.wShowWindow = subprocess.SW_HIDE
            injected = subprocess.Popen(
                [str(package / "opendrip_injector.exe"), "--ui", "--pid", str(process.pid), "--no-open"],
                creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=startup,
                env=dict(os.environ, TMP=directory, TEMP=directory))
            try:
                deadline = time.monotonic() + 10
                while True:
                    logs = list((Path(directory) / "OpenDrip/injector").glob(f"{injected.pid}-*.log"))
                    text = logs[0].read_text(encoding="utf-8") if logs else ""
                    if "Client ready" in text:
                        break
                    assert injected.poll() is None and time.monotonic() < deadline, text
                    time.sleep(0.05)
                assert "LoadLibraryW loaded" in text and "Waiting for the client control pipe" in text, text
                assert pipe(process.pid, "GET 1")[:4] == ["STATE", "1", "0", str(version_id)]
                print(version, "interactive console startup and progress log passed in an isolated hidden console")
            finally:
                if injected.poll() is None:
                    injected.terminate()
                injected.wait(timeout=5)
    finally:
        process.kill()
        process.wait(timeout=5)


def run_paths(jdk, fixture, package):
    with tempfile.TemporaryDirectory(prefix="opendrip-injector-paths-") as directory:
        root = Path(directory)
        relative = Path("中文 客户端") / "libdrip_lite.dll"
        dll = root / relative
        dll.parent.mkdir()
        shutil.copy2(package / "libdrip_lite.dll", dll)
        process = subprocess.Popen(
            [str(jdk / "bin/java.exe"), "-XX:+DisableAttachMechanism", "-XX:-EnableDynamicAgentLoading",
             "-cp", str(fixture / "classes"), "Fixture", "1.8.9", str(fixture), str(dll)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            assert read_line(process) == "ready 0.5"
            injector = str(package / "opendrip_injector.exe")
            result = subprocess.run(
                [injector, "--pid", str(process.pid), "--dll", str(relative), "--wait"], cwd=root,
                capture_output=True, text=True, encoding="utf-8", timeout=45)
            assert result.returncode == 0 and "Client ready" in result.stdout, result
            conflict = subprocess.run([injector, "--pid", str(process.pid)],
                                      capture_output=True, text=True, timeout=5)
            assert conflict.returncode == 2 and "another folder" in conflict.stdout, conflict
            existing = subprocess.run([injector, "--pid", str(process.pid), "--dll", str(dll)],
                                      capture_output=True, text=True, encoding="utf-8", timeout=5)
            assert existing.returncode == 0 and "already loaded" in existing.stdout, existing
            print("Unicode relative DLL path, loaded-module path conflict and legacy --pid mode passed")
        finally:
            process.kill()
            process.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jdk", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True, help="build/jvm-fixture")
    parser.add_argument("--package", type=Path, required=True, help="unpacked delivery directory")
    args = parser.parse_args()
    injector = args.package.resolve() / "opendrip_injector.exe"
    for arguments in (["--pid", "1garbage"], ["--pid", "-1"], ["--pid", "4294967296"],
                      ["--pid", "0"], ["--pid", "1", "--pid", "2"]):
        rejected = subprocess.run([str(injector), *arguments], capture_output=True, text=True, timeout=5)
        assert rejected.returncode == 1, (arguments, rejected)
    rejected = subprocess.run([str(injector), "--pid", str(os.getpid())],
                              capture_output=True, text=True, timeout=5)
    assert rejected.returncode == 2 and "jvm.dll" in rejected.stdout, rejected
    with tempfile.TemporaryDirectory(prefix="opendrip-bad-dll-") as directory:
        malformed = Path(directory) / "invalid.dll"
        malformed.write_bytes(b"not a PE image")
        rejected = subprocess.run([str(injector), "--pid", str(os.getpid()), "--dll", str(malformed)],
                                  capture_output=True, text=True, timeout=5)
        assert rejected.returncode == 2 and "valid Windows x64" in rejected.stdout, rejected
    print("strict PID parsing and non-JVM rejection passed")
    results = []
    for version, version_id in (("1.8.9", 0), ("1.21.4", 1)):
        results.append(run_version(version, version_id, args.jdk.resolve(), args.fixture.resolve(),
                                   args.package.resolve()))
        run_delayed(version, version_id, args.jdk.resolve(), args.fixture.resolve(), args.package.resolve())
        run_console(version, version_id, args.jdk.resolve(), args.fixture.resolve(), args.package.resolve())
    run_paths(args.jdk.resolve(), args.fixture.resolve(), args.package.resolve())
    print(json.dumps(results, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
