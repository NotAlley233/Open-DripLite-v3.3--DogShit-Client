import java.util.Arrays;
import java.util.List;
import java.util.function.IntConsumer;
import java.util.function.IntSupplier;

class yt extends zw { yt() { super(261); } }
class cva extends cwm { cva() { super(832); } }

class uz extends pk {
    private final zx stack;
    private int c = 32;
    public float a = 0.75f;

    uz(zx stack, double position) {
        this.stack = stack;
        W = 500;
        move(position);
    }

    void move(double position) {
        s = position;
        t = position + 1;
        u = position + 2;
        P = position - 2;
        Q = position - 1;
        R = position;
        f = new aug(position + 4, position + 5, position + 6);
    }

    void setDropAge(int age) { c = age; }
    zx l() { return stack; }
}

class cld extends bum {
    private final cwq stack;
    private int h = 73;
    public float b = -0.25f;

    cld(cwq stack, double position) {
        this.stack = stack;
        af = 600;
        move(position);
    }

    void move(double position) {
        t = new fbb(position, position + 1, position + 2);
        K = position - 2;
        L = position - 1;
        M = position;
        aC = new faw(position + 4, position + 5, position + 6);
    }

    void setDropAge(int age) { h = age; }
    cwq l() { return stack; }
}

public final class ItemEspInputsFixture {
    private static final int DIAMOND_CATEGORY = 0;

    private static native double[] sample(boolean modern, Class<?> client, Object world, boolean allowAxes);
    private static native double[] sampleInRange(boolean modern, Class<?> client, Object world,
                                                 int range, double x, double y, double z);
    private static native int[] sampleGrouping(boolean modern, Class<?> client, Object world, int categoryMask);
    private static native double[][] sampleCached(boolean modern, Class<?> client, Object world, IntConsumer change,
                                                   int disabledCategory);
    private static native double[] sampleVelocity(boolean modern, Class<?> client, Object entity, IntConsumer change);
    private static native float sampleHeight(boolean modern, Class<?> client, Object entity);
    private static native double[] sampleLabelCaches(boolean modern, Class<?> client, Object player, IntConsumer change);
    private static native String[] sampleProfileNames(boolean modern, Object player, IntConsumer change);
    private static native double[] sampleHealthCaches(boolean modern, Object player, IntConsumer change);

    private static double[] record(double base, double id, double count, double age, double phase,
                                   boolean weapon, boolean bow) {
        return record(base, base, id, count, age, phase, weapon, bow);
    }

    private static double[] record(double position, double bounds, double id, double count, double age, double phase,
                                   boolean weapon, boolean bow) {
        return record(position, position, bounds, id, count, age, phase, weapon, bow);
    }

    private static double[] record(double position, double previous, double bounds, double id, double count,
                                   double age, double phase, boolean weapon, boolean bow) {
        return new double[] {
            bounds + 3.5, bounds + 4.5, bounds + 5.5,
            bounds + 4.5, bounds + 5.5, bounds + 6.5,
            position, position + 1, position + 2,
            previous - 2, previous - 1, previous,
            id, count, age, phase, weapon ? 1 : 0, bow ? 1 : 0
        };
    }

    private static void check(double[] actual, double[]... expected) {
        if (actual == null || actual.length != expected.length * 18) {
            throw new AssertionError("wrong number of items: " + Arrays.toString(actual));
        }
        for (int i = 0; i < expected.length; ++i) {
            final double[] row = Arrays.copyOfRange(actual, i * 18, (i + 1) * 18);
            if (!Arrays.equals(expected[i], row)) {
                throw new AssertionError("record " + i + ": " + Arrays.toString(row));
            }
        }
    }

    private static void checkFailure(double[] actual) {
        if (actual != null) throw new AssertionError("failed collection should clear its output");
    }

    private static void checkCache(double[][] actual, double[]... expected) {
        if (actual == null || actual.length != expected.length) {
            throw new AssertionError("wrong number of cache samples: " + Arrays.deepToString(actual));
        }
        for (int i = 0; i < expected.length; ++i) {
            if (!Arrays.equals(expected[i], actual[i])) {
                throw new AssertionError("cache sample " + i + ": " + Arrays.toString(actual[i]));
            }
        }
    }

