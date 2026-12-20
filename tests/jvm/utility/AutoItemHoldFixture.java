public final class AutoItemHoldFixture {
    private static native int probe(boolean modern, boolean held, float yaw, Class<?> clientType, Object player);

    static void legacyState(bew player, pr target, int age, int lastAttack, float yaw, boolean held) {
        player.W = age;
        player.bl = lastAttack;
        player.bk = target;
        player.bi.slots[7] = held ? new zx(FixtureItem.AIR, new aay(6)) : new zx(FixtureItem.AXE);
        player.bi.slots[8] = new zx(FixtureItem.AIR, new aay(6));
        target.y = yaw;
        target.A = 180;
    }

    static void modernState(gkx player, bvi target, int age, int lastAttack, float yaw, boolean held) {
        player.af = age;
        player.cc = lastAttack;
        player.cb = target;
        player.g.slots[7] = new cwq(FixtureItem.AIR, new cye(1));
        player.offhand = new cwq(FixtureItem.AIR, new cwm(held ? 1214 : 1));
        target.aA = yaw;
        target.N = 180;
    }

    private static void verify(boolean held, float yaw) {
        final bew legacy = new bew();
        final wn legacyTarget = new wn();
        legacy.bi.c = 7;
        legacy.s = legacy.u = legacyTarget.u = 0.5;
        legacyTarget.s = 2.5;
        legacyState(legacy, legacyTarget, 42, 41, yaw, held);
        check(probe(false, held, yaw, ave.class, legacy), "1.8.9", held, yaw);

        final gkx modern = new gkx();
        final coy modernTarget = new coy();
        modern.g.j = 7;
        modern.t = new fbb(0.5, 64, 0.5);
        modernTarget.t = new fbb(2.5, 64, 0.5);
        modernState(modern, modernTarget, 42, 41, yaw, held);
        check(probe(true, held, yaw, flk.class, modern), "1.21.4", held, yaw);
    }

    private static void check(int result, String version, boolean held, float yaw) {
        if (result != 0) {
            throw new AssertionError(version + " right hold probe " + result + " (held=" + held + ", yaw=" + yaw + ")");
        }
    }

    public static void main(String[] args) {
        System.load(args[0]);
        verify(false, 15);
        verify(true, 14.75f);
        verify(true, 15);
        System.out.println("Right-button hold JNI bindings and tick timeout passed on 1.8.9 and 1.21.4");
    }
}
