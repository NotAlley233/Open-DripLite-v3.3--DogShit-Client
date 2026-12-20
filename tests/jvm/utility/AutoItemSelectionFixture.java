import com.google.common.collect.RegularImmutableList;
import java.util.Arrays;
import java.util.List;
import java.util.Optional;

public final class AutoItemSelectionFixture {
    private static native int probe(boolean modern, boolean tool, Class<?> clientType, Object client,
                                    Object world, Object player);
    private static native int crosshairCache(boolean modern, Class<?> clientType, Object client, Object block,
                                             Object entity);
    private static native int blockCellCache(boolean modern, Class<?> clientType, Object client, Object block);

    private static final int[][] BLOCK_CELLS = {{-1, -1, -1}, {-1, -1, 4}, {2, 3, 4}, {5, 6, 7}, null, {8, 9, 10}};

    private static final class CountedBlockHit extends faz {
        int reads;

        @Override a d() {
            reads++;
            return reads == 1 ? a.BLOCK : a.MISS;
        }
    }

    private static void blockCellCache() {
        final auh legacy = new auh(Enum.valueOf(auh.a.class, "BLOCK"), cq.WEST, null, null) {
            int reads;

            @Override cj a() {
                final int[] cell = BLOCK_CELLS[reads++];
                return cell == null ? null : new cj(cell[0], cell[1], cell[2]);
            }
        };
        final fax modern = new fax(null) {
            int reads;

            @Override ji b() {
                final int[] cell = BLOCK_CELLS[reads++];
                return cell == null ? null : new ji(cell[0], cell[1], cell[2]);
            }
        };
        final int legacyResult = blockCellCache(false, ave.class, ave.S, legacy);
        check(legacyResult == 0, "1.8.9 block cell cache probe " + legacyResult);
        final int modernResult = blockCellCache(true, flk.class, flk.F, modern);
        check(modernResult == 0, "1.21.4 block cell cache probe " + modernResult);
    }

    static void legacyScene(ave client, boolean tool, bew player) {
        Arrays.fill(player.bi.slots, null);
        player.bi.c = 7;
        player.sneaking = false;
        client.c.h = false;
        if (tool) {
            player.bi.slots[3] = legacyStack(new zw(257), 4, 0, 2);
            player.bi.slots[5] = legacyStack(new zw(278), 8, 0, 0);
            player.bi.slots[7] = legacyStack(new zw(1), 1, 0, 99);
            client.s = auh.block(new aui(1, 64, 1), new cj(1, 64, 1));
        } else {
            player.bi.slots[1] = legacyStack(new zw(1), 1, 99, 0);
            player.bi.slots[2] = legacyStack(new aay(6), 1, 2, 0);
            player.bi.slots[4] = legacyStack(new aay(7.25f), 1, 1, 0);
            player.bi.slots[6] = legacyStack(new aay(3), 1, 1, 0);
            client.s = new auh(Enum.valueOf(auh.a.class, "ENTITY"), null, new aui(1, 65, 1), null);
        }
    }

    static void modernScene(flk client, boolean tool, gkx player) {
        Arrays.fill(player.g.slots, null);
        player.g.j = 7;
        player.selectionSneak = false;
        client.r.i = false;
        if (tool) {
            player.g.slots[3] = modernStack(new cwm(1), 4, 0, 2);
            player.g.slots[5] = modernStack(new cwm(2), 8, 0, 0);
            player.g.slots[7] = modernStack(new cwm(3), 1, 0, 99);
            client.w = new fax(new fbb(1, 64, 1), new ji(1, 64, 1), jn.WEST);
        } else {
            final cye sword = new cye(1);
            final cyj trident = new cyj(2);
            final cxc mace = new cxc(3);
            sword.selectionComponents.selectionModifiers = new czh(new RegularImmutableList(
                new czh.b(new jr(), new bwo(99)), new czh.b(bwq.c, new bwo(6)), new czh.b(bwq.c, new bwo(99))));
            trident.selectionComponents.selectionModifiers = new czh(new RegularImmutableList(new czh.b(bwq.c, new bwo(7.25))));
            mace.selectionComponents.selectionModifiers = new czh(new RegularImmutableList(new czh.b(bwq.c, new bwo(3))));
            player.g.slots[1] = modernStack(new cwm(4), 1, 99, 0);
            player.g.slots[2] = modernStack(sword, 1, 2, 0);
            player.g.slots[4] = modernStack(trident, 1, 1, 0);
            player.g.slots[6] = modernStack(mace, 1, 1, 0);
            client.w = new fay();
        }
    }

    private static zx legacyStack(zw item, float speed, int sharpness, int efficiency) {
        final zx stack = new zx(FixtureItem.AIR, item);
        stack.selectionSpeed = speed;
        stack.selectionSharpness = sharpness;
        stack.selectionEfficiency = efficiency;
        return stack;
    }