    private static void velocityCache() {
        final double nearSentinel = Math.nextUp((double) Float.MAX_VALUE);
        final double initialY = 0.123456789012;
        final double[] expected = {
            Float.MAX_VALUE, (float) initialY, -0.0,
            -2.1f, (float) initialY, -0.0,
            -2.1f, 9.0, 10.0
        };

        final ws legacy = new ws();
        legacy.v = nearSentinel;
        legacy.w = initialY;
        legacy.x = -0.0;
        final double[] legacyValues = sampleVelocity(false, ave.class, legacy, step -> {
            if (step == 1) {
                legacy.v = -2.1;
                legacy.w = 9.0;
                legacy.x = 10.0;
            }
        });
        if (!Arrays.equals(legacyValues, expected)) {
            throw new AssertionError("legacy velocity cache: " + Arrays.toString(legacyValues));
        }

        final cpl modern = new cpl();
        modern.az = new fbb(nearSentinel, initialY, -0.0);
        final double[] modernValues = sampleVelocity(true, flk.class, modern, step -> {
            if (step == 1) modern.az = new fbb(-2.1, 9.0, 10.0);
        });
        if (!Arrays.equals(modernValues, expected)) {
            throw new AssertionError("modern velocity cache: " + Arrays.toString(modernValues));
        }
    }

    private static void missingVectors() {
        final cpl fireball = new cpl();
        fireball.az = null;
        final double[] velocity = sampleVelocity(true, flk.class, fireball, step -> {
            if (step == 1) fireball.az = new fbb(-2.1, 9.0, 10.0);
        });
        if (!Arrays.equals(velocity, new double[] {0, 0, 0, 0, 0, 0, -2.1f, 9, 10})) {
            throw new AssertionError("missing modern velocity cache: " + Arrays.toString(velocity));
        }

        final gga world = new gga();
        final cld drop = new cld(new cwq(FixtureItem.DIAMOND), 3);
        final cld peer = new cld(new cwq(FixtureItem.DIAMOND), 5);
        drop.t = null;
        world.entities.addAll(List.of(drop, peer));
        final double[][] rows = sampleCached(true, flk.class, world, step -> {
            if (step == 1) drop.t = new fbb(7, 8, 9);
        }, -1);
        if (rows == null || rows.length != 4) {
            throw new AssertionError("missing modern position should keep both records: " + Arrays.deepToString(rows));
        }
        final double[] missing = record(3, 836, 1, 73, -0.25, false, false);
        Arrays.fill(missing, 6, 9, 0.0);
        final double[] live = record(7, 3, 3, 836, 1, 73, -0.25, false, false);
        final double[] unchanged = record(5, 836, 1, 73, -0.25, false, false);
        for (int step = 0; step < rows.length; ++step) {
            check(rows[step], step == 3 ? live : missing, unchanged);
        }
    }

    private static void bodyHeight() {
        final pk legacy = new pk();
        legacy.K = 2.25f;
        if (sampleHeight(false, ave.class, legacy) != 2.25f ||
            sampleHeight(false, ave.class, new Object()) != 1.8f) {
            throw new AssertionError("legacy height and missing field fallback");
        }
        final bum modern = new bum() {
            @Override float dr() { throw new AssertionError("height must use the dimensions field"); }
        };
        modern.bb.b = 1.25f;
        if (sampleHeight(true, flk.class, modern) != 1.25f) {
            throw new AssertionError("modern height did not use dimensions");
        }
        modern.bb = null;
        if (sampleHeight(true, flk.class, modern) != 0.0f ||
            sampleHeight(true, flk.class, new Object()) != 0.0f) {
            throw new AssertionError("missing modern dimensions should be zero");
        }
    }

    private static void labelCaches() {
        for (boolean modern : new boolean[] {false, true}) {
            final int[] reads = {0, 0};
            final boolean[] hasBoard = {false};
            final boolean[] hasObjective = {false};
            final Object peer = modern ? new coy() {
                @Override fcg gy() {
                    ++reads[0];
                    if (!hasBoard[0]) return null;
                    return new fcg(hasObjective[0]) {
                        @Override fby a(fbx slot) { ++reads[1]; return super.a(slot); }
                    };
                }
            } : new wn() {
                @Override auo cp() {
                    ++reads[0];
                    if (!hasBoard[0]) return null;
                    return new auo(hasObjective[0]) {
                        @Override auk a(int slot) { ++reads[1]; return super.a(slot); }
                    };
                }
            };
            final double[] values = sampleLabelCaches(modern, modern ? flk.class : ave.class, peer, step -> {
                hasBoard[0] = step > 0;
                hasObjective[0] = step == 1 || step >= 4;
                final float height = step == 0 ? 1.25f : 2.5f;
                if (modern) ((coy) peer).bb.b = height;
                else ((wn) peer).K = height;
            });
            final double[] expected = {1.25, 0, 1.25, 1, 1.25, 1, 1.25, 0, 1.25, 0, 2.5, 1};
            if (!Arrays.equals(values, expected) || !Arrays.equals(reads, new int[] {4, 3})) {
                throw new AssertionError("label cache " + modern + ": " + Arrays.toString(values) + ", " + Arrays.toString(reads));
            }
        }
    }

