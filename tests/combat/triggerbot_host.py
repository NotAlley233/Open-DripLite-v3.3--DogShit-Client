"""Build and exercise the selector's JNI bindings in a standalone JVM fixture."""

import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jdk", type=Path)
    parser.add_argument("--compiler", default="g++")
    args = parser.parse_args()
    jdk = args.jdk.resolve()
    root = Path(__file__).resolve().parents[2]
    fixture = root / "tests/jvm"
    sources = (
        "src/jvm/combat/triggerbot_inputs.cpp",
        "src/jvm/visual/trajectories_collision.cpp",
        "src/jvm/visual/radar_colors.cpp",
        "src/jvm/utility/anti_bot.cpp",
        "src/modules/combat/triggerbot_selection.cpp",
        "src/modules/utility/anti_bot.cpp",
        "src/modules/settings/friends_roster.cpp",
        "tests/jvm/combat/triggerbot_probe.cpp",
    )
    with tempfile.TemporaryDirectory(prefix="opendrip-secondary-") as directory:
        build = Path(directory)
        dll = build / "secondary_association_probe.dll"
        subprocess.run(
            [args.compiler, "-std=c++17", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
             "-fno-fast-math", "-ffp-contract=off", "-static", "-shared",
             "-Iinclude", "-Isrc", "-I" + str(jdk / "include"), "-I" + str(jdk / "include/win32"),
             *sources, "-o", str(dll)],
            check=True, cwd=root,
        )
        subprocess.run([jdk / "bin/javac.exe", "-d", build, *fixture.rglob("*.java")], check=True)
        result = subprocess.run([jdk / "bin/java.exe", "-Xcheck:jni", "-cp", build, "TriggerbotFixture", dll],
                                check=True, capture_output=True, text=True)
        assert "WARNING in native method" not in result.stdout + result.stderr, result
        print(result.stdout.strip())


if __name__ == "__main__":
    main()
