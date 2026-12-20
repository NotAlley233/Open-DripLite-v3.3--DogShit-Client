import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

public final class AimAssistTurnProbe {
    private static native double[] turn(boolean modern, Object player, float x, float y, boolean activeView);
    private static native float sensitivity(boolean modern, Object settings);
    private static native float[] sensitivityCache(boolean modern, Object settings, Runnable mutate);
    private static native double[] sample(boolean modern, Object client, Object world, Object player,
                                          int mode, int id, int point);
    private static native double[] snapshotRound(boolean modern, Object client, Object world, Object player,
                                                  Object settings, int id, Runnable mutate);
    private static native double[] phase6(flk client, gga world, gkx player, flo settings, boolean attackActive,
                                          boolean requireAttack, boolean requireHeld, boolean pauseOnBlock,
                                          Runnable between);
    private static native double[] geometryCache(boolean modern, Class<?> clientType, Object world, int id,
                                                  Runnable mutate);
    private static native double[] vitalityCache(boolean modern, Class<?> clientType, Object world, int id,
                                                  Runnable mutate);
    private static native double[] endpointCache(boolean modern, Class<?> clientType, Object world, int id,
                                                  Runnable mutate);
    private static native double[] equipmentCache(boolean modern, Class<?> clientType, Object world, int id,
                                                   Runnable mutate, Runnable replace);
    private static native boolean selectedEmptyCache(boolean modern, Class<?> clientType, Object player, int slot,
                                                     Object expectedStack, Runnable fillSlot);
    private static native boolean firstWeaponCache(boolean modern, Class<?> clientType, Object player, Runnable mutate);
    private static native int[] inventoryHintCounts(boolean modern, Class<?> clientType, Object player, Runnable restore);
    private static native double[] trailPlayerCache(boolean modern, Class<?> clientType, Object player,
                                                     Runnable mutate);

    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static void equal(double[] result, double... expected) {
        check(Arrays.equals(result, expected), Arrays.toString(result) + " != " + Arrays.toString(expected));
    }

    private static void equalSensitivity(String label, float[] result, float... expected) {
        check(result != null && result.length == expected.length, label + ": " + Arrays.toString(result));
        for (int i = 0; i < expected.length; ++i) {
            final int actualBits = Float.floatToRawIntBits(result[i]);
            final int expectedBits = Float.floatToRawIntBits(expected[i]);
            check(actualBits == expectedBits, label + " at sample " + i + ": " + Integer.toHexString(actualBits) +
                  " != " + Integer.toHexString(expectedBits));
        }
    }

    private static final class SensitivitySettings extends flo {
        final fln ao = new fln() {
            @Override Object c() { throw new AssertionError("sensitivity called fln.c()"); }
            @Override Object k() { throw new AssertionError("sensitivity called fln.k()"); }
        };
    }

    private static final class LegacyPlayer extends bew {
        float turnX, turnY;

        @Override float aS() { return 1.5f; }
        @Override void c(float x, float y) { turnX = x; turnY = y; }
    }

    private static final class LegacyTarget extends wn {
        @Override float aS() { return 1.25f; }
    }

    private static final class ModernPlayer extends gkx {
        double turnX, turnY;
        Runnable onEyeRead;

        @Override float cS() {
            if (onEyeRead != null) onEyeRead.run();
            return super.cS();
        }
        @Override void b(double x, double y) { turnX = x; turnY = y; }
    }

    private static final class ModernTarget extends bvi {
        boolean failHealth;

        @Override float eD() {
            if (failHealth) throw new IllegalStateException("fixture health lookup failed");
            return super.eD();
        }
    }

    private static final class LegacyFallback {
        float y = 17, z = 89;
    }

    private static final class ModernFallback {
        float aA = 17, aB = -89;

        void b(float x, float y) { throw new AssertionError("wrong overload"); }
    }

    private static final class ThrowingModern extends gkx {
        @Override void b(double x, double y) { throw new IllegalStateException("fixture JNI failure"); }
    }

