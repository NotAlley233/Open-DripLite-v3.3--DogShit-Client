public final class SprintFixture {
    private static final int INACTIVE = 0, PHASE_ONE = 1, SECONDARY_PAUSE = 2, SHARED_READ = 3, DEACTIVATE = 4;

    private static native boolean probe(boolean modern, Class<?> client, Object player, Object settings, int action);

    private static void run(boolean modern, int action, boolean sprint, boolean pressed, int clicks,
                            boolean expectedSprint, boolean expectedPressed, int expectedClicks,
                            int reads, int writes, boolean pressedAtWrite) {
        final boolean ok;
        if (modern) {
            final gkx player = flk.F.t = new gkx();
            final fli binding = new fli(341);
            flk.F.n.V = new fli[9];
            flk.F.n.V[8] = binding;
            binding.p = pressed;
            binding.q = clicks;
            player.sprinting = sprint;
            ok = probe(true, flk.class, action == DEACTIVATE ? null : player, flk.F.n, action)
                && player.sprinting == expectedSprint && binding.p == expectedPressed && binding.q == expectedClicks
                && player.sprintReads == reads && player.sprintWrites == writes && player.sprintKeyAtWrite == pressedAtWrite;
        } else {
            final bew player = ave.S.h = new bew();
            final avb binding = new avb(29);
            ave.S.t.ax = new avb[9];
            ave.S.t.ax[8] = binding;
            binding.h = pressed;
            binding.i = clicks;
            player.sprinting = sprint;
            ok = probe(false, ave.class, action == DEACTIVATE ? null : player, ave.S.t, action)
                && player.sprinting == expectedSprint && binding.h == expectedPressed && binding.i == expectedClicks
                && player.sprintReads == reads && player.sprintWrites == writes && player.sprintKeyAtWrite == pressedAtWrite;
        }
        if (!ok) {
            throw new AssertionError((modern ? "1.21.4" : "1.8.9") + " action " + action + " sprint " + sprint);
        }
    }

    public static void main(String[] args) {
        System.load(args[0]);
        for (boolean modern : new boolean[] {false, true}) {
            run(modern, INACTIVE,         true,  true,  7, true,  true,  7, 0, 0, false);
            run(modern, PHASE_ONE,        false, false, 7, false, true,  8, 1, 0, false);
            run(modern, PHASE_ONE,        true,  false, 7, true,  true,  8, 1, 1, true);
            run(modern, SECONDARY_PAUSE,  true,  true,  7, false, false, 7, 1, 1, false);
            run(modern, SHARED_READ,      false, false, 7, false, true,  8, 1, 0, false);
            run(modern, SHARED_READ,      true,  false, 7, true,  true,  8, 1, 1, true);
            run(modern, DEACTIVATE,       true,  true,  7, true,  false, 7, 0, 0, false);
            run(modern, PHASE_ONE,        false, true,  Integer.MAX_VALUE, false, true, Integer.MIN_VALUE, 1, 0, false);
            System.out.println((modern ? "1.21.4" : "1.8.9") + " passed 8 sprint binding and entity JNI checks");
        }
    }
}
