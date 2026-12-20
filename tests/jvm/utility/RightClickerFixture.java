import java.util.Arrays;

public final class RightClickerFixture {
    private static native int[] probe(boolean modern, Class<?> client, Object player,
                                      boolean inventory, boolean blocksOnly);

    private static void check(String name, boolean modern, Object player, boolean inventory, boolean blocksOnly,
                              boolean stack, boolean throwable, boolean wool, boolean block, boolean full, int ticks) {
        final int[] expected = {stack ? 1 : 0, throwable ? 1 : 0, wool ? 1 : 0,
                                block ? 1 : 0, full ? 1 : 0, ticks};
        final int[] actual = probe(modern, modern ? flk.class : ave.class, player, inventory, blocksOnly);
        if (!Arrays.equals(actual, expected)) {
            throw new AssertionError(name + " expected " + Arrays.toString(expected) + ", got " + Arrays.toString(actual));
        }
    }

    private static zx legacyStack(int id) {
        return new zx(FixtureItem.EMPTY, new zw(id));
    }

    private static cwq modernStack(cwm item) {
        return new cwq(FixtureItem.EMPTY, item);
    }

    private static void legacy() {
        final bew player = new bew();
        player.bi.c = 4;
        player.bi.slots[0] = legacyStack(332);
        check("legacy selected slot absent", false, player, false, true, false, false, false, false, false, 0);

        player.remainingUse = 9;
        player.bi.slots[4] = PlayerTagHeldItem.BLOCK.legacyStack();
        check("legacy selected block", false, player, false, true, true, false, false, true, false, 9);
        check("legacy block option off", false, player, false, false, true, false, false, false, false, 0);

        for (int id : new int[] {332, 344}) {
            player.bi.slots[4] = legacyStack(id);
            check("legacy throwable " + id, false, player, false, true, true, true, false, false, false, 0);
        }
        player.bi.slots[4] = legacyStack(384);
        check("legacy experience bottle", false, player, false, true, true, false, false, false, false, 0);
        for (int id : new int[] {34, 35, 36}) {
            player.bi.slots[4] = legacyStack(id);
            check("legacy wool boundary " + id, false, player, false, true, true, false, id == 35, false, false, 0);
        }

        Arrays.fill(player.bi.slots, 0, 9, PlayerTagHeldItem.BLOCK.legacyStack());
        player.bi.slots[4] = PlayerTagHeldItem.BLOCK.legacyStack();
        player.bi.slots[4].b = 0;
        check("legacy full with zero count", false, player, true, true, false, false, false, false, true, 0);
        player.bi.slots[8] = null;
        player.bi.slots[9] = PlayerTagHeldItem.BLOCK.legacyStack();
        check("legacy empty ninth slot", false, player, true, true, false, false, false, false, false, 0);
        player.bi.failLastSlot = true;
        check("legacy slot exception", false, player, true, true, false, false, false, false, false, 0);
        System.out.println("1.8.9 passed 12 item and inventory JNI checks");
    }

    private static void modern() {
        final gkx player = new gkx();
        player.g.j = 4;
        player.g.slots[0] = modernStack(new cwm(945));
        check("modern selected slot absent", true, player, false, true, false, false, false, false, false, 0);

        player.remainingUse = 7;
        player.g.slots[4] = PlayerTagHeldItem.BLOCK.modernStack();
        check("modern selected block", true, player, false, true, true, false, false, true, false, 7);
        check("modern block option off", true, player, false, false, true, false, false, false, false, 0);

        player.offhand = PlayerTagHeldItem.BLOCK.modernStack();
        player.g.slots[4] = modernStack(new cwm(900));
        check("modern offhand eligible", true, player, false, true, true, false, false, true, false, 7);
        player.remainingUse = 0;
        check("modern offhand remaining use zero", true, player, false, true, true, false, false, true, false, 0);
        player.g.slots[4] = null;
        check("modern offhand without selected stack", true, player, false, true, false, false, false, true, false, 0);
        player.remainingUse = 7;

        for (int id : new int[] {945, 960}) {
            player.g.slots[4] = modernStack(new cwm(id));
            check("modern throwable and offhand exclusion " + id, true, player, false, true,
                  true, true, false, false, false, 0);
        }
        player.g.slots[4] = modernStack(new cwm(1138));
        check("modern experience bottle and offhand exclusion", true, player, false, true,
              true, false, false, false, false, 0);
        for (int id : new int[] {941, 1042}) {
            player.g.slots[4] = modernStack(new cwm(id));
            check("modern explicit offhand exclusion " + id, true, player, false, true,
                  true, false, false, false, false, 0);
        }
        final kr components = new kr() {
            @Override Object a(ku key) { return key == kv.w ? this : super.a(key); }
        };
        for (cwm item : new cwm[] {new cup(), new cxk(900), new cyb(900), new cwm(900) {
            @Override kr g() { return components; }
        }}) {
            player.g.slots[4] = modernStack(item);
            check("modern offhand exclusion " + item.getClass().getName(), true, player, false, true,
                  true, false, false, false, false, 0);
        }

        player.offhand = null;
        for (int id : new int[] {201, 202, 217, 218}) {
            player.g.slots[4] = modernStack(new cwm(id));
            check("modern wool boundary " + id, true, player, false, true,
                  true, false, id >= 202 && id <= 217, false, false, 0);
        }

        Arrays.fill(player.g.slots, 0, 9, PlayerTagHeldItem.BLOCK.modernStack());
        check("modern full hotbar", true, player, true, true, false, false, false, false, true, 0);
        player.g.slots[4] = PlayerTagHeldItem.BLOCK.modernStack();
        player.g.slots[4].n = 0;
        check("modern empty selected slot by count", true, player, true, true, false, false, false, false, false, 0);
        player.g.slots[4].n = 1;
        player.g.slots[8] = PlayerTagHeldItem.AIR.modernStack();
        player.g.slots[9] = PlayerTagHeldItem.BLOCK.modernStack();
        check("modern empty ninth slot by item", true, player, true, true, false, false, false, false, false, 0);
        player.g.slots[8] = null;
        check("modern empty ninth slot by reference", true, player, true, true, false, false, false, false, false, 0);
        player.g.failLastSlot = true;
        check("modern slot exception", true, player, true, true, false, false, false, false, false, 0);
        System.out.println("1.21.4 passed 24 item and inventory JNI checks");
    }

    public static void main(String[] args) {
        System.load(args[0]);
        legacy();
        modern();
    }
}