    private static final class Phase6Fixture {
        final flk client = new flk();
        final List<String> reads = new ArrayList<>();
        final Phase6Player player = new Phase6Player(reads);

        Phase6Fixture() {
            client.t = player;
            player.radarTeam = new fcb("blue");
        }

        void crosshair(faz.a kind) {
            client.w = new faz() {
                @Override a d() {
                    reads.add("crosshair");
                    if (kind == null) throw new IllegalStateException("fixture crosshair lookup failed");
                    return kind;
                }
            };
        }

        Phase6Target target(String name, int id, double x, double z) {
            final Phase6Target target = new Phase6Target(reads, name);
            target.p = id;
            target.t = new fbb(x, 0, z);
            client.s.entities.add(target);
            return target;
        }

        double[] run(boolean attack, boolean requireAttack, boolean requireHeld, boolean pause, Runnable between) {
            return phase6(client, client.s, player, client.n, attack, requireAttack, requireHeld, pause, between);
        }

        void expectReads(String... expected) {
            check(reads.equals(Arrays.asList(expected)), "phase 6 reads " + reads + " != " + Arrays.toString(expected));
            reads.clear();
        }
    }

    private static final class Phase6Player extends gkx {
        final List<String> reads;
        cwq held = new cwq(FixtureItem.AIR);
        Runnable onEye;

        Phase6Player(List<String> reads) { this.reads = reads; }

        @Override cwq eZ() {
            reads.add("held");
            return held;
        }

        @Override float cS() {
            reads.add("local.eye");
            if (onEye != null) onEye.run();
            return super.cS();
        }

        @Override boolean E(bum other) {
            return ((Phase6Target) other).lineOfSight();
        }
    }

    private static final class Phase6Target extends coy {
        final List<String> reads;
        boolean failHealth, failEye;
        boolean firstLos = true, secondLos = true;
        int losReads;
        Runnable onSecondLos;

        Phase6Target(List<String> reads, String name) {
            this.reads = reads;
            radarName = name;
        }

        @Override float eD() {
            reads.add(radarName + ".health");
            if (failHealth) throw new IllegalStateException("fixture health lookup failed");
            return super.eD();
        }

        @Override boolean d(coy player) {
            reads.add(radarName + ".visibility");
            return invisible;
        }

        @Override fcb cr() {
            reads.add(radarName + ".team");
            return super.cr();
        }

        @Override String cI() {
            reads.add(radarName + ".name");
            return super.cI();
        }

        @Override float cS() {
            reads.add(radarName + ".eye");
            if (failEye) throw new IllegalStateException("fixture eye lookup failed");
            return super.cS();
        }

        boolean lineOfSight() {
            reads.add(radarName + ".los");
            if (++losReads == 1) return firstLos;
            if (losReads == 2 && onSecondLos != null) onSecondLos.run();
            return secondLos;
        }
    }

    private static void testLegacy() {
        final ave client = ave.S;
        final LegacyPlayer player = new LegacyPlayer();
        player.P = 1; player.Q = 10; player.R = 100;
        player.s = 5; player.t = 18; player.u = 108;
        player.y = 25; player.z = -10; player.A = 225; player.B = 210;
        client.h = player;
        client.Y.c = .25f;
        client.t.a = .625f;
        final LegacyTarget candidate = new LegacyTarget();
        candidate.c = 7; candidate.P = 8; candidate.Q = 18; candidate.R = 81;
        candidate.s = 12; candidate.t = 22; candidate.u = 85;
        candidate.f = new aug(8, 13, 80, 12, 20, 90);
        client.f.f.add(candidate);

        check(sensitivity(false, client.t) == .625f, "legacy sensitivity");
        equal(sample(false, client, client.f, player, 0, 7, 0), 2, 13.5, 102, 9, 20.25, 82, 25, -10);
        equal(sample(false, client, client.f, player, 2, 7, 1), 2, 13.5, 102, 8, 13.5, 90, 25, -10);
        candidate.I = true;
        check(sample(false, client, client.f, player, 0, 7, 0) == null, "legacy removed candidate");
        equal(turn(false, player, 20.25f, -40.5f, true), 1, 50.25, 25.5, 30, -15);
        check(player.turnX == 20.25f && player.turnY == -40.5f, "legacy float arguments");
        final LegacyFallback fallback = new LegacyFallback();
        equal(turn(false, fallback, 20, 1000, true), 1, 50, -1015, 30, -15);
        check(fallback.y == 20 && fallback.z == 90, "legacy field fallback");
    }

