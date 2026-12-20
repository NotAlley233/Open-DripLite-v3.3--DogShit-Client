import com.google.common.collect.RegularImmutableList;
import java.util.Arrays;

public final class BlockInFixture {
    private static native int[] hotbarKeys(boolean modern, Class<?> clientType, Object settings,
                                           boolean inputFilter);
    private static native int exercise(boolean modern, Class<?> clientType, Object client,
                                       Object world, Object player, Object settings);
    private static native int exerciseRuntime(boolean modern, Class<?> clientType, Object client,
                                              Object world, Object player, Object settings);
    private static native int exerciseInventoryRelease(Class<?> clientType, Object client, Object world,
                                                       Object player, Object settings, Object inventoryKey);
    private static native int exerciseObstruction(boolean modern, Class<?> clientType, Object client, Object world,
                                                   Object player, Object settings, Runnable mutate);

    static final class LegacyPlayer extends wn {
        float probeYaw, probePitch, beforeTurn;
        int probes, turns;

        @Override auh a(double distance, float partial) {
            if (distance == 4.5 && partial == 0.75f) {
                return new auh(Enum.valueOf(auh.a.class, "MISS"), null, new aui(0, 0, 0), new cj(-1, -1, -1));
            }
            ++probes;
            if (distance != 4.5 || y != A || y != aK || y != aL || z != B) {
                throw new AssertionError("legacy probe angles or distance");
            }
            if (partial < 0) throw new IllegalArgumentException("fixture pick failed");
            if (partial != 0.25f) throw new AssertionError("legacy probe partial");
            probeYaw = y;
            probePitch = z;
            return legacyHit();
        }

        @Override void c(float x, float y) {
            beforeTurn = this.y;
            ++turns;
            super.c(x, y);
        }
    }

    static final class ModernPlayer extends coy {
        float probeYaw, probePitch, beforeTurn;
        int probes, turns;

        @Override faz a(double distance, float partial, boolean fluid) {
            if (distance == 4.5 && partial == 0.75f && !fluid) {
                return new fax(new fbb(0, 0, 0), new ji(-1, -1, -1), null) {
                    @Override faz.a d() { return faz.a.MISS; }
                };
            }
            ++probes;
            if (distance != 4.5 || aA != N || aB != O || fluid) {
                throw new AssertionError("modern probe angles, distance or fluid");
            }
            if (partial < 0) throw new IllegalArgumentException("fixture pick failed");
            if (partial != 0.25f) throw new AssertionError("modern probe partial");
            probeYaw = aA;
            probePitch = aB;
            return modernHit();
        }

        @Override void b(double x, double y) {
            beforeTurn = aA;
            ++turns;
            super.b(x, y);
        }
    }

    static auh legacyHit() {
        return auh.block(new aui(1, 66.1, 0.1), new cj(1, 66, 0));
    }

    static fax modernHit() {
        return new fax(new fbb(1, 66.1, 0.1), new ji(1, 66, 0), jn.WEST);
    }

    static boolean stone(int x, int y, int z) {
        return x == 1 && y == 66 && z == 0;
    }

    static avb[] legacyBindings() {
        return new avb[] {new avb(-100), new avb(-99), new avb(17), new avb(30),
                          new avb(31), new avb(32), new avb(57)};
    }

    static fli[] modernBindings() {
        return new fli[] {new fli(0), new fli(1), new fli(87), new fli(65),
                          new fli(83), new fli(68), new fli(32)};
    }

    private static void check(boolean value, String description) {
        if (!value) throw new AssertionError(description);
    }

