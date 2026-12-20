"""Verify module 34 item and inventory reads with two standalone JVM profiles."""

import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jdk", type=Path)
    parser.add_argument("probe", type=Path)
    args = parser.parse_args()
    jdk = args.jdk.resolve() / "bin"
    fixture = Path(__file__).resolve().parents[1] / "jvm"
    with tempfile.TemporaryDirectory(prefix="opendrip-module34-") as classes:
        subprocess.run([jdk / "javac.exe", "-d", classes, *fixture.rglob("*.java")], check=True)
        result = subprocess.run([jdk / "java.exe", "-Xcheck:jni", "-XX:+DisableAttachMechanism", "-cp", classes,
                                 "RightClickerFixture", args.probe.resolve()], capture_output=True, text=True)
        output = result.stdout + result.stderr
        assert result.returncode == 0, output
        assert "WARNING in native method" not in output, output
        print(result.stdout.strip())


if __name__ == "__main__":
    main()