    private static void testModern() {
        final flk client = flk.F;
        final ModernPlayer player = new ModernPlayer();
        player.K = 1; player.L = 10; player.M = 100;
        player.t = new fbb(5, 18, 108);
        player.aA = 25; player.aB = -10; player.N = 225; player.O = 210;
        player.eyeHeight = 1.5f;
        client.t = player;
        client.T.d = .25f;
        client.n.ao.k = .375;
        final bvi candidate = new bvi();
        candidate.p = 7; candidate.K = 8; candidate.L = 18; candidate.M = 81;
        candidate.t = new fbb(12, 22, 85);
        candidate.eyeHeight = 1.25f;
        candidate.aC = new faw(8, 13, 80, 12, 20, 90);
        final coy other = new coy();
        other.p = 19;
        client.s.entities.add(other);
        client.s.entities.add(candidate);

        check(sensitivity(true, client.n) == .375f, "modern sensitivity");
        equal(sample(true, client, client.s, player, 1, 7, 2), 2, 13.5, 102, 9, 20.25, 82, 25, -10);
        equal(sample(true, client, client.s, player, 2, 7, 1), 2, 13.5, 102, 8, 13.5, 90, 25, -10);
        check(sample(true, client, client.s, player, 0, 7, 2) == null, "modern player list excludes mob");
        candidate.health = 0;
        check(sample(true, client, client.s, player, 2, 7, 0) == null, "modern dead candidate");
        equal(turn(true, player, 20.25f, -40.5f, false), 1, 30, -15, 30, -15);
        check(player.turnX == 20.25 && player.turnY == -40.5, "modern double arguments");
        final ModernFallback fallback = new ModernFallback();
        equal(turn(true, fallback, -20, 1000, false), 1, 30, -15, 30, -15);
        check(fallback.aA == 14 && fallback.aB == -90, "modern field fallback");
        equal(turn(true, fallback, Float.NaN, 1, true), 0, 30, -15, 30, -15);
        equal(turn(true, new ThrowingModern(), 20, 10, true), 0, 30, -15, 30, -15);
    }

    private static void testSensitivityCache() {
        final avh legacy = new avh();
        final float next = .875f;
        for (float initial : new float[]{.625f, Float.intBitsToFloat(0x7fc12345), 0.0f, -0.0f}) {
            legacy.a = initial;
            equalSensitivity("legacy cache " + initial, sensitivityCache(false, legacy, () -> legacy.a = next),
                             initial, initial, next);
        }
        legacy.a = Float.MAX_VALUE;
        equalSensitivity("legacy sentinel", sensitivityCache(false, legacy, () -> legacy.a = next),
                         Float.MAX_VALUE, next, next);

        final SensitivitySettings modern = new SensitivitySettings();
        for (double initial : new double[]{.375, Double.NaN, 0.0, -0.0}) {
            modern.ao.k = initial;
            equalSensitivity("modern cache " + initial,
                             sensitivityCache(true, modern, () -> modern.ao.k = (double) next),
                             (float) initial, (float) initial, next);
        }
        modern.ao.k = (double) Float.MAX_VALUE;
        equalSensitivity("modern sentinel", sensitivityCache(true, modern, () -> modern.ao.k = (double) next),
                         Float.MAX_VALUE, next, next);
        modern.ao.k = null;
        equalSensitivity("missing modern value", sensitivityCache(true, modern, () -> modern.ao.k = (double) next),
                         0.0f, 0.0f, next);
    }

