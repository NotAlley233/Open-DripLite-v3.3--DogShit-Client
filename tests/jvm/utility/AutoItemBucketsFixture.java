public final class AutoItemBucketsFixture {
    private static native int probe(boolean modern, boolean lava, boolean falling, Class<?> clientType,
                                    Object client, Object world, Object player);

    static void legacyScene(ave client, boolean lava, bew player, wn remote) {
        player.s = player.u = 0.5;
        player.t = 64;
        player.y = player.A = -90;
        player.W = 42;
        player.C = true;
        player.bucketBurning = !lava;
        player.f = new aug(0.5, 64.25, 0.5);
        player.bi.c = 7;
        player.bi.slots[2] = new zx(FixtureItem.AXE);
        player.bi.slots[5] = new zx(FixtureItem.AIR, new zw(326));
        player.bi.slots[7] = lava ? new zx(FixtureItem.AIR, new zw(327)) : new zx(FixtureItem.SWORD);
        remote.f = new aug(2.5, 64.5, 0.5);
        remote.s = 2.5;
        remote.t = 64;
        remote.u = 0.5;
        player.secondaryRay = new auh(Enum.valueOf(auh.a.class, "BLOCK"), cq.EAST,
                                      new aui(1, 64.25, 0.5), new cj(1, 64, 0));
        client.s = lava ? player.secondaryRay : auh.block(new aui(0.5, 63.0, 0.5), new cj(0, 63, 0));
    }

    static void modernScene(flk client, boolean lava, gkx player, coy remote) {
        player.t = new fbb(0.5, 64, 0.5);
        player.aA = player.N = -90;
        player.af = 42;
        player.aD = true;
        player.bucketBurning = !lava;
        player.aC = new faw(0.5, 64.25, 0.5);
        player.g.j = 7;
        player.g.slots[2] = new cwq(FixtureItem.AXE);
        player.g.slots[5] = new cwq(FixtureItem.AIR, new cwm(942));
        player.g.slots[7] = lava ? new cwq(FixtureItem.AIR, new cwm(943)) : new cwq(FixtureItem.SWORD);
        remote.aC = new faw(2.5, 64.5, 0.5);
        remote.t = new fbb(2.5, 64, 0.5);
        player.secondaryRay = new fax(new fbb(1, 64.25, 0.5), new ji(1, 64, 0), jn.EAST);
        client.w = lava ? new fay() : new fax(new fbb(0.5, 63.0, 0.5), new ji(0, 63, 0), jn.UP);
    }

    private static void check(boolean condition, String description) {
        if (!condition) throw new AssertionError(description);
    }

    private static void checkReads(StringBuilder reads, String first, String second) {
        check(reads.toString().equals(first + second), "bucket JNI reads " + reads);
    }

    private static void legacy(boolean lava, boolean falling) {
        final StringBuilder reads = new StringBuilder();
        final bdb world = new bdb();
        final wn remote = new wn() {
            @Override float bn() { reads.append("remote "); return super.bn(); }
        };
        final bew player = new bew() {
            private int rays;

            @Override boolean at() { reads.append("burn "); return super.at(); }
            @Override auh a(double range, float tick) {
                reads.append("ray ");
                world.f.clear();
                if (++rays == 2) remote.f = new aug(50, 64, 0);
                return super.a(range, tick);
            }
            @Override float bn() { reads.append("local "); return super.bn(); }
        };
        player.bi = new wm() {
            @Override zx a(int slot) { reads.append(slot).append(' '); return super.a(slot); }
        };
        legacyScene(ave.S, lava, player, remote);
        if (falling) {
            player.C = false;
            player.bucketBurning = false;
        }
        final auh crosshair = ave.S.s;
        ave.S.s = new auh(crosshair.a, crosshair.b, crosshair.c, crosshair.cell) {
            @Override cj a() { reads.append("cell "); return super.a(); }
        };
        final auh ray = player.secondaryRay;
        player.secondaryRay = new auh(ray.a, ray.b, ray.c, ray.cell) {
            @Override cj a() { reads.append("pick "); return super.a(); }
        };
        player.bi.failLastSlot = true;
        world.f.add(player);
        final wn dead = new wn();
        dead.f = remote.f;
        dead.I = true;
        world.f.add(dead);
        world.f.add(remote);
        world.f.add(new wn() {
            @Override float bn() { reads.append("late "); return 20; }
        });
        final pr unrelated = new pr();
        unrelated.f = remote.f;
        world.f.add(unrelated);
        final int result = probe(false, lava, falling, ave.class, ave.S, world, player);
        check(result == 0, "1.8.9 bucket probe " + result);
        check(player.bi.c == 7, "1.8.9 bucket selection restored");
        if (lava) {
            final String path = "burn ray pick local remote 7 ";
            checkReads(reads, path, "burn ray pick 7 ");
        } else {
            final String gate = falling ? "" : "burn ";
            checkReads(reads, gate + "cell 7 0 1 2 3 4 5 ", gate + "cell 5 ");
        }
    }

    private static void modern(boolean lava, boolean falling) {
        final StringBuilder reads = new StringBuilder();
        final gga world = new gga();
        final coy remote = new coy() {
            @Override float eD() { reads.append("remote "); return super.eD(); }
        };
        remote.removed = true;
        final gkx player = new gkx() {
            private int rays;

            @Override boolean bY() { reads.append("burn "); return super.bY(); }
            @Override faz a(double range, float tick, boolean fluid) {
                reads.append("ray ");
                world.entities.clear();
                if (++rays == 2) remote.aC = new faw(50, 64, 0);
                return super.a(range, tick, fluid);
            }
            @Override float eD() { reads.append("local "); return super.eD(); }
        };
        player.g = new cox() {
            @Override cwq a(int slot) { reads.append(slot).append(' '); return super.a(slot); }
        };
        modernScene(flk.F, lava, player, remote);
        if (falling) {
            player.aD = false;
            player.bucketBurning = false;
        }
        final fax ray = (fax) player.secondaryRay;
        player.secondaryRay = new fax(ray.a, ray.cell, ray.face) {
            @Override ji b() { reads.append("pick "); return super.b(); }
            @Override jn c() { reads.append("face "); return super.c(); }
        };
        if (lava) {
            flk.F.w = new fay() {
                @Override faz.a d() { reads.append("kind "); return super.d(); }
            };
        } else {
            final fax crosshair = (fax) flk.F.w;
            flk.F.w = new fax(crosshair.a, crosshair.cell, crosshair.face) {
                @Override faz.a d() { reads.append("kind "); return super.d(); }
                @Override ji b() { reads.append("cell "); return super.b(); }
            };
        }
        player.g.failLastSlot = true;
        world.entities.add(player);
        final coy dead = new coy() {
            @Override float eD() { reads.append("deadHealth "); return super.eD(); }
        };
        dead.aC = remote.aC;
        dead.be = true;
        world.entities.add(dead);
        world.entities.add(remote);
        world.entities.add(new coy() {
            @Override float eD() { reads.append("late "); return super.eD(); }
        });
        final bvi unrelated = new bvi();
        unrelated.aC = remote.aC;
        world.entities.add(unrelated);
        final int result = probe(true, lava, falling, flk.class, flk.F, world, player);
        check(result == 0, "1.21.4 bucket probe " + result);
        check(player.g.j == 7, "1.21.4 bucket selection restored");
        if (lava) {
            final String path = "kind ray pick face local remote 7 ";
            checkReads(reads, path, "kind ray pick face 7 ");
        } else {
            final String gate = falling ? "kind " : "kind burn ";
            checkReads(reads, gate + "cell 7 0 1 2 3 4 5 ", gate + "cell 5 ");
        }
    }

    public static void main(String[] args) {
        System.load(args[0]);
        for (boolean lava : new boolean[] {false, true}) {
            legacy(lava, false);
            modern(lava, false);
        }
        legacy(false, true);
        modern(false, true);
        System.out.println("Water and lava bucket JNI ordering passed on 1.8.9 and 1.21.4");
    }
}
