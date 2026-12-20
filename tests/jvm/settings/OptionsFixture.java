import java.util.Arrays;

public final class OptionsFixture {
    private static native int[] probe(boolean modern, Class<?> clientType, Object client, Object player,
                                      int toggles, boolean interactable, boolean physicalRight,
                                      int trackedSlot, boolean latched);
    private static native int[] sharedCache(boolean modern, Class<?> clientType, Object client, Object player);

    private static void checkSharedCache(boolean modern, Class<?> clientType, Object client, Object player) {
        expect(sharedCache(modern, clientType, client, player), -1, 0, 0, 0, -2, -2, 6, 1, 0, 0, 1, 1, 0);
    }

    private static void expect(int[] actual, int... expected) {
        if (!Arrays.equals(actual, expected)) {
            throw new AssertionError(Arrays.toString(actual) + " expected " + Arrays.toString(expected));
        }
    }

    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static void legacy() {
        ave client = ave.S;
        bew player = client.h;
        player.bn = 9;
        client.ag = 11;
        client.c.h = true;
        player.bi.c = 3;
        player.bi.slots[3] = new zx(FixtureItem.STEW, new zs());
        player.remainingUse = 1;
        checkSharedCache(false, ave.class, client, player);
        expect(probe(false, ave.class, client, player, 7, true, true, -1, false), 3, 0, 1);
        check(player.bn == 0 && client.ag == 0 && !client.c.h, "legacy countdown and controller fields");

        player.bi.c = 4;
        expect(probe(false, ave.class, client, player, 2, true, true, 3, false), -1, 1, 2);
        player.bn = 9;
        client.ag = 11;
        client.c.h = true;
        expect(probe(false, ave.class, client, player, 7, false, true, -1, true), -1, 0, 1);
        check(player.bn == 9 && client.ag == 11 && client.c.h, "legacy inactive frame preserves fields");

        player.bi.c = 6;
        player.bi.slots[6] = new zx(FixtureItem.NON_SPLASH, new aai(373));
        expect(probe(false, ave.class, client, player, 2, true, false, -1, false), 6, 0, 1);
        check(client.c.h, "legacy controller requires physical right button");
        System.out.println("1.8.9 jump, miss time, food, potion, slot change and controller passed");
    }

    private static void modern() {
        flk client = flk.F;
        gkx player = client.t;
        player.ce = 9;
        client.x = 11;
        client.r.i = true;
        cwm food = new cwm(880);
        food.selectionComponents.food = new Object();
        player.g.j = 2;
        player.g.slots[2] = new cwq(FixtureItem.STEW, food);
        player.remainingUse = 1;
        checkSharedCache(true, flk.class, client, player);
        expect(probe(true, flk.class, client, player, 7, true, false, -1, false), 2, 0, 1);
        check(player.ce == 0 && client.x == 0 && client.r.i, "modern countdowns with right button released");

        player.g.j = 4;
        player.g.slots[4] = new cwq(FixtureItem.STEW, new cwm(880));
        expect(probe(true, flk.class, client, player, 2, true, true, 2, false), -1, 1, 2);
        check(!client.r.i, "modern controller uses the physical right button");
        player.g.slots[4] = new cwq(FixtureItem.NON_SPLASH, new cxk(900));
        expect(probe(true, flk.class, client, player, 2, true, false, -1, true), 4, 0, 1);
        player.g = null;
        expect(probe(true, flk.class, client, player, 2, true, true, 4, true), -1, 1, 0);
        System.out.println("1.21.4 jump, miss time, food component, potion, inventory and controller passed");
    }

    public static void main(String[] args) {
        System.load(args[0]);
        legacy();
        modern();
    }
}