    private static void testLegacySnapshot() {
        final ave client = ave.S;
        final LegacyPlayer player = new LegacyPlayer();
        client.h = player;
        final LegacyTarget candidate = new LegacyTarget();
        candidate.c = 7;
        candidate.s = candidate.P = 4;
        final LegacyTarget replacement = new LegacyTarget();
        replacement.c = 7;
        replacement.s = replacement.P = 6;
        client.f.f.clear();
        client.f.f.add(candidate);
        equal(snapshotRound(false, client, client.f, player, client.t, 7, () -> client.f.f.set(0, replacement)), 7, 2, 4, 1);
        check(player.turnX != 0.0f, "captured legacy player received turn");

        client.f.f.set(0, candidate);
        equal(snapshotRound(false, client, client.f, player, client.t, 7, () -> {
            client.f.f.remove(candidate);
            candidate.c = 9;
            candidate.s = 12;
            candidate.P = 8;
        }), 7, 2, 4, 1);
        candidate.c = 7;
        candidate.s = candidate.P = 4;
        client.f.f.add(candidate);
        equal(snapshotRound(false, client, client.f, player, client.t, 7, () -> candidate.I = true), 7, 2, 4, 1);
        candidate.I = false;
        player.turnX = 0.0f;
        final LegacyPlayer replacementPlayer = new LegacyPlayer();
        equal(snapshotRound(false, client, client.f, player, client.t, 7, () -> client.h = replacementPlayer), 7, 2, 4, 1);
        check(player.turnX != 0.0f && replacementPlayer.turnX == 0.0f, "turn stays with the frame player");
        client.h = player;
        equal(snapshotRound(false, client, client.f, player, client.t, 7, () -> client.t = null), 7, 2, 4, 1);
        client.t = new avh();
        equal(snapshotRound(false, client, client.f, player, client.t, 7, () -> client.m = new axu()), 7, 2, 4, 1);
        client.m = null;
        client.f.f.clear();
        check(sample(false, client, client.f, player, 2, 7, 0) == null, "empty candidate vector");
    }

    private static void testModernSnapshot() {
        final flk client = flk.F;
        final ModernPlayer player = new ModernPlayer();
        client.t = player;
        final ModernTarget candidate = new ModernTarget();
        candidate.p = 7;
        candidate.t = new fbb(4, 0, 0);
        candidate.K = 4;
        client.s.entities.clear();
        client.s.entities.add(candidate);
        equal(snapshotRound(true, client, client.s, player, client.n, 7, () -> candidate.health = 0), 7, 2, 4, 1);
        candidate.health = 20;
        equal(snapshotRound(true, client, client.s, player, client.n, 7, () -> candidate.failHealth = true), 7, 2, 4, 1);
        check(sample(true, client, client.s, player, 2, 7, 0) == null, "cold health read failure");
        candidate.failHealth = false;
        equal(snapshotRound(true, client, client.s, player, client.n, 7,
                            () -> player.onEyeRead = () -> client.s = new gga()),
              7, 2, 4, 1);
    }

    private static void testPhase6Gates() {
        final Phase6Fixture fixture = new Phase6Fixture();
        fixture.target("target", 7, 0, 4);
        fixture.player.onEye = () -> { throw new IllegalStateException("fixture local eye lookup failed"); };
        fixture.crosshair(null);

        equal(fixture.run(false, true, true, true, null), -1);
        fixture.expectReads();
        equal(fixture.run(true, false, true, true, null), -1);
        fixture.expectReads("held");
        equal(fixture.run(false, false, false, true, null), -1);
        fixture.expectReads("crosshair");

        fixture.crosshair(faz.a.BLOCK);
        equal(fixture.run(true, false, false, true, null), -1);
        fixture.expectReads("crosshair");

        fixture.player.onEye = null;
        fixture.player.held = new cwq(FixtureItem.SWORD);
        equal(fixture.run(false, false, true, true, null), 7);
        fixture.expectReads("held", "crosshair", "local.eye", "target.health", "target.visibility", "target.team",
                            "target.name", "target.los", "target.eye", "target.los");

        fixture.crosshair(null);
        equal(fixture.run(true, true, false, false, null), 7);
        fixture.expectReads("local.eye", "target.health", "target.visibility", "target.team", "target.name",
                            "target.los", "target.eye", "target.los");
    }

