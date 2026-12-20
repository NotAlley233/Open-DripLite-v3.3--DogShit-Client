"""Exercise optional radar bindings and actual call failures in isolated JVMs."""

import argparse
from pathlib import Path
import subprocess
import tempfile


FIXTURE = """\
import java.util.Arrays;
import java.util.List;
import java.util.function.IntConsumer;

class pk {
    int c;
    boolean I;
    double s, t, u, P, Q, R;
    float A = 80, z, B, eye;
    float aS() { return eye; }
}

class pr extends pk {
    float bn() { return 20; }
}

class auq {}

class aul extends auq {
    final String e;
    aul(String prefix) { e = prefix; }
}

class wn extends pr {
    auq team;
    int teamReads;
    auq bO() { ++teamReads; return team; }
}

class wp {
    final String text;
    wp(String text) { this.text = text; }
    String getString() { return text; }
}

class fcb {
    final wp g;
    fcb(String prefix) { g = new wp(prefix); }
}

class fbb {
    double d, e, f;
}

class bum {
    int p;
    fbb t = new fbb();
    double K, L, M;
    float aA = 100, N = 20, aB, O, eye;
    boolean rider, fail;
    fcb team;
    int teamReads;
    fcb cr() { ++teamReads; return team; }
    float cS() { return eye; }
    PASSENGER_METHOD
}

class bvi extends bum {
    float aZ = 80, aA = 900;
    boolean be;
    float eD() { return 20; }
}

class coy extends bvi {}

class RadarWorld {
    final List<Object> f;
    RadarWorld(Object... entities) { f = List.of(entities); }
    Iterable<Object> d() { return f; }
}

class fla {
    static class b { float d = 0.25f; }
}

enum fkt { FIRST_PERSON }

class flo {
    fkt aE() { return fkt.FIRST_PERSON; }
}

public final class RadarYawFixture {
    private final fla.b T = new fla.b();

    private static native float sample(boolean modern, Object player);
    private static native float[] samplePose(boolean modern, Object player, IntConsumer change);
    private static native float[] sampleCamera(RadarYawFixture client, flo options, bum camera, IntConsumer change);
    private static native int[] sampleTeam(boolean modern, Object player, Object other, IntConsumer change);
    private static native float[] sampleRadar(boolean modern, Object player, RadarWorld world, boolean showFireballs);

    private static void expect(float expected, float actual) {
        if (Float.floatToIntBits(expected) != Float.floatToIntBits(actual)) {
            throw new AssertionError("expected " + expected + " but sampled " + actual);
        }
    }

    private static void expectTeams(int[] actual, int localReads, int otherReads) {
        if (!Arrays.equals(actual, new int[] {1, 1, 1, 0, 0, 1, 0}) || localReads != 5 || otherReads != 4) {
            throw new AssertionError(Arrays.toString(actual) + " reads " + localReads + "/" + otherReads);
        }
    }

    private static void checkTeams() {
        final wn oldLocal = new wn();
        final wn oldOther = new wn();
        oldLocal.team = oldOther.team = new aul("Team ");
        final int[] legacy = sampleTeam(false, oldLocal, oldOther, step -> {
            if (step == 1) oldOther.team = new aul("Other ");
            if (step == 4) oldOther.team = new aul("Team ");
            if (step == 6) oldLocal.team = null;
        });
        expectTeams(legacy, oldLocal.teamReads, oldOther.teamReads);

        final bum local = new bum();
        final bum other = new bum();
        local.team = other.team = new fcb("Team ");
        final int[] modern = sampleTeam(true, local, other, step -> {
            if (step == 1) other.team = new fcb("Other ");
            if (step == 4) other.team = new fcb("Team ");
            if (step == 6) local.team = null;
        });
        expectTeams(modern, local.teamReads, other.teamReads);
    }

    private static void checkRadar(boolean modern, Object local, RadarWorld world) {
        for (boolean showFireballs : new boolean[] {false, true}) {
            final float[] expected = {6, 4, 0.25f, 0.5f, 0.75f, 8, 7, 1, 0.5f, 0};
            final float[] points = sampleRadar(modern, local, world, showFireballs);
            if (!Arrays.equals(points, expected)) {
                throw new AssertionError("modern=" + modern + ", showFireballs=" + showFireballs +
                                         ", points=" + Arrays.toString(points));
            }
        }
    }

    private static void checkMissingFireballClasses() {
        // Neither ws nor cpl is defined by this fixture.
        final wn oldLocal = new wn();
        final wn oldPeer = new wn();
        final pr oldLiving = new pr();
        oldPeer.c = 2; oldPeer.s = 6; oldPeer.P = 4;
        oldLiving.c = 3; oldLiving.s = 8; oldLiving.P = 7;
        checkRadar(false, oldLocal, new RadarWorld(oldLocal, oldPeer, oldLiving, new pk()));

        final coy local = new coy();
        final coy peer = new coy();
        final bvi living = new bvi();
        peer.p = 2; peer.t.d = 6; peer.K = 4;
        living.p = 3; living.t.d = 8; living.K = 7;
        checkRadar(true, local, new RadarWorld(local, peer, living, new bum()));
    }

    private static void expectPose(float[] actual, float... expected) {
        if (!Arrays.equals(actual, expected)) {
            throw new AssertionError("expected " + Arrays.toString(expected) + " but sampled " + Arrays.toString(actual));
        }
    }

    private static void checkPose(boolean hasPassengerMethod) {
        final pk legacy = new pk();
        legacy.s = 10;
        legacy.P = 2;
        legacy.A = legacy.B = 20;
        legacy.z = 60;
        legacy.eye = 1.5f;
        expectPose(samplePose(false, legacy, step -> {
            if (step == 1) {
                legacy.z = 100;
                legacy.B = 40;
                legacy.s = 42;
                legacy.eye = 2.5f;
            }
            if (step == 2) {
                legacy.A = 70;
                legacy.z = 120;
                legacy.B = 20;
                legacy.P = 6;
            }
        }), 0, 60, 1.5f, 10, 15, 85, 1.5f, 4, 15, 85, 1.5f, 4,
            10, 70, 1.5f, 6, 5, 45, 1.5f, 8, 35, 70, 2.5f, 24);

        final bvi modern = new bvi();
        modern.t.d = 10;
        modern.K = 2;
        modern.O = 20;
        modern.aB = 60;
        modern.eye = 1.5f;
        expectPose(samplePose(true, modern, step -> {
            if (step == 1) {
                ((bum) modern).aA = 180;
                modern.aB = 100;
                modern.O = 40;
                modern.t.d = 42;
                modern.eye = 2.5f;
            }
            if (step == 2) {
                modern.N = 70;
                modern.aB = 120;
                modern.O = 20;
                modern.K = 6;
                modern.rider = true;
                modern.aZ = 240;
            }
            if (step == 4) modern.rider = false;
        }), 100, 60, 1.5f, 10, 40, 85, 1.5f, 4, 40, 85, 1.5f, 4,
            hasPassengerMethod ? 120 : 60, 70, 1.5f, 6, 80, 45, 1.5f, 8, 125, 70, 2.5f, 24);
    }

    private static void checkCamera(boolean hasPassengerMethod) {
        final RadarYawFixture client = new RadarYawFixture();
        final bvi camera = new bvi();
        camera.O = 20;
        camera.aB = 60;
        expectPose(sampleCamera(client, new flo(), camera, step -> {
            if (step == 1) {
                ((bum) camera).aA = 140;
                camera.N = 60;
                camera.aB = 100;
                camera.O = 40;
                client.T.d = 0.5f;
            }
            if (step == 3) {
                camera.rider = true;
                camera.aZ = 160;
            }
            if (step == 4) camera.rider = false;
        }), 40, 30, 40, 30, 40, 30, 60, 40, 60, 70, 60, 40,
            hasPassengerMethod ? 80 : 60, 70, 60, 40, 100, 70, 100, 70);
    }

    public static void main(String[] args) {
        System.load(args[0]);
        checkTeams();
        checkMissingFireballClasses();
        final boolean hasPassengerMethod = Boolean.parseBoolean(args[1]);
        checkPose(hasPassengerMethod);
        checkCamera(hasPassengerMethod);
        expect(60, sample(false, new pk()));
        expect(Float.NaN, sample(false, null));

        final bvi player = new bvi();
        player.rider = true;
        if (hasPassengerMethod) {
            expect(20, sample(true, player));
            player.fail = true;
            expect(Float.NaN, sample(true, player));
            player.fail = false;
            expect(20, sample(true, player));
        } else {
            expect(40, sample(true, player));
        }
    }
}
"""

PASSENGER_METHOD = """\
boolean bZ() {
    if (fail) throw new NoSuchMethodError("fixture exception from method body");
    return rider;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jdk", type=Path)
    parser.add_argument("probe", type=Path)
    args = parser.parse_args()
    jdk = args.jdk.resolve()
    dll = args.probe.resolve()
    for has_method in (False, True):
        with tempfile.TemporaryDirectory(prefix="opendrip-radar-yaw-") as directory:
            build = Path(directory)
            source = build / "RadarYawFixture.java"
            source.write_text(FIXTURE.replace("PASSENGER_METHOD", PASSENGER_METHOD if has_method else ""),
                              encoding="utf-8")
            subprocess.run([jdk / "bin/javac.exe", "-d", build, source], check=True)
            result = subprocess.run([jdk / "bin/java.exe", "-Xcheck:jni", "-cp", build, "RadarYawFixture", dll,
                                     str(has_method).lower()], capture_output=True, text=True)
            assert result.returncode == 0, result.stdout + result.stderr
            assert "WARNING in native method" not in result.stdout + result.stderr, result
    print("Radar, trajectory and camera pose caches, optional members, missing Fireball classes and teams verified")


if __name__ == "__main__":
    main()
