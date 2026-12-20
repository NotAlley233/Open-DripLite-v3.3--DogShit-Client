import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

final class AutoTotemFixture {
    static final int TOTEM = 1215;
    static final int FIRST_MENU_SLOT = 4;
    static final int SECOND_MENU_SLOT = 11;

    private final TotemPlayer player = new TotemPlayer();
    private final gga world = flk.F.s;
    private final flo settings = flk.F.n;
    private final fwc screen = new fwc(player) {
        @Override void a(cua slotObject, int slot, int button, cso action) {
            final cwq previous = player.offhand;
            super.a(slotObject, slot, button, action);
            if (previous instanceof EmptiedStack) previous.n = 0;
        }
    };

    AutoTotemFixture(boolean legacy) {
        player.offhand = new cwq(FixtureItem.DIAMOND);
        player.g.slots[35] = totem();
        screen.z.items.a.set(FIRST_MENU_SLOT, totem());
        screen.z.items.a.set(SECOND_MENU_SLOT, totem());
        if (!legacy) {
            flk.F.t = player;
            flk.F.z = screen;
        }
    }

    private static cwq totem() {
        return new cwq(FixtureItem.AIR, new cwm(TOTEM));
    }

    void health(float current, float maximum) {
        player.health = current;
        player.maximumHealth = maximum;
    }

    void effects(boolean fireResistance, boolean regeneration) {
        player.fireResistance = fireResistance;
        player.regeneration = regeneration;
    }

    void reference(String name, boolean available) {
        switch (name) {
            case "player": flk.F.t = available ? player : null; break;
            case "world": flk.F.s = available ? world : null; break;
            case "settings": flk.F.n = available ? settings : null; break;
            default: throw new IllegalArgumentException(name);
        }
    }

    void emptyAfterSwap() {
        player.offhand = new EmptiedStack();
    }

    String state() {
        return screen.swaps + " " + screen.lastSlot + " " + player.offhand.item.id + " "
            + player.fireReads + " " + player.regenerationReads;
    }

    private static final class EmptiedStack extends cwq {
        private final cwm air = new cwm(0);

        EmptiedStack() { super(FixtureItem.DIAMOND); }

        @Override cwm h() { return f() ? air : item; }
    }

    private static final class TotemPlayer extends gkx {
        boolean fireResistance, regeneration;
        int fireReads, regenerationReads;

        @Override boolean b(jr effect) {
            if (effect == btt.l) {
                ++fireReads;
                return fireResistance;
            }
            if (effect == btt.j) {
                ++regenerationReads;
                return regeneration;
            }
            throw new AssertionError("Unexpected effect holder");
        }
    }
}

class btt {
    static final jr j = new jr();
    static final jr l = new jr();
}

class ka {
    final List<cwq> a = new ArrayList<>(Collections.nCopies(46, null));
}

class csd {
    final ka items = new ka();
    ka c() { return items; }
    cua b(int slot) { return new cua(slot); }
}

class cua {
    final int e, f;

    cua() { this(0); }

    cua(int slot) {
        e = 7 + slot % 9 * 18;
        f = 5 + slot / 9 * 18;
    }
}

enum cso { a, b, c }

class fvb extends fum {
    final csd z = new csd();
    final gkx player;
    int C = 11, D = 13;
    int swaps;
    int lastSlot = -1;

    fvb(gkx player) { this.player = player; }

    void a(cua slotObject, int slot, int button, cso action) {
        if (slotObject != null || button != 40 || action != cso.c) {
            throw new AssertionError("Invalid offhand SWAP invocation");
        }
        final cwq previous = z.items.a.set(slot, player.offhand);
        if (slot == AutoTotemFixture.FIRST_MENU_SLOT) player.g.slots[35] = player.offhand;
        player.offhand = previous;
        lastSlot = slot;
        ++swaps;
    }
}

class fwc extends fvb {
    fwc(gkx player) { super(player); }
}