    private static void testPhase6FreshScan() {
        final Phase6Fixture fixture = new Phase6Fixture();
        fixture.player.t = new fbb(0, 0, 100);
        fixture.player.aA = 180;
        fixture.player.onEye = () -> {
            fixture.player.t = new fbb(100, 100, 0);
            fixture.player.aA = 0;
        };
        fixture.target("dead", 1, 0, 4).health = 0;
        fixture.target("invisible", 2, 0, 4).invisible = true;
        fixture.target("teammate", 3, 0, 4).radarTeam = fixture.player.radarTeam;
        fixture.target("listed", 4, 0, 4);
        final Phase6Target obscured = fixture.target("obscured", 5, 0, 4);
        obscured.firstLos = false;
        obscured.failEye = true;
        fixture.target("distant", 6, 0, 12);
        fixture.target("side", 7, 4, 0);
        fixture.target("occluded", 8, 0, 3).secondLos = false;
        final Phase6Target selected = fixture.target("selected", 9, 0, 4);
        selected.onSecondLos = () -> selected.p = 19;

        equal(fixture.run(false, false, false, false, null), 19);
        fixture.expectReads("local.eye", "dead.health", "invisible.health", "invisible.visibility",
                            "teammate.health", "teammate.visibility", "teammate.team",
                            "listed.health", "listed.visibility", "listed.team", "listed.name",
                            "obscured.health", "obscured.visibility", "obscured.team", "obscured.name", "obscured.los",
                            "distant.health", "distant.visibility", "distant.team", "distant.name", "distant.los", "distant.eye",
                            "side.health", "side.visibility", "side.team", "side.name", "side.los", "side.eye",
                            "occluded.health", "occluded.visibility", "occluded.team", "occluded.name", "occluded.los",
                            "occluded.eye", "occluded.los", "selected.health", "selected.visibility", "selected.team",
                            "selected.name", "selected.los", "selected.eye", "selected.los");
    }

    private static void testPhase6RetainedTarget() {
        final Phase6Fixture fixture = new Phase6Fixture();
        final Phase6Target prior = fixture.target("prior", 5, 0, 6);
        fixture.target("retained", 7, 0, 4);
        final Phase6Target after = fixture.target("after", 9, 0, 5);
        equal(fixture.run(false, false, false, false, () -> {
            fixture.reads.clear();
            prior.failHealth = after.failHealth = true;
            after.p = 7;
        }), 7, 7);
        fixture.expectReads("retained.health", "retained.visibility", "retained.team", "retained.name",
                            "retained.los", "local.eye", "retained.eye", "retained.los");
    }

    private static void testGeometryCache() {
        final bdb oldWorld = new bdb();
        final wn oldTarget = new wn();
        oldTarget.c = 41;
        oldTarget.s = 4;
        oldTarget.P = 0;
        oldTarget.f = new aug(8, 0, 0, 9, 1, 1);
        oldWorld.f.add(oldTarget);
        equal(geometryCache(false, ave.class, oldWorld, 41, () -> {
            oldTarget.c = 95;
            oldTarget.s = 100;
            oldTarget.P = 20;
            oldTarget.f = new aug(15, 0, 0, 16, 1, 1);
            oldWorld.f.clear();
        }), 8, 1, 8, 1, 15, 3);

        final gga modernWorld = new gga();
        final coy modernTarget = new coy();
        modernTarget.p = 51;
        modernTarget.t = new fbb(4, 0, 0);
        modernTarget.K = 0;
        modernTarget.aC = new faw(8, 0, 0, 9, 1, 1);
        modernWorld.entities.add(modernTarget);
        equal(geometryCache(true, flk.class, modernWorld, 51, () -> {
            modernTarget.p = 96;
            modernTarget.t = new fbb(100, 0, 0);
            modernTarget.K = 20;
            modernTarget.aC = new faw(15, 0, 0, 16, 1, 1);
            modernWorld.entities.clear();
        }), 8, 1, 8, 1, 15, 3);
    }