    private static void profileNameCache() {
        final String unicode = "P\u0000\uD83D\uDE00";
        final String[] inputs = {null, unicode, "changed", "changed after reset", "", "changed after replacement"};
        final String[] expected = {null, unicode, unicode, unicode, "", ""};
        for (boolean modern : new boolean[] {false, true}) {
            final Object peer = modern ? new coy() : new wn();
            final String[] names = sampleProfileNames(modern, peer, step -> {
                if (modern) ((coy) peer).radarName = inputs[step];
                else ((wn) peer).radarName = inputs[step];
            });
            final int reads = modern ? ((coy) peer).radarNameReads : ((wn) peer).radarNameReads;
            if (!Arrays.equals(names, expected) || reads != 3) {
                throw new AssertionError("profile name cache " + modern + ": " + Arrays.toString(names) + ", reads " + reads);
            }
        }
    }

    private static void healthCaches() {
        final float limit = Float.MAX_VALUE;
        final float nan = Float.NaN;
        final float[][] inputs = {{13, 16, 2.5f}, {24, 48, 7}, {8, 12, 1}, {-3, nan, nan},
                                  {limit, limit, limit}, {6, 14, -1}, {7, 15, 4}};
        final double[] expected = {13, 16, 2.5, 13, 16, 2.5, 13, 16, 2.5, 0, 20, 0,
                                   limit, limit, limit, 6, 14, 0, 7, 0, 0};
        for (boolean modern : new boolean[] {false, true}) {
            final float[] scriptedVitals = new float[3];
            final StringBuilder calls = new StringBuilder();
            final Object peer = modern ? new coy() {
                @Override float eD() { calls.append('C'); return scriptedVitals[0]; }
                @Override float eS() { calls.append('M'); return scriptedVitals[1]; }
                @Override float fw() { calls.append('A'); return scriptedVitals[2]; }
            } : new wn() {
                @Override float bn() { calls.append('C'); return scriptedVitals[0]; }
                @Override float bu() { calls.append('M'); return scriptedVitals[1]; }
                @Override float bN() { calls.append('A'); return scriptedVitals[2]; }
            };
            final double[] actual = sampleHealthCaches(modern, peer, step -> {
                System.arraycopy(inputs[step], 0, scriptedVitals, 0, 3);
            });
            if (!Arrays.equals(actual, expected) || !calls.toString().equals("ACMACMACMACMC")) {
                throw new AssertionError("health caches " + modern + ": " + Arrays.toString(actual) + " calls " + calls);
            }
        }
    }

    private static void legacyCache() {
        final bdb world = new bdb();
        final zx sword = new zx(FixtureItem.SWORD);
        sword.b = -1;
        final zx bow = new zx(FixtureItem.BOW);
        bow.b = 9;
        final uz drop = new uz(sword, 2) {
            @Override zx l() { return sword.b == -1 ? sword : bow; }
        };
        drop.setDropAge(-1);
        world.f.add(drop);

        final double[][] rows = sampleCached(false, ave.class, world, step -> {
            if (step == 1) {
                sword.b = 4;
                drop.move(8);
                drop.setDropAge(15);
                drop.a = 0.25f;
            } else if (step == 2) {
                drop.setDropAge(18);
                drop.a = 0.5f;
            }
        }, -1);
        checkCache(rows,
                   record(2, 267, -1, -1, 0.75, true, false),
                   record(2, 267, 4, 15, 0.25, true, false),
                   record(2, 8, 261, 9, 15, 0.5, false, true),
                   record(8, 261, 9, 18, 0.5, false, true));
    }

