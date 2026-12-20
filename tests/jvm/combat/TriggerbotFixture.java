import java.util.List;

public final class TriggerbotFixture {
    private static native int sampleCaptured(boolean modern, Class<?> client, Object world, Object player, int flags,
                                             Runnable mutate);

    private static int sample(boolean modern, Class<?> client, Object world, Object player, int flags) {
        return sampleCaptured(modern, client, world, player, flags, null);
    }

    private static void check(int expected, int actual) {
        if (actual != expected) throw new AssertionError("expected " + expected + ", found " + actual);
    }

    private static void legacy() {
        final bdb world = new bdb();
        final wn player = new wn();
        player.f = new aug(0, player.aS(), 0);
        final wn target = new wn();
        target.c = 41;
        target.f = new aug(2.5, player.aS(), 0);
        target.radarName = "Listed";
        final wn fallback = new wn();
        fallback.c = 42;
        fallback.f = new aug(3, player.aS(), 0);
        final pr mob = new pr();
        mob.c = 43;
        mob.f = new aug(1.5, player.aS(), 0);
        final um stand = new um();
        stand.c = 44;
        stand.f = new aug(1, player.aS(), 0);
        world.f.addAll(List.of(player, fallback, target, mob, stand));

        check(41, sample(false, ave.class, world, player, 0));
        check(43, sample(false, ave.class, world, player, 1));
        check(-1, sample(false, ave.class, world, player, 2));
        player.m = target;
        check(42, sample(false, ave.class, world, player, 0));
        player.m = null;
        target.health = 0;
        check(42, sample(false, ave.class, world, player, 0));
        target.health = 20;
        player.secondaryRay = auh.block(new aui(1, player.aS(), 0), null);
        check(-1, sample(false, ave.class, world, player, 0));
        player.secondaryRay = null;
        player.secondaryLook = new aui(0, 0, 1);
        check(-1, sample(false, ave.class, world, player, 0));
        player.secondaryLook = new aui(1, 0, 0);
        check(41, sampleCaptured(false, ave.class, world, player, 0, () -> world.f.remove(target)));
        check(42, sample(false, ave.class, world, player, 0));
    }

    private static void modern() {
        final gga world = new gga();
        final coy player = new coy();
        player.t = new fbb(10, 4, 20);
        player.aC = new faw(10, 4 + player.cS(), 20);
        final coy target = new coy();
        target.p = 51;
        target.aC = new faw(12.5, 4 + player.cS(), 20);
        target.radarName = "Listed";
        final coy fallback = new coy();
        fallback.p = 52;
        fallback.aC = new faw(14.5, 4 + player.cS(), 20);
        final bvi mob = new bvi();
        mob.p = 53;
        mob.aC = new faw(11.5, 4 + player.cS(), 20);
        final cks stand = new cks();
        stand.p = 54;
        stand.aC = new faw(11, 4 + player.cS(), 20);
        world.entities.addAll(List.of(player, fallback, target, mob, stand));

        check(51, sample(true, flk.class, world, player, 0));
        check(53, sample(true, flk.class, world, player, 1));
        check(-1, sample(true, flk.class, world, player, 2));
        player.r = target;
        check(52, sample(true, flk.class, world, player, 0));
        player.r = null;
        target.removed = true;
        check(51, sample(true, flk.class, world, player, 0));
        target.removed = false;
        target.be = true;
        check(52, sample(true, flk.class, world, player, 0));
        target.be = false;
        player.secondaryRay = new fax(new fbb(11, 4 + player.cS(), 20));
        check(-1, sample(true, flk.class, world, player, 0));
        player.secondaryRay = new fax(new fbb(14.5, 4 + player.cS(), 20));
        check(51, sample(true, flk.class, world, player, 0));
        player.secondaryLook = new fbb(0, 0, 1);
        check(-1, sample(true, flk.class, world, player, 0));
        final coy failingRay = new coy() {
            @Override faz a(double range, float partial, boolean fluid) {
                throw new IllegalStateException("fixture ray failed");
            }
        };
        check(-2, sample(true, flk.class, world, failingRay, 0));
        player.secondaryLook = new fbb(1, 0, 0);
        player.secondaryRay = null;
        check(53, sampleCaptured(true, flk.class, world, player, 1, () -> world.entities.remove(mob)));
        check(51, sample(true, flk.class, world, player, 1));
    }

    public static void main(String[] args) {
        System.load(args[0]);
        legacy();
        modern();
        System.out.println("21 JNI selector observations passed");
    }
}