    private static cwq modernStack(cwm item, float speed, int sharpness, int efficiency) {
        final cwq stack = new cwq(FixtureItem.AIR, item);
        stack.selectionSpeed = speed;
        stack.selectionSharpness = sharpness;
        stack.selectionEfficiency = efficiency;
        return stack;
    }

    private static void check(boolean condition, String description) {
        if (!condition) throw new AssertionError(description);
    }

    private static void legacy(boolean tool) {
        final ave client = ave.S;
        final bew player = new bew();
        client.f = new bdb();
        legacyScene(client, tool, player);
        if (tool) {
            player.sneaking = true;
            client.c.h = true;
        }
        final int result = probe(false, tool, ave.class, client, client.f, player);
        check(result == 0, "1.8.9 selection probe " + result);
        check(player.bi.c == (tool ? 3 : 2), "1.8.9 selected " + player.bi.c);
    }

    private static void modern(boolean tool) {
        final flk client = flk.F;
        final gkx player = new gkx();
        client.s = new gga();
        modernScene(client, tool, player);
        if (tool) {
            player.selectionSneak = true;
            client.r.i = true;
        }
        final int result = probe(true, tool, flk.class, client, client.s, player);
        check(result == 0, "1.21.4 selection probe " + result);
        check(player.g.j == (tool ? 3 : 2), "1.21.4 selected " + player.g.j);
    }

    public static void main(String[] args) {
        System.load(args[0]);
        for (boolean tool : new boolean[] {false, true}) {
            legacy(tool);
            modern(tool);
        }
        final int legacyCache = crosshairCache(false, ave.class, ave.S,
                auh.block(new aui(1, 64, 1), new cj(1, 64, 1)), new auh(new bew(), new aui(1, 65, 1)));
        check(legacyCache == 0, "1.8.9 crosshair cache probe " + legacyCache);
        final CountedBlockHit block = new CountedBlockHit();
        final int modernCache = crosshairCache(true, flk.class, flk.F, block, new fay());
        check(modernCache == 0 && block.reads == 1,
              "1.21.4 crosshair cache probe " + modernCache + ", kind reads " + block.reads);
        blockCellCache();
        System.out.println("Weapon and tool selection JNI bindings passed on 1.8.9 and 1.21.4");
    }
}

class bda { float e; int g; boolean h; }
class ggk { float f; int h; boolean i; }

class ack {
    static int a(int id, zx stack) {
        if (id == 0) return stack.armorProtection;
        if (id == 16) return stack.selectionSharpness;
        if (id == 32) return stack.selectionEfficiency;
        if (id == 34) return stack.armorUnbreaking;
        throw new IllegalArgumentException("fixture enchantment id");
    }
}

class aku {}
class mc { static final aku aO = new aku(); }
class ddf {
    static final aku a = new aku();
    static final aku n = new aku();
    static final aku u = new aku();
    static final aku w = new aku();
}
class jr {
    final Object value;
    jr() { this(null); }
    jr(Object value) { this.value = value; }
    Object a() { return value; }
}
class bwq { static final jr a = new jr(), c = new jr(); }
class bwo {
    final double e;
    bwo(double amount) { e = amount; }
}
class czh {
    static class b {
        final jr c;
        final bwo d;
        b(jr attribute, bwo modifier) { c = attribute; d = modifier; }
    }
    final List<?> e;
    czh(List<?> modifiers) { e = modifiers; }
}
class js {
    static final jr SHARPNESS = new jr(), EFFICIENCY = new jr();
    static final jr PROTECTION = new jr(), UNBREAKING = new jr();
    Optional<jr> a(aku key) {
        if (key == ddf.a) return Optional.of(PROTECTION);
        if (key == ddf.n) return Optional.of(SHARPNESS);
        if (key == ddf.u) return Optional.of(EFFICIENCY);
        if (key == ddf.w) return Optional.of(UNBREAKING);
        return Optional.empty();
    }
}
class jt extends js {}
class ddc {
    static int a(jr key, cwq stack) {
        if (key == js.PROTECTION) return stack.armorProtection;
        if (key == js.SHARPNESS) return stack.selectionSharpness;
        if (key == js.EFFICIENCY) return stack.selectionEfficiency;
        if (key == js.UNBREAKING) return stack.armorUnbreaking;
        throw new IllegalArgumentException("fixture enchantment key");
    }
}
abstract class dfo { abstract dwy a_(ji cell); }
abstract class dgm extends dfo {
    final jt fixtureEnchantments = new jt();
    jt a(aku registry) {
        if (registry != mc.aO) throw new IllegalArgumentException("fixture registry key");
        return fixtureEnchantments;
    }
}