    private static void modernCache() {
        final gga world = new gga();
        final cwq sword = new cwq(FixtureItem.SWORD, new cye(4000));
        sword.n = -1;
        final cwq bow = new cwq(FixtureItem.BOW);
        bow.n = 12;
        final cld drop = new cld(sword, 3) {
            @Override cwq l() { return sword.n == -1 ? sword : bow; }
        };
        drop.setDropAge(-1);
        world.entities.add(drop);

        final double[][] rows = sampleCached(true, flk.class, world, step -> {
            if (step == 1) {
                sword.n = 5;
                drop.move(9);
                drop.setDropAge(20);
                drop.b = 0.125f;
            } else if (step == 2) {
                drop.setDropAge(24);
                drop.b = 0.5f;
            }
        }, -1);
        checkCache(rows,
                   record(3, 4000, -1, -1, -0.25, true, false),
                   record(3, 4000, 5, 20, 0.125, true, false),
                   record(3, 9, 832, 12, 20, 0.5, false, true),
                   record(9, 832, 12, 24, 0.5, false, true));
    }

    private static void legacyCategory() {
        final bdb world = new bdb();
        final zx diamond = new zx(FixtureItem.DIAMOND);
        final uz drop = new uz(diamond, 2);
        world.f.add(drop);

        final double[][] rows = sampleCached(false, ave.class, world, step -> {
            if (step == 1) {
                diamond.b = 5;
                drop.move(8);
                drop.setDropAge(37);
            }
        }, DIAMOND_CATEGORY);
        final double[] enabled = record(2, 8, 8, 264, 5, 37, 0.75, false, false);
        checkCache(rows, new double[0], enabled, enabled, record(8, 264, 5, 37, 0.75, false, false));
    }

    private static void modernCategory() {
        final gga world = new gga();
        final cwq diamond = new cwq(FixtureItem.DIAMOND);
        final cld drop = new cld(diamond, 3);
        world.entities.add(drop);

        final double[][] rows = sampleCached(true, flk.class, world, step -> {
            if (step == 1) {
                diamond.n = 7;
                drop.move(9);
                drop.setDropAge(40);
            }
        }, DIAMOND_CATEGORY);
        final double[] enabled = record(3, 9, 9, 836, 7, 40, -0.25, false, false);
        checkCache(rows, new double[0], enabled, enabled, record(9, 836, 7, 40, -0.25, false, false));
    }

    private static int[] registrySample(boolean modern, int mask, IntSupplier registry) {
        if (modern) {
            final gga world = new gga();
            final cwm item = new cwm(837) {
                @Override int registryId() { return registry.getAsInt(); }
            };
            world.entities.add(new cld(new cwq(FixtureItem.EMERALD, item), 1));
            return sampleGrouping(true, flk.class, world, mask);
        }
        final bdb world = new bdb();
        final zw item = new zw(388) {
            @Override int registryId() { return registry.getAsInt(); }
        };
        world.f.add(new uz(new zx(FixtureItem.EMERALD, item), 1));
        return sampleGrouping(false, ave.class, world, mask);
    }

    private static void registryRetries(boolean modern) {
        final int emerald = modern ? 837 : 388;
        final int emeraldOnly = 1 << 1;
        final int otherOnly = 1 << 6;
        final int[] attempts = {0};
        final int[][] cases = {
            {1, emeraldOnly, 2, emerald, 0xff00ff00},
            {2, otherOnly, 3, emerald, 0xffffc1bf},
            {5, otherOnly, 6, emerald, 0xffffc1bf},
            {5, emeraldOnly, 5},
            {6, otherOnly, 6, -1, 0xffffc1bf},
        };
        for (final int[] test : cases) {
            attempts[0] = 0;
            final int[] actual = registrySample(modern, test[1], () -> ++attempts[0] <= test[0] ? -1 : emerald);
            final int[] expected = Arrays.copyOfRange(test, 3, test.length);
            if (attempts[0] != test[2] || !Arrays.equals(actual, expected)) {
                throw new AssertionError("registry attempts " + attempts[0] + ", sample " + Arrays.toString(actual)
                                         + ", expected " + Arrays.toString(test));
            }
        }
        attempts[0] = 0;
        final int[] failed = registrySample(modern, emeraldOnly, () -> {
            if (++attempts[0] == 1) return -1;
            throw new IllegalStateException("fixture registry retry");
        });
        if (failed != null || attempts[0] != 2) throw new AssertionError("failed registry retry should clear its output");
    }

