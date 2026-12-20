"""Exercise weapon and tool selection in two standalone JVM host profiles."""

import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jdk", type=Path)
    parser.add_argument("probe", type=Path)
    args = parser.parse_args()
    jdk = args.jdk.resolve()
    dll = args.probe.resolve()
    fixture = Path(__file__).resolve().parents[1] / "jvm"
    with tempfile.TemporaryDirectory(prefix="opendrip-blocking-axe-selection-") as directory:
        build = Path(directory)
        subprocess.run([jdk / "bin/javac.exe", "-d", build, *fixture.rglob("*.java")], check=True)
        result = subprocess.run([jdk / "bin/java.exe", "-Xcheck:jni", "-XX:+DisableAttachMechanism",
                                 "-cp", build, "AutoItemSelectionFixture", dll], capture_output=True, text=True)
        assert result.returncode == 0, result.stdout + result.stderr
        assert "WARNING in native method" not in result.stdout + result.stderr, result.stdout + result.stderr
        print(result.stdout.strip())


if __name__ == "__main__":
    main()