    private static void testVitalityCache() {
        final bdb oldWorld = new bdb();
        final LegacyTarget oldTarget = new LegacyTarget();
        oldTarget.c = 41;
        oldTarget.health = Float.NaN;
        oldWorld.f.add(oldTarget);
        equal(vitalityCache(false, ave.class, oldWorld, 41, () -> oldTarget.health = -4f), 0, 20, 0, 20, 1, 0);
        oldTarget.health = -0f;
        equal(vitalityCache(false, ave.class, oldWorld, 41, () -> oldTarget.health = Float.POSITIVE_INFINITY),
              1, -0.0, 1, -0.0, 0, Double.POSITIVE_INFINITY);

        final gga modernWorld = new gga();
        final ModernTarget modernTarget = new ModernTarget();
        modernTarget.p = 51;
        modernTarget.health = Float.MAX_VALUE;
        modernWorld.entities.add(modernTarget);
        equal(vitalityCache(true, flk.class, modernWorld, 51, () -> modernTarget.health = Float.NEGATIVE_INFINITY),
              0, Float.MAX_VALUE, 0, 0, 1, 0);
        modernTarget.health = 7f;
        modernTarget.failHealth = true;
        equal(vitalityCache(true, flk.class, modernWorld, 51, () -> modernTarget.failHealth = false), -1, -1, 0, 7, 0, 7);
    }

    private static void testEndpointCache() {
        final double max = Double.MAX_VALUE;
        final bdb oldWorld = new bdb();
        final wn oldTarget = new wn();
        oldTarget.c = 41;
        oldTarget.s = max; oldTarget.t = 5; oldTarget.u = Double.NaN;
        oldTarget.P = -0.0; oldTarget.Q = max; oldTarget.R = -max;
        oldWorld.f.add(oldTarget);
        equal(endpointCache(false, ave.class, oldWorld, 41, () -> {
            oldTarget.s = 14; oldTarget.t = 15; oldTarget.u = 16;
            oldTarget.P = 17; oldTarget.Q = 18; oldTarget.R = 19;
        }), max, 5, Double.NaN, -0.0, max, -max,
            14, 5, Double.NaN, -0.0, 18, -max,
            14, 15, 16, 17, 18, 19);

        final gga modernWorld = new gga();
        final coy modernTarget = new coy();
        modernTarget.p = 51;
        modernTarget.t = new fbb(4, max, Double.NaN);
        modernTarget.K = max; modernTarget.L = -0.0; modernTarget.M = -max;
        modernWorld.entities.add(modernTarget);
        equal(endpointCache(true, flk.class, modernWorld, 51, () -> {
            modernTarget.t = new fbb(14, 15, 16);
            modernTarget.K = 17; modernTarget.L = 18; modernTarget.M = 19;
        }), 4, max, Double.NaN, max, -0.0, -max,
            4, 15, Double.NaN, 17, -0.0, -max,
            14, 15, 16, 17, 18, 19);
    }

    private static void setEquipment(wm inventory, int selected, int id) {
        inventory.c = selected;
        inventory.slots[selected] = new zx(FixtureItem.EMPTY, new zw(id));
        for (int slot = 0; slot < inventory.armor.length; ++slot) {
            inventory.armor[slot] = new zx(FixtureItem.EMPTY, new zw(id + slot + 1));
        }
    }

    private static void setEquipment(cox inventory, int selected, int id) {
        inventory.j = selected;
        inventory.slots[selected] = new cwq(FixtureItem.EMPTY, new cwm(id));
        for (int slot = 0; slot < inventory.armor.length; ++slot) {
            inventory.armor[slot] = new cwq(FixtureItem.EMPTY, new cwm(id + slot + 1));
        }
    }