    private static void legacy() {
        final ave client = ave.S;
        final bdb world = new bdb() {
            @Override alz p(cj cell) {
                return new alz(new afh(stone(cell.x, cell.y, cell.z) ? 1 : 0));
            }
        };
        final LegacyPlayer player = new LegacyPlayer();
        player.s = player.u = 0.5;
        player.t = 64;
        player.P = player.R = 0.25;
        player.Q = 63.75;
        player.C = true;
        player.y = 10;
        player.z = 5;
        player.A = 9;
        player.B = 4;
        player.aK = 30;
        player.aL = 29;
        player.bi.c = 1;
        player.bi.slots[2] = new zx(FixtureItem.AIR, new yo(new afh(1)));
        final avh settings = new avh();
        settings.ax = legacyBindings();
        settings.ax[1].i = 7;
        client.Y.c = 0.25f;
        client.s = legacyHit();

        final int result = exercise(false, ave.class, client, world, player, settings);
        check(result == 0, "legacy native check " + result);
        check(player.bi.c == 2, "legacy selected solid hotbar slot");
        check(player.probes == 2 && player.turns == 1 && player.beforeTurn == 10
              && player.probeYaw != player.beforeTurn && player.probePitch != 5, "legacy probe and turn");
        check(player.A == 9 && player.B == 4 && player.aL == 30 && player.aK == player.y, "legacy yaw fields");
        check(!settings.ax[1].h && settings.ax[1].i == 8 && settings.ax[0].i == 0, "legacy key pulse");
        final int runtimeResult = exerciseRuntime(false, ave.class, client, world, player, settings);
        check(runtimeResult == 0, "legacy runtime check " + runtimeResult);
        check(!settings.ax[1].h && settings.ax[1].i == 9, "legacy timed key release");
        final pk nonLiving = new pk();
        final um stand = new um();
        final wn peer = new wn();
        peer.health = 0;
        nonLiving.f = stand.f = peer.f = player.f = new aug(1, 66.5, 0.5, 2, 67, 1);
        world.f.addAll(java.util.List.of(nonLiving, stand, peer, player));
        final int obstruction = exerciseObstruction(false, ave.class, client, world, player, settings, () -> {
            world.f.clear();
            peer.f = new aug(8, 70, 8);
        });
        check(obstruction == 0, "legacy retained obstruction check " + obstruction);
    }

    private static void modern() {
        final flk client = flk.F;
        final gga world = new gga() {
            @Override dwy a_(ji cell) {
                return new dwy(new djn(stone(cell.x, cell.y, cell.z) ? "stone" : "air"));
            }
        };
        final ModernPlayer player = new ModernPlayer();
        player.t = new fbb(0.5, 64, 0.5);
        player.K = player.M = 0.25;
        player.L = 63.75;
        player.aD = true;
        player.aA = 10;
        player.aB = 5;
        player.N = 9;
        player.O = 4;
        player.g.j = 1;
        player.g.slots[2] = new cwq(FixtureItem.AIR, new cuw(new djn("stone")));
        final flo settings = new flo();
        settings.V = modernBindings();
        settings.V[1].q = 7;
        client.T.d = 0.25f;
        client.w = modernHit();

        final int result = exercise(true, flk.class, client, world, player, settings);
        check(result == 0, "modern native check " + result);
        check(player.g.j == 2, "modern selected solid hotbar slot");
        check(player.probes == 2 && player.turns == 1 && player.beforeTurn == 10
              && player.probeYaw != player.beforeTurn && player.probePitch != 5, "modern probe and turn");
        check(player.N == 9 && player.O == 4, "modern previous entity angles");
        check(!settings.V[1].p && settings.V[1].q == 8 && settings.V[0].q == 0, "modern key pulse");
        final int runtimeResult = exerciseRuntime(true, flk.class, client, world, player, settings);
        check(runtimeResult == 0, "modern runtime check " + runtimeResult);
        check(!settings.V[1].p && settings.V[1].q == 9, "modern timed key release");

        final flo inventorySettings = new flo();
        inventorySettings.V = java.util.Arrays.copyOf(modernBindings(), 11);
        final fli inventoryKey = new fli(69);
        inventorySettings.V[10] = inventoryKey;
        final int releaseResult = exerciseInventoryRelease(flk.class, client, world, player, inventorySettings,
                                                           inventoryKey);
        check(releaseResult == 0, "inventory key cleanup check " + releaseResult);
        check(!inventoryKey.p && inventoryKey.q == 2, "inventory releases preserve click count");
        final bum nonLiving = new bum();
        final cks stand = new cks();
        final coy peer = new coy();
        peer.health = 0;
        nonLiving.aC = stand.aC = peer.aC = player.aC = new faw(1, 66.5, 0.5, 2, 67, 1);
        world.entities.addAll(java.util.List.of(nonLiving, stand, peer, player));
        final int obstruction = exerciseObstruction(true, flk.class, client, world, player, settings, () -> {
            world.entities.clear();
            peer.aC = new faw(8, 70, 8);
        });
        check(obstruction == 0, "modern retained obstruction check " + obstruction);
    }