    private static void legacy() {
        final bdb world = new bdb();
        final zx bow = new zx(FixtureItem.BOW);
        bow.b = 4;
        final zx absentItem = new zx(FixtureItem.AIR) {
            @Override zw b() { return null; }
        };
        final uz absentBounds = new uz(bow, 0);
        absentBounds.f = null;
        world.f.addAll(List.of(new wn(), new uz(null, 0), new uz(bow, 2), absentBounds,
                               new uz(new zx(FixtureItem.AXE), 4), new uz(absentItem, 6),
                               new uz(new zx(FixtureItem.SWORD), 8)));
        for (boolean allowAxes : new boolean[] {false, true}) {
            check(sample(false, ave.class, world, allowAxes),
                  record(2, 261, 4, 32, 0.75, false, true),
                  record(4, 258, 1, 32, 0.75, allowAxes, false),
                  record(6, -1, 1, 32, 0.75, false, false),
                  record(8, 267, 1, 32, 0.75, true, false));
        }
        final uz far = new uz(new zx(FixtureItem.AIR) {
            @Override zw b() { throw new IllegalStateException("fixture far prototype read"); }
        }, 50);
        world.f.add(3, far);
        world.f.add(4, new uz(new zx(FixtureItem.DIAMOND), 2.5));
        check(sampleInRange(false, ave.class, world, 1, 2, 3, 4),
              record(2, 261, 4, 32, 0.75, false, true),
              record(2.5, 264, 1, 32, 0.75, false, false));
        checkFailure(sample(false, ave.class, world, false));
        world.f.remove(far);
        world.f.add(new uz(null, 10) {
            @Override zx l() { throw new IllegalStateException("fixture dropped stack read"); }
        });
        checkFailure(sample(false, ave.class, world, false));
    }

    private static void modern() {
        final gga world = new gga();
        final cwq bow = new cwq(FixtureItem.BOW);
        bow.n = 12;
        final cwq trident = new cwq(FixtureItem.AIR) {
            @Override cwm h() { return new cyj(); }
        };
        final cwq mace = new cwq(FixtureItem.AIR) {
            @Override cwm h() { return new cxc(); }
        };
        final cld absentBounds = new cld(bow, 0);
        absentBounds.aC = null;
        world.entities.addAll(List.of(new coy(), new cld(null, 0), new cld(bow, 3), absentBounds,
                                      new cld(new cwq(FixtureItem.AXE), 5), new cld(trident, 7),
                                      new cld(mace, 9), new cld(new cwq(FixtureItem.SWORD), 11)));
        for (boolean allowAxes : new boolean[] {false, true}) {
            check(sample(true, flk.class, world, allowAxes),
                  record(3, 832, 12, 73, -0.25, false, true),
                  record(5, 0, 1, 73, -0.25, allowAxes, false),
                  record(7, 0, 1, 73, -0.25, true, false),
                  record(9, 0, 1, 73, -0.25, true, false),
                  record(11, 0, 1, 73, -0.25, true, false));
        }
        final cld far = new cld(new cwq(FixtureItem.AIR) {
            @Override cwm h() { throw new IllegalStateException("fixture far prototype read"); }
        }, 50);
        world.entities.add(3, far);
        world.entities.add(4, new cld(new cwq(FixtureItem.DIAMOND), 3.5));
        check(sampleInRange(true, flk.class, world, 1, 3, 4, 5),
              record(3, 832, 12, 73, -0.25, false, true),
              record(3.5, 836, 1, 73, -0.25, false, false));
        checkFailure(sample(true, flk.class, world, false));
        world.entities.remove(far);
        world.entities.add(new cld(null, 13) {
            @Override cwq l() { throw new IllegalStateException("fixture dropped stack read"); }
        });
        checkFailure(sample(true, flk.class, world, false));
    }

    public static void main(String[] args) {
        System.load(args[0]);
        legacy();
        modern();
        legacyCache();
        modernCache();
        legacyCategory();
        modernCategory();
        registryRetries(false);
        registryRetries(true);
        velocityCache();
        missingVectors();
        bodyHeight();
        labelCaches();
        profileNameCache();
        healthCaches();
        System.out.println("Dropped item JNI bindings, cache lifetimes, classification, range and failed collection verified in both versions");
        System.out.println("Shared entity rounding, null-vector fallback and per-axis cache lifetime verified");
    }
}