    private static void testEquipmentCache() {
        final bdb legacyWorld = new bdb();
        final wn legacy = new wn();
        final int[] legacyArmorReads = new int[5];
        final wm legacyInventory = new wm() {
            @Override zx e(int slot) {
                ++legacyArmorReads[slot >= 0 && slot < armor.length ? slot : armor.length];
                if (slot == 3 && c == 0) throw new IllegalStateException("fixture armor read failed");
                return super.e(slot);
            }
        };
        legacy.c = 41;
        legacy.bi = legacyInventory;
        legacyWorld.f.add(legacy);
        setEquipment(legacyInventory, 0, 100);
        legacyInventory.armor[1] = null;
        legacyInventory.armor[2] = new zx(FixtureItem.EMPTY, new zw(0));
        equal(equipmentCache(false, ave.class, legacyWorld, 41,
                () -> setEquipment(legacyInventory, 1, 200), () -> {
                    setEquipment(legacyInventory, 2, 300);
                    legacy.bi = new wm();
                    setEquipment(legacy.bi, 3, 400);
                }),
                100, 101, -2,   0,  -1, 0,
                100, 101, 202,  0, 204, 0,
                300, 301, 302, 303, 304, 0,
                400, 401, 402, 403, 404, 0);
        check(Arrays.equals(legacyArmorReads, new int[] {2, 3, 2, 3, 0}), Arrays.toString(legacyArmorReads));

        final gga modernWorld = new gga();
        final int[] modernArmorReads = new int[5];
        final int[] offhandReads = new int[2];
        final coy modern = new coy() {
            @Override cwq fa() { ++offhandReads[0]; return super.fa(); }
        };
        final cox modernInventory = new cox() {
            @Override cwq g(int slot) {
                ++modernArmorReads[slot >= 0 && slot < armor.length ? slot : armor.length];
                if (slot == 3 && j == 0) throw new IllegalStateException("fixture armor read failed");
                return super.g(slot);
            }
        };
        modern.p = 51;
        modern.g = modernInventory;
        modernWorld.entities.add(modern);
        setEquipment(modernInventory, 0, 100);
        modernInventory.armor[1] = null;
        modernInventory.armor[2] = new cwq(FixtureItem.EMPTY, new cwm(0));
        modern.offhand = new cwq(FixtureItem.EMPTY, new cwm(0)) {
            @Override cwm h() { ++offhandReads[1]; return super.h(); }
        };
        equal(equipmentCache(true, flk.class, modernWorld, 51, () -> {
                    setEquipment(modernInventory, 1, 200);
                    modern.offhand = new cwq(FixtureItem.EMERALD);
                }, () -> {
                    setEquipment(modernInventory, 2, 300);
                    modern.g = new cox();
                    setEquipment(modern.g, 3, 400);
                }),
                100, 101, -2,   0,  -1, 0,
                100, 101, 202,  0, 204, 0,
                300, 301, 302, 303, 304, 1,
                400, 401, 402, 403, 404, 1);
        check(Arrays.equals(modernArmorReads, new int[] {2, 3, 2, 3, 0}), Arrays.toString(modernArmorReads));
        check(Arrays.equals(offhandReads, new int[] {3, 1}), Arrays.toString(offhandReads));
    }

    private static void testSelectedEmptyCache() {
        final int slot = 2;
        final wn legacy = new wn();
        legacy.bi.c = slot;
        final zx legacyStack = new zx(FixtureItem.BOW);
        check(selectedEmptyCache(false, ave.class, legacy, slot, legacyStack, () -> legacy.bi.slots[slot] = legacyStack),
              "legacy selected cache must preserve an empty read until derived cleanup");
        check(legacy.bi.selectedStackReads == 3, "legacy selected slot reads: " + legacy.bi.selectedStackReads);

        final coy modern = new coy();
        modern.g.j = slot;
        modern.g.slots[slot] = new cwq(FixtureItem.AIR);
        final cwq modernStack = new cwq(FixtureItem.BOW);
        check(selectedEmptyCache(true, flk.class, modern, slot, modernStack, () -> modern.g.slots[slot] = modernStack),
              "modern selected cache must preserve an empty read until derived cleanup");
        check(modern.g.selectedStackReads == 3, "modern selected slot reads: " + modern.g.selectedStackReads);
    }

