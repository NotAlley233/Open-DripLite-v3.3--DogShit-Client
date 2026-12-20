"""Verify the stage 1 JNI fields and selected stack on both offline host profiles."""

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
    probe = args.probe.resolve()
    fixture = Path(__file__).resolve().parents[1] / "jvm"
    with tempfile.TemporaryDirectory(prefix="module28-fixture-", dir=probe.parent) as classes:
        subprocess.run([jdk / "javac.exe", "-d", classes, *fixture.rglob("*.java")], check=True)
        result = subprocess.run([jdk / "java.exe", "-Xcheck:jni", "-XX:+DisableAttachMechanism", "-cp", classes,
                                 "OptionsFixture", probe], capture_output=True, text=True)
        output = result.stdout + result.stderr
        assert result.returncode == 0, output
        assert "WARNING in native method" not in output, output
        print(result.stdout.strip())


if __name__ == "__main__":
    main()