    private static void hotbarBindings() {
        final avh legacy = new avh();
        final flo modern = new flo();
        final int first = 11;
        legacy.ax = Arrays.copyOf(legacyBindings(), first + 9);
        modern.V = Arrays.copyOf(modernBindings(), first + 9);
        final int[] digits = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
        for (int slot = 0; slot < 9; slot++) {
            legacy.ax[first + slot] = new avb(slot + 2);
            modern.V[first + slot] = new fli(digits[slot]);
        }
        check(Arrays.equals(hotbarKeys(false, ave.class, legacy, false), digits), "legacy hotbar keys");
        check(Arrays.equals(hotbarKeys(true, flk.class, modern, false), digits), "modern hotbar keys");
        legacy.ax[first].g = 32;  // Scan code for D, also the input filter's literal space code.
        legacy.ax[first + 1] = null;
        legacy.ax[first + 2].g = -100;
        modern.V[first] = new fli(333);  // Keypad subtract has scan code 0x4a.
        modern.V[first + 1] = null;
        modern.V[first + 2] = new fli(1);
        check(Arrays.equals(hotbarKeys(false, ave.class, legacy, false),
                new int[]{'D', 0, 0, '4', '5', '6', '7', '8', '9'}), "legacy bound scan codes");
        check(Arrays.equals(hotbarKeys(false, ave.class, legacy, true),
                new int[]{' ', 0, 0, '4', '5', '6', '7', '8', '9'}), "legacy input filter conversion");
        check(Arrays.equals(hotbarKeys(true, flk.class, modern, false),
                new int[]{0x6d, 0, 0, '4', '5', '6', '7', '8', '9'}), "modern bound scan codes");
        check(Arrays.equals(hotbarKeys(true, flk.class, modern, true),
                new int[]{'J', 0, 0, '4', '5', '6', '7', '8', '9'}), "modern input filter conversion");
        legacy.ax = legacyBindings();
        check(Arrays.equals(hotbarKeys(false, ave.class, legacy, false),
                new int[]{0, 0, 0, 0, 'W', 'A', 'S', 'D', ' '}), "short key array preserves valid tail indices");
    }

    public static void main(String[] args) {
        System.load(args[0]);
        legacy();
        modern();
        hotbarBindings();
        System.out.println("Module #39 JNI action sequence passed for 1.8.9 and 1.21.4");
    }
}

class avb {
    boolean h;
    int g, i;
    avb(int code) { g = code; }
}

class fli {
    boolean p;
    int q;
    final feq.a o;
    fli(int code) { o = new feq.a(code); }
}

class feq {
    static class a {
        final int c;
        a(int code) { c = code; }
    }
}

class yo extends zw {
    private final afh block;
    yo(afh block) { super(41); this.block = block; }
    afh d() { return block; }
}

class cuw extends cwm {
    private final djn block;
    cuw(djn block) { super(80); this.block = block; }
    djn d() { return block; }
}

class yj extends zw {
    enum a { LEATHER, CHAIN, IRON, GOLD, DIAMOND }
    private final a m;
    final int b;
    yj() { super(0); m = a.IRON; b = 0; }
    yj(a material) { this(material, 0); }
    yj(a material, int slot) { super(298); m = material; b = slot; }
    int b(zx stack) { return stack.armorDye == null ? 0xa06540 : stack.armorDye; }
    @Override int a(zx stack, int pass) {
        if (pass != 0) throw new IllegalArgumentException("fixture armor render pass");
        return b(stack);
    }
}
class zs extends zw { zs() { super(0); } }
class cup extends cwm {
    cup() { super(0); }
    cup(int repairId, double armorRating) {
        super(854);
        selectionComponents.repair = new ddi(new jv(new jr(new cwm(repairId))));
        selectionComponents.selectionModifiers = new czh(new RegularImmutableList(new czh.b(bwq.a, new bwo(armorRating))));
    }

    cup(int repairId, buu slot) {
        this(repairId, 0);
        selectionComponents.equippable = new dev(slot);
    }
}
class cxk extends cwm {
    cxk() { this(0); }
    cxk(int id) { super(id); }
}
class ddi {
    final jv c;
    ddi(jv repair) { c = repair; }
}
class jv {
    final jr material;
    jv(jr value) { material = value; }
    int b() { return 1; }
    jr a(int index) { if (index != 0) throw new IndexOutOfBoundsException(index); return material; }
}
class cze {
    static int a(cwq stack, int fallback) { return stack.armorDye == null ? fallback : stack.armorDye | 0xff000000; }
}
class kr {
    czh selectionModifiers;
    ddi repair;
    czs tool;
    dev equippable;
    Object food;

    Object a(ku key) {
        if (key == kv.o) return selectionModifiers;
        if (key == kv.E) return repair;
        if (key == kv.B) return tool;
        if (key == kv.D) return equippable;
        if (key == kv.w) return food;
        return null;
    }
}