    private static void testFirstWeaponCache() {
        final List<Integer> reads = new ArrayList<>();
        final List<Integer> expected = List.of(0, 1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 0);

        final wn legacy = new wn();
        legacy.bi = new wm() {
            @Override zx a(int slot) { reads.add(slot); return super.a(slot); }
        };
        legacy.bi.slots[0] = new zx(FixtureItem.STEW);
        check(firstWeaponCache(false, ave.class, legacy, () -> {
            legacy.bi.slots[0] = legacy.bi.slots[2] = PlayerTagHeldItem.SWORD.legacyStack();
        }), "legacy first-weapon cache per axe option and sampling scope");
        check(reads.equals(expected), "legacy first-weapon slot reads: " + reads);

        reads.clear();
        final coy modern = new coy();
        modern.g = new cox() {
            @Override cwq a(int slot) { reads.add(slot); return super.a(slot); }
        };
        modern.g.slots[0] = new cwq(FixtureItem.STEW);
        check(firstWeaponCache(true, flk.class, modern, () -> {
            modern.g.slots[0] = modern.g.slots[2] = PlayerTagHeldItem.SWORD.modernStack();
        }), "modern first-weapon cache per axe option and sampling scope");
        check(reads.equals(expected), "modern first-weapon slot reads: " + reads);
    }

    private static void testInventoryHintCounts() {
        final wn legacy = new wn();
        final coy modern = new coy();
        final wm legacyInventory = legacy.bi;
        final cox modernInventory = modern.g;
        for (int slot : new int[] {0, 8, 35}) {
            legacyInventory.slots[slot] = new zx(FixtureItem.STEW);
            modernInventory.slots[slot] = new cwq(FixtureItem.STEW);
        }
        legacy.bi = null;
        modern.g = null;

        final int[] expected = {3, 5, 0, 0, 0, 2, 0, 1};
        final int[] legacyCounts = inventoryHintCounts(false, ave.class, legacy, () -> legacy.bi = legacyInventory);
        check(Arrays.equals(legacyCounts, expected), "legacy inventory hint counts: " + Arrays.toString(legacyCounts));
        final int[] modernCounts = inventoryHintCounts(true, flk.class, modern, () -> modern.g = modernInventory);
        check(Arrays.equals(modernCounts, expected), "modern inventory hint counts: " + Arrays.toString(modernCounts));
    }

    private static void testTrailPlayerCache() {
        final double max = Double.MAX_VALUE;
        final bew legacy = new bew();
        legacy.s = 4; legacy.t = max; legacy.u = 6;
        legacy.W = 10; legacy.bl = -1; legacy.au = 0;
        equal(trailPlayerCache(false, ave.class, legacy, () -> {
            legacy.s = 14; legacy.t = 15; legacy.u = 16;
            legacy.W = 20; legacy.bl = 5; legacy.au = 3;
        }), 4, max, 6, 10, -1, 0,
            4, 15, 6, 10, 5, 0,
            14, 15, 16, 20, 5, 3);

        final gkx modern = new gkx();
        modern.t = new fbb(4, 5, max);
        modern.af = 10; modern.cc = -1; modern.aN = 0;
        equal(trailPlayerCache(true, flk.class, modern, () -> {
            modern.t = new fbb(14, 15, 16);
            modern.af = 20; modern.cc = 5; modern.aN = 3;
        }), 4, 5, max, 10, -1, 0,
            4, 5, 16, 10, 5, 0,
            14, 15, 16, 20, 5, 3);
    }

    public static void main(String[] args) {
        System.load(args[0]);
        testLegacy();
        testModern();
        testSensitivityCache();
        testLegacySnapshot();
        testModernSnapshot();
        testPhase6Gates();
        testPhase6FreshScan();
        testPhase6RetainedTarget();
        testGeometryCache();
        testVitalityCache();
        testEndpointCache();
        testEquipmentCache();
        testSelectedEmptyCache();
        testFirstWeaponCache();
        testInventoryHintCounts();
        testTrailPlayerCache();
        System.out.println("Both JNI profiles verified: phase 6 gates, retained targets, host changes, caching and turns.");
    }
}
