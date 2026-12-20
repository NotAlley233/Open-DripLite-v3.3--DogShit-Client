import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.HexFormat;
import java.util.List;
import java.util.Optional;
import java.util.UUID;
import com.mojang.authlib.GameProfile;
import com.mojang.blaze3d.platform.GlStateManager;
import com.mojang.blaze3d.systems.RenderSystem;
import org.joml.Matrix4f;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.WindowsContextImplementation;
import org.lwjgl.system.JNI;

enum FixtureItem {
    EMPTY, SPLASH, WRONG_EFFECT, NON_SPLASH, STEW, AIR, SNOWBALL, BOW, SWORD, AXE, DIAMOND, EMERALD;

    String effect() {
        return this == WRONG_EFFECT ? "fixture.speed" : "fixture.healing.boost";
    }
}

enum PlayerTagHeldItem {
    AIR, ARROW, SWORD, ENCHANTED_SWORD, PICKAXE, ZERO_SPEED_PICKAXE, BLOCK,
    BLOCK_NULL_COLOR, BLOCK_ZERO_COLOR, BLOCK_ABSENT, POTION, SPLASH_POTION,
    ARMOR_LEGS, ARMOR_HEAD, UNSUPPORTED, EMPTY;

    zx legacyStack() {
        switch (this) {
            case AIR: return new zx(FixtureItem.AIR);
            case ARROW: return new zx(FixtureItem.EMPTY, new zw(262));
            case SWORD: case ENCHANTED_SWORD: {
                final zx stack = new zx(FixtureItem.SWORD, new aay(276, 7));
                if (this == ENCHANTED_SWORD) { stack.selectionSharpness = 4; stack.armorUnbreaking = 3; }
                return stack;
            }
            case PICKAXE: return new zx(FixtureItem.EMPTY, new aag(4));
            case ZERO_SPEED_PICKAXE: return new zx(FixtureItem.EMPTY, new aag(0));
            case BLOCK: return new zx(FixtureItem.EMPTY, new yo(new afh(41)));
            case BLOCK_NULL_COLOR: case BLOCK_ZERO_COLOR: {
                final boolean nullColor = this == BLOCK_NULL_COLOR;
                return new zx(FixtureItem.EMPTY, new yo(new afh(41) {
                    @Override arn g(alz state) { return nullColor ? null : new arn(0); }
                }));
            }
            case BLOCK_ABSENT: return new zx(FixtureItem.EMPTY, new yo(null));
            case POTION: return new zx(FixtureItem.NON_SPLASH);
            case SPLASH_POTION: return new zx(FixtureItem.SPLASH);
            case ARMOR_LEGS: return new zx(FixtureItem.EMPTY, new yj(yj.a.DIAMOND, 2));
            case ARMOR_HEAD: return new zx(FixtureItem.EMPTY, new yj(yj.a.DIAMOND, 0));
            case UNSUPPORTED: return new zx(FixtureItem.DIAMOND);
            case EMPTY: return null;
        }
        throw new AssertionError(this);
    }

    cwq modernStack() {
        switch (this) {
            case AIR: return new cwq(FixtureItem.AIR);
            case ARROW: return new cwq(FixtureItem.EMPTY, new cwm(833));
            case SWORD: case ENCHANTED_SWORD: {
                final cwq stack = new cwq(FixtureItem.SWORD, new cye(869));
                if (this == ENCHANTED_SWORD) { stack.selectionSharpness = 4; stack.armorUnbreaking = 3; }
                return stack;
            }
            case PICKAXE: return new cwq(FixtureItem.EMPTY, new cxh(4));
            case ZERO_SPEED_PICKAXE: return new cwq(FixtureItem.EMPTY, new cxh(0));
            case BLOCK: return new cwq(FixtureItem.EMPTY, new cuw(new djn("gold_block")));
            case BLOCK_NULL_COLOR: case BLOCK_ZERO_COLOR: {
                final boolean nullColor = this == BLOCK_NULL_COLOR;
                return new cwq(FixtureItem.EMPTY, new cuw(new djn("gold_block") {
                    @Override ete w() { return nullColor ? null : new ete(0); }
                }));
            }
            case BLOCK_ABSENT: return new cwq(FixtureItem.EMPTY, new cuw(null));
            case POTION: return new cwq(FixtureItem.NON_SPLASH, new cxk(966));
            case SPLASH_POTION: return new cwq(FixtureItem.SPLASH);
            case ARMOR_LEGS: return new cwq(FixtureItem.EMPTY, new cup(0x344, buu.LEGS));
            case ARMOR_HEAD: return new cwq(FixtureItem.EMPTY, new cup(0x344, buu.HEAD));
            case UNSUPPORTED: return new cwq(FixtureItem.DIAMOND);
            case EMPTY: return null;
        }
        throw new AssertionError(this);
    }
}

enum TrajectoryScene {
    ENTITY, BLOCK, MISS, EMPTY, FLYING;

    boolean clipsBlocks() { return this == BLOCK || this == FLYING; }
}

final class FixtureRay {
    static double crossing(double from, double to, double x) {
        return from < x && to >= x ? (x - from) / (to - from) : Double.NaN;
    }

    static double interpolate(double from, double to, double fraction) {
        return from + (to - from) * fraction;
    }
}

final class ReachHitRay {
    static final float PARTIAL = 0.25f;
    boolean blocked;
    int picks;
    double range;

    static void requirePartial(float partial) {
        if (partial != PARTIAL) throw new IllegalArgumentException("reach render partial tick");
    }

    double pickX(double origin, double range, float partial) {
        requirePartial(partial);
        ++picks;
        this.range = range;
        return origin + (blocked ? 2.0 : range);
    }
}

enum BedFixture {
    EMPTY, SINGLE, PAIRED, COVERED, HIGH, OBSIDIAN, MIXED_BLOCKS;

    int height() { return this == HIGH ? 72 : 64; }

    int block(int x, int y, int z) {
        if (this == EMPTY) return 0;
        if (y == height() && z == -8 && (x == 1 || x == 2)) {
            if (this == OBSIDIAN || this == MIXED_BLOCKS && x == 2) return 49;
            if (x == 1 || this != SINGLE) return 26;
        }
        if (this == COVERED && y == 65 && z == -8) {
            if (x == 1) return 35;
            if (x == 2) return 1;
        }
        if (this == COVERED && x == 1 && y == 66 && z == -8) return 1;
        return 0;
    }

    static String name(int id) {
        switch (id) {
            case 26: return "red_bed";
            case 35: return "white_wool";
            case 49: return "obsidian";
            case 1: return "stone";
            default: return "air";
        }
    }

    static int index(int x, int y, int z) { return (y << 8) | (z << 4) | x; }
}
class amy {
    final amz[] d = new amz[16];

    amy(BedFixture bed) { d[4] = new amz(bed); }
}
class amz {
    final int b;
    final char[] d = new char[4096];

    amz(BedFixture bed) {
        int count = 0;
        for (int x = 1; x <= 2; x++) {
            for (int y = 0; y <= 8; y++) {
                final int block = bed.block(x, 64 + y, -8);
                d[BedFixture.index(x, y, 8)] = (char)(block << 4);
                if (block != 0) ++count;
            }
        }
        b = count;
    }
}
class adm {
    final List<pk> f = new ArrayList<>() {
        @Override
        public Object[] toArray() {
            Fixture.detachPlayerTagHost(adm.this);
            return super.toArray();
        }
    };
    TrajectoryScene trajectory;
    int trajectoryClips;
    boolean viewBlocked;
    boolean viewRayUnavailable;
    BedFixture beds;
    int bedChunks;
    int bedSolidReads, bedColorReads;
    boolean module39Site;

    pk a(int id) { return f.stream().filter(entity -> entity.c == id).findFirst().orElse(null); }
    auh a(aui from, aui end) {
        ++trajectoryClips;
        Fixture.observeWorldStateAtClip(true);
        if (viewRayUnavailable) throw new IllegalStateException("view ray unavailable");
        if (viewBlocked) {
            final double plane = 30;
            if (from.c <= plane || end.c > plane) return null;
            final double fraction = (plane - from.c) / (end.c - from.c);
            final double x = FixtureRay.interpolate(from.a, end.a, fraction);
            final double y = FixtureRay.interpolate(from.b, end.b, fraction);
            return x < 13 || x > 15 || y < 23 || y > 24 ? null : auh.block(new aui(x, y, plane), null);
        }
        final double fraction = FixtureRay.crossing(from.a, end.a, 106);
        if (trajectory == null || !trajectory.clipsBlocks() || Double.isNaN(fraction)) return null;
        return auh.block(new aui(106, FixtureRay.interpolate(from.b, end.b, fraction),
                                  FixtureRay.interpolate(from.c, end.c, fraction)), new cj(106, 65, 200));
    }

    amy a(int x, int z) {
        ++bedChunks;
        return beds != null && beds != BedFixture.EMPTY && x == 0 && z == -1 ? new amy(beds) : null;
    }

    alz p(cj cell) {
        if (module39Site) return new alz(new afh(BlockInFixture.stone(cell.x, cell.y, cell.z) ? 1 : 0));
        if (beds != null) {
            final int id = beds.block(cell.x, cell.y, cell.z);
            if (id == 1) {
                return new alz(new afh(id) {
                    @Override boolean d() { ++bedSolidReads; return super.d(); }
                    @Override arn g(alz state) { ++bedColorReads; return super.g(state); }
                });
            }
            return new alz(new afh(id));
        }
        return new alz(new afh(trajectory == TrajectoryScene.MISS && cell.x == 103 ? 9 : 1));
    }
}
class bdb extends adm {}
class pr extends pk {
    float health = 20;
    int healthReads;
    float maximumHealth = 20, absorption;
    float aI, aJ, aC, aB, aA; // Body yaw and walk animation.
    float aK, aL; // Current and previous head yaw.
    float ay, az; // Previous and current swing progress.
    boolean ar;
    int as, swingDuration = 6;
    int au, bl, bn; // Hurt time, last attacker age and jump delay.
    pr bk; // Last attacked target.

    private int n() { return swingDuration; }
    float bn() { ++healthReads; return health; }
    float bu() { return maximumHealth; }
    float bN() { return absorption; }
    float bI() { return 0.4f; }
    zx bA() { return null; }
    boolean t(pk target) { return !target.invisible; }
}
class um extends pr {}
class wn extends pr {
    wm bi = new wm();
    auq radarTeam;
    int remainingUse;
    boolean belowName;
    boolean blocking;

    auq bO() { return radarTeam; }
    int bR() { return remainingUse; }
    boolean bW() { return blocking; }
    @Override zx bA() { return bi.slots[bi.c]; }
    auo cp() { return new auo(belowName); }
}
class bew extends wn {}
class wm {
    final zx[] slots = new zx[36];
    final zx[] armor = new zx[4];
    boolean failLastSlot;
    int c;
    int selectedStackReads;

    zx a(int slot) {
        Fixture.recordInventorySlotRead(this, slot);
        if (slot == c) {
            selectedStackReads++;
            Fixture.recordPlayerTagRead(this, "main hand");
        }
        if (slot == 8 && failLastSlot) throw new IllegalStateException("fixture inventory read");
        return slots[slot];
    }
    zx e(int index) {
        Fixture.recordPlayerTagRead(this, "armor");
        return armor[index];
    }
}
class zx {
    final zw item;
    final FixtureItem kind;
    int b = 1;
    float selectionSpeed = 1;
    int selectionSharpness, selectionEfficiency;
    int armorProtection, armorUnbreaking;
    Integer armorDye;

    zx(FixtureItem kind) {
        this.kind = kind;
        switch (kind) {
            case STEW: item = new zw(282); break;
            case SNOWBALL: item = new zw(332); break;
            case BOW: item = new yt(); break;
            case SWORD: item = new aay(); break;
            case AXE: item = new yl(); break;
            case DIAMOND: item = new zw(264); break;
            case EMERALD: item = new zw(388); break;
            default: item = new aai(kind == FixtureItem.AIR ? 0 : 373); break;
        }
    }

    zx(FixtureItem kind, zw item) {
        this.kind = kind;
        this.item = item;
    }

    zw b() { return item; }
    int c() { return 64; }
    float a(afh block) {
        if (block.id != 1) throw new IllegalArgumentException("fixture mining block");
        return selectionSpeed;
    }
    int i() { return kind == FixtureItem.NON_SPLASH || kind == FixtureItem.SNOWBALL || kind == FixtureItem.BOW
                    ? 0 : 1 << 14; }
}
class zw {
    final int id;

    zw(int id) { this.id = id; }
    static int b(zw item) { return item.registryId(); }
    int registryId() { return id; }
    int a(zx stack, int pass) { return 0xffffff; }
}
class aai extends zw {
    aai(int id) { super(id); }
    List<pf> h(zx stack) {
        Fixture.recordSplashEffectsRead();
        return List.of(new pf("fixture.invisibility"), new pf(stack.kind.effect()));
    }
    @Override int a(zx stack, int pass) {
        if (pass != 0) throw new IllegalArgumentException("fixture potion render pass");
        return 0x1010f0;
    }
}
class aay extends zw {
    final float a;
    aay() { this(6); }
    aay(float damage) { this(267, damage); }
    aay(int id, float damage) { super(id); a = damage; }
}
class za extends zw {
    final float a;
    za(int id, float speed) { super(id); a = speed; }
}
class yl extends za { yl() { super(258, 6); } }
class aaq extends za { aaq() { super(256, 6); } }
class aag extends za { aag(float speed) { super(274, speed); } }
class zv extends zw { zv() { super(290); } }
class pf {
    final String key;

    pf(String key) { this.key = key; }
    String g() { return key; }
}
class pk {
    int c;
    int W;
    pk m;
    double s, t, u; // Current position.
    double v, w, x; // Motion.
    double P, Q, R; // Last tick position.
    aug f;
    float y, A;    // Current and previous yaw.
    float z, B;    // Current and previous pitch.
    float K = 1.8f;
    boolean C;     // On ground.
    boolean D;     // Horizontal collision.
    boolean I;
    boolean bucketBurning;
    boolean invisible;
    boolean sneaking;
    float eyeHeight = 1.62f;
    private final UUID uuid = UUID.randomUUID();
    String radarName = "Fixture";
    int radarNameReads;
    eu radarDisplayName = new eu(radarName);
    aui secondaryLook = new aui(1, 0, 0);
    auh secondaryRay;
    boolean module39Probe;
    ReachHitRay reachRay;
    boolean sprinting;
    int sprintReads, sprintWrites;
    boolean sprintKeyAtWrite;

    String e_() { ++radarNameReads; return radarName; }
    eu f_() { return radarDisplayName; }
    boolean f(wn player) { return invisible || player != ave.S.h; }
    boolean ax() { return invisible; }
    boolean av() {
        Fixture.recordPlayerTagRead(this, "sneaking");
        return sneaking;
    }
    boolean au() { return m != null; }
    boolean aw() { ++sprintReads; return sprinting; }
    void d(boolean enabled) {
        ++sprintWrites;
        sprinting = enabled;
        final avb[] keys = ave.S.t != null ? ave.S.t.ax : null;
        sprintKeyAtWrite = keys != null && keys.length > 8 && keys[8] != null && keys[8].h;
    }
    boolean at() { return bucketBurning; }
    UUID aK() { return uuid; }
    float aS() { return eyeHeight; }

    aui d(float partial) {
        if (reachRay != null) ReachHitRay.requirePartial(partial);
        else if (partial != 1) throw new IllegalArgumentException("secondary look tick");
        return secondaryLook;
    }
    aui e(float partial) {
        if (reachRay != null) ReachHitRay.requirePartial(partial);
        else if (partial != 1) throw new IllegalArgumentException("secondary eye tick");
        return new aui(s, t + aS(), u);
    }
    auh a(double range, float partial) {
        if (reachRay != null) {
            final double hitX = reachRay.pickX(s, range, partial);
            final double eyeY = t + aS();
            return reachRay.blocked ? auh.block(new aui(hitX, eyeY, u), new cj((int) hitX, (int) eyeY, (int) u)) : null;
        }
        if (range != 4.5 || (!module39Probe && partial != 1)) throw new IllegalArgumentException("fixture world ray");
        return secondaryRay;
    }
    void c(float x, float y) {
        this.y += (float) (x * 0.15);
        this.z -= (float) (y * 0.15);
    }
}
class auk {}
class auo {
    final boolean belowName;
    auo(boolean belowName) { this.belowName = belowName; }
    auk a(int slot) { return slot == 2 && belowName ? new auk() : null; }
}
class eu {
    final String formatted;

    eu(String formatted) { this.formatted = formatted; }
    String c() { return formatted; }
    String d() { return formatted; }
}
class auq {}
class aul extends auq {
    final String e;

    aul(String prefix) { e = prefix; }
}
class ws extends pk {}
class FixtureBounds {
    final double a, b, c, d, e, f;

    FixtureBounds(double x, double y, double z) {
        this(x - 0.5, y - 0.5, z - 0.5, x + 0.5, y + 0.5, z + 0.5);
    }

    FixtureBounds(double a, double b, double c, double d, double e, double f) {
        this.a = a;
        this.b = b;
        this.c = c;
        this.d = d;
        this.e = e;
        this.f = f;
    }

    // The synthetic trajectory scenes fire east and enter boxes through their west face.
    double entry(double x, double y, double z, double endX, double endY, double endZ) {
        final double fraction = FixtureRay.crossing(x, endX, a);
        final double hitY = FixtureRay.interpolate(y, endY, fraction);
        final double hitZ = FixtureRay.interpolate(z, endZ, fraction);
        return hitY >= b && hitY <= e && hitZ >= c && hitZ <= f ? fraction : Double.NaN;
    }
}
class aug extends FixtureBounds {
    aug(double x, double y, double z) { super(x, y, z); }
    aug(double a, double b, double c, double d, double e, double f) { super(a, b, c, d, e, f); }

    aug b(double x, double y, double z) { return new aug(a - x, b - y, c - z, d + x, e + y, f + z); }

    auh a(aui from, aui end) {
        final double fraction = entry(from.a, from.b, from.c, end.a, end.b, end.c);
        return Double.isNaN(fraction) ? null : auh.block(new aui(a, FixtureRay.interpolate(from.b, end.b, fraction),
                                                       FixtureRay.interpolate(from.c, end.c, fraction)), null);
    }

    boolean a(aui point) { return point.a > a && point.a < d && point.b > b && point.b < e && point.c > c && point.c < f; }
}
class aui {
    final double a, b, c;

    aui(double a, double b, double c) { this.a = a; this.b = b; this.c = c; }

    double f(aui other) {
        final double x = other.a - a, y = other.b - b, z = other.c - c;
        return (float) Math.sqrt(x * x + y * y + z * z);
    }
}
enum cq { DOWN, UP, NORTH, SOUTH, WEST, EAST }
class auh {
    enum a { MISS, BLOCK, ENTITY }
    final a a;
    final cq b;
    final aui c;
    final cj cell;
    final pk d;

    auh(a type, cq face, aui position, cj cell) { this(type, face, position, cell, null); }
    auh(pk entity, aui position) { this(Enum.valueOf(a.class, "ENTITY"), null, position, null, entity); }
    private auh(a type, cq face, aui position, cj cell, pk entity) {
        a = type;
        b = face;
        c = position;
        this.cell = cell;
        d = entity;
    }
    static auh block(aui position, cj cell) { return new auh(Enum.valueOf(a.class, "BLOCK"), cq.WEST, position, cell); }
    cj a() { return cell; }
}
class cj {
    final int x, y, z;

    cj(int x, int y, int z) { this.x = x; this.y = y; this.z = z; }
    int n() { return x; }
    int o() { return y; }
    int p() { return z; }
}
class alz {
    final afh block;

    alz(afh block) { this.block = block; }
    afh c() { return block; }
}
class afh {
    final int id;

    afh(int id) { this.id = id; }
    static int a(afh block) { return block.id; }
    boolean d() { return id == 1; }
    alz Q() { return new alz(this); }
    arn g(alz state) { return new arn(); }
}
class arn {
    final int L;

    arn() { this(0x22ff44); }
    arn(int color) { L = color; }
}
class auz {
    static final FloatBuffer b = matrixBuffer();
    static final FloatBuffer c = matrixBuffer();

    private static FloatBuffer matrixBuffer() {
        return ByteBuffer.allocateDirect(16 * Float.BYTES).order(ByteOrder.nativeOrder()).asFloatBuffer();
    }
}
class axu {}
class awv extends axu {}
class LegacyChat extends awv {}
class avr {
    static double width = 319.25, height = 239.5;
    avr(ave client) {}
    double c() { return width; }
    double d() { return height; }
}
class yg {
    final int f, g;

    yg(int slot) {
        f = 7 + slot % 9 * 18;
        g = 5 + slot / 9 * 18;
    }
}
class xi {
    final List<zx> items = new ArrayList<>(Arrays.asList(new zx[45]));
    List<zx> a() { return items; }
    yg a(int slot) { return new yg(slot); }
}
class ayl extends axu {
    final xi h = new xi();
    int i = 11, r = 13;

    void a(yg slotObject, int slot, int button, int action) {
        throw new AssertionError("unexpected legacy container action");
    }
}
class azc extends ayl {}
class og {
    eu title;
    eu f_() { return title; }
}
class ayr extends ayl {
    final og w = new og();
}
class avh {
    int aB;
    boolean aH;
    boolean d;
    float a = 0.5f;
    float aJ = 0.5f;
    avb[] ax;
}
class avl {
    float c = 0.5f;
    float d = 1.0f;
}
class bfw {
    int f;
    int g;
}
class avo {
    int n;
}
class bqs {
    static boolean framebufferEnabled = true;
    static boolean measureHudLayer;
    static boolean widenBedScissor;
    static boolean hudSceneDispatch;
    private static native void captureHudLayer();

    static boolean i() {
        if (hudSceneDispatch) Fixture.observeHudSceneTexture();
        if (hudSceneDispatch && measureHudLayer) captureHudLayer();
        if (hudSceneDispatch && widenBedScissor) {
            widenBedScissor = false;
            Fixture.clipBedFrame(false);
        }
        return framebufferEnabled;
    }
}
class bdc {
    private final GameProfile a;

    bdc(UUID uuid) { a = new GameProfile(uuid); }
}
class bcy {
    final List<bdc> profiles = new ArrayList<>();
    boolean failRead;
    int rosterReads;

    Collection<bdc> d() {
        ++rosterReads;
        if (failRead) throw new IllegalStateException("fixture roster read");
        return profiles;
    }
}
class bfl {
    static class a { final c a = new c(); int b = 0x0207; float c; }
    static class b { final c a = new c(); int b, c, d, e; }
    static class c { boolean b; }
    static class d {
        final e b = new e();

        d(float red, float green, float blue, float alpha) {
            b.a = red;
            b.b = green;
            b.c = blue;
            b.d = alpha;
        }
    }
    static class e { float a = 1, b = 1, c = 1, d = 1; }
    static class i { final c a = new c(); }
    static class j { final c a = new c(); boolean b; int c; }
    static class r { final c a = new c(); int b; }
    static final a a = new a();
    static final c b = new c();
    static b e;
    static j f;
    static final i h = new i();
    // The clear-cache test enables this after preparing the fixture's back buffer.
    static d l;
    static int o;
    static final r[] p = {new r(), new r(), new r(), new r()};
    static final e t = new e();

    static void m(int mask) { GL11.glClear(mask); }
    static void b(float x, float y, float z) { GL11.glTranslatef(x, y, z); }
    static void b(float angle, float x, float y, float z) { GL11.glRotatef(angle, x, y, z); }
}
class avn {
    int submissions;
    int[] lastTagState = {};

    int a(String text) { return text.replaceAll("\u00a7.", "").length() * 6; }
    int a(String text, float x, float y, int argb, boolean shadow) {
        if (y != 0 || shadow || !Float.isFinite(x) || (argb >>> 24) == 0) {
            throw new IllegalArgumentException("legacy tag font parameters");
        }
        ++submissions;
        lastTagState = Fixture.playerTagHostState();
        return a(text);
    }
}
class biu {
    float e, f;
}
class bfk {
    float yaw, pitch;
    float cameraCacheYaw, cameraCachePitch;
    float cameraZ, unrelatedZ;
    float nativeCameraZ = -4;
    boolean module3ProbeCamera;
    int module3CameraCalls;
    boolean module3BobbingSeen;
    boolean module3CapturingCamera;
    boolean module3CameraThrows;
    float module3FixtureYaw;
    float module3Partial, module3Yaw, module3Pitch, module3Distance;
    float module3OuterYaw, module3OuterPitch, module3OuterDistance;
    int module3Pass;

    void a(int end, float partial, long time) {
        GL11.resetCameraTransforms();
        bfl.m(0x4100);
        bfl.b(0, 0, -2);
        unrelatedZ = GL11.translationZ();
        final boolean probe = module3ProbeCamera;
        module3ProbeCamera = false;
        try {
            a(partial, 0);
        } finally {
            module3ProbeCamera = probe;
        }
        module3OuterYaw = yaw;
        module3OuterPitch = pitch;
        module3OuterDistance = cameraZ;
        ave.S.aa.e = ave.S.ad.A + (ave.S.ad.y - ave.S.ad.A) * partial;
        ave.S.aa.f = ave.S.ad.B + (ave.S.ad.z - ave.S.ad.B) * partial;
        if (end != 0) bfl.m(0x100);
    }

    private void a(float partial, int pass) {
        if (module3ProbeCamera) {
            ++module3CameraCalls;
            module3BobbingSeen = ave.S.t.d;
            module3Partial = partial;
            module3Pass = pass;
            Fixture.beginModule3UnbobbedMatrices();
            module3CapturingCamera = true;
            try {
                f(partial);
                module3Yaw = yaw;
                module3Pitch = pitch;
                module3Distance = cameraZ;
                if (module3CameraThrows) throw new IllegalStateException("fixture camera setup failed");
            } finally {
                module3CapturingCamera = false;
                Fixture.endModule3UnbobbedMatrices();
            }
            return;
        }
        f(partial);
    }

    private void f(float partial) {
        final pk camera = ave.S.ad;
        final boolean debug = ave.S.t.aH;
        if (!debug) {
            bfl.b(0, 1, 0, 0);
            bfl.b(0, 0, 1, 0);
        }
        bfl.b(0, 0, nativeCameraZ);
        cameraZ = GL11.translationZ();
        if (!debug) {
            bfl.b(0, 0, 1, 0);
            bfl.b(0, 1, 0, 0);
            bfl.b(camera.B + (camera.z - camera.B) * partial, 1, 0, 0);
            pitch = GL11.rotationAngle();
            cameraCachePitch = ave.S.aa.f;
            bfl.b(camera.A + (camera.y - camera.A) * partial + 180, 0, 1, 0);
            yaw = GL11.rotationAngle() - 180;
            cameraCacheYaw = ave.S.aa.e;
        }
        if (module3CapturingCamera && module3FixtureYaw != 0) {
            bfl.b(module3FixtureYaw, 0, 1, 0);
        }
        bfl.b(0, -camera.aS(), 0);
    }
}
class bfr {
    double L = Double.longBitsToDouble(0x4010123456789abcL);
    double M = Double.longBitsToDouble(0xc024fedcba987654L);
}
class ave {
    static final ave S = new ave();
    final bda c = new bda();
    int d, e;
    int ap, ag;
    bdb f = new bdb();
    final bfr g = new bfr();
    bew h = new bew();
    pk i;
    avn k = new avn();
    avh t = new avh();
    avl Y = new avl();
    final avo q = new avo();
    bfw aF = new bfw();
    final avf u = new avf();
    final biu aa = new biu();
    final bfk renderer = new bfk();
    final bfk o = renderer;
    final bcy roster = new bcy();
    axu m;
    auh s;
    pk ad = new pk();

    bcy u() { return roster; }
}

class axo {
    final long[] words = new long[256];

    int c() { return 4; }
    long[] a() { return words; }
    int b() { return 4096; }
}
class dzj {
    final dwy[] entries = {
        new dwy(new djn("air")), new dwy(new djn("red_bed")),
        new dwy(new djn("white_wool")), new dwy(new djn("stone")), new dwy(new djn("obsidian"))
    };

    int b() { return entries.length; }
    Object a(int index) { return entries[index]; }
}
class dzl {
    static class c {
        final axo b;
        final dzj c = new dzj();

        c(axo storage) { b = storage; }
    }

    final c d;

    dzl(axo storage) { d = new c(storage); }
}
class dze {
    final short e;
    final dzl h;

    dze(BedFixture beds, axo storage) {
        h = new dzl(storage);
        int blocks = 0;
        for (int x = 1; x <= 2; x++) {
            for (int y = 0; y <= 8; y++) {
                final int id = beds.block(x, 64 + y, -8);
                final int value = id == 26 ? 1 : id == 35 ? 2 : id == 1 ? 3 : id == 49 ? 4 : 0;
                final int index = BedFixture.index(x, y, 8);
                h.d.b.words[index / 16] |= (long)value << ((index % 16) * 4);
                if (value != 0) ++blocks;
            }
        }
        e = (short)blocks;
    }

    dze(dzl storage) {
        h = storage;
        e = 1;
    }
}
class dyt {
    final dze[] m = new dze[24];
}
class dzd extends dyt {
    dzd() {}

    dzd(BedFixture bed, List<String> storageReads) {
        final axo storage = storageReads == null ? new axo() : tracedStorage(storageReads, "blocks", 4, true);
        m[8] = new dze(bed, storage);
    }

    dzd(List<String> storageReads) {
        m[0] = storageSection(storageReads, "air", "air", 4, true);
        m[1] = storageSection(storageReads, "zero", "red_wool", 0, true);
        m[2] = storageSection(storageReads, "absent", "red_wool", 4, false);
        m[3] = storageSection(storageReads, "wool", "red_wool", 4, true);
    }

    private static dze storageSection(List<String> reads, String tag, String block, int bits, boolean hasRaw) {
        final dzl container = new dzl(tracedStorage(reads, tag, bits, hasRaw));
        Arrays.fill(container.d.c.entries, new dwy(new djn(block)));
        return new dze(container);
    }

    private static axo tracedStorage(List<String> reads, String tag, int bits, boolean hasRaw) {
        return new axo() {
            @Override int c() { reads.add(tag + ".width"); return bits; }
            @Override long[] a() { reads.add(tag + ".raw"); return hasRaw ? super.a() : null; }
            @Override int b() { reads.add(tag + ".size"); return super.b(); }
        };
    }
}

class MutableBlockStorage extends dzd {
    final axo lower = new axo();
    boolean secondPaletteRead;

    MutableBlockStorage() {
        final axo upper = new axo();
        putBed(lower, 1, 15);
        putBed(upper, 2, 1);
        m[7] = new dze(new dzl(lower));
        m[8] = new dze(new dzl(upper));
    }

    private static void putBed(axo storage, int x, int y) {
        final int index = BedFixture.index(x, y, 8);
        storage.words[index / 16] |= 1L << ((index % 16) * 4);
    }

    void rejectUpperPalette(boolean mutate) {
        final dwy[] entries = m[8].h.d.c.entries;
        Arrays.fill(entries, new dwy(new djn("stone")));
        entries[0] = new dwy(new djn("stone") {
            @Override String v() {
                secondPaletteRead = true;
                if (mutate) Arrays.fill(lower.words, 0x1111111111111111L);
                return super.v();
            }
        });
    }
}

class bsu {
    float rate = 20.0f;
    int writes;
    void a(float value) { rate = Math.max(value, 1.0f); ++writes; }
}
class gga extends dgm {
    final bsu J = new bsu();
    final List<bum> entities = new ArrayList<>();
    boolean clipAtHalf;
    double visualClipOriginY = Double.NaN;
    TrajectoryScene trajectory;
    int trajectoryClips;
    BedFixture beds;
    int bedChunks;
    List<String> bedStorageReads;
    List<String> blockStorageReads;
    MutableBlockStorage mutableBlockStorage;
    int bedSolidReads, bedColorReads;
    int bedWoolStateReads, bedWoolDescriptionReads, bedStoneStateReads, bedEarlyStoneStateReads;
    int bedStoneDescriptionReads;
    boolean module39Site;

    Iterable<bum> d() {
        Fixture.detachPlayerTagHost(this);
        return entities;
    }
    bum a(int id) { return entities.stream().filter(entity -> entity.p == id).findFirst().orElse(null); }
    fax a(dfr query) {
        if (query.shape == dfr.a.a) {
            ++trajectoryClips;
            Fixture.observeWorldStateAtClip(false);
            final double fraction = FixtureRay.crossing(query.origin.d, query.end.d, 106);
            if (trajectory == null || !trajectory.clipsBlocks() || Double.isNaN(fraction)) return new fax(query.end);
            return new fax(new fbb(106, FixtureRay.interpolate(query.origin.e, query.end.e, fraction),
                                   FixtureRay.interpolate(query.origin.f, query.end.f, fraction)),
                           new ji(106, 65, 200), jn.WEST);
        }
        visualClipOriginY = query.origin.e;
        if (!clipAtHalf) return new fax(query.end);
        return new fax(new fbb((query.origin.d + query.end.d) / 2, (query.origin.e + query.end.e) / 2,
                               (query.origin.f + query.end.f) / 2));
    }

    int L_() { return -64; }
    dzd d(int x, int z) {
        ++bedChunks;
        if (x != 0 || z != -1) return null;
        if (mutableBlockStorage != null) return mutableBlockStorage;
        if (bedStorageReads != null) return new dzd(bedStorageReads);
        return beds != null && beds != BedFixture.EMPTY ? new dzd(beds, blockStorageReads) : null;
    }

    dwy a_(ji cell) {
        if (module39Site) return new dwy(new djn(BlockInFixture.stone(cell.x, cell.y, cell.z) ? "stone" : "air"));
        if (beds != null) {
            final int id = beds.block(cell.x, cell.y, cell.z);
            if (id == 1) {
                return new dwy(new djn("stone") {
                    int descriptionReads;

                    @Override String v() {
                        ++bedStoneDescriptionReads;
                        if (++descriptionReads == 1 && cell.y == 65) return null;
                        return super.v();
                    }
                    @Override dwy m() {
                        ++bedStoneStateReads;
                        if (descriptionReads != 2) ++bedEarlyStoneStateReads;
                        return new dwy(this) {
                            @Override boolean s() { ++bedSolidReads; return super.s(); }
                        };
                    }
                    @Override ete w() { ++bedColorReads; return super.w(); }
                });
            }
            if (id == 35) {
                return new dwy(new djn("fixture_glass") {
                    @Override dwy m() { ++bedWoolStateReads; return super.m(); }
                    @Override String v() {
                        ++bedWoolDescriptionReads;
                        return "block.minecraft.woblock.minecraft.ol_glass";
                    }
                });
            }
            if (id == 26 && beds == BedFixture.HIGH) {
                return new dwy(new djn(BedFixture.name(id)) {
                    @Override String v() { return "bed"; }
                });
            }
            return new dwy(new djn(BedFixture.name(id)));
        }
        return new dwy(new djn(trajectory == TrajectoryScene.MISS && cell.x == 103 ? "water" : "stone"));
    }
}
class dfr {
    enum a { a, OUTLINE, c }
    enum b { a }

    final fbb origin, end;
    final a shape;

    dfr(fbb origin, fbb end, a shape, b fluid, bum player) {
        if ((shape != a.a && shape != a.c) || fluid != b.a || player != flk.F.t) {
            throw new IllegalArgumentException("fixture world ray");
        }
        this.origin = origin;
        this.end = end;
        this.shape = shape;
    }
}
class faz {
    enum a { MISS, BLOCK, ENTITY }
    a d() { return a.MISS; }
    fbb g() { return null; }
}
class fay extends faz {
    final bum entity;
    final fbb point;

    fay() { this(null, null); }
    fay(bum entity, fbb point) { this.entity = entity; this.point = point; }
    bum a() { return entity; }
    @Override a d() { return a.ENTITY; }
    @Override fbb g() { return point; }
}
class fax extends faz {
    final fbb a;
    final ji cell;
    final jn face;

    fax(fbb point) { this(point, null, null); }
    fax(fbb point, ji cell, jn face) { a = point; this.cell = cell; this.face = face; }
    ji b() { return cell; }
    jn c() { return face; }
    faz.a d() { return cell == null ? faz.a.MISS : faz.a.BLOCK; }
    fbb g() { return a; }
}
enum jn { DOWN, UP, NORTH, SOUTH, WEST, EAST }
class ji {
    final int x, y, z;

    ji(int x, int y, int z) { this.x = x; this.y = y; this.z = z; }
    int u() { return x; }
    int v() { return y; }
    int w() { return z; }
}
class dwy {
    final djn block;

    dwy(djn block) { this.block = block; }
    djn b() { return block; }
    boolean s() { return block.name.equals("stone"); }
    @Override public String toString() { return "Block{minecraft:" + block.name + "}"; }
}
class djn {
    final String name;

    djn(String name) { this.name = name; }
    String v() { return "block.minecraft." + name; }
    dwy m() { return new dwy(this); }
    ete w() { return new ete(); }
}
class ete {
    final int ak;

    ete() { this(0x22ff44); }
    ete(int color) { ak = color; }
}
class bwj {
    float a, b, c; // Previous walk speed, walk speed and walk position.
}
class bvi extends bum {
    final bwj aT = new bwj();
    float aX, aY; // Current and previous body yaw.
    float aZ, ba; // Current and previous head yaw.
    float aQ, aR; // Previous and current attack animation.
    float health = 20;
    int healthReads;
    float maximumHealth = 20, absorption;
    int remainingUse;
    boolean blocking;
    cwq offhand;
    boolean aI;
    protected boolean be; // LivingEntity.dead.
    int aK, swingDuration = 6;
    int aN, cc, ce; // Hurt time, last attacker age and jump delay.
    bvi cb; // Last attacked target.

    private int F() { return swingDuration; }
    float eD() { ++healthReads; return health; }
    float eS() { return maximumHealth; }
    float fw() { return absorption; }
    float fp() { return 0.4f; }
    boolean b(jr effect) { return false; }
    int fC() { return remainingUse; }
    boolean fG() { return blocking; }
    cwq eZ() { return null; }
    cwq fa() {
        Fixture.recordPlayerTagRead(this, "offhand");
        return offhand;
    }
    boolean E(bum target) { return !target.invisible; }
}
class cks extends bvi {}
class coy extends bvi {
    cox g = new cox();
    float secondaryCooldown = 1;
    float ch, ci;
    boolean belowName;
    @Override cwq eZ() { return g.slots[g.j]; }
    fcg gy() { return new fcg(belowName); }
    float H(float partial) {
        if (partial != 0) throw new IllegalArgumentException("secondary cooldown tick");
        return secondaryCooldown;
    }
}
class gku extends coy {}
class gkx extends gku {}
class cox {
    final cwq[] slots = new cwq[36];
    final cwq[] armor = new cwq[4];
    boolean failLastSlot;
    int j;
    int selectedStackReads;

    cwq a(int slot) {
        Fixture.recordInventorySlotRead(this, slot);
        if (slot == j) {
            selectedStackReads++;
            Fixture.recordPlayerTagRead(this, "main hand");
        }
        if (slot == 8 && failLastSlot) throw new IllegalStateException("fixture inventory read");
        return slots[slot];
    }
    cwq g(int index) {
        Fixture.recordPlayerTagRead(this, "armor");
        return armor[index];
    }
}
class cwq {
    final cwm item;
    final cyp contents;
    int n = 1;
    float selectionSpeed = 1;
    int selectionSharpness, selectionEfficiency;
    int armorProtection, armorUnbreaking;
    Integer armorDye;

    cwq(FixtureItem kind) {
        switch (kind) {
            case STEW: item = new cwm(880); break;
            case NON_SPLASH: item = new cwm(900); break;
            case SNOWBALL: item = new cwm(945); break;
            case BOW: item = new cva(); break;
            case SWORD: item = new cye(); break;
            case AXE: item = new cus(); break;
            case DIAMOND: item = new cwm(836); break;
            case EMERALD: item = new cwm(837); break;
            case AIR: item = new cyb(0); break;
            default: item = new cyb(900); break;
        }
        contents = new cyp(kind.effect());
    }

    cwq(FixtureItem kind, cwm item) {
        this.item = item;
        contents = new cyp(kind.effect());
    }

    boolean f() { return n <= 0 || item.id == 0; }
    cwm h() { return item; }
    int k() { return 64; }
    float a(dwy state) {
        if (!state.block.name.equals("stone")) throw new IllegalArgumentException("fixture mining state");
        return selectionSpeed;
    }
    Object a(ku key) { return key == kv.Q ? contents : null; }
}
class cwm {
    final int id;
    final kr selectionComponents = new kr();

    cwm(int id) { this.id = id; }
    static int a(cwm item) { return item.registryId(); }
    int registryId() { return id; }
    kr g() { return selectionComponents; }
}
class cyb extends cxk {
    cyb(int id) { super(id); }
}
class cye extends cwm {
    cye() { this(0); }
    cye(int id) { super(id); }
}
class cus extends cwm { cus() { super(0); } }
class cvj extends cwm { cvj() { super(852); } }
class cxt extends cwm { cxt() { super(858); } }
class cwg extends cwm { cwg() { super(853); } }
class cxh extends cwm {
    cxh(float speed) {
        super(852);
        selectionComponents.tool = new czs(Arrays.asList(null, new czs.a(Optional.empty()),
                                                         new czs.a(Optional.of(speed)), new czs.a(Optional.of(12f))));
    }
}
class cyj extends cwm {
    cyj() { this(0); }
    cyj(int id) { super(id); }
}
class cxc extends cwm {
    cxc() { this(0); }
    cxc(int id) { super(id); }
}
class ku {}
class kv {
    static final ku Q = new ku();
    static final ku B = new ku();
    static final ku D = new ku();
    static final ku w = new ku();
    static final ku o = new ku();
    static final ku E = new ku();
}
class cyp {
    final List<btr> effects;

    cyp(String key) { effects = List.of(new btr("fixture.invisibility"), new btr(key)); }
    Iterable<btr> a() {
        Fixture.recordSplashEffectsRead();
        return effects;
    }
    int b() { return 0x1010f0; }
}
class czs {
    static class a {
        final Optional<Float> d;
        a(Optional<Float> speed) { d = speed; }
    }
    final List<a> c;
    czs(List<a> rules) { c = rules; }
}
enum buu { MAIN_HAND, OFF_HAND, FEET, LEGS, CHEST, HEAD, BODY }
class dev {
    final buu c;
    dev(buu slot) { c = slot; }
}
class btr {
    final String key;

    btr(String key) { this.key = key; }
    String i() { return key; }
}
class fbb {
    final double d, e, f;

    fbb(double x, double y, double z) {
        d = x;
        e = y;
        f = z;
    }

    double f(fbb other) {
        final double x = other.d - d, y = other.e - e, z = other.f - f;
        return Math.sqrt(x * x + y * y + z * z);
    }
}
class bup { float b = 1.8f; }
class bum {
    int p;
    int af;
    bum r;
    fbb t = new fbb(0, 0, 0);
    fbb az = new fbb(0, 0, 0);
    faw aC;
    bup bb = new bup();
    double K, L, M; // Last tick position.
    float aA, N;   // Current and previous body yaw.
    float aB, O;   // Current and previous pitch.
    float eyeHeight = 1.62f;
    boolean aD;   // On ground.
    boolean P;    // Horizontal collision.
    boolean removed;
    boolean bucketBurning;
    boolean passenger;
    boolean crouching;
    boolean selectionSneak;
    boolean invisible;
    private final UUID uuid = UUID.randomUUID();
    fcb radarTeam;
    String radarName = "Fixture";
    int radarNameReads;
    wp radarDisplayName = new wp(radarName, null, List.of());
    fbb secondaryLook = new fbb(1, 0, 0);
    fbb secondaryEye;
    faz secondaryRay;
    boolean module39Probe;
    ReachHitRay reachRay;
    boolean sprinting;
    int sprintReads, sprintWrites;
    boolean sprintKeyAtWrite;

    boolean dQ() { return removed; }
    boolean bZ() { return passenger; }
    boolean bY() { return bucketBurning; }
    boolean ci() {
        Fixture.recordPlayerTagRead(this, "sneaking");
        return crouching;
    }
    boolean cj() { ++sprintReads; return sprinting; }
    void h(boolean enabled) {
        ++sprintWrites;
        sprinting = enabled;
        final fli[] keys = flk.F.n != null ? flk.F.n.V : null;
        sprintKeyAtWrite = keys != null && keys.length > 8 && keys[8] != null && keys[8].p;
    }
    boolean cd() { return selectionSneak; }
    float dr() { return bb.b; }
    fcb cr() { return radarTeam; }
    String cI() { ++radarNameReads; return radarName; }
    wp p_() { return radarDisplayName; }
    boolean d(coy player) { return invisible || player != flk.F.t; }
    boolean cp() { return invisible; }
    UUID cG() { return uuid; }
    float cS() { return eyeHeight; }

    fbb g(float partial) {
        if (reachRay != null) ReachHitRay.requirePartial(partial);
        else if (partial != 1) throw new IllegalArgumentException("secondary look tick");
        return secondaryLook;
    }
    fbb m(float partial) {
        if (reachRay != null) ReachHitRay.requirePartial(partial);
        else if (partial != 1) throw new IllegalArgumentException("secondary eye tick");
        return secondaryEye == null ? new fbb(t.d, t.e + cS(), t.f) : secondaryEye;
    }
    faz a(double range, float partial, boolean fluid) {
        if (reachRay != null) {
            if (fluid) throw new IllegalArgumentException("reach pick fluid mode");
            final double hitX = reachRay.pickX(t.d, range, partial);
            final fbb point = new fbb(hitX, t.e + cS(), t.f);
            return reachRay.blocked ? new fax(point, new ji((int) hitX, (int) point.e, (int) point.f), jn.WEST)
                                    : new fax(point);
        }
        if (range != 4.5 || (!module39Probe && partial != 1) || fluid) throw new IllegalArgumentException("fixture world ray");
        return secondaryRay;
    }
    void b(double x, double y) {
        aA += (float) (x * 0.15);
        aB += (float) (y * 0.15);
    }
}
enum fbx {
    a, b, belowName;
    static fbx c = belowName;
}
class fby {}
class fcg {
    final boolean belowName;
    fcg(boolean belowName) { this.belowName = belowName; }
    fby a(fbx slot) { return slot == fbx.belowName && belowName ? new fby() : null; }
}
class fcb {
    final wp g;

    fcb(String prefix) { g = new wp(prefix, null, List.of()); }
}
class wp {
    final String text;
    final xm style;
    final List<wp> siblings;

    wp(String text, xo color, List<wp> siblings) {
        this.text = text;
        style = new xm(color);
        this.siblings = siblings;
    }

    String getString() { return text; }
    xm a() { return style; }
    List<wp> c() { return siblings; }
}
class xm {
    final xo color;

    xm(xo color) { this.color = color; }
    xo a() { return color; }
}
class xo {
    final int rgb;

    xo(int rgb) { this.rgb = rgb; }
    int a() { return rgb; }
}
class cpl extends bum {}
class faw extends FixtureBounds {
    faw(double x, double y, double z) { super(x, y, z); }
    faw(double a, double b, double c, double d, double e, double f) { super(a, b, c, d, e, f); }

    faw c(double x, double y, double z) { return new faw(a - x, b - y, c - z, d + x, e + y, f + z); }

    Optional<fbb> b(fbb from, fbb end) {
        final double fraction = entry(from.d, from.e, from.f, end.d, end.e, end.f);
        return Double.isNaN(fraction) ? Optional.empty()
            : Optional.of(new fbb(a, FixtureRay.interpolate(from.e, end.e, fraction),
                                   FixtureRay.interpolate(from.f, end.f, fraction)));
    }

    boolean d(fbb point) { return point.d >= a && point.d < d && point.e >= b && point.e < e && point.f >= c && point.f < f; }
}
class fum {
    wp title;
    wp n() { return title; }
}
class fti extends fum {}
class ftz extends fti {}
class fln {
    Object k = Double.valueOf(0.5);
    int reads;
    Object c() { return k; }
    Object k() { ++reads; return k; }
}
class flo {
    final fln ck = new fln();
    final fln ao = new fln();
    final fln viewBobbing = new fln();
    fli[] V;
    fkt cameraMode = fkt.FIRST_PERSON;

    fkt aE() { return cameraMode; }
    fln ae() { return viewBobbing; }
}
enum fkt { FIRST_PERSON, THIRD_PERSON_BACK, THIRD_PERSON_FRONT }
class fks {
    float r, s;
}
class glq {
    final fks K = new fks();
}
class fod {}
class gsd {}
class fla {
    static class b {
        float d = 0.5f;
        float i = 50.0f;
    }
}
class fef {
    int h;
    int i;
}
class avf {
    int released;
    int grabbed;

    void a() { ++grabbed; }
    void b() { ++released; }
}
class fll {
    int released;
    int grabbed;

    void i() { ++grabbed; }
    void j() { ++released; }
}
class foe {
    int am;
}
class ggm {
    private final GameProfile a;

    ggm(UUID uuid) { a = new GameProfile(uuid); }
}
class ggb {
    final List<ggm> profiles = new ArrayList<>();
    boolean failRead;
    int rosterReads;

    Collection<ggm> m() {
        ++rosterReads;
        if (failRead) throw new IllegalStateException("fixture roster read");
        return profiles;
    }
}
class fey {
    int s, t, u, v;
    int o() { return u; }
    int p() { return v; }
}

class flk {
    static final flk F = new flk();
    final fey S = new fey();
    gga s = new gga();
    gkx t = new gkx();
    flo n = new flo();
    final ggk r = new ggk();
    final glq j = new glq();
    final gsd V = new gsd();
    fod h = new fod();
    fla.b T = new fla.b();
    final fll o = new fll();
    final foe m = new foe();
    final ggb roster = new ggb();
    int aV, x;
    fef aq = new fef();
    fum z;
    bum v;
    faz w;
    bum u = new bum();

    ggb L() { return roster; }
}

public final class Fixture {
    private static final int TRAJECTORY_FIREBALL_ID = 43;

    private record PlayerTagReads(Object player, Object inventory, List<String> events) {}
    private static PlayerTagReads playerTagReads;
    private static Object playerTagWorldToDetach;
    private static Runnable restorePlayerTagHost;
    private static Object inventorySlotReadTarget;
    private static final List<Integer> inventorySlotReads = new ArrayList<>();

    static void recordPlayerTagRead(Object source, String event) {
        final PlayerTagReads reads = playerTagReads;
        if (reads != null && (source == reads.player() || source == reads.inventory())) {
            reads.events().add(event);
        }
    }

    static void detachPlayerTagHost(Object world) {
        if (world != playerTagWorldToDetach) return;
        playerTagWorldToDetach = null;
        if (world instanceof adm) {
            final bew player = ave.S.h;
            final pk camera = ave.S.ad;
            ave.S.h = null;
            ave.S.ad = null;
            restorePlayerTagHost = () -> {
                ave.S.h = player;
                ave.S.ad = camera;
            };
        } else {
            final gkx player = flk.F.t;
            final bum camera = flk.F.u;
            flk.F.t = null;
            flk.F.u = null;
            restorePlayerTagHost = () -> {
                flk.F.t = player;
                flk.F.u = camera;
            };
        }
    }

    static void recordInventorySlotRead(Object source, int slot) {
        if (source == inventorySlotReadTarget) inventorySlotReads.add(slot);
    }

    private static int splashEffectsReads;
    private static boolean failSplashEffectsRead;

    static void recordSplashEffectsRead() {
        ++splashEffectsReads;
        if (failSplashEffectsRead) {
            failSplashEffectsRead = false;
            throw new IllegalStateException("fixture splash effects read");
        }
    }
    private static final ByteBuffer peer = ByteBuffer.allocateDirect(8).order(ByteOrder.nativeOrder());
    private static final float[] identity = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };
    private static final float[] perspective = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, -1.002f, -1,
        0, 0, -0.2f, 0
    };
    private static final float[] nonfiniteBedProjection = {
        0, 0, 0, 1e-30f,
        0, 0, 0, 0,
        0, 0, 0, 0,
        1e10f, 0, 0, 0
    };
    private static avh oldLegacy;
    private static pk oldViewCamera;
    private static flo oldModern;
    private static AutoTotemFixture offhandTotem;
    private static RefillInventoryFixture refillInventory;
    private static ContainerTransferFixture transferInventory;
    private static ReachHitScene reachHit;
    private static fbb module38Motion;
    private static boolean module3ProjectionUnchanged;
    private static native long startGraphics(int mode, boolean core42, boolean compatibilityProfile);
    private static native void configureTimingSurface(int width, int height, boolean fullScene);
    private static native boolean prepareTimingQueries(int frames);
    private static native void stampTimingQuery();
    private static native long[] readTimingQueries();
    private static native void timingMotion(int count);
    private static native boolean timingWait(long nanos);
    private static native void finishTimingBatch();
    private static native String timingGraphicsInfo();
    private static native int graphicsError(boolean seed);
    private static native void setHudViewport(int width, int height);
    private static native void expectHudSwapViewport(int width, int height);
    private static native int[] beginHudWindowProbe();
    private static native void seedHudWindowProbe();
    private static native boolean beginHudWindowSceneProbe();
    private static native int[] hudWindowSwapStencil();
    private static native double[] hudWindowSwapState();
    private static native void endHudWindowProbe();
    private static native boolean prepareGraphics(boolean unread, boolean openPanel, boolean grayScreenBackground,
                                               boolean maskGreen);
    private static native boolean probeHudDrawBuffers(boolean seed);
    private static native void seedClearValues(double depth);
    private static native double[] clearValues();
    private static native int graphicsPixels();
    private static native int hudBackgroundRun();
    private static native int noticePixels();
    private static native int[] noticeIconPixels();
    private static native int modulePixels(boolean left);
    private static native int[] hudListCoverage();
    private static native int hudRightmost();
    private static native int[] hudGreenBounds();
    private static native int[] hudGreenRuns();
    private static native int headerPixels(boolean fps);
    private static native int unreadPixels();
    private static native int inventorySpan();
    private static native void enableInventoryPixels();
    private static native int[] inventoryPixels();
    private static native int[] radarPixels();
    private static native void clipRadarFrame();
    private static native int panelCountPixels();
    private static native int[] panelBadgePixels(int left, int top, int width, int height);
    private static native int[] panelHistoryPixels();
    private static native int panelHistoryRedIntensity();
    private static native int[] panelHistoryScissorPixels();
    private static native int[] panelHistoryScissorState();
    private static native int[] panelChromePixels();
    private static native int createSceneTexture(boolean cube, boolean translucent);
    private static native boolean sceneTextureObject(int texture);
    private static native int scenePixels();
    private static native int[] sceneMaskedAlpha();
    private static native boolean hudAlphaMaxBlendEquations(boolean seed);
    private static native int[] hudProgressAlpha(int right, int bottom);
    private static native void stopGraphics();
    private static native int loadClient(String path);
    private static native int[] bootstrapStatus();
    private static native int[] nioBinding();
    private static native String nioError();
    private static native int setNioDelay(int mode, int millis);
    private static native int setNioThreadDescription(String name);
    private static native int retryBootstrap();
    private static native int releaseClientHandle();
    private static native int startClient(int version, boolean enabled);
    private static native int startClientDetached(int version);
    private static native int setClientBrightness(boolean enabled);
    private static native int setClientHud(boolean enabled);
    private static native int setHudTheme(int preset);
    private static native int setHudHeader(int flags);
    private static native int setHudUnread(int count, boolean available, boolean open, float panelScale, int iconRgb,
                                           float leftOffset);
    private static native int setHudPanelSettings(int flags);
    private static native int setHudPanelCount(int preset, int count, int anchor, boolean available);
    private static native int setHudPanelBorder(int state);
    private static native int setHudPanelInbox(int ready, boolean listAvailable);
    private static native int enqueueHudPanelSlot(byte[] slot);
    private static native int setHudPanelOutbound(int enabled);
    private static native int setHudPanelInputBytes(int enabled);
    private static native String readHudPanelOutboundSlot(int capacity, boolean destination, boolean required);
    private static native int postHudPanelRecord(int id, int kind, int preset);
    private static native int clearHudPanelRecords();
    private static native int dismissHudPanel();
    private static native int scrollHudPanel(int delta);
    private static native int setHudPanelTextScale(float scale);
    private static native int setHudPanelHotkey(int key);
    private static native boolean preparePanelWindow();
    private static native boolean focusPanelWindow(boolean primary);
    private static native boolean panelWindowHooked();
    private static native int sendPanelWindowMessage(int message, int value, boolean repeated);
    private static native int editHudPanel(int key, boolean shift, boolean control);
    private static native int insertHudPanel(String text, boolean paste);
    private static native String readHudPanelText(boolean submission, int capacity, boolean cut, boolean hexadecimal);
    private static native int setHudInventoryHint(int preset, int hotbarFirst, int hotbarSecond,
                                                   int inventoryFirst, int inventorySecond);
    private static native int watchHudInventory(int preset);
    private static native int setHudRadar(int preset, int entityMode, boolean fireballs, float scale, int radius);
    private static native int setHudRadarPolicy(int flags, int entityId);
    private static native int setHudRadarRoster(int flags);
    private static native int setHudRadarRosterName(String name, boolean member);
    private static native int setHudPlayerExclusions(int flags);
    private static native int setFireballWarning(int mode, boolean label, boolean enabled, float scale, float distance,
                                                  boolean emptyCaption);
    private static native int setBedLabels(int mode, int padding);
    private static native int[] bedLabelPixels();
    private static native int bedPixel(int x, int y);
    static native void clipBedFrame(boolean narrow);
    private static native int setDroppedItems(int enabled, int boxMode, int range, boolean allowAxe,
                                               int effectMode, float strength, int categories);
    private static native int setBlockHighlights(int enabled, int boxMode, int chunkSpan, int effectMode,
                                                 float strength, boolean validate);
    private static native int[] droppedItemPixels();
    private static native void seedDroppedItemDepth(boolean tailClear, double terminalClear);
    private static native void enableDroppedItemDepthWrite();
    private static native void seedDroppedItemAlpha(boolean enabled);
    private static native boolean worldViewportProbe(boolean seed);
    private static native int beginWorldFramebufferProbe(boolean depthWrite, int stencilFunction);
    private static native int[] endWorldFramebufferProbe(boolean cullCached);
    private static native void seedWorldGlyphState(boolean winding);
    private static native void seedWorldRasterizerDiscard();
    private static native int beginWorldComputeQuery();
    private static native int endWorldComputeQuery(int query);
    private static native int beginPrimitiveQuery();
    private static native int endPrimitiveQuery(int query);
    private enum AlphaSampleExit { INHERITED, HUD_GLYPHS, WORLD_PLAYERS }
    private static native int hudAlphaSamples(int query, int exitMode);
    private static native int hudGlyphSamples(int query, boolean clip);
    private static native int worldGlyphDepthSamples(int query);
    private enum ScratchTextureExit { CLEARED, EITHER }
    private static native boolean worldGlyphTextureProbe(boolean begin, int exit);
    private static native boolean hudGlyphStorageProbe(boolean begin);
    private static native int[] fireballWarningPixels();
    private static native int setWarningList(int id, boolean catalog);
    private static native int[] fireballWarningListPixels();
    private static native int setTrajectory(int flags);
    private static native int setTrajectoryPalette(int preset);
    private static native int setAssociatedMarker(int mode);
    private static native int setTrackedAssociation(int mode);
    private static native int setTrackedActivity(long millis);
    private static native int setTrackedTurn(int mode);
    private static native int setViewOverride(int key, boolean clamp);
    private static native int setViewDistance(boolean enabled, float multiplier, boolean wheel, boolean bypass);
    private static native int setSecondaryAssociation(int cooldown, boolean waitForDescent);
    private static native int setSecondaryWindowActions(int enabled);
    private static native void resetSecondaryWindowEvents(int delay);
    private static native long[] secondaryWindowEvents(boolean pump);
    private static native int setModule1(int flags, int mode, int delayMillis, int durationMillis);
    private static native int setModule7(int flags, int mode, int rightMode, float rate);
    private static native boolean module7PhysicalMouse(boolean down);
    private static native int[] module7MouseMessages();
    private static native int setModule34(int flags, int delay, float rate);
    private static native boolean module34PhysicalMouse(boolean down);
    private static native int setModule33Refill(int flags, int trigger, int mode, int speed, String effect);
    private static native int setModule15Transfer(int flags, int speed, int blockLimit, int otherLimit,
                                                   String titleA, String titleB);
    private static native int[] module33WindowInputs(boolean reset);
    private static native int setModule36(int flags, float range, int intervalTicks, int activationKey);
    private static native int setModule37(int flags, int key, int interval, float factor);
    private static native int setModule44(int flags, int hurtThreshold);
    private static native boolean module1WindowKey(boolean down);
    private static native int[] module1WindowKeys();
    private static native int setModule35(int enabled);
    private static native int setBlockingAxe(int flags);
    private static native int setBlockingAxeBuckets(int flags, float setting);
    private static native int setBlockingAxeSelection(int flags, int miningTicks);
    private static native int setBlockingAxeHold(int enabled, int durationMs);
    private static native int setMushroomStew(int flags, int mode, int key, int healthThreshold, int delayTicks);
    private static native int setModule26(int flags, int health, String effect);
    private static native int setOffhandTotem(int flags, int healthThreshold, int delayMillis);
    private static native int pumpFixtureRightButton();
    private static native int[] bucketMouseCounts();
    private static native int setModule39(int key, int postUseDelay);
    private static native int setPlayerSkeleton(int effect, int distance, boolean showInvisible,
                                                 boolean gpuOverridesOnly);
    private static native int setPlayerSkeletonV2(int effect, int distance, boolean showInvisible,
                                                   boolean fixedGpuRgb);
    private static native int setPlayerBoxes(int mode, int effect, boolean showInvisible, boolean fixedRgb);
    private static native int setPlayerModel(int mode, int distance, boolean showInvisible, boolean fixedRgb,
                                             float effectStrength);
    private static native int setPlayerTags(int flags, int range);
    private static native int setPlayerTagEquipment(int flags);
    private static native int setPlayerTagEquipmentV2(int flags);
    private static native int setPlayerScreenEquipment(int flags, int distance);
    private static native int setPlayerScreenOverlay(int flags, int distance, float rounding);
    private static native int setPlayerScreenOverlayV2(int flags, int distance, int mode, float rounding,
                                                       float outline, float red, float green, float blue);
    private static native int setPositionTrail(int mode, int key, int limit, int effect, boolean show, boolean blue,
                                                boolean excludeListed);
    private static native int setPositionTrailPolicy(int flags, int delayMillis);
    private static native int setPositionTrailTestActive(boolean active);
    private static native int testBlockInReasonOne();
    private static native int setBacktrack(int flags, int holdMillis, float minimum, float maximum);
    private static native int setLagRange(int flags, int delayMillis);
    private static native int[] queryNativeDelays(boolean invalidOutput);
    private static native boolean supportsCompute();
    private static native String graphicsVersion();
    private static native int setReachRange(boolean enabled, float minimum, float maximum);
    private static native float getReachRange();
    private static native int setReachHistory(int length, int effect, boolean blue);
    private static native int setReachHit(int flags, int comboLimit, float boundsExpansion);
    private static native int setFastBreak(int flags, int delay, float multiplier);
    private static native int setFastPlace(int flags, int delay);
    private static native int setModule28(int flags);
    private static native int setModule38(int flags, int mode, float percent);
    private static native int setModule13(int flags, int mode, int delay, float distance);
    private static native int setModule3(int mode, int distance, int flags);
    private static native int[] module3Pixels();
    private static native int[] module3Color(int x, int y);
    private static native void prepareModule3LineState(boolean legacy);
    private static native boolean module3LineStateRestored(boolean legacy);
    private static native boolean exchangeLineSmoothing(int enabled);
    static native void beginModule3UnbobbedMatrices();
    static native void endModule3UnbobbedMatrices();
    private static native int setModule14(int flags);
    private static native float[] module14GlState();
    private static native long[] windowBindingMessages();
    private static native boolean viewKey(boolean down);
    private static native boolean viewMotion(int x, int y);
    private static native int associatedCyanPixels();
    private static native int associatedBottom();
    private static native boolean focusTrajectoryWindow();
    private static native int trajectoryForeground();
    private static native int[] trajectoryPixels();
    private static native int trajectoryPixelsOutsideViewport();
    private static native int[] playerTagPixels();
    private static native boolean immediateTagDrawState(boolean seed, int face, int winding,
                                                        int rgbEquation, int alphaEquation);
    static native int[] playerTagHostState();
    private static native int exchangeWorldDepthFlags(int flags);
    private static native int[] exchangeWorldRasterState(int test, int function, int write, int cull);
    private static native int[] exchangeWorldBlendState(int enabled, int srcRgb, int dstRgb, int srcAlpha, int dstAlpha);
    private static native int[] exchangeHudAlphaState(int enabled, int function, int referenceBits);
    private static native int exchangeLegacyWorldLighting(int requested);
    private static native int[] beginWorldTextureProbe(boolean legacy);
    private static native int[] readWorldTextureProbe();
    private static native void endWorldTextureProbe();
    private static native void captureSwapBlend(boolean inspectWorldEquipment);
    private static native int[] worldEquipmentBeforeSwap();

    private static final int[] worldDepthAtClip = new int[3];
    private static boolean observeWorldDepth;
    private static int[] pendingWorldTextureCache;
    private static int[] worldTexturesAtClip;
    private static int worldTextureClips;

    static void observeWorldStateAtClip(boolean legacy) {
        if (observeWorldDepth) {
            ++worldDepthAtClip[0];
            worldDepthAtClip[1] = exchangeWorldDepthFlags(-1);
        }
        if (pendingWorldTextureCache != null && worldTextureClips++ == 0) {
            worldTexturesAtClip = readWorldTextureProbe();
            setWorldTextureCache(legacy, pendingWorldTextureCache);
        }
    }
    private static native int equipmentWhitePixels();
    private static native int equipmentChainPixels();
    private static native int[] equipmentColorPixels();
    private static native int captureScreenEquipmentBeforeSwap(boolean compareAlways);
    private static native int[] screenEquipmentPixels();
    private static native boolean screenBlendEquations(boolean seed);
    private static native boolean hudAlphaReverseBlendEquations(boolean seed);
    private static native boolean warningBlendEquations(boolean seed);
    private static native int[] hudSceneLayer();
    private static native int liveHudSceneLayerObjects(int framebuffer, int texture);
    private static native int[] screenHealthPixels();
    private static native int[] screenBoxPixels(int sampleX, int sampleY);
    private static native boolean saveScreenEquipmentReference(int slot);
    private static native int[] screenEquipmentBedOverlap();
    private static native void seedTrajectoryDepth();
    private static native void seedTrajectoryDepthNever();
    private static native void seedTrajectoryCullAll();
    private static native void seedPolygonOffset(boolean strictDepth);
    private static native int trajectoryDepthPixels();
    private static native int setHudList(int preset);
    private static native int setHudListCount(int count);
    private static native int setHudListLive(int preset);
    private static native int setHudListDetails(int moduleId, int flags, String key, String suffix);
    private static native int setHudModuleKey(int moduleId, int virtualKey);
    private static native int setMisplace(int flags, float minimum, float maximum);
    private static native int postNotice(boolean valid);
    private static native int setHudStatus(int state);
    private static native int postModuleChange(boolean valid);
    private static native int postModuleChangeDir(boolean enabled);
    private static native int[] selfStatus();
    private static native String selfStatusMessage();
    private static native int debugCommand(String command);
    private static native int stopClient();

    public static double gamma(boolean legacy) {
        if (legacy) return ave.S.t == null ? Double.NaN : ave.S.t.aJ;
        final Object value = flk.F.n == null ? null : flk.F.n.ck.k;
        return value instanceof Double ? ((Double) value).doubleValue() : Double.NaN;
    }

    private static double oldGamma(boolean legacy) {
        return legacy ? oldLegacy.aJ : ((Double) oldModern.ck.k).doubleValue();
    }

    private enum RadarEntity { PLAYER, LIVING, FIREBALL, DEAD_PLAYER, ZERO_HEALTH, NEGATIVE_HEALTH, ARMOR_STAND }

    private static void radarPosition(Object entity, double x, double y, double z,
                                      double lastX, double lastY, double lastZ) {
        if (entity instanceof pk) {
            final pk old = (pk) entity;
            old.s = x;
            old.t = y;
            old.u = z;
            old.P = lastX;
            old.Q = lastY;
            old.R = lastZ;
        } else {
            final bum modern = (bum) entity;
            modern.t = new fbb(x, y, z);
            modern.K = lastX;
            modern.L = lastY;
            modern.M = lastZ;
        }
    }

    private static final class ReachHitScene {
        private static final double X = 105, Y = 64, Z = 200;
        final ReachHitRay ray = new ReachHitRay();
        final boolean legacy;
        final Object entity;
        final Object previousHit;

        ReachHitScene(boolean legacy, int id) {
            this.legacy = legacy;
            radarScene(legacy, "empty");
            final Object local = legacy ? ave.S.h : flk.F.t;
            radarPosition(local, 100, Y, Z, 100, Y, Z);
            radarView(legacy, -90, -90, ReachHitRay.PARTIAL, false);
            radarEntity(legacy, RadarEntity.PLAYER, X, Y, Z, X, Y, Z + 2);
            if (legacy) {
                ave.S.h.reachRay = ray;
                ave.S.h.secondaryLook = new aui(1, 0, 0);
                ave.S.h.f = new aug(99.5, Y, Z - 0.5, 100.5, Y + 1.8, Z + 0.5);
                entity = ave.S.f.f.get(0);
                ((pk) entity).c = id;
                ave.S.f.f.add(ave.S.h);
                previousHit = auh.block(new aui(109, Y + 1.62, Z), new cj(109, 65, 200));
            } else {
                flk.F.t.reachRay = ray;
                flk.F.t.secondaryLook = new fbb(1, 0, 0);
                flk.F.t.aC = new faw(99.5, Y, Z - 0.5, 100.5, Y + 1.8, Z + 0.5);
                entity = flk.F.s.entities.get(0);
                ((bum) entity).p = id;
                flk.F.s.entities.add(flk.F.t);
                previousHit = new fax(new fbb(109, Y + 1.62, Z), new ji(109, 65, 200), jn.WEST);
            }
            place(Z, 0);
            sprint(false);
            restoreHit();
        }

        void place(double z, int hurt) {
            // The previous position misses the ray even when the current box crosses it.
            radarPosition(entity, X, Y, z, X, Y, z + 2);
            if (legacy) {
                final pr target = (pr) entity;
                target.au = hurt;
                target.f = new aug(X - 0.5, Y, z - 0.5, X + 0.5, Y + 1.8, z + 0.5);
            } else {
                final bvi target = (bvi) entity;
                target.aN = hurt;
                target.aC = new faw(X - 0.5, Y, z - 0.5, X + 0.5, Y + 1.8, z + 0.5);
            }
        }

        void sprint(boolean enabled) {
            if (legacy) ave.S.h.sprinting = enabled;
            else flk.F.t.sprinting = enabled;
        }

        void restoreHit() {
            if (legacy) {
                ave.S.s = (auh) previousHit;
                ave.S.i = ave.S.h;
            } else {
                flk.F.w = (faz) previousHit;
                flk.F.v = flk.F.t;
            }
        }

        String result() {
            if (legacy) {
                final auh hit = ave.S.s;
                if (hit == previousHit && ave.S.i == ave.S.h) return "previous";
                if (hit == null || hit.d != entity || ave.S.i != entity || hit.c == null) return "invalid";
                return "entity " + hit.c.a + " " + hit.c.b + " " + hit.c.c;
            }
            final faz hit = flk.F.w;
            if (hit == previousHit && flk.F.v == flk.F.t) return "previous";
            if (!(hit instanceof fay result) || result.entity != entity || flk.F.v != entity || result.point == null) {
                return "invalid";
            }
            return "entity " + result.point.d + " " + result.point.e + " " + result.point.f;
        }
    }

    private static void visualScene(boolean legacy, double origin) {
        radarScene(legacy, "empty");
        if (legacy) {
            ave.S.ad = new pk();
            ave.S.ad.y = ave.S.ad.A = 180;
            radarPosition(ave.S.ad, origin, 0, origin, origin, 0, origin);
            radarPosition(ave.S.h, origin - 1.0, 0, origin - 2.8, origin - 1.0, 0, origin - 2.8);
            ave.S.f.f.add(ave.S.h);
        } else {
            flk.F.u = new bum();
            flk.F.u.aA = flk.F.u.N = 180;
            flk.F.u.eyeHeight = flk.F.j.K.r = flk.F.j.K.s = 1.62f;
            radarPosition(flk.F.u, origin, 0, origin, origin, 0, origin);
            radarPosition(flk.F.t, origin - 1.0, 0, origin - 2.8, origin - 1.0, 0, origin - 2.8);
            flk.F.s.entities.add(flk.F.t);
        }
    }

    private static void playerSkeletonScene(boolean legacy, double origin) {
        visualScene(legacy, origin);
        radarEntity(legacy, RadarEntity.PLAYER, origin, 0, origin - 2.8, origin, 0, origin - 2.8);
        playerSkeletonPose(legacy, false);
    }

    private static void module3Scene(boolean legacy) {
        visualScene(legacy, 0);
        radarPosition(legacy ? ave.S.h : flk.F.t, 0, 0, 0, 0, 0, 0);
        if (legacy) {
            ave.S.h.y = ave.S.h.A = 180;
            ave.S.t.d = false;
            ave.S.o.module3ProbeCamera = false;
            ave.S.o.nativeCameraZ = -0.15f;
            ave.S.o.module3FixtureYaw = 0;
        } else {
            flk.F.t.aA = flk.F.t.N = 180;
            flk.F.n.viewBobbing.k = Boolean.FALSE;
        }
        radarEntity(legacy, RadarEntity.PLAYER, 2, 0, -5, 2, 0, -5);
        module3Target(legacy, 2, -5, false);
    }

    private static void module3Target(boolean legacy, double x, double z, boolean invisible) {
        final Object entity = legacy ? ave.S.f.f.get(1) : flk.F.s.entities.get(1);
        radarPosition(entity, x, 0, z, x, 0, z);
        if (legacy) {
            final pk target = (pk) entity;
            target.c = 41;
            target.invisible = invisible;
        } else {
            final bum target = (bum) entity;
            target.p = 41;
            target.invisible = invisible;
        }
    }

    private static void playerSkeletonPose(boolean legacy, boolean alternate) {
        final double dx = alternate ? 0.85 : 0.15;
        if (legacy) {
            final wn peer = (wn) ave.S.f.f.get(1);
            final double x = ave.S.ad.s + dx;
            final double z = ave.S.ad.u - 2.8;
            radarPosition(peer, x, 0, z, x - 0.1, 0, z);
            peer.c = 41;
            peer.W = alternate ? 27 : 17;
            peer.aI = alternate ? 145 : 173;
            peer.aJ = alternate ? 175 : 182;
            peer.y = 175;
            peer.A = 155;
            peer.z = alternate ? 27 : -14;
            peer.B = 4;
            peer.aC = alternate ? 2.5f : 0.4f;
            peer.aB = 0.55f;
            peer.aA = 0.35f;
            peer.sneaking = alternate;
            peer.bi.slots[0] = new zx(FixtureItem.BOW);
            peer.remainingUse = alternate ? 14 : 0;
        } else {
            final coy peer = (coy) flk.F.s.entities.get(1);
            final double x = flk.F.u.t.d + dx;
            final double z = flk.F.u.t.f - 2.8;
            radarPosition(peer, x, 0, z, x - 0.1, 0, z);
            peer.p = 41;
            peer.af = alternate ? 27 : 17;
            peer.aX = alternate ? 145 : 173;
            peer.aY = alternate ? 175 : 182;
            peer.aA = 175;
            peer.N = 155;
            peer.aB = alternate ? 27 : -14;
            peer.O = 4;
            peer.aT.c = alternate ? 2.5f : 0.4f;
            peer.aT.b = 0.55f;
            peer.aT.a = 0.35f;
            peer.crouching = alternate;
            peer.g.slots[0] = new cwq(FixtureItem.BOW);
            peer.offhand = new cwq(FixtureItem.EMERALD);
            peer.remainingUse = alternate ? 14 : 0;
        }
    }

    private static void radarEntity(boolean legacy, RadarEntity kind, double x, double y, double z,
                                    double lastX, double lastY, double lastZ) {
        if (legacy) {
            final pk entity;
            switch (kind) {
                case PLAYER:
                case DEAD_PLAYER:
                    final wn player = new wn();
                    player.I = kind == RadarEntity.DEAD_PLAYER;
                    entity = player;
                    break;
                case FIREBALL:
                    entity = new ws();
                    break;
                case ARMOR_STAND:
                    entity = new um();
                    break;
                default:
                    final pr living = new pr();
                    if (kind == RadarEntity.ZERO_HEALTH) living.health = 0;
                    if (kind == RadarEntity.NEGATIVE_HEALTH) living.health = -1;
                    entity = living;
                    break;
            }
            radarPosition(entity, x, y, z, lastX, lastY, lastZ);
            ave.S.f.f.add(entity);
        } else {
            final bum entity;
            switch (kind) {
                case PLAYER:
                case DEAD_PLAYER:
                    final gku player = new gku();
                    player.be = kind == RadarEntity.DEAD_PLAYER;
                    entity = player;
                    break;
                case FIREBALL:
                    entity = new cpl();
                    break;
                case ARMOR_STAND:
                    entity = new cks();
                    break;
                default:
                    final bvi living = new bvi();
                    if (kind == RadarEntity.ZERO_HEALTH) living.health = 0;
                    if (kind == RadarEntity.NEGATIVE_HEALTH) living.health = -1;
                    entity = living;
                    break;
            }
            radarPosition(entity, x, y, z, lastX, lastY, lastZ);
            flk.F.s.entities.add(entity);
        }
    }

    private static void radarView(boolean legacy, float previousYaw, float yaw, float partial, boolean passenger) {
        if (legacy) {
            ave.S.h.A = previousYaw;
            ave.S.h.y = yaw;
            ave.S.Y.c = partial;
        } else {
            flk.F.t.passenger = passenger;
            flk.F.t.ba = passenger ? previousYaw : -45;
            flk.F.t.aZ = passenger ? yaw : -45;
            flk.F.t.N = passenger ? -45 : previousYaw;
            flk.F.t.aA = passenger ? -45 : yaw;
            flk.F.T.d = partial;
        }
    }

    private static void radarScene(boolean legacy, String name) {
        final Object player = legacy ? ave.S.h : flk.F.t;
        if (legacy) {
            ave.S.h.radarTeam = null;
            ave.S.f = new bdb();
            ave.S.roster.profiles.clear();
        } else {
            flk.F.t.radarTeam = null;
            flk.F.s = new gga();
            flk.F.roster.profiles.clear();
        }
        radarView(legacy, 0, 0, 0.5f, false);
        if (name.equals("empty")) return;
        if (legacy) {
            ave.S.f.f.add(ave.S.h);
        } else {
            flk.F.s.entities.add(flk.F.t);
        }
        if (name.equals("edge")) {
            radarPosition(player, 0, 0, 0, 0, 0, 0);
            radarEntity(legacy, RadarEntity.PLAYER, 9.8, 0, 0, 9.8, 0, 0);
            radarEntity(legacy, RadarEntity.LIVING, 0, 0, 10, 0, 0, 10);
            radarEntity(legacy, RadarEntity.LIVING, 0, 10, -2, 0, 10, -2);
            radarEntity(legacy, RadarEntity.FIREBALL, -50, 0, 0, -4, 0, 0);
        } else {
            radarPosition(player, 102, 64, 200, 100, 64, 200);
            radarEntity(legacy, RadarEntity.PLAYER, 108, 64, 200, 104, 64, 200);
            radarEntity(legacy, RadarEntity.LIVING, 101, 64, 204, 101, 64, 204);
            radarEntity(legacy, RadarEntity.FIREBALL, 101, 64, 196, 101, 64, 196);
            radarEntity(legacy, RadarEntity.DEAD_PLAYER, 104, 64, 194, 104, 64, 194);
            radarEntity(legacy, RadarEntity.ZERO_HEALTH, 104, 64, 206, 104, 64, 206);
            radarEntity(legacy, RadarEntity.NEGATIVE_HEALTH, 98, 64, 204, 98, 64, 204);
            radarEntity(legacy, RadarEntity.ARMOR_STAND, 102, 64, 202, 102, 64, 202);
            if (legacy) {
                ave.S.f.f.get(1).c = 41;
                ave.S.f.f.get(2).c = 42;
            } else {
                flk.F.s.entities.get(1).p = 41;
                flk.F.s.entities.get(2).p = 42;
            }
            radarName(legacy, "colored");
        }
    }

    private static void module14Scene(boolean legacy) {
        radarScene(legacy, "empty");
        final Object player = legacy ? ave.S.h : flk.F.t;
        if (legacy) {
            ave.S.ad = new pk();
            ave.S.f.f.add(ave.S.h);
        } else {
            flk.F.u = new bum();
            flk.F.s.entities.add(flk.F.t);
        }
        radarPosition(player, 100, 66, 200, 100, 66, 200);
        radarPosition(legacy ? ave.S.ad : flk.F.u, 112, 72, 208, 104, 68, 200);
        radarEntity(legacy, RadarEntity.PLAYER, 120, 76, 196, 108, 70, 188);
        radarEntity(legacy, RadarEntity.PLAYER, 118, 67, 212, 106, 63, 204);
        radarEntity(legacy, RadarEntity.LIVING, 110, 69, 198, 110, 69, 198);
        radarView(legacy, 0, 0, 0.25f, false);
        if (legacy) {
            ave.S.f.f.get(1).c = 41;
            ave.S.f.f.get(1).sneaking = true;
            ave.S.f.f.get(2).c = 42;
            ave.S.f.f.get(2).invisible = true;
        } else {
            flk.F.s.entities.get(1).p = 41;
            flk.F.s.entities.get(1).crouching = true;
            flk.F.s.entities.get(2).p = 42;
            flk.F.s.entities.get(2).invisible = true;
        }
    }

    private static void radarTeams(boolean legacy, String mode) {
        final boolean missing = mode.equals("missing");
        final boolean shared = mode.equals("shared");
        if (legacy) {
            final wn remote = (wn) ave.S.f.f.get(1);
            ave.S.h.radarTeam = missing ? null : new aul("Team ");
            remote.radarTeam = shared || missing ? ave.S.h.radarTeam : new aul("Team ");
        } else {
            final bum remote = flk.F.s.entities.get(1);
            flk.F.t.radarTeam = missing ? null : new fcb("Team ");
            remote.radarTeam = shared || missing ? flk.F.t.radarTeam : new fcb("Team ");
        }
    }

    private static void radarName(boolean legacy, String mode) {
        final String name = "Peer";
        final boolean plain = mode.equals("plain");
        if (legacy) {
            final pk remote = ave.S.f.f.get(1);
            remote.radarName = name;
            remote.radarDisplayName = new eu(plain ? name : "\u00a7d" + name);
        } else {
            final bum remote = flk.F.s.entities.get(1);
            remote.radarName = name;
            final wp peerName = new wp(name, plain ? null : new xo(0xFF55FF), List.of());
            if (mode.equals("child")) {
                final wp other = new wp("Other", new xo(0x55FF55), List.of());
                final wp laterPeer = new wp(name, new xo(0x5555FF), List.of());
                remote.radarDisplayName = new wp("Prefix", new xo(0xFF5555),
                                                 List.of(other, peerName, laterPeer));
            } else {
                remote.radarDisplayName = peerName;
            }
        }
    }

    private static String radarRawName(String name) {
        if (name.equals("encoded")) return "P\u0000\uD83D\uDE00";
        if (name.equals("empty")) return "";
        return name.equals("null") ? null : name;
    }

    private static void radarExclusionPlayer(boolean legacy, float pitch, int id, boolean grounded,
                                             boolean visible, boolean moving, boolean inRoster) {
        final int movement = moving ? 4 : 0;
        if (legacy) {
            final pk peer = ave.S.f.f.get(1);
            peer.z = pitch;
            peer.c = id;
            peer.C = grounded;
            peer.invisible = !visible;
            peer.P = peer.s - movement;
            peer.Q = peer.t;
            peer.R = peer.u;
            final List<bdc> profiles = ave.S.roster.profiles;
            profiles.clear();
            if (inRoster) profiles.add(new bdc(peer.aK()));
        } else {
            final bum peer = flk.F.s.entities.get(1);
            peer.aB = pitch;
            peer.p = id;
            peer.aD = grounded;
            peer.invisible = !visible;
            peer.K = peer.t.d - movement;
            peer.L = peer.t.e;
            peer.M = peer.t.f;
            final List<ggm> profiles = flk.F.roster.profiles;
            profiles.clear();
            if (inRoster) profiles.add(new ggm(peer.cG()));
        }
    }

    private static void warningFireball(boolean legacy, double x, double z, double vx, double vz) {
        if (legacy) {
            final ws fireball = new ws();
            radarPosition(fireball, x, 0, z, x, 0, z);
            fireball.v = vx;
            fireball.x = vz;
            fireball.f = new aug(x, 0, z);
            ave.S.f.f.add(fireball);
        } else {
            final cpl fireball = new cpl();
            radarPosition(fireball, x, 0, z, x, 0, z);
            fireball.az = new fbb(vx, 0, vz);
            fireball.aC = new faw(x, 0, z);
            flk.F.s.entities.add(fireball);
        }
    }

    private static void warningScene(boolean legacy, String scene, boolean replaceWorld) {
        if (legacy && replaceWorld) {
            ave.S.f = new bdb();
            ave.S.ad = new pk();
            ave.S.Y.c = 0.5f;
        } else if (replaceWorld) {
            flk.F.s = new gga();
            flk.F.u = new bum();
            flk.F.u.aA = flk.F.u.N = 180;
            flk.F.u.eyeHeight = 0;
            flk.F.T.d = 0.5f;
        } else if (legacy) {
            ave.S.f.f.clear();
        } else {
            flk.F.s.entities.clear();
        }
        switch (scene) {
            case "empty":
                break;
            case "near":
                warningFireball(legacy, 1, -2, -1, 0.25);
                break;
            case "away":
                warningFireball(legacy, 4, -8, 1, -0.25);
                break;
            case "flight":
                warningFireball(legacy, 4, -8, 1, -0.25);
                if (legacy) {
                    final pk fireball = ave.S.f.f.get(0);
                    fireball.c = TRAJECTORY_FIREBALL_ID;
                    fireball.W = 5;
                    ave.S.h.bi.slots[ave.S.h.bi.c] = null;
                } else {
                    final bum fireball = flk.F.s.entities.get(0);
                    fireball.p = TRAJECTORY_FIREBALL_ID;
                    fireball.af = 5;
                    flk.F.t.g.slots[flk.F.t.g.j] = null;
                }
                break;
            case "approach":
                warningFireball(legacy, 4, -8, -1, 0.25);
                break;
            case "left":
                warningFireball(legacy, -4, -8, 1, 0.25);
                break;
            case "multi":
                warningFireball(legacy, 4, -8, -1, 0.25);
                warningFireball(legacy, -4, -8, 1, 0.25);
                break;
            default:
                throw new IllegalArgumentException(scene);
        }
    }

    private static void trajectoryScene(boolean legacy, TrajectoryScene scene) {
        radarScene(legacy, "primary");
        radarView(legacy, 90, -90, 0.5f, false);
        final boolean entity = scene == TrajectoryScene.ENTITY;
        final boolean flying = scene == TrajectoryScene.FLYING;
        final boolean empty = scene == TrajectoryScene.EMPTY || flying;
        final double cameraX = scene == TrajectoryScene.BLOCK ? 104.75 : 104;
        final double cameraDistance = scene == TrajectoryScene.BLOCK ? 2.5 : 8;
        if (legacy) {
            ave.S.f.trajectory = scene;
            ave.S.h.z = 0;
            ave.S.h.W = 20;
            ave.S.h.bi.c = 0;
            ave.S.h.bi.slots[0] = empty ? null : new zx(FixtureItem.SNOWBALL);
            ave.S.f.f.get(1).f = entity ? new aug(108, 65.25, 200) : null;
            ave.S.ad = new pk();
            radarPosition(ave.S.ad, cameraX, 65.7, 200 + cameraDistance,
                          cameraX, 65.7, 200 + cameraDistance);
            if (flying) {
                final ws fireball = new ws();
                radarPosition(fireball, 101, 65.7, 200, 101, 65.7, 200);
                fireball.c = TRAJECTORY_FIREBALL_ID;
                fireball.W = 5;
                fireball.v = 0.625;
                ave.S.f.f.add(fireball);
            }
        } else {
            flk.F.s.trajectory = scene;
            flk.F.t.aB = 0;
            flk.F.t.af = 20;
            flk.F.t.g.j = 0;
            flk.F.t.g.slots[0] = empty ? null : new cwq(FixtureItem.SNOWBALL);
            flk.F.s.entities.get(1).aC = entity ? new faw(108, 65.25, 200) : null;
            flk.F.u = new bum();
            radarPosition(flk.F.u, cameraX, 65.7, 200 - cameraDistance,
                          cameraX, 65.7, 200 - cameraDistance);
            flk.F.u.N = 90;
            flk.F.u.aA = -90;
            flk.F.n.cameraMode = fkt.FIRST_PERSON;
            flk.F.u.eyeHeight = flk.F.j.K.r = flk.F.j.K.s = 0;
            if (flying) {
                final cpl fireball = new cpl();
                radarPosition(fireball, 101, 65.7, 200, 101, 65.7, 200);
                fireball.p = TRAJECTORY_FIREBALL_ID;
                fireball.af = 5;
                fireball.az = new fbb(0.625, 0, 0);
                flk.F.s.entities.add(fireball);
            }
        }
    }

    private static void stopTrajectoryFireball(boolean legacy) {
        if (legacy) {
            final pk fireball = ave.S.f.f.stream().filter(entity -> entity instanceof ws && entity.c == TRAJECTORY_FIREBALL_ID)
                                       .findFirst().orElseThrow();
            fireball.v = fireball.w = fireball.x = 0;
        } else {
            final bum fireball = flk.F.s.entities.stream()
                                          .filter(entity -> entity instanceof cpl && entity.p == TRAJECTORY_FIREBALL_ID)
                                          .findFirst().orElseThrow();
            fireball.az = new fbb(0, 0, 0);
        }
    }

    private static void movementScene(boolean legacy, double distance, int lastAttackAge) {
        radarScene(legacy, "empty");
        radarView(legacy, -90, -90, 0.5f, false);
        radarEntity(legacy, RadarEntity.PLAYER, distance, 64, 0, distance, 64, 0);
        if (legacy) {
            final bew player = ave.S.h;
            radarPosition(player, 0, 64, 0, 0, 64, 0);
            ave.S.f.f.get(0).c = 41;
            player.W = 100;
            player.bl = lastAttackAge;
            player.sprinting = true;
            player.D = false;
            player.bi.c = 0;
            player.bi.slots[0] = PlayerTagHeldItem.SWORD.legacyStack();
            final avb[] keys = Arrays.copyOf(BlockInFixture.legacyBindings(), 9);
            keys[2] = new avb(67); // F9, the physical forward key used by the fixture.
            keys[7] = new avb(42);
            keys[8] = new avb(29);
            ave.S.t.ax = keys;
        } else {
            final gkx player = flk.F.t;
            radarPosition(player, 0, 64, 0, 0, 64, 0);
            flk.F.s.entities.get(0).p = 41;
            player.af = 100;
            player.cc = lastAttackAge;
            player.sprinting = true;
            player.P = false;
            player.g.j = 0;
            player.g.slots[0] = PlayerTagHeldItem.SWORD.modernStack();
            final fli[] keys = Arrays.copyOf(BlockInFixture.modernBindings(), 9);
            keys[2] = new fli(298); // GLFW_KEY_F9.
            keys[7] = new fli(340);
            keys[8] = new fli(341);
            flk.F.n.V = keys;
        }
    }

    private static void module39Scene(boolean legacy) {
        radarScene(legacy, "primary");
        radarView(legacy, -90, -90, 0.25f, false);
        if (legacy) {
            ave.S.f.module39Site = true;
            radarPosition(ave.S.h, 0.5, 64, 0.5, 0.5, 64, 0.5);
            radarPosition(ave.S.f.f.get(1), 3, 64, 0.5, 3, 64, 0.5);
            ave.S.h.C = true;
            ave.S.h.module39Probe = true;
            ave.S.s = ave.S.h.secondaryRay = BlockInFixture.legacyHit();
            ave.S.h.bi.c = 7;
            ave.S.h.bi.slots[2] = new zx(FixtureItem.AXE);
            ave.S.h.bi.slots[7] = new zx(FixtureItem.AIR, new yo(new afh(1)));
            ave.S.t.ax = BlockInFixture.legacyBindings();
        } else {
            flk.F.s.module39Site = true;
            radarPosition(flk.F.t, 0.5, 64, 0.5, 0.5, 64, 0.5);
            radarPosition(flk.F.s.entities.get(1), 3, 64, 0.5, 3, 64, 0.5);
            flk.F.t.aD = true;
            flk.F.t.module39Probe = true;
            flk.F.w = flk.F.t.secondaryRay = BlockInFixture.modernHit();
            flk.F.t.g.j = 7;
            flk.F.t.g.slots[2] = new cwq(FixtureItem.AXE);
            flk.F.t.g.slots[7] = new cwq(FixtureItem.AIR, new cuw(new djn("stone")));
            flk.F.n.V = BlockInFixture.modernBindings();
        }
    }

    private static void mushroomStewScene(boolean legacy) {
        radarScene(legacy, "empty");
        if (legacy) {
            final wm inventory = ave.S.h.bi;
            Arrays.fill(inventory.slots, null);
            inventory.slots[0] = new zx(FixtureItem.AIR, new zw(880));
            inventory.slots[2] = new zx(FixtureItem.AXE);
            inventory.slots[3] = new zx(FixtureItem.STEW);
            inventory.slots[4] = new zx(FixtureItem.SWORD);
            inventory.slots[6] = new zx(FixtureItem.STEW);
            inventory.c = 7;
            ave.S.h.health = 20;
            ave.S.s = null;
            ave.S.t.ax = Arrays.copyOf(BlockInFixture.legacyBindings(), 10);
            ave.S.t.ax[9] = new avb(16);
            ave.S.t.ax[9].i = 5;
        } else {
            final cox inventory = flk.F.t.g;
            Arrays.fill(inventory.slots, null);
            inventory.slots[0] = new cwq(FixtureItem.AIR, new cwm(282));
            inventory.slots[2] = new cwq(FixtureItem.AXE);
            inventory.slots[3] = new cwq(FixtureItem.STEW);
            inventory.slots[4] = new cwq(FixtureItem.SWORD, new cye(2));
            inventory.slots[6] = new cwq(FixtureItem.STEW);
            inventory.j = 7;
            flk.F.t.health = 20;
            flk.F.w = null;
            flk.F.n.V = Arrays.copyOf(BlockInFixture.modernBindings(), 10);
            flk.F.n.V[9] = new fli(81);
            flk.F.n.V[9].q = 5;
        }
    }

    private static void setupInventoryWindow(boolean legacy) {
        if (legacy) {
            ave.S.d = 641;
            ave.S.e = 607;
            ave.S.t.ax = Arrays.copyOf(BlockInFixture.legacyBindings(), 20);
            ave.S.t.ax[10] = new avb(18); // E.
            for (int slot = 0; slot < 9; ++slot) ave.S.t.ax[11 + slot] = new avb(2 + slot);
        } else {
            flk.F.S.s = 641;
            flk.F.S.t = 607;
            flk.F.S.u = 320;
            flk.F.S.v = 240;
            flk.F.n.V = Arrays.copyOf(BlockInFixture.modernBindings(), 20);
            flk.F.n.V[10] = new fli(69);
            for (int slot = 0; slot < 9; ++slot) flk.F.n.V[11 + slot] = new fli('1' + slot);
        }
    }

    private static final class RefillInventoryFixture {
        private final boolean legacy;
        private final azc legacyScreen;
        private final fwc modernScreen;
        private int moves;
        private int lastSlot = -1;
        private int lastItemId;
        private int closePressBaseline = -1;

        RefillInventoryFixture(boolean legacy) {
            this.legacy = legacy;
            legacyScreen = legacy ? new azc() {
                @Override void a(yg slotObject, int slot, int button, int action) {
                    checkClick(slotObject, button, action == 1);
                    final zx stack = h.items.set(slot, null);
                    if (stack == null) throw new AssertionError("missing legacy refill stack");
                    ave.S.h.bi.slots[slot] = null;
                    ave.S.h.bi.slots[0] = stack;
                    recordMove(slot, stack.item.id);
                }
            } : null;
            modernScreen = legacy ? null : new fwc(flk.F.t) {
                @Override void a(cua slotObject, int slot, int button, cso action) {
                    checkClick(slotObject, button, action == cso.b);
                    final cwq stack = z.items.a.set(slot, null);
                    if (stack == null) throw new AssertionError("missing modern refill stack");
                    flk.F.t.g.slots[slot] = null;
                    flk.F.t.g.slots[0] = stack;
                    recordMove(slot, stack.item.id);
                }
            };
            setupInventoryWindow(legacy);
            supply("empty");
            show(false);
        }

        private static void checkClick(Object slotObject, int button, boolean quickMove) {
            if (slotObject != null || button != 0 || !quickMove) {
                throw new AssertionError("unexpected refill QUICK_MOVE parameters");
            }
        }

        private void recordMove(int slot, int id) {
            ++moves;
            lastSlot = slot;
            lastItemId = id;
        }

        void supply(String kind) {
            if (legacy) {
                Arrays.fill(ave.S.h.bi.slots, null);
                java.util.Collections.fill(legacyScreen.h.items, null);
                ave.S.h.bi.slots[2] = PlayerTagHeldItem.SWORD.legacyStack();
                ave.S.h.bi.c = 7;
            } else {
                Arrays.fill(flk.F.t.g.slots, null);
                java.util.Collections.fill(modernScreen.z.items.a, null);
                flk.F.t.g.slots[2] = PlayerTagHeldItem.SWORD.modernStack();
                flk.F.t.g.j = 7;
            }
            switch (kind) {
                case "empty": break;
                case "splash":
                    stack(9, FixtureItem.WRONG_EFFECT);
                    stack(10, FixtureItem.SPLASH);
                    break;
                case "stew":
                    stack(9, FixtureItem.STEW);
                    break;
                case "shift":
                    stack(9, FixtureItem.STEW);
                    stack(10, FixtureItem.STEW);
                    break;
                default: throw new IllegalArgumentException(kind);
            }
        }

        private void stack(int slot, FixtureItem item) {
            if (legacy) {
                final zx stack = new zx(item);
                ave.S.h.bi.slots[slot] = stack;
                legacyScreen.h.items.set(slot, stack);
            } else {
                final cwq stack = new cwq(item);
                flk.F.t.g.slots[slot] = stack;
                modernScreen.z.items.a.set(slot, stack);
            }
        }

        void show(boolean open) {
            closePressBaseline = -1;
            if (legacy) ave.S.m = open ? legacyScreen : null;
            else flk.F.z = open ? modernScreen : null;
        }

        void openUntilClosePress() {
            show(true);
            closePressBaseline = closePressCount();
        }

        private int closePressCount() {
            return module33WindowInputs(false)[legacy ? 6 : 4];
        }

        void processClosePress() {
            if (closePressBaseline >= 0 && closePressCount() > closePressBaseline) {
                show(false);
            }
        }

        String state() {
            return moves + " " + lastSlot + " " + lastItemId + " " + (legacy ? ave.S.h.bi.c : flk.F.t.g.j);
        }
    }

    private static final class ContainerTransferFixture {
        private final boolean legacy;
        private final List<Integer> moved = new ArrayList<>();
        private int titleReads;

        ContainerTransferFixture(boolean legacy, String screen, String title) {
            this.legacy = legacy;
            setupInventoryWindow(legacy);
            if (legacy) {
                Arrays.fill(ave.S.h.bi.slots, null);
                ave.S.h.bi.slots[2] = PlayerTagHeldItem.SWORD.legacyStack();
                ave.S.h.bi.slots[4] = PlayerTagHeldItem.ARROW.legacyStack();
                ave.S.h.bi.slots[5] = PlayerTagHeldItem.BLOCK.legacyStack();
                ave.S.h.bi.slots[4].b = 8;
                ave.S.h.bi.c = 7;
                final ayl menu = screen.equals("container") ? new ayr() {
                    @Override void a(yg item, int slot, int button, int action) {
                        moveLegacy(this, item, slot, button, action);
                    }
                } : screen.equals("player") ? new azc() {
                    @Override void a(yg item, int slot, int button, int action) {
                        moveLegacy(this, item, slot, button, action);
                    }
                } : new ayl() {
                    @Override void a(yg item, int slot, int button, int action) {
                        moveLegacy(this, item, slot, button, action);
                    }
                };
                populate(menu.h.items, new zx(FixtureItem.DIAMOND), PlayerTagHeldItem.ARROW.legacyStack(),
                         new zx(FixtureItem.EMERALD), PlayerTagHeldItem.BLOCK.legacyStack(),
                         new zx(FixtureItem.STEW));
                ave.S.m = menu;
            } else {
                Arrays.fill(flk.F.t.g.slots, null);
                flk.F.t.g.slots[2] = PlayerTagHeldItem.SWORD.modernStack();
                flk.F.t.g.slots[4] = PlayerTagHeldItem.ARROW.modernStack();
                flk.F.t.g.slots[5] = PlayerTagHeldItem.BLOCK.modernStack();
                flk.F.t.g.slots[4].n = 8;
                flk.F.t.g.j = 7;
                if (screen.equals("unsupported")) {
                    flk.F.z = new fum();
                } else {
                    final fvb menu = screen.equals("player") ? new fwc(flk.F.t) {
                        @Override void a(cua item, int slot, int button, cso action) {
                            moveModern(this, item, slot, button, action);
                        }
                    } : new fvb(flk.F.t) {
                        @Override void a(cua item, int slot, int button, cso action) {
                            moveModern(this, item, slot, button, action);
                        }
                    };
                    populate(menu.z.items.a, new cwq(FixtureItem.DIAMOND), PlayerTagHeldItem.ARROW.modernStack(),
                             new cwq(FixtureItem.EMERALD), PlayerTagHeldItem.BLOCK.modernStack(),
                             new cwq(FixtureItem.STEW));
                    flk.F.z = menu;
                }
            }
            title(title);
        }

        private static <T> void populate(List<T> items, T first, T arrow, T second, T block, T tail) {
            while (items.size() < 63) items.add(null);
            items.set(0, first);
            items.set(1, arrow);
            items.set(2, second);
            items.set(3, block);
            items.set(27, tail);
        }

        private void moveLegacy(ayl menu, yg item, int slot, int button, int action) {
            RefillInventoryFixture.checkClick(item, button, action == 1);
            move(menu.h.items, ave.S.h.bi.slots, slot);
        }

        private void moveModern(fvb menu, cua item, int slot, int button, cso action) {
            RefillInventoryFixture.checkClick(item, button, action == cso.b);
            move(menu.z.items.a, flk.F.t.g.slots, slot);
        }

        private <T> void move(List<T> source, T[] inventory, int slot) {
            final T stack = source.get(slot);
            if (stack == null) throw new AssertionError("missing container transfer stack");
            for (int index = 0; index < inventory.length; ++index) {
                if (inventory[index] == null) {
                    inventory[index] = stack;
                    source.set(slot, null);
                    moved.add(slot);
                    return;
                }
            }
            throw new AssertionError("full fixture inventory");
        }

        void title(String title) {
            if (legacy && ave.S.m instanceof ayr) {
                ((ayr) ave.S.m).w.title = title.equals("missing") ? null : new eu(title) {
                    @Override String c() {
                        ++titleReads;
                        return super.c();
                    }
                };
            } else if (!legacy && flk.F.z != null) {
                flk.F.z.title = title.equals("missing") ? null : new wp(title, null, List.of()) {
                    @Override String getString() {
                        ++titleReads;
                        return super.getString();
                    }
                };
            }
        }

        void close() {
            if (legacy) ave.S.m = null;
            else flk.F.z = null;
        }

        String state() {
            return (legacy ? ave.S.h.bi.c : flk.F.t.g.j) + " " + moved;
        }
    }

    private static void prepareWarningProjection(boolean legacy, String command) {
        if (command.equals("warning-frame-shifted")) {
            final float[] shifted = perspective.clone();
            shifted[8] = -0.25f;
            prepareWorldProjection(legacy, 0x100, shifted);
            return;
        }
        final boolean orthographic = command.equals("warning-frame-ortho");
        final boolean noClear = command.equals("warning-frame-no-clear");
        if (legacy) {
            auz.b.put(0, identity);
            if (command.equals("warning-frame-ortho-first")) {
                auz.c.put(0, identity);
                GL11.nglClear(0x100, 0);
            }
            auz.c.put(0, orthographic || noClear ? identity : perspective);
            if (!noClear) GL11.nglClear(command.equals("warning-frame-combined") ? 0x4100 : 0x100, 0);
        } else {
            if (command.equals("warning-frame-ortho-first")) {
                RenderSystem.projectionMatrix = new Matrix4f(identity);
                GL11C.glClear(0x100);
            }
            RenderSystem.projectionMatrix = new Matrix4f(orthographic ? identity : perspective);
            if (!noClear) GL11C.glClear(command.equals("warning-frame-combined") ? 0x4100 : 0x100);
            RenderSystem.projectionMatrix = new Matrix4f(identity);
        }
    }

    private static void prepareTrajectoryProjection(boolean legacy, boolean clear) {
        prepareWorldProjection(legacy, clear ? 0x100 : 0);
    }

    private static void prepareWorldProjection(boolean legacy, int clearMask) {
        prepareWorldProjection(legacy, clearMask, perspective);
    }

    private static void prepareWorldProjection(boolean legacy, int clearMask, float[] projection) {
        if (legacy) {
            auz.b.put(0, identity);
            auz.c.put(0, projection);
            if (clearMask != 0) GL11.nglClear(clearMask, 0);
        } else {
            RenderSystem.projectionMatrix = new Matrix4f(projection);
            if (clearMask != 0) GL11C.glClear(clearMask);
            RenderSystem.projectionMatrix = new Matrix4f(identity);
        }
    }

    private static void reportWorldFramebuffer(boolean legacy, int target) {
        if (legacy && ave.S.aF != null) ave.S.aF.f = target;
        if (!legacy && flk.F.aq != null) flk.F.aq.h = target;
    }

    private static void setCullCache(boolean legacy, boolean enabled) {
        if (legacy) bfl.h.a.b = enabled;
        else GlStateManager.setCullEnabled(enabled);
    }

    private static int[] worldTextureCache(boolean legacy) {
        if (!legacy) return GlStateManager.readTextureCache();
        final int[] values = new int[9];
        values[0] = bfl.o;
        for (int unit = 0; unit < 4; ++unit) {
            values[1 + unit] = bfl.p[unit].b;
            values[5 + unit] = bfl.p[unit].a.b ? 1 : 0;
        }
        return values;
    }

    private static void setWorldTextureCache(boolean legacy, int[] values) {
        if (!legacy) {
            GlStateManager.seedTextureCache(values);
            return;
        }
        bfl.o = values[0];
        for (int unit = 0; unit < 4; ++unit) {
            bfl.p[unit].b = values[1 + unit];
            bfl.p[unit].a.b = values[5 + unit] != 0;
        }
    }

    private static int[] sampleTextureCache(boolean legacy, int active, int[] seeded) {
        final int[] sampled = new int[legacy ? 9 : 5];
        sampled[0] = active;
        System.arraycopy(seeded, 17, sampled, 1, 4);
        if (legacy) sampled[5] = sampled[8] = 1;
        return sampled;
    }

    private static int[] editTextureCache(boolean legacy, int[] sampled) {
        final int[] edited = sampled.clone();
        edited[0] = 6;
        for (int unit = 0; unit < 4; ++unit) {
            edited[1 + unit] = sampled[4 - unit];
            if (legacy) edited[5 + unit] = 1 - sampled[5 + unit];
        }
        return edited;
    }

    private static int[][] probeWorldTextureCache(boolean legacy, int active) {
        final int[] previous = worldTextureCache(legacy);
        final int[] seeded = beginWorldTextureProbe(legacy);
        if (seeded == null) throw new IllegalStateException("could not seed the world texture probe");
        try {
            final int[] sampled = sampleTextureCache(legacy, active, seeded);
            final int[] edited = editTextureCache(legacy, sampled);
            setWorldTextureCache(legacy, sampled);
            pendingWorldTextureCache = edited;
            worldTexturesAtClip = new int[0];
            worldTextureClips = 0;
            prepareWorldProjection(legacy, 0x100);
            return new int[][]{Arrays.copyOf(seeded, 17), sampled, edited, new int[]{worldTextureClips},
                               worldTexturesAtClip, readWorldTextureProbe(), worldTextureCache(legacy)};
        } finally {
            pendingWorldTextureCache = null;
            setWorldTextureCache(legacy, previous);
            endWorldTextureProbe();
        }
    }

    private static final class HudTextureProbe {
        final boolean legacy;
        final boolean observeScene;
        final bfw previousScene;
        final int[] previousCache;
        final int[] liveSeed;
        final int[] sampled;
        final int[] edited;
        int activeAtScene = -1;

        HudTextureProbe(boolean legacy, boolean observeScene) {
            this.legacy = legacy;
            this.observeScene = observeScene;
            previousScene = observeScene ? ave.S.aF : null;
            previousCache = worldTextureCache(legacy);
            final int[] seeded = beginWorldTextureProbe(legacy);
            if (seeded == null) throw new IllegalStateException("could not seed the HUD texture probe");
            try {
                liveSeed = Arrays.copyOf(seeded, 17);
                sampled = sampleTextureCache(legacy, 3, seeded);
                edited = editTextureCache(legacy, sampled);
                setWorldTextureCache(legacy, sampled);
                if (observeScene) {
                    ave.S.aF = new bfw();
                    ave.S.aF.g = createSceneTexture(false, false);
                    if (ave.S.aF.g <= 0) throw new IllegalStateException("could not seed the HUD scene texture");
                }
            } catch (RuntimeException | Error failure) {
                restore();
                throw failure;
            }
        }

        int[][] result() {
            return new int[][]{liveSeed, sampled, edited, new int[]{activeAtScene},
                               readWorldTextureProbe(), worldTextureCache(legacy)};
        }

        void restore() {
            if (observeScene) ave.S.aF = previousScene;
            setWorldTextureCache(legacy, previousCache);
            endWorldTextureProbe();
        }
    }

    private static HudTextureProbe hudTextureProbe;

    static void observeHudSceneTexture() {
        final HudTextureProbe probe = hudTextureProbe;
        if (probe != null && probe.observeScene && probe.activeAtScene == -1) {
            probe.activeAtScene = readWorldTextureProbe()[0];
            setWorldTextureCache(true, probe.edited);
        }
    }

    private static int[] legacyAlphaCache() {
        return new int[]{bfl.a.a.b ? 1 : 0, bfl.a.b, Float.floatToRawIntBits(bfl.a.c)};
    }

    private static void seedLegacyAlphaCache(int enabled, int function, int referenceBits) {
        bfl.a.a.b = enabled != 0;
        bfl.a.b = function;
        bfl.a.c = Float.intBitsToFloat(referenceBits);
    }

    private static void fixtureSwap(boolean legacy, long address) {
        if (legacy) WindowsContextImplementation.swap(peer);
        else JNI.invokePV(2, address);
    }

    private static int[] hudRasterCache(boolean legacy) {
        return legacy ? new int[]{bfl.f.a.b ? 1 : 0, bfl.f.c, bfl.f.b ? 1 : 0, bfl.h.a.b ? 1 : 0}
                      : GlStateManager.readRasterState();
    }

    private static int[] hudBlendCache(boolean legacy) {
        return legacy ? new int[]{bfl.e.a.b ? 1 : 0, bfl.e.b, bfl.e.c, bfl.e.d, bfl.e.e}
                      : GlStateManager.readBlendState();
    }

    private static void seedHudRasterCache(boolean legacy, int[] depth, int[] blend) {
        if (legacy) {
            if (bfl.f == null) bfl.f = new bfl.j();
            if (bfl.e == null) bfl.e = new bfl.b();
            bfl.f.a.b = depth[0] != 0;
            bfl.f.c = depth[1];
            bfl.f.b = depth[2] != 0;
            bfl.e.a.b = blend[0] != 0;
            bfl.e.b = blend[1];
            bfl.e.c = blend[2];
            bfl.e.d = blend[3];
            bfl.e.e = blend[4];
        } else {
            GlStateManager.seedDepthState(depth[0] != 0, depth[1], depth[2] != 0);
            GlStateManager.seedBlendState(blend[0] != 0, blend[1], blend[2], blend[3], blend[4]);
        }
        setCullCache(legacy, depth[3] != 0);
    }

    private static int[][] probeHudRasterCache(boolean legacy, long swapAddress, boolean warm, boolean small) {
        final long start = System.nanoTime();
        if (warm) fixtureSwap(legacy, swapAddress);
        final int[] liveRaster = exchangeWorldRasterState(1, 0x0204, 0, 0);
        final int[] liveBlend = exchangeWorldBlendState(0, 0x0302, 0x0306, 0x0304, 1);
        final int[] liveAlpha = exchangeHudAlphaState(small ? 1 : 0, 0x0200, Float.floatToRawIntBits(0.375f));
        final int[] originalRaster = hudRasterCache(legacy);
        final int[] originalBlend = hudBlendCache(legacy);
        final int[] alpha = legacyAlphaCache();
        try {
            seedHudRasterCache(legacy, new int[]{0, 0x0201, 1, 1}, new int[]{warm || small ? 1 : 0, 0x0304, 0x0301, 0, 1});
            if (legacy) {
                seedLegacyAlphaCache(1, 0x0203, Float.floatToRawIntBits(0.625f));
            }
            fixtureSwap(legacy, swapAddress);
            final int milliseconds = (int)((System.nanoTime() - start) / 1_000_000);
            return new int[][]{new int[]{milliseconds},
                exchangeWorldRasterState(-1, 0, 0, 0), hudRasterCache(legacy),
                exchangeWorldBlendState(-1, 0, 0, 0, 0), hudBlendCache(legacy),
                exchangeHudAlphaState(-1, 0, 0), legacy ? legacyAlphaCache() : new int[0]};
        } finally {
            exchangeWorldRasterState(liveRaster[0], liveRaster[1], liveRaster[2], liveRaster[3]);
            exchangeWorldBlendState(liveBlend[0], liveBlend[1], liveBlend[2], liveBlend[3], liveBlend[4]);
            exchangeHudAlphaState(liveAlpha[0], liveAlpha[1], liveAlpha[2]);
            seedHudRasterCache(legacy, originalRaster, originalBlend);
            if (legacy) seedLegacyAlphaCache(alpha[0], alpha[1], alpha[2]);
        }
    }

    private static int[][] probeWorldRasterCache(boolean legacy, String command) {
        final int[] input = Arrays.stream(command.split(" ")).skip(1).mapToInt(Integer::parseInt).toArray();
        final int[] previous = exchangeWorldRasterState(input[0], input[1], input[2], input[3]);
        final int[] previousBlend = exchangeWorldBlendState(input[8], input[9], input[10], input[11], input[12]);
        if (legacy) {
            if (bfl.f == null) bfl.f = new bfl.j();
            bfl.f.a.b = input[4] != 0;
            bfl.f.c = input[5];
            bfl.f.b = input[6] != 0;
        } else {
            GlStateManager.seedDepthState(input[4] != 0, input[5], input[6] != 0);
        }
        final boolean blendAvailable = input[13] >= 0;
        if (blendAvailable) {
            if (legacy) {
                if (bfl.e == null) bfl.e = new bfl.b();
                bfl.e.a.b = input[13] != 0;
                bfl.e.b = input[14];
                bfl.e.c = input[15];
                bfl.e.d = input[16];
                bfl.e.e = input[17];
            } else {
                GlStateManager.seedBlendState(input[13] != 0, input[14], input[15], input[16], input[17]);
            }
        }
        setCullCache(legacy, input[7] != 0);
        try {
            prepareWorldProjection(legacy, 0x100);
            final int[] cached = legacy
                ? new int[]{bfl.f.a.b ? 1 : 0, bfl.f.c, bfl.f.b ? 1 : 0, bfl.h.a.b ? 1 : 0}
                : GlStateManager.readRasterState();
            int[] cachedBlend = {};
            if (blendAvailable) {
                cachedBlend = legacy ? new int[]{bfl.e.a.b ? 1 : 0, bfl.e.b, bfl.e.c, bfl.e.d, bfl.e.e}
                                     : GlStateManager.readBlendState();
            }
            return new int[][]{exchangeWorldRasterState(-1, 0, 0, 0), cached,
                               exchangeWorldBlendState(-1, 0, 0, 0, 0), cachedBlend};
        } finally {
            exchangeWorldRasterState(previous[0], previous[1], previous[2], previous[3]);
            exchangeWorldBlendState(previousBlend[0], previousBlend[1], previousBlend[2], previousBlend[3], previousBlend[4]);
            setCullCache(legacy, previous[3] != 0);
        }
    }

    private static void prepareScreenEquipmentProjection(boolean legacy, boolean clear, boolean shifted) {
        final float[] projection = perspective.clone();
        if (shifted) projection[8] = -0.30f;
        if (legacy) {
            auz.b.put(0, identity);
            auz.c.put(0, projection);
            if (clear) GL11.nglClear(0x100, 0);
            auz.c.put(0, identity);
        } else {
            RenderSystem.projectionMatrix = new Matrix4f(projection);
            if (clear) GL11C.glClear(0x100);
            RenderSystem.projectionMatrix = new Matrix4f(identity);
        }
    }

    private static Runnable suspendScreenEquipmentHost(boolean legacy, String field) {
        final ave old = ave.S;
        final flk modern = flk.F;
        switch (field) {
            case "player":
                if (legacy) {
                    final bew player = old.h;
                    old.h = null;
                    return () -> old.h = player;
                }
                final gkx player = modern.t;
                modern.t = null;
                return () -> modern.t = player;
            case "world":
                if (legacy) {
                    final bdb world = old.f;
                    old.f = null;
                    return () -> old.f = world;
                }
                final gga world = modern.s;
                modern.s = null;
                return () -> modern.s = world;
            case "settings":
                if (legacy) {
                    final avh settings = old.t;
                    old.t = null;
                    return () -> old.t = settings;
                }
                final flo settings = modern.n;
                modern.n = null;
                return () -> modern.n = settings;
            case "camera":
                if (legacy) {
                    final pk camera = old.ad;
                    old.ad = null;
                    return () -> old.ad = camera;
                }
                final bum camera = modern.u;
                modern.u = null;
                return () -> modern.u = camera;
            default:
                throw new IllegalArgumentException(field);
        }
    }

    private static void bedScene(boolean legacy, BedFixture beds) {
        if (legacy) {
            ave.S.f = new bdb();
            ave.S.f.beds = beds;
            ave.S.h.W = 100;
            ave.S.h.s = ave.S.h.P = 2;
            ave.S.h.t = ave.S.h.Q = beds.height();
            ave.S.h.u = ave.S.h.R = 0;
            ave.S.ad = ave.S.h;
        } else {
            flk.F.s = new gga();
            flk.F.s.beds = beds;
            flk.F.t.af = 100;
            flk.F.t.t = new fbb(2, beds.height(), 0);
            flk.F.t.K = 2;
            flk.F.t.L = beds.height();
            flk.F.t.M = 0;
            flk.F.t.aA = flk.F.t.N = 180;
            flk.F.u = flk.F.t;
            flk.F.u.eyeHeight = flk.F.j.K.r = flk.F.j.K.s = 1.62f;
        }
    }

    private static void droppedItemScene(boolean legacy) {
        if (legacy) {
            ave.S.f = new bdb();
            ave.S.h.W = 100;
            ave.S.ad = ave.S.h;
            ave.S.ad.y = ave.S.ad.A = 180;
            ave.S.ad.z = ave.S.ad.B = 0;
            radarPosition(ave.S.h, 100, 64, 200, 100, 64, 200);
            ave.S.Y.c = 0.5f;
        } else {
            flk.F.s = new gga();
            flk.F.t.af = 100;
            flk.F.u = flk.F.t;
            flk.F.u.aA = flk.F.u.N = 180;
            flk.F.u.aB = flk.F.u.O = 0;
            radarPosition(flk.F.t, 100, 64, 200, 100, 64, 200);
            // Label publication binds textures while this scene keeps the same camera origin.
            flk.F.u.eyeHeight = flk.F.j.K.r = flk.F.j.K.s = 0;
            flk.F.T.d = 0.5f;
        }
        addDroppedItem(legacy, FixtureItem.DIAMOND, 0, 98.6, 64.6, 196.5);
        addDroppedItem(legacy, FixtureItem.EMERALD, 7, 101.4, 64.6, 196.5);
        addDroppedItem(legacy, FixtureItem.AXE, 0, 100, 63.2, 196.5);
    }

    private static void addDroppedItem(boolean legacy, FixtureItem kind, int count, double x, double baseY, double z) {
        final double y = baseY + (legacy ? 0 : flk.F.j.K.r);
        if (legacy) {
            final zx stack = new zx(kind);
            stack.b = count;
            final uz item = new uz(stack, 0);
            radarPosition(item, x, y, z, x, y, z);
            item.f = new aug(x, y, z);
            ave.S.f.f.add(item);
        } else {
            final cwq stack = new cwq(kind);
            stack.n = count;
            final cld item = new cld(stack, 0);
            radarPosition(item, x, y, z, x, y, z);
            item.aC = new faw(x, y, z);
            flk.F.s.entities.add(item);
        }
    }

    private static void library(Path directory, String name) {
        System.load(directory.resolve(name + ".dll").toString());
    }

    private static void displaySize(boolean legacy, int width, int height) {
        if (legacy) {
            ave.S.d = width;
            ave.S.e = height;
        } else {
            flk.F.S.s = width;
            flk.F.S.t = height;
        }
    }

    private static boolean beginGraphics(boolean legacy, int mode) {
        return beginGraphics(legacy, mode, false);
    }

    private static boolean beginGraphics(boolean legacy, int mode, boolean core42) {
        return beginGraphics(legacy, mode, core42, false);
    }

    private static boolean beginGraphics(boolean legacy, int mode, boolean core42, boolean compatibilityProfile) {
        final long size = startGraphics(mode, core42, compatibilityProfile);
        if (size == 0) {
            return false;
        }
        displaySize(legacy, (int)(size >>> 32), (int)size);
        return true;
    }

    private static java.nio.channels.ServerSocketChannel nioServer;
    private static java.nio.channels.SocketChannel nioClient;
    private static java.nio.channels.SocketChannel nioPeer;
    private static java.nio.channels.ServerSocketChannel nioServer2;
    private static java.nio.channels.SocketChannel nioClient2;
    private static java.nio.channels.SocketChannel nioPeer2;

    private static int nioOpen() throws Exception {
        nioClose();
        nioServer = java.nio.channels.ServerSocketChannel.open();
        nioServer.bind(new java.net.InetSocketAddress(java.net.InetAddress.getLoopbackAddress(), 0));
        nioClient = java.nio.channels.SocketChannel.open(nioServer.getLocalAddress());
        nioPeer = nioServer.accept();
        nioPeer.configureBlocking(false);
        nioServer2 = java.nio.channels.ServerSocketChannel.open();
        nioServer2.bind(new java.net.InetSocketAddress(java.net.InetAddress.getLoopbackAddress(), 0));
        nioClient2 = java.nio.channels.SocketChannel.open(nioServer2.getLocalAddress());
        nioPeer2 = nioServer2.accept();
        nioPeer2.configureBlocking(false);
        return 1;
    }

    private static int nioSend() throws Exception {
        if (nioClient == null) return -1;
        final ByteBuffer out = ByteBuffer.allocateDirect(8);
        out.putLong(0x1122334455667788L).flip();
        return nioClient.write(out);
    }

    private static int nioSend2() throws Exception {
        if (nioClient2 == null) return -1;
        final ByteBuffer out = ByteBuffer.allocateDirect(8);
        out.putLong(0x1122334455667788L).flip();
        return nioClient2.write(out);
    }

    private static int nioPoll() throws Exception {
        if (nioPeer == null) return -1;
        final ByteBuffer in = ByteBuffer.allocateDirect(8);
        return nioPeer.read(in);
    }

    private static int nioPoll2() throws Exception {
        if (nioPeer2 == null) return -1;
        final ByteBuffer in = ByteBuffer.allocateDirect(8);
        return nioPeer2.read(in);
    }

    private static int nioClose() throws Exception {
        if (nioClient != null) {
            nioClient.close();
            nioClient = null;
        }
        if (nioPeer != null) {
            nioPeer.close();
            nioPeer = null;
        }
        if (nioServer != null) {
            nioServer.close();
            nioServer = null;
        }
        if (nioClient2 != null) {
            nioClient2.close();
            nioClient2 = null;
        }
        if (nioPeer2 != null) {
            nioPeer2.close();
            nioPeer2 = null;
        }
        if (nioServer2 != null) {
            nioServer2.close();
            nioServer2 = null;
        }
        return 1;
    }

    private static java.nio.channels.ServerSocketChannel nioBlockServer;
    private static java.nio.channels.SocketChannel nioBlockClient;
    private static java.nio.channels.SocketChannel nioBlockPeer;
    private static Thread nioBlockThread;
    private static volatile int nioBlockResult;

    private static int nioBlockOpen() throws Exception {
        nioBlockClose();
        nioBlockServer = java.nio.channels.ServerSocketChannel.open();
        nioBlockServer.bind(new java.net.InetSocketAddress(java.net.InetAddress.getLoopbackAddress(), 0));
        nioBlockClient = java.nio.channels.SocketChannel.open(nioBlockServer.getLocalAddress());
        nioBlockPeer = nioBlockServer.accept();
        return 1;
    }

    private static int nioBlockStart() throws Exception {
        if (nioBlockPeer == null) return -1;
        nioBlockResult = Integer.MIN_VALUE;
        nioBlockThread = new Thread(() -> {
            try {
                final java.nio.ByteBuffer in = java.nio.ByteBuffer.allocateDirect(1);
                nioBlockResult = nioBlockPeer.read(in);
            } catch (Exception error) {
                nioBlockResult = -2;
            }
        }, "opendrip-blocking-read");
        nioBlockThread.setDaemon(true);
        nioBlockThread.start();
        Thread.sleep(50);
        return nioBlockThread.isAlive() ? 1 : 0;
    }

    private static int nioBlockStop() throws Exception {
        if (nioBlockThread != null) {
            final java.nio.ByteBuffer out = java.nio.ByteBuffer.allocateDirect(1);
            out.put((byte)7).flip();
            nioBlockClient.write(out);
            nioBlockThread.join(2000);
            nioBlockThread = null;
        }
        return 1;
    }

    private static int nioBlockClose() throws Exception {
        if (nioBlockThread != null) {
            nioBlockThread.interrupt();
            nioBlockThread = null;
        }
        if (nioBlockClient != null) { nioBlockClient.close(); nioBlockClient = null; }
        if (nioBlockPeer != null) { nioBlockPeer.close(); nioBlockPeer = null; }
        if (nioBlockServer != null) { nioBlockServer.close(); nioBlockServer = null; }
        return 1;
    }

    private static int nioRoundtrip() throws Exception {
        try (java.nio.channels.ServerSocketChannel server = java.nio.channels.ServerSocketChannel.open()) {
            server.bind(new java.net.InetSocketAddress(java.net.InetAddress.getLoopbackAddress(), 0));
            try (java.nio.channels.SocketChannel client =
                     java.nio.channels.SocketChannel.open(server.getLocalAddress());
                 java.nio.channels.SocketChannel peer = server.accept()) {
                final ByteBuffer out = ByteBuffer.allocateDirect(8);
                out.putLong(0x1122334455667788L).flip();
                while (out.hasRemaining()) client.write(out);
                final ByteBuffer in = ByteBuffer.allocateDirect(8);
                while (in.hasRemaining()) peer.read(in);
                in.flip();
                if (in.getLong() != 0x1122334455667788L) throw new AssertionError("loopback mismatch");
                final ByteBuffer[] gather = {ByteBuffer.allocateDirect(8), ByteBuffer.allocateDirect(8)};
                gather[0].putLong(0x0123456789ABCDEFL).flip();
                gather[1].putLong(0x0FEDCBA987654321L).flip();
                while (gather[0].hasRemaining() || gather[1].hasRemaining()) client.write(gather);
                final ByteBuffer[] scatter = {ByteBuffer.allocateDirect(8), ByteBuffer.allocateDirect(8)};
                while (scatter[0].hasRemaining() || scatter[1].hasRemaining()) peer.read(scatter);
                scatter[0].flip();
                scatter[1].flip();
                if (scatter[0].getLong() != 0x0123456789ABCDEFL || scatter[1].getLong() != 0x0FEDCBA987654321L)
                    throw new AssertionError("gathering loopback mismatch");
            }
        }
        return 1;
    }

    // The fixture forwards to a counter. Readbacks and optional synchronization
    // happen outside submission timing. Only --hud-gpu adds timestamp commands.
    private static void timeLegacyFrames(int frames, int moves, int hz, boolean sync, int binds, boolean gpu,
                                         boolean notices) {
        final long[] submitSamples = new long[frames];
        final long[] completeSamples = sync ? new long[frames] : null;
        final long[] intervals = new long[frames - 1];
        long setup = 0, clear = 0, swap = 0, finish = 0;
        final long forwarded = peer.getLong(0);
        final int initialBinds = GL11.textureCalls();
        if (gpu && !prepareTimingQueries(frames)) throw new AssertionError("GPU timestamps unavailable");
        finishTimingBatch();
        final long start = System.nanoTime();
        long nextTick = start, last = start, nextNotice = start + 1_000_000_000L;
        int ticks = 0;
        for (int i = 0; i < frames; ++i) {
            if (hz > 0) {
                final long due = start + i * 1_000_000_000L / hz;
                long wait;
                while ((wait = due - System.nanoTime()) > 0) {
                    if (!timingWait(wait)) java.util.concurrent.locks.LockSupport.parkNanos(wait);
                }
            }
            final long t0 = System.nanoTime();
            if (i > 0) intervals[i - 1] = t0 - last;
            last = t0;
            timingMotion(moves);
            if (notices && t0 >= nextNotice) {
                if (postNotice(true) != 0) throw new AssertionError("timing notice rejected");
                nextNotice += 1_000_000_000L;
            }
            final double angle = moves == 0 ? 0 : i * 0.045;
            ave.S.ad.y = ave.S.h.y = 180 + (float)Math.toDegrees(angle);
            auz.b.put(0, identity);
            auz.b.put(0, (float)Math.cos(angle)).put(2, (float)-Math.sin(angle))
                 .put(8, (float)Math.sin(angle)).put(10, (float)Math.cos(angle));
            final long t1 = System.nanoTime();
            while (t0 >= nextTick) {
                ++ave.S.q.n;
                ++ticks;
                nextTick += 50_000_000L;
            }
            for (int j = 0; j < binds; ++j) GL11.nglBindTexture(0xde1, 0, 0);
            GL11.nglClear(0x100, 0);
            final long t2 = System.nanoTime();
            if (gpu) stampTimingQuery();
            fixtureSwap(true, 0);
            if (gpu) stampTimingQuery();
            final long t3 = System.nanoTime();
            if (sync) {
                finishTimingBatch();
                final long t4 = System.nanoTime();
                finish += t4 - t3;
                completeSamples[i] = t4 - t0;
            }
            setup += t1 - t0;
            clear += t2 - t1;
            swap += t3 - t2;
            submitSamples[i] = t3 - t0;
        }
        finishTimingBatch();
        final long elapsed = System.nanoTime() - start;
        if (peer.getLong(0) != forwarded + frames) throw new AssertionError("missing swap forwards");
        if (GL11.textureCalls() - initialBinds != frames * binds) throw new AssertionError("missing texture forwards");
        Arrays.sort(submitSamples);
        Arrays.sort(intervals);
        final double divisor = 1000.0 * frames;
        String completion = "";
        if (sync) {
            Arrays.sort(completeSamples);
            completion = String.format(java.util.Locale.ROOT,
                " complete_mean=%.2f complete_p50=%.2f complete_p95=%.2f complete_p99=%.2f finish_wait=%.2f",
                (setup + clear + swap + finish) / divisor, completeSamples[frames / 2] / 1000.0,
                completeSamples[frames * 95 / 100] / 1000.0, completeSamples[frames * 99 / 100] / 1000.0,
                finish / divisor);
        }
        if (gpu) {
            final long[] spans = readTimingQueries();
            if (spans == null || spans.length != frames) throw new AssertionError("missing GPU timestamps");
            Arrays.sort(spans);
            if (spans[0] < 0) throw new AssertionError("GPU clock moved backwards");
            completion += String.format(java.util.Locale.ROOT,
                " gpu_span_p50=%.2f gpu_span_p95=%.2f gpu_span_p99=%.2f", spans[frames / 2] / 1000.0,
                spans[frames * 95 / 100] / 1000.0, spans[frames * 99 / 100] / 1000.0);
        }
        System.out.printf(java.util.Locale.ROOT,
            "frames=%d moves=%d ticks=%d elapsed_ms=%.2f period_p50=%.2f period_p95=%.2f "
                + "cpu_mean=%.2f cpu_p50=%.2f cpu_p95=%.2f cpu_p99=%.2f "
                + "setup=%.2f clear=%.2f swap_hook=%.2f%s us%n",
            frames, moves, ticks, elapsed / 1e6,
            frames < 2 ? 0 : intervals[intervals.length / 2] / 1000.0,
            frames < 2 ? 0 : intervals[intervals.length * 95 / 100] / 1000.0,
            (setup + clear + swap) / divisor, submitSamples[frames / 2] / 1000.0,
            submitSamples[frames * 95 / 100] / 1000.0, submitSamples[frames * 99 / 100] / 1000.0,
            setup / divisor, clear / divisor, swap / divisor, completion);
    }

    public static void main(String[] args) throws Exception {
        final boolean legacy = args[0].equals("1.8.9");
        final Path directory = Path.of(args[1]);
        long swapAddress = 0;
        long otherAddress = 0;
        int computeInvocations = -1;
        int bedPrimitives = -1;
        int bedAlphaSamples = -1;
        int glyphSamples = -1;
        int worldAlphaSamples = -1;
        int screenEquipmentPrimitives = -1;
        int[] worldFramebufferResult = null;
        int[][] hudRasterResult = null;
        double[] worldClearResult = null;
        double[][] repeatedWorldClearResult = null;
        Runnable restoreScreenEquipmentHost = null;
        bew previousOptionsLegacyPlayer = null;
        gkx previousOptionsModernPlayer = null;
        if (legacy) {
            library(directory, "lwjgl64");
            bqs.i();
            GL11.clearCalls();
            WindowsContextImplementation.swap(peer);
        } else {
            library(directory, "glfw");
            library(directory, "lwjgl");
            library(directory, "lwjgl_opengl");
            GL11C.glClear(0);
            swapAddress = JNI.address(true);
            otherAddress = JNI.address(false);
            JNI.invokePV(2, swapAddress);
        }
        final boolean delayedHost = args.length > 3 && args[3].equals("bootstrap-delayed");
        System.out.println(delayedHost ? "ready delayed" : "ready " + gamma(legacy));
        final BufferedReader in = new BufferedReader(new InputStreamReader(System.in));
        for (String command; (command = in.readLine()) != null;) {
            if (legacy && command.startsWith("time-frames ")) {
                final String[] parts = command.split(" ");
                final int count = Integer.parseInt(parts[1]);
                if (count <= 0) throw new IllegalArgumentException(command);
                timeLegacyFrames(count, Integer.parseInt(parts[2]), Integer.parseInt(parts[3]),
                                 Boolean.parseBoolean(parts[4]), Integer.parseInt(parts[5]),
                                 Boolean.parseBoolean(parts[6]), Boolean.parseBoolean(parts[7]));
                continue;
            }
            if (command.startsWith("hud-list-count ")) {
                System.out.println(setHudListCount(Integer.parseInt(command.substring("hud-list-count ".length()))));
                continue;
            }
            if (legacy && command.startsWith("graphics-timing ")) {
                final String[] parts = command.split(" ");
                configureTimingSurface(Integer.parseInt(parts[2]), Integer.parseInt(parts[3]),
                                       Boolean.parseBoolean(parts[4]));
                if (Boolean.parseBoolean(parts[5])) {
                    // Match the initial GL values. Unseeded objects force the missing-state lookup path.
                    seedHudRasterCache(true, new int[]{0, 0x0201, 1, 0}, new int[]{0, 1, 0, 1, 0});
                    bfl.l = new bfl.d(0, 0, 0, 0);
                }
                playerSkeletonScene(true, 0);
                for (int i = 1; i < 32; ++i) {
                    double angle = i * Math.PI / 16;
                    double x = 8 * Math.cos(angle), z = 8 * Math.sin(angle);
                    radarEntity(true, RadarEntity.PLAYER, x, 0, z, x, 0, z);
                }
                prepareWorldProjection(true, 0);
                System.out.println(beginGraphics(true, 13, Boolean.parseBoolean(parts[1])));
                continue;
            }
            if (legacy && command.equals("timing-draw-counts")) {
                final int primitives = beginPrimitiveQuery();
                final int compute = beginWorldComputeQuery();
                fixtureSwap(true, 0);
                final int invocations = endWorldComputeQuery(compute);
                System.out.println(endPrimitiveQuery(primitives) + " " + invocations + " " + peer.getLong(0));
                continue;
            }
            if (legacy && command.equals("graphics-timing-info")) {
                System.out.println(timingGraphicsInfo());
                continue;
            }
            if (command.startsWith("start ")) {
                final String[] parts = command.split(" ");
                System.out.println(startClient(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2])));
                continue;
            }
            if (command.startsWith("start-detached ")) {
                System.out.println(startClientDetached(Integer.parseInt(command.substring("start-detached ".length()))));
                continue;
            }
            if (command.startsWith("gamma-set ")) {
                final double value = Double.parseDouble(command.substring("gamma-set ".length()));
                if (legacy) ave.S.t.aJ = (float) value;
                else flk.F.n.ck.k = Double.valueOf(value);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("gui-tick-set ")) {
                final int tick = Integer.parseInt(command.substring("gui-tick-set ".length()));
                if (legacy) ave.S.q.n = tick;
                else flk.F.m.am = tick;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("module14-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module14-config":
                        System.out.println(setModule14(Integer.parseInt(parts[1])));
                        break;
                    case "module14-scene":
                        module14Scene(legacy);
                        System.out.println("ok");
                        break;
                    case "module14-graphics":
                        System.out.println(beginGraphics(legacy, 10));
                        break;
                    case "module14-state":
                        System.out.println(Arrays.toString(module14GlState()));
                        break;
                    case "module14-partial":
                        radarView(legacy, 0, 0, Float.parseFloat(parts[1]), false);
                        System.out.println("ok");
                        break;
                    case "module14-translate":
                        GL11.glTranslatef(Float.parseFloat(parts[1]), Float.parseFloat(parts[2]), Float.parseFloat(parts[3]));
                        System.out.println("ok");
                        break;
                    case "module14-scale":
                        final float scale = Float.parseFloat(parts[1]);
                        GL11.nglScalef(scale, scale, scale, 0);
                        System.out.println("ok");
                        break;
                    case "module14-color3":
                        GL11.nglColor3f(0, 1, 0, 0);
                        System.out.println("ok");
                        break;
                    case "module14-color4":
                        GL11.nglColor4f(0, 1, 0, 0.25f, 0);
                        System.out.println("ok");
                        break;
                    case "module14-enable":
                        GL11.nglEnable(Integer.decode(parts[1]), 0);
                        System.out.println("ok");
                        break;
                    case "module14-disable":
                        GL11.nglDisable(Integer.decode(parts[1]), 0);
                        System.out.println("ok");
                        break;
                    default:
                        throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module3-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module3-config":
                        System.out.println(setModule3(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                      Integer.parseInt(parts[3])));
                        break;
                    case "module3-scene":
                        module3Scene(legacy);
                        System.out.println("ok");
                        break;
                    case "module3-target":
                        module3Target(legacy, Double.parseDouble(parts[1]),
                                      parts.length == 4 ? Double.parseDouble(parts[3]) : -5,
                                      Boolean.parseBoolean(parts[2]));
                        System.out.println("ok");
                        break;
                    case "module3-pixels":
                        System.out.println(Arrays.toString(module3Pixels()));
                        break;
                    case "module3-color":
                        System.out.println(Arrays.toString(module3Color(Integer.parseInt(parts[1]),
                                                                       Integer.parseInt(parts[2]))));
                        break;
                    case "module3-line-state":
                        System.out.println(module3LineStateRestored(legacy));
                        break;
                    case "module3-bob": {
                        final boolean enabled = Boolean.parseBoolean(parts[1]);
                        if (legacy) {
                            ave.S.ad = ave.S.h;
                            ave.S.t.d = enabled;
                            ave.S.o.module3ProbeCamera = enabled;
                            ave.S.o.module3CameraCalls = 0;
                            ave.S.o.module3BobbingSeen = true;
                        } else {
                            flk.F.u = flk.F.t;
                            flk.F.t.ch = flk.F.t.ci = 0.55f;
                            flk.F.n.viewBobbing.k = Boolean.valueOf(enabled);
                            flk.F.n.viewBobbing.reads = 0;
                        }
                        System.out.println("ok");
                        break;
                    }
                    case "module3-bob-state":
                        if (legacy) {
                            System.out.println(ave.S.o.module3CameraCalls + " " + ave.S.t.d + " " +
                                               ave.S.o.module3BobbingSeen);
                        } else {
                            System.out.println(flk.F.n.viewBobbing.reads + " " + flk.F.n.viewBobbing.k + " " +
                                               module3ProjectionUnchanged);
                        }
                        break;
                    case "module3-camera-throws":
                        ave.S.o.module3CameraThrows = Boolean.parseBoolean(parts[1]);
                        System.out.println("ok");
                        break;
                    case "module3-probe-angle":
                        ave.S.o.module3FixtureYaw = Float.parseFloat(parts[1]);
                        System.out.println("ok");
                        break;
                    case "module3-probe-pitch":
                        ave.S.ad.z = ave.S.ad.B = Float.parseFloat(parts[1]);
                        System.out.println("ok");
                        break;
                    case "module3-recompute":
                        final bfk cameraRenderer = ave.S.o;
                        System.out.println(cameraRenderer.module3Partial + " " + cameraRenderer.module3Pass + " " +
                                           cameraRenderer.module3Yaw + " " + cameraRenderer.module3Pitch + " " +
                                           cameraRenderer.module3Distance + " " + cameraRenderer.module3OuterYaw + " " +
                                           cameraRenderer.module3OuterPitch + " " + cameraRenderer.module3OuterDistance);
                        break;
                    case "module3-depth-again":
                        GL11.nglClear(0x100, 0);
                        System.out.println("ok");
                        break;
                    case "module3-depth-state":
                        System.out.println(exchangeWorldDepthFlags(-1));
                        break;
                    case "module3-clear":
                        setCullCache(legacy, prepareGraphics(false, false, false, false));
                        final boolean worldPass = parts.length == 2 && parts[1].equals("world");
                        final boolean reverseBlend = parts.length == 2 && parts[1].equals("line-reverse");
                        final boolean tracer = worldPass || reverseBlend || (parts.length == 2 && parts[1].equals("line"));
                        if (tracer) prepareModule3LineState(legacy);
                        if (reverseBlend) seedWorldGlyphState(false);
                        if (legacy && tracer) {
                            auz.b.put(0, identity);
                            if (ave.S.t.d) auz.b.put(12, 0.15f);
                            auz.b.put(13, -ave.S.ad.aS());
                            auz.b.put(14, -0.15f);
                            auz.c.put(0, perspective);
                            if (worldPass) ave.S.o.a(1, ave.S.Y.c, 0);
                            else GL11.nglClear(0x100, 0);
                        } else if (tracer) {
                            final Matrix4f projection = new Matrix4f(perspective);
                            RenderSystem.projectionMatrix = projection;
                            GL11C.glClear(0x100);
                            module3ProjectionUnchanged = RenderSystem.projectionMatrix == projection;
                            RenderSystem.projectionMatrix = new Matrix4f(identity);
                        } else {
                            prepareTrajectoryProjection(legacy, true);
                            if (parts.length == 2 && parts[1].equals("hud-depth")) {
                                // HUD cache depth clears use the write mask present at swap.
                                exchangeWorldDepthFlags(3);
                            }
                        }
                        System.out.println("ok");
                        break;
                    default:
                        throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("hud-theme ")) {
                System.out.println(setHudTheme(Integer.parseInt(command.substring(10))));
                continue;
            }
            if (command.startsWith("hud-display ")) {
                final String[] parts = command.split(" ");
                displaySize(legacy, Integer.parseInt(parts[1]), Integer.parseInt(parts[2]));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("hud-viewport ")) {
                final String[] parts = command.split(" ");
                setHudViewport(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("hud-expect-viewport ")) {
                final String[] parts = command.split(" ");
                final int width = Integer.parseInt(parts[1]);
                final int height = Integer.parseInt(parts[2]);
                if (width < 5 || height < 5) throw new IllegalArgumentException(command);
                expectHudSwapViewport(width, height);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("world-outline-size ")) {
                final String[] parts = command.split(" ");
                if (legacy) {
                    avr.width = Double.parseDouble(parts[1]);
                    avr.height = Double.parseDouble(parts[2]);
                } else {
                    flk.F.S.u = Integer.parseInt(parts[1]);
                    flk.F.S.v = Integer.parseInt(parts[2]);
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("hud-status ")) {
                System.out.println(setHudStatus(Integer.parseInt(command.substring(11))));
                continue;
            }
            if (command.startsWith("hud-list ")) {
                System.out.println(setHudList(Integer.parseInt(command.substring(9))));
                continue;
            }
            if (command.startsWith("hud-list-live ")) {
                System.out.println(setHudListLive(Integer.parseInt(command.substring("hud-list-live ".length()))));
                continue;
            }
            if (command.startsWith("hud-list-details ")) {
                final String[] parts = command.split(" ", 5);
                System.out.println(setHudListDetails(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                    parts[3].equals("-") ? null : parts[3], parts[4].equals("-") ? null : parts[4]));
                continue;
            }
            if (command.startsWith("hud-module-key ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudModuleKey(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("misplace-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setMisplace(Integer.parseInt(parts[1]), Float.parseFloat(parts[2]),
                                               Float.parseFloat(parts[3])));
                continue;
            }
            if (command.startsWith("hud-header ")) {
                System.out.println(setHudHeader(Integer.parseInt(command.substring(11))));
                continue;
            }
            if (command.startsWith("hud-unread ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudUnread(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2]),
                                                Boolean.parseBoolean(parts[3]),
                                                parts.length > 4 ? Float.parseFloat(parts[4]) : 0.5f,
                                                parts.length > 5 ? Integer.parseInt(parts[5], 16) : 0x00ffff,
                                                parts.length > 6 ? Float.parseFloat(parts[6]) : 0.0f));
                continue;
            }
            if (command.startsWith("panel-badge-pixels ")) {
                final String[] parts = command.split(" ");
                System.out.println(Arrays.toString(panelBadgePixels(
                        Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                        Integer.parseInt(parts[3]), Integer.parseInt(parts[4]))));
                continue;
            }
            if (command.startsWith("hud-panel-settings ")) {
                System.out.println(setHudPanelSettings(Integer.parseInt(command.substring("hud-panel-settings ".length()))));
                continue;
            }
            if (command.startsWith("hud-inventory ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudInventoryHint(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                        Integer.parseInt(parts[3]), Integer.parseInt(parts[4]),
                                                        Integer.parseInt(parts[5])));
                continue;
            }
            if (command.startsWith("hud-watch-inventory ")) {
                System.out.println(watchHudInventory(Integer.parseInt(command.substring(20))));
                continue;
            }
            if (command.startsWith("hud-radar ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudRadar(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                              Boolean.parseBoolean(parts[3]), Float.parseFloat(parts[4]),
                                              Integer.parseInt(parts[5])));
                continue;
            }
            if (command.startsWith("hud-radar-policy ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudRadarPolicy(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("fireball-warning ")) {
                final String[] parts = command.split(" ");
                System.out.println(setFireballWarning(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2]),
                                                      Boolean.parseBoolean(parts[3]), Float.parseFloat(parts[4]),
                                                      Float.parseFloat(parts[5]), parts.length > 6 && parts[6].equals("empty")));
                continue;
            }
            if (command.startsWith("warning-scene ") || command.startsWith("warning-entities ")) {
                warningScene(legacy, command.substring(command.indexOf(' ') + 1), command.startsWith("warning-scene "));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("warning-camera-x ")) {
                final String[] parts = command.split(" ");
                radarPosition(legacy ? ave.S.ad : flk.F.u, Double.parseDouble(parts[1]), 0, 0,
                              Double.parseDouble(parts[2]), 0, 0);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("warning-eye-height ")) {
                final String[] parts = command.split(" ");
                flk.F.u.eyeHeight = Float.parseFloat(parts[1]);
                flk.F.t.eyeHeight = Float.parseFloat(parts[2]);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("warning-position ")) {
                final String[] parts = command.split(" ");
                final Object entity = legacy ? ave.S.f.f.get(0) : flk.F.s.entities.get(0);
                radarPosition(entity, Double.parseDouble(parts[1]), 0, Double.parseDouble(parts[2]),
                              Double.parseDouble(parts[3]), 0, Double.parseDouble(parts[4]));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("warning-velocity ") || command.startsWith("warning-bounds ")) {
                final String[] parts = command.split(" ");
                final double x = Double.parseDouble(parts[1]);
                final double z = Double.parseDouble(parts[2]);
                final boolean velocity = parts[0].equals("warning-velocity");
                if (legacy) {
                    final pk entity = ave.S.f.f.get(0);
                    if (velocity) {
                        entity.v = x;
                        entity.x = z;
                    } else {
                        entity.f = new aug(x, 0, z);
                    }
                } else {
                    final bum entity = flk.F.s.entities.get(0);
                    if (velocity) entity.az = new fbb(x, 0, z);
                    else entity.aC = new faw(x, 0, z);
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("bed-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setBedLabels(Integer.parseInt(values[1]), values.length > 2 ? Integer.parseInt(values[2]) : 0));
                continue;
            }
            if (command.startsWith("bed-pixel ")) {
                final String[] coordinates = command.split(" ");
                System.out.println(bedPixel(Integer.parseInt(coordinates[1]), Integer.parseInt(coordinates[2])));
                continue;
            }
            if (command.startsWith("hud-progress-alpha ")) {
                final String[] coordinates = command.split(" ");
                System.out.println(Arrays.toString(hudProgressAlpha(Integer.parseInt(coordinates[1]),
                                                                    Integer.parseInt(coordinates[2]))));
                continue;
            }
            if (command.startsWith("bed-scene ")) {
                bedScene(legacy, BedFixture.valueOf(command.substring("bed-scene ".length())));
                System.out.println("ok");
                continue;
            }
            if (command.equals("bed-arrow-peer")) {
                radarEntity(legacy, RadarEntity.PLAYER, 25, 64, -30, 25, 64, -30);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("bed-player-x ")) {
                final String[] values = command.split(" ");
                final double current = Double.parseDouble(values[1]);
                final double previous = Double.parseDouble(values[2]);
                if (legacy) {
                    ave.S.h.s = current;
                    ave.S.h.P = previous;
                } else {
                    flk.F.t.t = new fbb(current, flk.F.t.t.e, flk.F.t.t.f);
                    flk.F.t.K = previous;
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("render-partial ")) {
                final float partial = Float.parseFloat(command.substring("render-partial ".length()));
                if (legacy) ave.S.Y.c = partial;
                else flk.F.T.d = partial;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("render-timer ")) {
                final boolean present = Boolean.parseBoolean(command.substring("render-timer ".length()));
                if (legacy) ave.S.Y = present ? new avl() : null;
                else flk.F.T = present ? new fla.b() : null;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("drops-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setDroppedItems(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                   Integer.parseInt(parts[3]), Boolean.parseBoolean(parts[4]),
                                                   Integer.parseInt(parts[5]), Float.parseFloat(parts[6]),
                                                   Integer.parseInt(parts[7])));
                continue;
            }
            if (command.startsWith("blocks-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setBlockHighlights(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                       Integer.parseInt(parts[3]), Integer.parseInt(parts[4]),
                                                       Float.parseFloat(parts[5]), Boolean.parseBoolean(parts[6])));
                continue;
            }
            if (command.startsWith("trajectory-scene ")) {
                final String scene = command.substring("trajectory-scene ".length());
                switch (scene) {
                    case "entity": trajectoryScene(legacy, TrajectoryScene.ENTITY); break;
                    case "block": trajectoryScene(legacy, TrajectoryScene.BLOCK); break;
                    case "miss": trajectoryScene(legacy, TrajectoryScene.MISS); break;
                    case "empty": trajectoryScene(legacy, TrajectoryScene.EMPTY); break;
                    case "flying": trajectoryScene(legacy, TrajectoryScene.FLYING); break;
                    default: throw new IllegalArgumentException(scene);
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("trajectory-config ")) {
                System.out.println(setTrajectory(Integer.parseInt(command.substring("trajectory-config ".length()))));
                continue;
            }
            if (command.startsWith("position-trail-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPositionTrail(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                    Integer.parseInt(parts[3]), Integer.parseInt(parts[4]),
                                                    Boolean.parseBoolean(parts[5]), Boolean.parseBoolean(parts[6]),
                                                    Boolean.parseBoolean(parts[7])));
                continue;
            }
            if (command.startsWith("position-trail-policy ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPositionTrailPolicy(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("position-trail-test-active ")) {
                System.out.println(setPositionTrailTestActive(
                    Boolean.parseBoolean(command.substring("position-trail-test-active ".length()))));
                continue;
            }
            if (command.startsWith("native-delay-backtrack ")) {
                final String[] parts = command.split(" ");
                System.out.println(setBacktrack(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                               Float.parseFloat(parts[3]), Float.parseFloat(parts[4])));
                continue;
            }
            if (command.startsWith("native-delay-lag-range ")) {
                final String[] parts = command.split(" ");
                System.out.println(setLagRange(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("native-delay-peer ")) {
                final double z = Double.parseDouble(command.substring("native-delay-peer ".length()));
                final Object target = legacy ? ave.S.f.f.get(1) : flk.F.s.entities.get(1);
                radarPosition(target, 0, 0, z, 0, 0, z);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("position-trail-move ")) {
                final String[] parts = command.split(" ");
                final double x = Double.parseDouble(parts[1]);
                final double z = Double.parseDouble(parts[2]);
                radarPosition(legacy ? ave.S.h : flk.F.t, x, 0, z, x, 0, z);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("position-trail-timers ")) {
                final String[] parts = command.split(" ");
                final int age = Integer.parseInt(parts[1]);
                final int lastAttack = Integer.parseInt(parts[2]);
                final int hurt = Integer.parseInt(parts[3]);
                if (legacy) {
                    ave.S.h.W = age;
                    ave.S.h.bl = lastAttack;
                    ave.S.h.au = hurt;
                } else {
                    flk.F.t.af = age;
                    flk.F.t.cc = lastAttack;
                    flk.F.t.aN = hurt;
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-skeleton-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerSkeleton(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                      Boolean.parseBoolean(parts[3]), Boolean.parseBoolean(parts[4])));
                continue;
            }
            if (command.startsWith("player-skeleton-config-v2 ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerSkeletonV2(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                       Boolean.parseBoolean(parts[3]), Boolean.parseBoolean(parts[4])));
                continue;
            }
            if (command.startsWith("player-boxes-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerBoxes(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                   Boolean.parseBoolean(parts[3]), Boolean.parseBoolean(parts[4])));
                continue;
            }
            if (command.startsWith("player-model-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerModel(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                   Boolean.parseBoolean(parts[3]), Boolean.parseBoolean(parts[4]),
                                                   Float.parseFloat(parts[5])));
                continue;
            }
            if (command.startsWith("player-model-head ") || command.startsWith("player-model-swing ")) {
                final String[] parts = command.split(" ");
                final boolean swing = parts[0].equals("player-model-swing");
                final float current = Float.parseFloat(parts[1]), previous = Float.parseFloat(parts[2]);
                if (legacy) {
                    final pr peer = (pr) ave.S.f.f.get(1);
                    if (swing) {
                        peer.az = current;
                        peer.ay = previous;
                    } else {
                        peer.aK = current;
                        peer.aL = previous;
                    }
                } else {
                    final bvi peer = (bvi) flk.F.s.entities.get(1);
                    if (swing) {
                        peer.aR = current;
                        peer.aQ = previous;
                    } else {
                        peer.aZ = current;
                        peer.ba = previous;
                    }
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-tags-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerTags(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("player-tags-equipment ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerTagEquipment(Integer.parseInt(parts[1])));
                continue;
            }
            if (command.startsWith("player-tags-equipment-v2 ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerTagEquipmentV2(Integer.parseInt(parts[1])));
                continue;
            }
            if (command.startsWith("player-screen-equipment-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerScreenEquipment(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("player-screen-overlay-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerScreenOverlay(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                          Float.parseFloat(parts[3])));
                continue;
            }
            if (command.startsWith("player-screen-overlay-v2 ")) {
                final String[] parts = command.split(" ");
                System.out.println(setPlayerScreenOverlayV2(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                    Integer.parseInt(parts[3]), Float.parseFloat(parts[4]), Float.parseFloat(parts[5]),
                    Float.parseFloat(parts[6]), Float.parseFloat(parts[7]), Float.parseFloat(parts[8])));
                continue;
            }
            if (command.startsWith("screen-box-pixels ")) {
                final String[] parts = command.split(" ");
                System.out.println(Arrays.toString(screenBoxPixels(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]))));
                continue;
            }
            if (command.startsWith("screen-equipment-host ")) {
                if (restoreScreenEquipmentHost != null) throw new IllegalStateException(command);
                restoreScreenEquipmentHost = suspendScreenEquipmentHost(legacy, command.split(" ")[1]);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("hud-scene-layer-live-objects ")) {
                final String[] parts = command.split(" ");
                System.out.println(liveHudSceneLayerObjects(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("player-screen-health ")) {
                final String[] parts = command.split(" ");
                final float health = Float.parseFloat(parts[1]);
                final float maximum = Float.parseFloat(parts[2]);
                final float absorption = Float.parseFloat(parts[3]);
                if (legacy) {
                    final wn peer = (wn) ave.S.f.f.get(1);
                    peer.health = health;
                    peer.maximumHealth = maximum;
                    peer.absorption = absorption;
                } else {
                    final coy peer = (coy) flk.F.s.entities.get(1);
                    peer.health = health;
                    peer.maximumHealth = maximum;
                    peer.absorption = absorption;
                }
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-screen-health-reads")) {
                final int local = legacy ? ave.S.h.healthReads : flk.F.t.healthReads;
                final int peer = legacy ? ((wn) ave.S.f.f.get(1)).healthReads : ((coy) flk.F.s.entities.get(1)).healthReads;
                System.out.println(Arrays.toString(new int[]{local, peer}));
                continue;
            }
            if (command.startsWith("player-tags-armor ")) {
                final String armor = command.substring("player-tags-armor ".length());
                final boolean leather = armor.equals("dyed") || armor.equals("enchanted");
                final boolean rounded = armor.equals("chain-rounded");
                final boolean chain = armor.equals("chain") || rounded;
                final int slot = chain ? 2 : 3;
                if (legacy) {
                    final wm inventory = ((wn) ave.S.f.f.get(1)).bi;
                    Arrays.fill(inventory.armor, null);
                    if (!armor.equals("empty")) {
                        final yj.a material = leather ? yj.a.LEATHER : chain ? yj.a.CHAIN : yj.a.DIAMOND;
                        final zx stack = new zx(FixtureItem.EMPTY, new yj(material));
                        if (leather) stack.armorDye = 0x22b644;
                        if (armor.equals("enchanted")) { stack.armorProtection = 4; stack.armorUnbreaking = 3; }
                        inventory.armor[slot] = stack;
                    }
                } else {
                    final cox inventory = ((coy) flk.F.s.entities.get(1)).g;
                    Arrays.fill(inventory.armor, null);
                    if (!armor.equals("empty")) {
                        final int repair = leather ? 0x3b2 : chain ? 0x34a : 0x344;
                        final double rating = rounded ? Math.nextDown(4.0) : chain ? 5.5 : 0.0;
                        final cwq stack = new cwq(FixtureItem.EMPTY, new cup(repair, rating));
                        if (leather) stack.armorDye = 0x22b644;
                        if (armor.equals("enchanted")) { stack.armorProtection = 4; stack.armorUnbreaking = 3; }
                        inventory.armor[slot] = stack;
                    }
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-tags-held-stack ")) {
                final String[] parts = command.split(" ");
                final int slot = Integer.parseInt(parts[1]);
                final PlayerTagHeldItem item = PlayerTagHeldItem.valueOf(parts[2]);
                if (legacy) ((wn) ave.S.f.f.get(1)).bi.slots[slot] = item.legacyStack();
                else ((coy) flk.F.s.entities.get(1)).g.slots[slot] = item.modernStack();
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-tags-held-slot ")) {
                final int slot = Integer.parseInt(command.substring("player-tags-held-slot ".length()));
                if (legacy) ((wn) ave.S.f.f.get(1)).bi.c = slot;
                else ((coy) flk.F.s.entities.get(1)).g.j = slot;
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-tags-held-reads")) {
                System.out.println(legacy ? ((wn) ave.S.f.f.get(1)).bi.selectedStackReads
                                          : ((coy) flk.F.s.entities.get(1)).g.selectedStackReads);
                continue;
            }
            if (command.equals("player-tags-read-order-start")) {
                final Object player = legacy ? ave.S.f.f.get(1) : flk.F.s.entities.get(1);
                final Object inventory = legacy ? ((wn) player).bi : ((coy) player).g;
                playerTagReads = new PlayerTagReads(player, inventory, new ArrayList<>());
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-tags-read-order")) {
                System.out.println(String.join(",", playerTagReads.events()));
                playerTagReads = null;
                continue;
            }
            if (command.equals("player-tags-detach-on-enumeration")) {
                playerTagWorldToDetach = legacy ? ave.S.f : flk.F.s;
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-tags-restore-host")) {
                final boolean detached = restorePlayerTagHost != null &&
                    (legacy ? ave.S.h == null && ave.S.ad == null : flk.F.t == null && flk.F.u == null);
                if (restorePlayerTagHost != null) restorePlayerTagHost.run();
                restorePlayerTagHost = null;
                playerTagWorldToDetach = null;
                System.out.println(detached);
                continue;
            }
            if (command.equals("player-tags-held-read-failure")) {
                if (legacy) ((wn) ave.S.f.f.get(1)).bi.failLastSlot = true;
                else ((coy) flk.F.s.entities.get(1)).g.failLastSlot = true;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-tags-peer ")) {
                final String[] parts = command.split(" ");
                final double depth = Double.parseDouble(parts[1]);
                final float health = Float.parseFloat(parts[2]), absorption = Float.parseFloat(parts[3]);
                final boolean scoreboard = Boolean.parseBoolean(parts[4]);
                final double previousY = parts.length > 5 ? Double.parseDouble(parts[5]) : 0;
                final double currentY = parts.length > 6 ? Double.parseDouble(parts[6]) : 0;
                if (legacy) {
                    final wn peer = (wn) ave.S.f.f.get(1);
                    radarPosition(peer, 0.15, currentY, depth, 0.15, previousY, depth);
                    peer.health = health;
                    peer.absorption = absorption;
                    peer.belowName = scoreboard;
                } else {
                    final coy peer = (coy) flk.F.s.entities.get(1);
                    radarPosition(peer, 0.15, currentY, depth, 0.15, previousY, depth);
                    peer.health = health;
                    peer.absorption = absorption;
                    peer.belowName = scoreboard;
                }
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-tags-no-display")) {
                flk.F.s.entities.get(1).radarDisplayName = null;
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-tags-no-style")) {
                flk.F.s.entities.get(1).radarDisplayName = new wp("Peer", null, List.of()) {
                    @Override xm a() { return null; }
                };
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-tags-unready")) {
                if (legacy) {
                    final wn peer = new wn() {
                        @Override float bu() { throw new IllegalStateException("unreadable maximum health"); }
                    };
                    radarPosition(peer, 0, 0, -8, 0, 0, -8);
                    ave.S.f.f.add(peer);
                } else {
                    final gku peer = new gku() {
                        @Override float eS() { throw new IllegalStateException("unreadable maximum health"); }
                    };
                    radarPosition(peer, 0, 0, -8, 0, 0, -8);
                    flk.F.s.entities.add(peer);
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-tags-draw-state ")) {
                final String[] parts = command.split(" ");
                System.out.println(immediateTagDrawState(Boolean.parseBoolean(parts[1]),
                    Integer.parseInt(parts[2]), Integer.parseInt(parts[3]),
                    Integer.parseInt(parts[4]), Integer.parseInt(parts[5])));
                continue;
            }
            if (command.startsWith("player-tags-score-slot ")) {
                fbx.c = Boolean.parseBoolean(command.substring("player-tags-score-slot ".length())) ? fbx.belowName : null;
                System.out.println("ok");
                continue;
            }
            if (command.equals("player-tags-alternate")) {
                radarEntity(legacy, RadarEntity.PLAYER, 0, 0, -8, 0, 0, -8);
                if (legacy) {
                    ave.S.f.f.get(2).radarName = "HiddenPeer";
                } else {
                    flk.F.s.entities.get(2).radarName = "HiddenPeer";
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-skeleton-scene ")) {
                playerSkeletonScene(legacy, Double.parseDouble(command.substring("player-skeleton-scene ".length())));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-layer-font ")) {
                final boolean available = Boolean.parseBoolean(command.substring("player-layer-font ".length()));
                if (legacy) ave.S.k = available ? new avn() : null;
                else flk.F.h = available ? new fod() : null;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-skeleton-pose ")) {
                playerSkeletonPose(legacy, Boolean.parseBoolean(command.substring("player-skeleton-pose ".length())));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("player-skeleton-peer ")) {
                final String state = command.substring("player-skeleton-peer ".length());
                if (legacy) {
                    final pk peer = ave.S.f.f.get(1);
                    peer.I = state.equals("dead");
                    peer.invisible = state.equals("invisible");
                } else {
                    final bvi peer = (bvi) flk.F.s.entities.get(1);
                    peer.be = state.equals("dead");
                    peer.invisible = state.equals("invisible");
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("trajectory-palette ")) {
                System.out.println(setTrajectoryPalette(Integer.parseInt(command.substring("trajectory-palette ".length()))));
                continue;
            }
            if (command.startsWith("associated-eye-height ")) {
                final float height = Float.parseFloat(command.substring("associated-eye-height ".length()));
                if (legacy) ave.S.f.f.get(1).eyeHeight = height;
                else flk.F.s.entities.get(1).eyeHeight = height;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("associated-marker ")) {
                System.out.println(setAssociatedMarker(Integer.parseInt(command.substring("associated-marker ".length()))));
                continue;
            }
            if (command.startsWith("tracked-association ")) {
                System.out.println(setTrackedAssociation(Integer.parseInt(command.substring("tracked-association ".length()))));
                continue;
            }
            if (command.startsWith("tracked-activity ")) {
                System.out.println(setTrackedActivity(Long.parseLong(command.substring("tracked-activity ".length()))));
                continue;
            }
            if (command.startsWith("tracked-block ")) {
                final boolean block = command.endsWith("true");
                if (legacy) ave.S.s = block ? auh.block(new aui(1, 64, 0), new cj(1, 64, 0)) : null;
                else flk.F.w = block ? new fax(new fbb(1, 64, 0), new ji(1, 64, 0), jn.WEST) : null;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("tracked-turn ")) {
                System.out.println(setTrackedTurn(Integer.parseInt(command.substring("tracked-turn ".length()))));
                continue;
            }
            if (command.startsWith("tracked-angles ")) {
                final String[] parts = command.split(" ");
                final float yaw = Float.parseFloat(parts[1]), pitch = Float.parseFloat(parts[2]);
                if (legacy) {
                    ave.S.h.y = yaw;
                    ave.S.h.z = pitch;
                } else {
                    flk.F.t.aA = yaw;
                    flk.F.t.aB = pitch;
                }
                System.out.println("ok");
                continue;
            }
            if (command.equals("tracked-angles")) {
                System.out.println(legacy ? ave.S.h.y + " " + ave.S.h.z : flk.F.t.aA + " " + flk.F.t.aB);
                continue;
            }
            if (command.startsWith("view-config ")) {
                final String[] parts = command.split(" ");
                System.out.println(setViewOverride(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2])));
                continue;
            }
            if (command.startsWith("view-distance ")) {
                final String[] parts = command.split(" ");
                System.out.println(setViewDistance(true, Float.parseFloat(parts[1]),
                                                   Boolean.parseBoolean(parts[2]), Boolean.parseBoolean(parts[3])));
                continue;
            }
            if (command.startsWith("view-blocked ")) {
                ave.S.f.viewBlocked = command.endsWith("true");
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("view-ray-unavailable ")) {
                ave.S.f.viewRayUnavailable = command.endsWith("true");
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("view-native-z ")) {
                ave.S.renderer.nativeCameraZ = Float.parseFloat(command.substring("view-native-z ".length()));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("view-debug ")) {
                ave.S.t.aH = command.endsWith("true");
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("view-marker ")) {
                final float marker = Float.parseFloat(command.substring("view-marker ".length()));
                final float beforeYaw = ave.S.aa.e;
                final float beforePitch = ave.S.aa.f;
                GL11.resetCameraTransforms();
                bfl.b(marker, marker, marker);
                System.out.println(beforeYaw + " " + beforePitch + " " + ave.S.aa.e + " " + ave.S.aa.f);
                continue;
            }
            if (command.startsWith("secondary-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setSecondaryAssociation(Integer.parseInt(values[1]),
                    values.length > 2 && Boolean.parseBoolean(values[2])));
                continue;
            }
            if (command.startsWith("secondary-window-actions ")) {
                System.out.println(setSecondaryWindowActions(Integer.parseInt(command.substring("secondary-window-actions ".length()))));
                continue;
            }
            if (command.startsWith("secondary-window-reset ")) {
                resetSecondaryWindowEvents(Integer.parseInt(command.substring("secondary-window-reset ".length())));
                System.out.println("ok");
                continue;
            }
            if (command.equals("secondary-window-events") || command.equals("secondary-window-events pump")) {
                System.out.println(Arrays.toString(secondaryWindowEvents(command.endsWith("pump"))));
                continue;
            }
            if (command.startsWith("blocking-axe-config ")) {
                System.out.println(setBlockingAxe(Integer.parseInt(command.substring("blocking-axe-config ".length()))));
                continue;
            }
            if (command.startsWith("blocking-axe-buckets-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setBlockingAxeBuckets(Integer.parseInt(values[1]), Float.parseFloat(values[2])));
                continue;
            }
            if (command.startsWith("blocking-axe-selection-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setBlockingAxeSelection(Integer.parseInt(values[1]), Integer.parseInt(values[2])));
                continue;
            }
            if (command.startsWith("blocking-axe-selection-scene ")) {
                final boolean tool = command.endsWith("tool");
                radarScene(legacy, "primary");
                if (legacy) AutoItemSelectionFixture.legacyScene(ave.S, tool, ave.S.h);
                else AutoItemSelectionFixture.modernScene(flk.F, tool, flk.F.t);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("blocking-axe-selection-mining ")) {
                final String[] values = command.split(" ");
                final boolean mining = Boolean.parseBoolean(values[1]);
                final boolean sneaking = Boolean.parseBoolean(values[2]);
                if (legacy) {
                    ave.S.c.h = mining;
                    ave.S.h.sneaking = sneaking;
                } else {
                    flk.F.r.i = mining;
                    flk.F.t.selectionSneak = sneaking;
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("blocking-axe-hold-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setBlockingAxeHold(Integer.parseInt(values[1]), Integer.parseInt(values[2])));
                continue;
            }
            if (command.equals("blocking-axe-hold-scene")) {
                module39Scene(legacy);
                if (legacy) {
                    ave.S.h.bi.slots[5] = ave.S.h.bi.slots[7];
                    radarPosition(ave.S.f.f.get(1), 2.5, 64, 0.5, 2.5, 64, 0.5);
                } else {
                    flk.F.t.g.slots[5] = flk.F.t.g.slots[7];
                    radarPosition(flk.F.s.entities.get(1), 2.5, 64, 0.5, 2.5, 64, 0.5);
                }
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("blocking-axe-hold-state ")) {
                final String[] values = command.split(" ");
                final int age = Integer.parseInt(values[1]);
                final int lastAttack = Integer.parseInt(values[2]);
                final float yaw = Float.parseFloat(values[3]);
                final boolean held = Boolean.parseBoolean(values[4]);
                if (legacy) {
                    AutoItemHoldFixture.legacyState(ave.S.h, (pr) ave.S.f.f.get(1), age, lastAttack, yaw, held);
                } else {
                    AutoItemHoldFixture.modernState(flk.F.t, (bvi) flk.F.s.entities.get(1), age, lastAttack, yaw, held);
                }
                System.out.println("ok");
                continue;
            }
            if (command.equals("blocking-axe-hold-pump")) {
                System.out.println(pumpFixtureRightButton());
                continue;
            }
            if (command.startsWith("blocking-axe-buckets-scene ")) {
                final boolean lava = command.endsWith("lava");
                radarScene(legacy, "primary");
                if (legacy) {
                    AutoItemBucketsFixture.legacyScene(ave.S, lava, ave.S.h, (wn) ave.S.f.f.get(1));
                } else {
                    AutoItemBucketsFixture.modernScene(flk.F, lava, flk.F.t, (coy) flk.F.s.entities.get(1));
                }
                System.out.println("ok");
                continue;
            }
            if (command.equals("blocking-axe-buckets-mouse")) {
                final int[] counts = bucketMouseCounts();
                System.out.println(counts[0] + " " + counts[1]);
                continue;
            }
            if (command.startsWith("module26-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module26-config":
                        System.out.println(setModule26(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                            parts.length > 3 ? parts[3] : null));
                        break;
                    case "module26-scene":
                        if (legacy) {
                            final wm inventory = ave.S.h.bi;
                            final int[] ids = {346, 344, 368, 322, 770};
                            Arrays.fill(inventory.slots, null);
                            inventory.slots[0] = new zx(FixtureItem.WRONG_EFFECT);
                            inventory.slots[1] = new zx(FixtureItem.SPLASH);
                            for (int slot = 0; slot < ids.length; ++slot) {
                                inventory.slots[slot + 2] = new zx(FixtureItem.EMPTY, new zw(ids[slot]));
                            }
                            inventory.c = 7;
                        } else {
                            final cox inventory = flk.F.t.g;
                            final int[] ids = {980, 960, 1042, 915, 1156};
                            Arrays.fill(inventory.slots, null);
                            inventory.slots[0] = new cwq(FixtureItem.WRONG_EFFECT);
                            inventory.slots[1] = new cwq(FixtureItem.SPLASH);
                            for (int slot = 0; slot < ids.length; ++slot) {
                                inventory.slots[slot + 2] = new cwq(FixtureItem.EMPTY, new cwm(ids[slot]));
                            }
                            inventory.j = 7;
                        }
                        System.out.println("ok");
                        break;
                    case "module26-health":
                        final float health = Float.parseFloat(parts[1]);
                        if (legacy) ave.S.h.health = health;
                        else flk.F.t.health = health;
                        System.out.println("ok");
                        break;
                    case "module26-selected":
                        final int selected = Integer.parseInt(parts[1]);
                        if (legacy) ave.S.h.bi.c = selected;
                        else flk.F.t.g.j = selected;
                        System.out.println("ok");
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("mushroom-stew-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setMushroomStew(Integer.parseInt(values[1]), Integer.parseInt(values[2]),
                    Integer.parseInt(values[3]), Integer.parseInt(values[4]), Integer.parseInt(values[5])));
                continue;
            }
            if (command.equals("mushroom-stew-scene")) {
                mushroomStewScene(legacy);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("mushroom-stew-health ")) {
                final String[] values = command.split(" ");
                final float current = Float.parseFloat(values[1]);
                final float maximum = Float.parseFloat(values[2]);
                if (legacy) {
                    ave.S.h.health = current;
                    ave.S.h.maximumHealth = maximum;
                } else {
                    flk.F.t.health = current;
                    flk.F.t.maximumHealth = maximum;
                }
                System.out.println("ok");
                continue;
            }
            if (command.equals("mushroom-stew-drop")) {
                System.out.println(legacy ? (ave.S.t.ax[9].h ? 1 : 0) + " " + ave.S.t.ax[9].i
                                           : (flk.F.n.V[9].p ? 1 : 0) + " " + flk.F.n.V[9].q);
                continue;
            }
            if (command.startsWith("offhand-totem-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setOffhandTotem(Integer.parseInt(values[1]), Integer.parseInt(values[2]),
                    Integer.parseInt(values[3])));
                continue;
            }
            if (command.equals("offhand-totem-scene")) {
                radarScene(legacy, "empty");
                offhandTotem = new AutoTotemFixture(legacy);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("offhand-totem-health ")) {
                final String[] values = command.split(" ");
                offhandTotem.health(Float.parseFloat(values[1]), Float.parseFloat(values[2]));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("offhand-totem-effects ")) {
                final String[] values = command.split(" ");
                offhandTotem.effects(Boolean.parseBoolean(values[1]), Boolean.parseBoolean(values[2]));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("offhand-totem-reference ")) {
                final String[] values = command.split(" ");
                offhandTotem.reference(values[1], Boolean.parseBoolean(values[2]));
                System.out.println("ok");
                continue;
            }
            if (command.equals("offhand-totem-empty-after-swap")) {
                offhandTotem.emptyAfterSwap();
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("offhand-totem-clear ")) {
                prepareWorldProjection(legacy, Integer.parseInt(command.substring("offhand-totem-clear ".length())));
                System.out.println("ok");
                continue;
            }
            if (command.equals("offhand-totem-state")) {
                System.out.println(offhandTotem.state());
                continue;
            }
            if (command.startsWith("debug ")) {
                System.out.println(debugCommand(command.substring("debug ".length())));
                continue;
            }
            if (command.startsWith("module39-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setModule39(Integer.parseInt(values[1]),
                                               values.length > 2 ? Integer.parseInt(values[2]) : 0));
                continue;
            }
            if (command.equals("module39-scene")) {
                module39Scene(legacy);
                System.out.println("ok");
                continue;
            }
            if (command.equals("module39-use")) {
                System.out.println(legacy ? (ave.S.t.ax[1].h ? 1 : 0) + " " + ave.S.t.ax[1].i
                                           : (flk.F.n.V[1].p ? 1 : 0) + " " + flk.F.n.V[1].q);
                continue;
            }
            if (command.startsWith("blocking-axe-target ")) {
                final boolean blocking = Boolean.parseBoolean(command.substring("blocking-axe-target ".length()));
                if (legacy) ((wn) ave.S.f.f.get(1)).blocking = blocking;
                else ((bvi) flk.F.s.entities.get(1)).blocking = blocking;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("blocking-axe-slot ")) {
                final int slot = Integer.parseInt(command.substring("blocking-axe-slot ".length()));
                if (legacy) ave.S.h.bi.c = slot;
                else flk.F.t.g.j = slot;
                System.out.println("ok");
                continue;
            }
            if (command.equals("blocking-axe-slot")) {
                System.out.println(legacy ? ave.S.h.bi.c : flk.F.t.g.j);
                continue;
            }
            if (command.startsWith("reach-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setReachRange(Boolean.parseBoolean(values[1]), Float.parseFloat(values[2]),
                    Float.parseFloat(values[3])));
                continue;
            }
            if (command.equals("reach-range")) {
                System.out.println(getReachRange());
                continue;
            }
            if (command.startsWith("reach-history-config ")) {
                final String[] values = command.split(" ");
                System.out.println(setReachHistory(Integer.parseInt(values[1]), Integer.parseInt(values[2]),
                    Boolean.parseBoolean(values[3])));
                continue;
            }
            if (command.startsWith("reach-history-move ")) {
                final String[] values = command.split(" ");
                final double x = Double.parseDouble(values[1]);
                final double z = Double.parseDouble(values[2]);
                radarPosition(legacy ? ave.S.f.f.get(1) : flk.F.s.entities.get(1), x, 0, z, x, 0, z);
                System.out.println("ok");
                continue;
            }
            if (command.equals("reach-history-name-reads")) {
                System.out.println(legacy ? ave.S.f.f.get(1).radarNameReads : flk.F.s.entities.get(1).radarNameReads);
                continue;
            }
            if (command.startsWith("reach-hit-")) {
                final String[] values = command.split(" ");
                switch (values[0]) {
                    case "reach-hit-config":
                        System.out.println(setReachHit(Integer.parseInt(values[1]), Integer.parseInt(values[2]),
                                                       Float.parseFloat(values[3])));
                        break;
                    case "reach-hit-result":
                        System.out.println(reachHit.result());
                        break;
                    case "reach-hit-ray":
                        System.out.println(reachHit.ray.picks + " " + reachHit.ray.range);
                        break;
                    default:
                        switch (values[0]) {
                            case "reach-hit-scene": reachHit = new ReachHitScene(legacy, Integer.parseInt(values[1])); break;
                            case "reach-hit-restore": reachHit.restoreHit(); break;
                            case "reach-hit-blocked": reachHit.ray.blocked = Boolean.parseBoolean(values[1]); break;
                            case "reach-hit-sprint": reachHit.sprint(Boolean.parseBoolean(values[1])); break;
                            case "reach-hit-target": reachHit.place(Double.parseDouble(values[1]), Integer.parseInt(values[2])); break;
                            default: throw new IllegalArgumentException(command);
                        }
                        System.out.println("ok");
                }
                continue;
            }
            if (command.startsWith("module13-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module13-config":
                        System.out.println(setModule13(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                            Integer.parseInt(parts[3]), Float.parseFloat(parts[4])));
                        break;
                    case "module13-scene":
                        if (legacy) {
                            ave.S.t.ax = Arrays.copyOf(BlockInFixture.legacyBindings(), 8);
                            ave.S.t.ax[7] = new avb(42);
                            ave.S.f.module39Site = true;
                        } else {
                            flk.F.n.V = Arrays.copyOf(BlockInFixture.modernBindings(), 8);
                            flk.F.n.V[7] = new fli(340);
                            flk.F.s.module39Site = true;
                        }
                        System.out.println("ok");
                        break;
                    case "module13-state": {
                        final double x = Double.parseDouble(parts[1]), z = Double.parseDouble(parts[2]);
                        final float pitch = Float.parseFloat(parts[3]);
                        final boolean ground = Boolean.parseBoolean(parts[4]);
                        final boolean main = parts[5].equals("main"), excluded = parts[5].equals("excluded");
                        final boolean offhand = parts[5].equals("offhand") || excluded;
                        if (legacy) {
                            final bew player = ave.S.h;
                            radarPosition(player, x, 67, z, x, 67, z);
                            player.f = new aug(x - 0.3, 67, z - 0.3, x + 0.3, 68.8, z + 0.3);
                            player.z = pitch;
                            player.C = ground;
                            player.bi.slots[player.bi.c] = main ? PlayerTagHeldItem.BLOCK.legacyStack() : null;
                        } else {
                            final gkx player = flk.F.t;
                            radarPosition(player, x, 67, z, x, 67, z);
                            player.aC = new faw(x - 0.3, 67, z - 0.3, x + 0.3, 68.8, z + 0.3);
                            player.aB = pitch;
                            player.aD = ground;
                            player.g.slots[player.g.j] = main ? PlayerTagHeldItem.BLOCK.modernStack() : null;
                            if (excluded) player.g.slots[player.g.j] = new cwq(FixtureItem.EMPTY, new cwm(0x3d4));
                            player.offhand = offhand ? PlayerTagHeldItem.BLOCK.modernStack() : null;
                        }
                        System.out.println("ok");
                        break;
                    }
                    case "module13-forward":
                        if (legacy) ave.S.t.ax[2].h = Boolean.parseBoolean(parts[1]);
                        else flk.F.n.V[2].p = Boolean.parseBoolean(parts[1]);
                        System.out.println("ok");
                        break;
                    case "module13-keys":
                        if (legacy) {
                            final avb sneak = ave.S.t.ax[7];
                            System.out.println((sneak.h ? 1 : 0) + " " + sneak.i);
                        } else {
                            final long[] keys = windowBindingMessages();
                            System.out.println(keys[0] + " " + keys[1] + " " + keys[2] + " " + keys[3]);
                        }
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module1-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module1-config":
                        System.out.println(setModule1(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                      Integer.parseInt(parts[3]), Integer.parseInt(parts[4])));
                        break;
                    case "module1-scene":
                        movementScene(legacy, 2, 99);
                        System.out.println("ok");
                        break;
                    case "module1-hit":
                        final int hurtTime = Integer.parseInt(parts[1]);
                        if (legacy) ((pr) ave.S.f.f.get(0)).au = hurtTime;
                        else ((bvi) flk.F.s.entities.get(0)).aN = hurtTime;
                        System.out.println("ok");
                        break;
                    case "module1-window-key":
                        System.out.println(module1WindowKey(Boolean.parseBoolean(parts[1])));
                        break;
                    case "module1-window-keys":
                        System.out.println(Arrays.toString(module1WindowKeys()));
                        break;
                    case "module1-observe":
                        if (legacy) {
                            final avb sneak = ave.S.t.ax[7];
                            System.out.println(ave.S.h.D + " " + sneak.h + " " + sneak.i);
                        } else {
                            final fli sneak = flk.F.n.V[7];
                            System.out.println(flk.F.t.P + " " + sneak.p + " " + sneak.q);
                        }
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module35-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module35-config":
                        System.out.println(setModule35(Integer.parseInt(parts[1])));
                        break;
                    case "module35-scene":
                        if (legacy) {
                            ave.S.t.ax = Arrays.copyOf(BlockInFixture.legacyBindings(), 9);
                            ave.S.t.ax[8] = new avb(29);
                        } else {
                            flk.F.n.V = Arrays.copyOf(BlockInFixture.modernBindings(), 9);
                            flk.F.n.V[8] = new fli(341);
                        }
                        System.out.println("ok");
                        break;
                    case "module35-key":
                        if (legacy) {
                            ave.S.t.ax[8].h = true;
                            ave.S.t.ax[8].i = Integer.parseInt(parts[1]);
                        } else {
                            flk.F.n.V[8].p = true;
                            flk.F.n.V[8].q = Integer.parseInt(parts[1]);
                        }
                        System.out.println("ok");
                        break;
                    case "module35-state": {
                        final boolean sprint = Boolean.parseBoolean(parts[1]), ground = Boolean.parseBoolean(parts[2]);
                        final boolean mounted = Boolean.parseBoolean(parts[3]);
                        final double y = Double.parseDouble(parts[4]);
                        if (legacy) {
                            final bew player = ave.S.h;
                            player.sprinting = sprint;
                            player.C = ground;
                            player.m = mounted ? new pk() : null;
                            player.t = y;
                        } else {
                            final gkx player = flk.F.t;
                            player.sprinting = sprint;
                            player.aD = ground;
                            player.passenger = mounted;
                            player.t = new fbb(player.t.d, y, player.t.f);
                        }
                        System.out.println("ok");
                        break;
                    }
                    case "module35-observe":
                        if (legacy) {
                            final bew player = ave.S.h;
                            final avb key = ave.S.t.ax[8];
                            System.out.println(key.h + " " + key.i + " " + player.sprinting + " " + player.sprintReads +
                                " " + player.sprintWrites + " " + player.sprintKeyAtWrite);
                        } else {
                            final gkx player = flk.F.t;
                            final fli key = flk.F.n.V[8];
                            System.out.println(key.p + " " + key.q + " " + player.sprinting + " " + player.sprintReads +
                                " " + player.sprintWrites + " " + player.sprintKeyAtWrite);
                        }
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module36-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module36-config":
                        System.out.println(setModule36(Integer.parseInt(parts[1]), Float.parseFloat(parts[2]),
                                                       Integer.parseInt(parts[3]), Integer.parseInt(parts[4])));
                        break;
                    case "module36-scene":
                        movementScene(legacy, 1.5, 95);
                        System.out.println("ok");
                        break;
                    case "module36-target": {
                        final double distance = Double.parseDouble(parts[1]);
                        final Object target = legacy ? ave.S.f.f.get(0) : flk.F.s.entities.get(0);
                        radarPosition(target, distance, 64, 0, distance, 64, 0);
                        System.out.println("ok");
                        break;
                    }
                    case "module36-bindings":
                        if (parts.length == 3) {
                            final boolean forward = Boolean.parseBoolean(parts[1]);
                            final boolean back = Boolean.parseBoolean(parts[2]);
                            if (legacy) {
                                ave.S.t.ax[2].h = forward;
                                ave.S.t.ax[4].h = back;
                            } else {
                                flk.F.n.V[2].p = forward;
                                flk.F.n.V[4].p = back;
                            }
                            System.out.println("ok");
                        } else if (legacy) {
                            System.out.println(ave.S.t.ax[2].h + " " + ave.S.t.ax[4].h);
                        } else {
                            System.out.println(flk.F.n.V[2].p + " " + flk.F.n.V[4].p);
                        }
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module7-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module7-config":
                        System.out.println(setModule7(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                            Integer.parseInt(parts[3]), Float.parseFloat(parts[4])));
                        break;
                    case "module7-scene":
                        movementScene(legacy, Double.parseDouble(parts[1]), 99);
                        System.out.println("ok");
                        break;
                    case "module7-hurt": {
                        final int local = Integer.parseInt(parts[1]);
                        final double vertical = Double.parseDouble(parts[2]);
                        final int target = Integer.parseInt(parts[3]);
                        if (legacy) {
                            ave.S.h.au = local;
                            ave.S.h.w = vertical;
                            ((pr) ave.S.f.f.get(0)).au = target;
                        } else {
                            flk.F.t.aN = local;
                            flk.F.t.az = new fbb(0, vertical, 0);
                            ((bvi) flk.F.s.entities.get(0)).aN = target;
                        }
                        System.out.println("ok");
                        break;
                    }
                    case "module7-mouse":
                        System.out.println(module7PhysicalMouse(Boolean.parseBoolean(parts[1])));
                        break;
                    case "module7-messages":
                        System.out.println(Arrays.toString(module7MouseMessages()));
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module37-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module37-config":
                        System.out.println(setModule37(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                            Integer.parseInt(parts[3]), Float.parseFloat(parts[4])));
                        break;
                    case "module37-timer":
                        System.out.println(legacy ? String.valueOf(ave.S.Y.d) :
                            flk.F.T.i + " " + flk.F.s.J.rate + " " + flk.F.s.J.writes);
                        break;
                    case "module37-motion": {
                        final double x = Double.parseDouble(parts[1]);
                        final double y = Double.parseDouble(parts[2]);
                        final double z = Double.parseDouble(parts[3]);
                        final boolean ground = Boolean.parseBoolean(parts[4]);
                        final int hurt = Integer.parseInt(parts[5]);
                        if (legacy) {
                            ave.S.h.v = x;
                            ave.S.h.w = y;
                            ave.S.h.x = z;
                            ave.S.h.C = ground;
                            ave.S.h.au = hurt;
                        } else {
                            flk.F.t.az = new fbb(x, y, z);
                            flk.F.t.aD = ground;
                            flk.F.t.aN = hurt;
                        }
                        System.out.println("ok");
                        break;
                    }
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module34-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module34-config":
                        System.out.println(setModule34(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                            Float.parseFloat(parts[3])));
                        break;
                    case "module34-mouse":
                        System.out.println(module34PhysicalMouse(Boolean.parseBoolean(parts[1])));
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module33-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module33-config":
                        System.out.println(setModule33Refill(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                            Integer.parseInt(parts[3]), Integer.parseInt(parts[4]), parts.length > 5 ? parts[5] : null));
                        break;
                    case "module33-scene":
                        radarScene(legacy, "empty");
                        radarView(legacy, -90, -90, 0.25f, false);
                        if (legacy) radarPosition(ave.S.h, 0, 64, 0, 0, 64, 0);
                        else radarPosition(flk.F.t, 0, 64, 0, 0, 64, 0);
                        refillInventory = new RefillInventoryFixture(legacy);
                        System.out.println("ok");
                        break;
                    case "module33-target": {
                        final double x = Double.parseDouble(parts[1]);
                        final double z = parts.length > 2 ? Double.parseDouble(parts[2]) : 0;
                        if (legacy) ave.S.f.f.clear();
                        else flk.F.s.entities.clear();
                        radarEntity(legacy, RadarEntity.PLAYER, x, 64, z, x, 64, z);
                        System.out.println("ok");
                        break;
                    }
                    case "module33-supply":
                        refillInventory.supply(parts[1]);
                        System.out.println("ok");
                        break;
                    case "module33-effect-reads":
                        if (parts.length > 1) {
                            splashEffectsReads = 0;
                            failSplashEffectsRead = parts[1].equals("fail-once");
                        }
                        System.out.println(splashEffectsReads);
                        break;
                    case "module33-screen":
                        refillInventory.show(Boolean.parseBoolean(parts[1]));
                        System.out.println("ok");
                        break;
                    case "module33-open-until-close-press":
                        refillInventory.openUntilClosePress();
                        System.out.println("ok");
                        break;
                    case "module33-clear":
                        prepareWorldProjection(legacy, parts.length > 1 ? Integer.decode(parts[1]) : 0x100);
                        System.out.println("ok");
                        break;
                    case "module33-state":
                        System.out.println(refillInventory.state());
                        break;
                    case "module33-inputs":
                        System.out.println(Arrays.toString(module33WindowInputs(parts.length > 1)));
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module15-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module15-config":
                        System.out.println(setModule15Transfer(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                            Integer.parseInt(parts[3]), Integer.parseInt(parts[4]),
                            parts.length > 5 ? parts[5] : null, parts.length > 6 ? parts[6] : null));
                        break;
                    case "module15-scene":
                        transferInventory = new ContainerTransferFixture(legacy, parts[1], parts[2]);
                        System.out.println("ok");
                        break;
                    case "module15-title":
                        transferInventory.title(parts[1]);
                        System.out.println("ok");
                        break;
                    case "module15-close":
                        transferInventory.close();
                        System.out.println("ok");
                        break;
                    case "module15-clear":
                        prepareWorldProjection(legacy, parts.length > 1 ? Integer.decode(parts[1]) : 0x100);
                        System.out.println("ok");
                        break;
                    case "module15-state":
                        System.out.println(transferInventory.state());
                        break;
                    case "module15-title-reads":
                        System.out.println(transferInventory.titleReads);
                        break;
                    case "module15-inputs":
                        System.out.println(Arrays.toString(module33WindowInputs(parts.length > 1)));
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module44-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module44-config":
                        System.out.println(setModule44(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                        break;
                    case "module44-scene":
                        movementScene(legacy, 2, 99);
                        if (legacy) ave.S.s = new auh(ave.S.f.f.get(0), new aui(2, 64, 0));
                        else flk.F.w = new fay(flk.F.s.entities.get(0), new fbb(2, 64, 0));
                        System.out.println("ok");
                        break;
                    case "module44-crosshair": {
                        final boolean living = parts[1].equals("living");
                        final int hurt = Integer.parseInt(parts[2]);
                        if (legacy) {
                            final pk hit = living ? new pr() : new pk();
                            if (living) ((pr) hit).au = hurt;
                            ave.S.s = new auh(hit, new aui(2, 64, 0));
                        } else {
                            final bum hit = living ? new bvi() : new bum();
                            if (living) ((bvi) hit).aN = hurt;
                            flk.F.w = new fay(hit, new fbb(2, 64, 0));
                        }
                        System.out.println("ok");
                        break;
                    }
                    case "module44-swing":
                        if (parts.length > 1) {
                            final boolean swinging = Boolean.parseBoolean(parts[1]);
                            final int progress = Integer.parseInt(parts[2]);
                            final int duration = Integer.parseInt(parts[3]);
                            if (legacy) {
                                ave.S.h.ar = swinging;
                                ave.S.h.as = progress;
                                ave.S.h.swingDuration = duration;
                            } else {
                                flk.F.t.aI = swinging;
                                flk.F.t.aK = progress;
                                flk.F.t.swingDuration = duration;
                            }
                            System.out.println("ok");
                        } else if (legacy) {
                            System.out.println(ave.S.h.ar + " " + ave.S.h.as);
                        } else {
                            System.out.println(flk.F.t.aI + " " + flk.F.t.aK);
                        }
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("module38-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "module38-config":
                        System.out.println(setModule38(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                        Float.parseFloat(parts[3])));
                        break;
                    case "module38-scene":
                        if (legacy) {
                            ave.S.t.ax = new avb[11];
                            ave.S.t.ax[6] = new avb(57);
                            ave.S.f.f.clear();
                            radarPosition(ave.S.h, 0, 0, 0, 0, 0, 0);
                            ave.S.h.y = 0;
                        } else {
                            flk.F.n.V = new fli[11];
                            flk.F.n.V[6] = new fli(32);
                            flk.F.s.entities.clear();
                            radarPosition(flk.F.t, 0, 0, 0, 0, 0, 0);
                            flk.F.t.aA = 0;
                        }
                        System.out.println("ok");
                        break;
                    case "module38-player":
                        radarEntity(legacy, RadarEntity.PLAYER, 0, 0, 3, 0, 0, 3);
                        System.out.println("ok");
                        break;
                    case "module38-state": {
                        final int hurt = Integer.parseInt(parts[1]);
                        final boolean sprint = Boolean.parseBoolean(parts[2]), ground = Boolean.parseBoolean(parts[3]);
                        if (legacy) {
                            final bew player = ave.S.h;
                            player.au = hurt;
                            player.sprinting = sprint;
                            player.C = ground;
                            player.v = 0.5;
                            player.w = 0.25;
                            player.x = -0.75;
                        } else {
                            final gku player = flk.F.t;
                            player.aN = hurt;
                            player.sprinting = sprint;
                            player.aD = ground;
                            module38Motion = player.az = new fbb(0.5, 0.25, -0.75);
                        }
                        System.out.println("ok");
                        break;
                    }
                    case "module38-velocity":
                        if (legacy) {
                            final bew player = ave.S.h;
                            System.out.println(player.v + " " + player.w + " " + player.x + " true");
                        } else {
                            final fbb motion = flk.F.t.az;
                            System.out.println(motion.d + " " + motion.e + " " + motion.f + " " + (motion == module38Motion));
                        }
                        break;
                    case "module38-keys":
                        final long[] keys = windowBindingMessages();
                        System.out.println(keys[0] + " " + keys[1] + " " + keys[2] + " " + keys[3]);
                        break;
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("interaction-")) {
                final String[] parts = command.split(" ");
                switch (parts[0]) {
                    case "interaction-break":
                        System.out.println(setFastBreak(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                        Float.parseFloat(parts[3])));
                        break;
                    case "interaction-place":
                        System.out.println(setFastPlace(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                        break;
                    case "interaction-module28":
                        System.out.println(setModule28(Integer.parseInt(parts[1])));
                        break;
                    case "interaction-module28-state":
                        if (legacy) {
                            ave.S.h.bn = 9;
                            ave.S.ag = 11;
                        } else {
                            flk.F.t.ce = 9;
                            flk.F.x = 11;
                        }
                        System.out.println("ok");
                        break;
                    case "interaction-module28-values":
                        if (legacy) {
                            final String jump = ave.S.h == null ? "null" : Integer.toString(ave.S.h.bn);
                            System.out.println(jump + " " + ave.S.ag);
                        } else {
                            final String jump = flk.F.t == null ? "null" : Integer.toString(flk.F.t.ce);
                            System.out.println(jump + " " + flk.F.x);
                        }
                        break;
                    case "interaction-module28-replace-player":
                        if (legacy) {
                            previousOptionsLegacyPlayer = ave.S.h;
                            ave.S.h = new bew();
                        } else {
                            previousOptionsModernPlayer = flk.F.t;
                            flk.F.t = new gkx();
                        }
                        System.out.println("ok");
                        break;
                    case "interaction-module28-previous-jump":
                        System.out.println(legacy ? previousOptionsLegacyPlayer.bn : previousOptionsModernPlayer.ce);
                        break;
                    case "interaction-state": {
                        final int hit = Integer.parseInt(parts[1]), use = Integer.parseInt(parts[3]);
                        final float progress = Float.parseFloat(parts[2]);
                        final int remaining = Integer.parseInt(parts[4]);
                        if (legacy) {
                            ave.S.c.g = hit;
                            ave.S.c.e = progress;
                            ave.S.ap = use;
                            ave.S.h.remainingUse = remaining;
                        } else {
                            flk.F.r.h = hit;
                            flk.F.r.f = progress;
                            flk.F.aV = use;
                            flk.F.t.remainingUse = remaining;
                        }
                        System.out.println("ok");
                        break;
                    }
                    case "interaction-values":
                        System.out.println(legacy ? ave.S.c.g + " " + ave.S.c.e + " " + ave.S.ap
                                                  : flk.F.r.h + " " + flk.F.r.f + " " + flk.F.aV);
                        break;
                    case "interaction-tool":
                        if (legacy) ave.S.h.bi.slots[ave.S.h.bi.c] = new zx(FixtureItem.AIR, new za(257, 6));
                        else flk.F.t.g.slots[flk.F.t.g.j] = new cwq(FixtureItem.AIR, new cvj());
                        System.out.println("ok");
                        break;
                    case "interaction-offhand":
                        if (!legacy) flk.F.t.offhand = new cwq(FixtureItem.valueOf(parts[1]));
                        System.out.println("ok");
                        break;
                    case "interaction-bed": {
                        final boolean bed = Boolean.parseBoolean(parts[1]);
                        if (legacy) {
                            ave.S.f.beds = bed ? BedFixture.PAIRED : null;
                            ave.S.s = auh.block(new aui(1, 64, -8), new cj(1, 64, -8));
                        } else {
                            flk.F.s.beds = bed ? BedFixture.PAIRED : null;
                            flk.F.w = new fax(new fbb(1, 64, -8), new ji(1, 64, -8), jn.UP);
                        }
                        System.out.println("ok");
                        break;
                    }
                    default: throw new IllegalArgumentException(command);
                }
                continue;
            }
            if (command.startsWith("secondary-texture ")) {
                final int target = Integer.parseInt(command.substring("secondary-texture ".length()));
                if (legacy) GL11.nglBindTexture(target, 0, 0);
                else GL11C.glBindTexture(target, 0);
                System.out.println(legacy ? GL11.textureCalls() : GL11C.textureCalls());
                continue;
            }
            if (command.equals("secondary-steady-eye")) {
                // Keep the selection ray's eye while the render-phase binds leave the camera origin steady.
                flk.F.t.secondaryEye = flk.F.t.m(1);
                flk.F.t.eyeHeight = 0;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("secondary-look ")) {
                final int x = Integer.parseInt(command.substring("secondary-look ".length()));
                if (legacy) ave.S.h.secondaryLook = new aui(x, 0, 0);
                else flk.F.t.secondaryLook = new fbb(x, 0, 0);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("secondary-crosshair ")) {
                if (!legacy) flk.F.w = command.endsWith("true") ? new fay() : null;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("secondary-cooldown ")) {
                final int percent = Integer.parseInt(command.substring("secondary-cooldown ".length()));
                if (legacy) ave.S.h.bl = ave.S.h.W - percent / 10;
                else flk.F.t.secondaryCooldown = percent / 100.0f;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("view-motion ")) {
                final String[] parts = command.split(" ");
                System.out.println(viewMotion(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            if (command.startsWith("view-sensitivity ")) {
                ave.S.t.a = Float.parseFloat(command.substring("view-sensitivity ".length()));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("view-key ")) {
                System.out.println(viewKey(command.endsWith("down")));
                continue;
            }
            if (command.startsWith("tracked-held ")) {
                final FixtureItem item = FixtureItem.valueOf(command.substring("tracked-held ".length()));
                if (legacy) ave.S.h.bi.slots[ave.S.h.bi.c] = new zx(item);
                else flk.F.t.g.slots[flk.F.t.g.j] = new cwq(item);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("warning-list ")) {
                final String[] parts = command.split(" ");
                System.out.println(setWarningList(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2])));
                continue;
            }
            if (command.startsWith("warning-camera ")) {
                final int cameraMode = Integer.parseInt(command.substring("warning-camera ".length()));
                if (!legacy) flk.F.n.cameraMode = fkt.values()[cameraMode];
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("warning-clip ")) {
                final String clip = command.substring("warning-clip ".length());
                if (!clip.equals("miss") && !clip.equals("half")) throw new IllegalArgumentException(clip);
                if (!legacy) flk.F.s.clipAtHalf = clip.equals("half");
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("radar-scene ")) {
                radarScene(legacy, command.substring("radar-scene ".length()));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("radar-teams ")) {
                radarTeams(legacy, command.substring("radar-teams ".length()));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("hud-radar-roster ")) {
                System.out.println(setHudRadarRoster(Integer.parseInt(command.substring("hud-radar-roster ".length()))));
                continue;
            }
            if (command.startsWith("hud-player-exclusions ")) {
                final int flags = Integer.parseInt(command.substring("hud-player-exclusions ".length()));
                System.out.println(setHudPlayerExclusions(flags));
                continue;
            }
            if (command.startsWith("radar-roster-name ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudRadarRosterName(radarRawName(parts[2]), Boolean.parseBoolean(parts[1])));
                continue;
            }
            if (command.startsWith("radar-raw-name ")) {
                final String name = radarRawName(command.substring("radar-raw-name ".length()));
                if (legacy) ave.S.f.f.get(1).radarName = name;
                else flk.F.s.entities.get(1).radarName = name;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("radar-peer-id ")) {
                final int id = Integer.parseInt(command.substring("radar-peer-id ".length()));
                if (legacy) ave.S.f.f.get(1).c = id;
                else flk.F.s.entities.get(1).p = id;
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("radar-exclusion-player ")) {
                final String[] parts = command.split(" ");
                radarExclusionPlayer(legacy, Float.parseFloat(parts[1]), Integer.parseInt(parts[2]),
                                     Boolean.parseBoolean(parts[3]), Boolean.parseBoolean(parts[4]),
                                     Boolean.parseBoolean(parts[5]), Boolean.parseBoolean(parts[6]));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("radar-exclusion-roster-failure ")) {
                final boolean failed = Boolean.parseBoolean(command.substring("radar-exclusion-roster-failure ".length()));
                if (legacy) ave.S.roster.failRead = failed;
                else flk.F.roster.failRead = failed;
                System.out.println("ok");
                continue;
            }
            if (command.equals("radar-exclusion-roster-reads")) {
                System.out.println(legacy ? ave.S.roster.rosterReads : flk.F.roster.rosterReads);
                continue;
            }
            if (command.startsWith("radar-name ")) {
                radarName(legacy, command.substring("radar-name ".length()));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("radar-view ")) {
                final String[] parts = command.split(" ");
                radarView(legacy, Float.parseFloat(parts[1]), Float.parseFloat(parts[2]), Float.parseFloat(parts[3]),
                          parts.length == 5 && Boolean.parseBoolean(parts[4]));
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("inventory-slot ")) {
                final String[] parts = command.split(" ");
                final int slot = Integer.parseInt(parts[1]);
                final FixtureItem item = FixtureItem.valueOf(parts[2]);
                if (legacy) ave.S.h.bi.slots[slot] = item == FixtureItem.EMPTY ? null : new zx(item);
                else flk.F.t.g.slots[slot] = item == FixtureItem.EMPTY ? null : new cwq(item);
                System.out.println("ok");
                continue;
            }
            if (command.startsWith("hud-panel-count ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudPanelCount(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                    Integer.parseInt(parts[3]), Boolean.parseBoolean(parts[4])));
                continue;
            }
            if (command.startsWith("hud-panel-inbox ")) {
                final String[] parts = command.split(" ");
                System.out.println(setHudPanelInbox(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2])));
                continue;
            }
            if (command.startsWith("hud-panel-slot ")) {
                final String bytes = command.substring("hud-panel-slot ".length());
                System.out.println(enqueueHudPanelSlot(bytes.equals("-") ? null : HexFormat.of().parseHex(bytes)));
                continue;
            }
            if (command.startsWith("hud-panel-outbound ")) {
                System.out.println(setHudPanelOutbound(Integer.parseInt(command.substring("hud-panel-outbound ".length()))));
                continue;
            }
            if (command.startsWith("hud-panel-input-bytes ")) {
                System.out.println(setHudPanelInputBytes(Integer.parseInt(command.substring("hud-panel-input-bytes ".length()))));
                continue;
            }
            if (command.startsWith("hud-panel-take-slot ")) {
                final String[] parts = command.split(" ");
                System.out.println(readHudPanelOutboundSlot(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2]),
                                                            Boolean.parseBoolean(parts[3])));
                continue;
            }
            if (command.startsWith("hud-panel-record ")) {
                final String[] parts = command.split(" ");
                final int preset = parts.length > 3 ? Integer.parseInt(parts[3]) : 0;
                System.out.println(postHudPanelRecord(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]), preset));
                continue;
            }
            if (command.startsWith("hud-panel-scroll ")) {
                System.out.println(scrollHudPanel(Integer.parseInt(command.substring("hud-panel-scroll ".length()))));
                continue;
            }
            if (command.startsWith("hud-panel-text-scale ")) {
                System.out.println(setHudPanelTextScale(Float.parseFloat(command.substring("hud-panel-text-scale ".length()))));
                continue;
            }
            if (command.startsWith("hud-panel-border ")) {
                System.out.println(setHudPanelBorder(Integer.parseInt(command.substring("hud-panel-border ".length()))));
                continue;
            }
            if (command.startsWith("hud-panel-hotkey ")) {
                System.out.println(setHudPanelHotkey(Integer.parseInt(command.substring("hud-panel-hotkey ".length()))));
                continue;
            }
            if (command.startsWith("panel-window-message ")) {
                final String[] parts = command.split(" ");
                System.out.println(sendPanelWindowMessage(Integer.parseInt(parts[1]), Integer.parseInt(parts[2]),
                                                           parts.length > 3 && Boolean.parseBoolean(parts[3])));
                continue;
            }
            if (command.startsWith("hud-panel-edit ")) {
                final String[] parts = command.split(" ");
                System.out.println(editHudPanel(Integer.parseInt(parts[1]), Boolean.parseBoolean(parts[2]),
                                                Boolean.parseBoolean(parts[3])));
                continue;
            }
            if (command.startsWith("hud-panel-insert ")) {
                final String[] parts = command.split(" ", 3);
                System.out.println(insertHudPanel(parts[2], Boolean.parseBoolean(parts[1])));
                continue;
            }
            if (command.startsWith("hud-panel-copy ") || command.startsWith("hud-panel-take ") ||
                command.startsWith("hud-panel-take-hex ")) {
                final String[] parts = command.split(" ");
                System.out.println(readHudPanelText(!parts[0].equals("hud-panel-copy"), Integer.parseInt(parts[1]),
                                                  parts.length == 3 && Boolean.parseBoolean(parts[2]),
                                                  parts[0].equals("hud-panel-take-hex")));
                continue;
            }
            if (command.startsWith("world-raster-cache ")) {
                System.out.println(Arrays.deepToString(probeWorldRasterCache(legacy, command)));
                continue;
            }
            if (command.startsWith("world-texture-cache ")) {
                final int active = Integer.parseInt(command.substring("world-texture-cache ".length()));
                System.out.println(Arrays.deepToString(probeWorldTextureCache(legacy, active)));
                continue;
            }
            if (legacy && command.startsWith("world-lighting-cache ")) {
                final String[] parts = command.split(" ");
                final int live = exchangeLegacyWorldLighting(Integer.parseInt(parts[1]));
                final boolean cached = bfl.b.b;
                bfl.b.b = Integer.parseInt(parts[2]) != 0;
                try {
                    prepareWorldProjection(true, 0x100);
                    System.out.println(Arrays.toString(new int[]{exchangeLegacyWorldLighting(-1), bfl.b.b ? 1 : 0}));
                } finally {
                    exchangeLegacyWorldLighting(live);
                    bfl.b.b = cached;
                }
                continue;
            }
            if (command.startsWith("module-change-dir ")) {
                System.out.println(postModuleChangeDir(
                    Boolean.parseBoolean(command.substring("module-change-dir ".length()))));
                continue;
            }
            if (command.startsWith("nio-thread ")) {
                System.out.println(setNioThreadDescription(command.substring("nio-thread ".length())));
                continue;
            }
            if (command.startsWith("nio-delay-mode ")) {
                final String[] parts = command.split(" ");
                System.out.println(setNioDelay(Integer.parseInt(parts[1]), Integer.parseInt(parts[2])));
                continue;
            }
            switch (command) {
                case "initialize-host":
                    System.out.println(gamma(legacy));
                    break;
                case "bootstrap-status":
                    System.out.println(Arrays.toString(bootstrapStatus()));
                    break;
                case "nio-binding":
                    System.out.println(Arrays.toString(nioBinding()));
                    break;
                case "nio-error":
                    System.out.println(nioError());
                    break;
                case "bootstrap-retry":
                    System.out.println(retryBootstrap());
                    break;
                case "release-client-handle":
                    System.out.println(releaseClientHandle());
                    break;
                case "nio-roundtrip":
                    System.out.println(nioRoundtrip());
                    break;
                case "nio-open":
                    System.out.println(nioOpen());
                    break;
                case "nio-send":
                    System.out.println(nioSend());
                    break;
                case "nio-send2":
                    System.out.println(nioSend2());
                    break;
                case "nio-poll":
                    System.out.println(nioPoll());
                    break;
                case "nio-poll2":
                    System.out.println(nioPoll2());
                    break;
                case "nio-close":
                    System.out.println(nioClose());
                    break;
                case "nio-block-open":
                    System.out.println(nioBlockOpen());
                    break;
                case "nio-block-start":
                    System.out.println(nioBlockStart());
                    break;
                case "nio-block-stop":
                    System.out.println(nioBlockStop());
                    break;
                case "nio-block-close":
                    System.out.println(nioBlockClose());
                    break;
                case "load":
                    System.out.println(loadClient(args[2]));
                    break;
                case "on":
                case "off":
                    System.out.println(setClientBrightness(command.equals("on")));
                    break;
                case "hud-on":
                case "hud-off":
                    System.out.println(setClientHud(command.equals("hud-on")));
                    break;
                case "hud-panel-clear":
                    System.out.println(clearHudPanelRecords());
                    break;
                case "hud-panel-dismiss":
                    System.out.println(dismissHudPanel());
                    break;
                case "notice":
                case "invalid-notice":
                    System.out.println(postNotice(command.equals("notice")));
                    break;
                case "self-status":
                    System.out.println(Arrays.toString(selfStatus()));
                    break;
                case "self-status-message":
                    System.out.println(selfStatusMessage());
                    break;
                case "self-status-block-in":
                    System.out.println(testBlockInReasonOne());
                    break;
                case "module-change":
                case "invalid-module-change":
                    System.out.println(postModuleChange(command.equals("module-change")));
                    break;
                case "module-pixels":
                case "module-left":
                    System.out.println(modulePixels(command.equals("module-left")));
                    break;
                case "hud-list-coverage":
                    System.out.println(Arrays.toString(hudListCoverage()));
                    break;
                case "hud-rightmost":
                    System.out.println(hudRightmost());
                    break;
                case "hud-background-run":
                    System.out.println(hudBackgroundRun());
                    break;
                case "hud-green-bounds":
                    System.out.println(Arrays.toString(hudGreenBounds()));
                    break;
                case "hud-green-runs":
                    System.out.println(Arrays.toString(hudGreenRuns()));
                    break;
                case "hud-notice-icon-pixels":
                    System.out.println(Arrays.toString(noticeIconPixels()));
                    break;
                case "header-pixels":
                case "fps-left":
                    System.out.println(headerPixels(command.equals("fps-left")));
                    break;
                case "unread-pixels":
                    System.out.println(unreadPixels());
                    break;
                case "inventory-span":
                    System.out.println(inventorySpan());
                    break;
                case "inventory-pixel-background":
                    enableInventoryPixels();
                    System.out.println("ok");
                    break;
                case "inventory-pixels":
                    System.out.println(Arrays.toString(inventoryPixels()));
                    break;
                case "inventory-radar-overlap":
                    radarScene(legacy, "empty");
                    radarPosition(legacy ? ave.S.h : flk.F.t, 0, 0, 0, 0, 0, 0);
                    // Radar at scale 1.5 puts these blue markers across the inventory caption.
                    radarEntity(legacy, RadarEntity.FIREBALL, 7.0, 0, -5.5, 7.0, 0, -5.5);
                    radarEntity(legacy, RadarEntity.FIREBALL, 4.3, 0, -5.5, 4.3, 0, -5.5);
                    radarEntity(legacy, RadarEntity.FIREBALL, 5.0, 0, -6.2, 5.0, 0, -6.2);
                    System.out.println("ok");
                    break;
                case "radar-pixels":
                    System.out.println(Arrays.toString(radarPixels()));
                    break;
                case "warning-pixels":
                    System.out.println(Arrays.toString(fireballWarningPixels()));
                    break;
                case "warning-clip-origin-y":
                    System.out.println(flk.F.s.visualClipOriginY);
                    flk.F.s.visualClipOriginY = Double.NaN;
                    break;
                case "bed-pixels":
                    System.out.println(Arrays.toString(bedLabelPixels()));
                    break;
                case "drops-scene":
                    droppedItemScene(legacy);
                    System.out.println("ok");
                    break;
                case "world-fbo-result":
                    System.out.println(Arrays.toString(worldFramebufferResult));
                    break;
                case "world-clear-result":
                    System.out.println(Arrays.toString(worldClearResult));
                    break;
                case "world-repeat-depth-clear-result":
                    System.out.println(Arrays.deepToString(repeatedWorldClearResult));
                    break;
                case "drops-add-coincident-label":
                    addDroppedItem(legacy, FixtureItem.DIAMOND, 7, 101.4, 64.6, 196.5);
                    System.out.println("ok");
                    break;
                case "blocks-add-drop":
                    addDroppedItem(legacy, FixtureItem.EMERALD, 1, 4.4, 64.6, -6.5);
                    System.out.println("ok");
                    break;
                case "drops-world-empty":
                    if (legacy) ave.S.f = new bdb();
                    else flk.F.s = new gga();
                    System.out.println("ok");
                    break;
                case "drops-move":
                    if (legacy) {
                        final pk item = ave.S.f.f.get(0);
                        item.s = item.P = item.s - 0.55;
                        item.f = new aug(item.s, item.t, item.u);
                    } else {
                        final bum item = flk.F.s.entities.get(0);
                        item.t = new fbb(item.t.d - 0.55, item.t.e, item.t.f);
                        item.K = item.t.d;
                        item.aC = new faw(item.t.d, item.t.e, item.t.f);
                    }
                    System.out.println("ok");
                    break;
                case "drops-zero-count":
                    if (legacy) ((uz)ave.S.f.f.get(1)).l().b = 0;
                    else ((cld)flk.F.s.entities.get(1)).l().n = 0;
                    System.out.println("ok");
                    break;
                case "drops-tick":
                    if (legacy) ++ave.S.h.W;
                    else ++flk.F.t.af;
                    System.out.println("ok");
                    break;
                case "drops-pixels":
                    System.out.println(Arrays.toString(droppedItemPixels()));
                    break;
                case "bed-chunks":
                    System.out.println(legacy ? ave.S.f.bedChunks : flk.F.s.bedChunks);
                    break;
                case "bed-material-reads": {
                    final int solidReads = legacy ? ave.S.f.bedSolidReads : flk.F.s.bedSolidReads;
                    final int colorReads = legacy ? ave.S.f.bedColorReads : flk.F.s.bedColorReads;
                    System.out.println("[" + solidReads + "," + colorReads + "]");
                    break;
                }
                case "bed-shell-reads": {
                    final gga world = flk.F.s;
                    System.out.println(Arrays.toString(new int[]{world.bedWoolStateReads,
                        world.bedWoolDescriptionReads, world.bedStoneDescriptionReads,
                        world.bedStoneStateReads, world.bedEarlyStoneStateReads}));
                    break;
                }
                case "bed-storage-scene":
                    bedScene(false, BedFixture.EMPTY);
                    flk.F.s.bedStorageReads = new ArrayList<>();
                    System.out.println("ok");
                    break;
                case "bed-storage-reads":
                    System.out.println(flk.F.s.bedStorageReads);
                    break;
                case "blocks-storage-trace":
                    flk.F.s.blockStorageReads = new ArrayList<>();
                    System.out.println("ok");
                    break;
                case "blocks-storage-reads":
                    System.out.println(flk.F.s.blockStorageReads);
                    break;
                case "blocks-storage-live-scene":
                    bedScene(false, BedFixture.PAIRED);
                    flk.F.s.mutableBlockStorage = new MutableBlockStorage();
                    System.out.println("ok");
                    break;
                case "blocks-storage-live-arm":
                case "blocks-storage-live-mutate":
                    flk.F.s.mutableBlockStorage.rejectUpperPalette(command.endsWith("mutate"));
                    System.out.println("ok");
                    break;
                case "blocks-storage-live-read":
                    System.out.println(flk.F.s.mutableBlockStorage.secondPaletteRead);
                    break;
                case "bed-remove":
                    if (legacy) ave.S.f.beds = BedFixture.EMPTY;
                    else flk.F.s.beds = BedFixture.EMPTY;
                    System.out.println("ok");
                    break;
                case "warning-list-pixels":
                    System.out.println(Arrays.toString(fireballWarningListPixels()));
                    break;
                case "warning-clears":
                    System.out.println(legacy ? 0 : GL11C.clearCalls());
                    break;
                case "trajectory-clears":
                    System.out.println(legacy ? GL11.clearCalls() : GL11C.clearCalls());
                    break;
                case "trajectory-pixels":
                    System.out.println(Arrays.toString(trajectoryPixels()));
                    break;
                case "trajectory-viewport-pixels":
                    System.out.println(trajectoryPixelsOutsideViewport());
                    break;
                case "player-tags-pixels":
                    System.out.println(Arrays.toString(playerTagPixels()));
                    break;
                case "player-tags-equipment-white-pixels":
                    System.out.println(equipmentWhitePixels());
                    break;
                case "player-tags-equipment-chain-pixels":
                    System.out.println(equipmentChainPixels());
                    break;
                case "player-tags-equipment-colors":
                    System.out.println(Arrays.toString(equipmentColorPixels()));
                    break;
                case "player-tags-equipment-before-swap":
                    System.out.println(Arrays.toString(worldEquipmentBeforeSwap()));
                    break;
                case "screen-equipment-pixels":
                    System.out.println(Arrays.toString(screenEquipmentPixels()));
                    break;
                case "line-smoothing":
                case "line-smoothing-off":
                case "line-smoothing-on":
                    System.out.println(exchangeLineSmoothing(
                        command.equals("line-smoothing") ? -1 : command.equals("line-smoothing-on") ? 1 : 0));
                    break;
                case "screen-equipment-host-restore":
                    restoreScreenEquipmentHost.run();
                    restoreScreenEquipmentHost = null;
                    System.out.println("ok");
                    break;
                case "hud-scene-layer-probe":
                case "hud-scene-layer-probe-off":
                    bqs.measureHudLayer = command.equals("hud-scene-layer-probe");
                    System.out.println("ok");
                    break;
                case "hud-scene-layer":
                    System.out.println(Arrays.toString(hudSceneLayer()));
                    break;
                case "screen-health-pixels":
                    System.out.println(Arrays.toString(screenHealthPixels()));
                    break;
                case "screen-equipment-save-icons":
                case "screen-equipment-save-bed":
                    System.out.println(saveScreenEquipmentReference(command.endsWith("icons") ? 0 : 1));
                    break;
                case "screen-equipment-bed-overlap":
                    System.out.println(Arrays.toString(screenEquipmentBedOverlap()));
                    break;
                case "screen-equipment-bed-scene":
                    bedScene(legacy, BedFixture.PAIRED);
                    if (legacy) {
                        ave.S.h.y = ave.S.h.A = 180;
                        ave.S.h.z = ave.S.h.B = 0;
                        ave.S.f.f.add(ave.S.h);
                    } else {
                        flk.F.t.aB = flk.F.t.O = 0;
                        flk.F.s.entities.add(flk.F.t);
                    }
                    radarEntity(legacy, RadarEntity.PLAYER, 0.45, 62.9, -7.5, 0.45, 62.9, -7.5);
                    System.out.println("ok");
                    break;
                case "player-tags-host-draws":
                    System.out.println(legacy ? ave.S.k.submissions : -1);
                    break;
                case "player-tags-host-state":
                    System.out.println(Arrays.toString(legacy ? ave.S.k.lastTagState : new int[0]));
                    break;
                case "trajectory-depth-pixels":
                    System.out.println(trajectoryDepthPixels());
                    break;
                case "trajectory-clip-calls":
                    System.out.println(legacy ? ave.S.f.trajectoryClips : flk.F.s.trajectoryClips);
                    break;
                case "trajectory-depth-handoff":
                    System.out.println(Arrays.toString(worldDepthAtClip));
                    break;
                case "trajectory-steady":
                    if (legacy) ave.S.h.A = ave.S.h.y;
                    else flk.F.t.N = flk.F.t.aA;
                    System.out.println("ok");
                    break;
                case "trajectory-shift-player":
                case "trajectory-unshift-player":
                    final double playerLift = command.equals("trajectory-shift-player") ? 512 : 0;
                    if (legacy) ave.S.h.Q = ave.S.h.t + playerLift;
                    else flk.F.t.L = flk.F.t.t.e + playerLift;
                    System.out.println("ok");
                    break;
                case "trajectory-shift-target":
                case "trajectory-unshift-target":
                    final double targetLift = command.equals("trajectory-shift-target") ? 32 : 0;
                    if (legacy) ave.S.f.f.get(1).Q = ave.S.f.f.get(1).t + targetLift;
                    else flk.F.s.entities.get(1).L = flk.F.s.entities.get(1).t.e + targetLift;
                    System.out.println("ok");
                    break;
                case "trajectory-flight-still":
                    stopTrajectoryFireball(legacy);
                    System.out.println("ok");
                    break;
                case "trajectory-player-respawn":
                    if (legacy) ave.S.h.W = 1;
                    else flk.F.t.af = 1;
                    System.out.println("ok");
                    break;
                case "radar-move-player":
                    final Object remote = legacy ? ave.S.f.f.get(1) : flk.F.s.entities.get(1);
                    radarPosition(remote, 109, 64, 200, 108, 64, 200);
                    System.out.println("ok");
                    break;
                case "inventory-fail":
                case "inventory-recover":
                    final boolean fail = command.equals("inventory-fail");
                    if (legacy) ave.S.h.bi.failLastSlot = fail;
                    else flk.F.t.g.failLastSlot = fail;
                    System.out.println("ok");
                    break;
                case "inventory-slot-reads-start":
                    inventorySlotReads.clear();
                    inventorySlotReadTarget = legacy ? ave.S.h.bi : flk.F.t.g;
                    System.out.println("ok");
                    break;
                case "inventory-slot-reads":
                    inventorySlotReadTarget = null;
                    System.out.println(inventorySlotReads);
                    break;
                case "inventory-world-on":
                case "inventory-world-off":
                    final boolean inWorld = command.equals("inventory-world-on");
                    if (legacy) ave.S.f = inWorld ? new bdb() : null;
                    else flk.F.s = inWorld ? new gga() : null;
                    System.out.println("ok");
                    break;
                case "panel-count-pixels":
                    System.out.println(panelCountPixels());
                    break;
                case "panel-history-pixels":
                    System.out.println(Arrays.toString(panelHistoryPixels()));
                    break;
                case "panel-history-red-intensity":
                    System.out.println(panelHistoryRedIntensity());
                    break;
                case "panel-history-scissor-pixels":
                    System.out.println(Arrays.toString(panelHistoryScissorPixels()));
                    break;
                case "panel-history-scissor-state":
                    System.out.println(Arrays.toString(panelHistoryScissorState()));
                    break;
                case "panel-chrome-pixels":
                    System.out.println(Arrays.toString(panelChromePixels()));
                    break;
                case "panel-window-prepare":
                    System.out.println(preparePanelWindow());
                    break;
                case "panel-window-focus":
                case "panel-window-away":
                    System.out.println(focusPanelWindow(command.equals("panel-window-focus")));
                    break;
                case "panel-window-hooked":
                    System.out.println(panelWindowHooked());
                    break;
                case "gui-tick":
                    if (legacy) ++ave.S.q.n;
                    else ++flk.F.m.am;
                    System.out.println("ok");
                    break;
                case "panel-cursor":
                    System.out.println(legacy ? ave.S.u.released + " " + ave.S.u.grabbed
                                              : flk.F.o.released + " " + flk.F.o.grabbed);
                    break;
                case "panel-settings-on":
                case "panel-settings-off":
                    final boolean settings = command.equals("panel-settings-on");
                    if (legacy) ave.S.t = settings ? new avh() : null;
                    else flk.F.n = settings ? new flo() : null;
                    System.out.println("ok");
                    break;
                case "chat-open":
                case "chat-other":
                case "chat-close":
                    if (legacy) {
                        ave.S.m = command.equals("chat-open") ? new LegacyChat()
                                : command.equals("chat-other") ? new axu() : null;
                    } else {
                        flk.F.z = command.equals("chat-open") ? new ftz()
                                : command.equals("chat-other") ? new fum() : null;
                    }
                    System.out.println("ok");
                    break;
                case "camera-on":
                case "camera-off":
                    if (legacy) ave.S.ad = command.equals("camera-on") ? new pk() : null;
                    else flk.F.u = command.equals("camera-on") ? new bum() : null;
                    System.out.println("ok");
                    break;
                case "scene-on":
                case "scene-translucent":
                case "scene-cube":
                case "scene-invalid":
                case "scene-negative":
                case "scene-zero":
                    final boolean cube = command.equals("scene-cube");
                    final boolean translucent = command.equals("scene-translucent");
                    final int texture = command.equals("scene-on") || cube || translucent ? createSceneTexture(cube, translucent)
                                      : command.equals("scene-invalid") ? Integer.MAX_VALUE
                                      : command.equals("scene-negative") ? -7 : 0;
                    if (cube && texture <= 0) {
                        System.out.println("creation-failed");
                        break;
                    }
                    if (legacy) {
                        ave.S.aF = new bfw();
                        ave.S.aF.g = texture;
                    } else {
                        flk.F.aq = new fef();
                        flk.F.aq.i = texture;
                    }
                    System.out.println("ok");
                    break;
                case "scene-invalid-is-texture":
                    System.out.println(sceneTextureObject(Integer.MAX_VALUE));
                    break;
                case "scene-null":
                    if (legacy) ave.S.aF = null;
                    else flk.F.aq = null;
                    System.out.println("ok");
                    break;
                case "scene-enable":
                case "scene-disable":
                    bqs.framebufferEnabled = command.equals("scene-enable");
                    System.out.println("ok");
                    break;
                case "scene-pixels":
                    System.out.println(scenePixels());
                    break;
                case "scene-masked-alpha":
                    System.out.println(Arrays.toString(sceneMaskedAlpha()));
                    break;
                case "stop":
                    System.out.println(stopClient());
                    break;
                case "hud-depth-clear":
                case "hud-combined-clear":
                    final int clearMask = command.equals("hud-depth-clear") ? 0x100 : 0x4100;
                    if (legacy) GL11.nglClear(clearMask, 0);
                    else GL11C.glClear(clearMask);
                    System.out.println("ok");
                    break;
                case "bed-clear":
                case "bed-combined-clear":
                    prepareWorldProjection(legacy, command.equals("bed-clear") ? 0x100 : 0x4100);
                    System.out.println("ok");
                    break;
                case "warning-clear":
                case "warning-combined-clear":
                    prepareWorldProjection(legacy, command.equals("warning-clear") ? 0x100 : 0x4100);
                    if (legacy) {
                        auz.c.put(0, identity);
                        auz.b.put(12, 8);
                    }
                    System.out.println("ok");
                    break;
                case "world-raster-cache-reset":
                    bfl.e = null;
                    bfl.f = null;
                    GlStateManager.clearDepthState();
                    GlStateManager.clearBlendState();
                    System.out.println("ok");
                    break;
                case "hud-raster-warm":
                case "hud-raster-small":
                case "hud-raster-glyph":
                    hudRasterResult = probeHudRasterCache(legacy, swapAddress, command.endsWith("-warm"),
                                                           command.endsWith("-small"));
                    System.out.println(gamma(legacy) + " " + (legacy ? peer.getLong(0) : JNI.calls()));
                    break;
                case "hud-raster-cache-init":
                    final boolean hostCull = legacy ? bfl.h.a.b : GlStateManager.isCullEnabled();
                    seedHudRasterCache(legacy, new int[]{0, 0x0207, 1, hostCull ? 1 : 0}, new int[]{0, 1, 0, 1, 0});
                    System.out.println("ok");
                    break;
                case "hud-raster-result":
                    System.out.println(Arrays.deepToString(hudRasterResult));
                    hudRasterResult = null;
                    break;
                case "hud-window-probe-begin":
                    System.out.println(Arrays.toString(beginHudWindowProbe()));
                    break;
                case "hud-window-probe-swap":
                case "hud-window-probe-warm-swap":
                    final long windowProbeStarted = System.nanoTime();
                    if (command.equals("hud-window-probe-warm-swap")) {
                        seedHudWindowProbe();
                        fixtureSwap(legacy, swapAddress);
                    }
                    seedHudWindowProbe();
                    fixtureSwap(legacy, swapAddress);
                    final long windowProbeMicros = (System.nanoTime() - windowProbeStarted) / 1000;
                    System.out.println(gamma(legacy) + " " + (legacy ? peer.getLong(0) : JNI.calls()) + " " + windowProbeMicros);
                    break;
                case "hud-window-probe-state":
                    System.out.println(Arrays.toString(hudWindowSwapState()));
                    break;
                case "hud-window-scene-probe-begin":
                    System.out.println(beginHudWindowSceneProbe());
                    break;
                case "hud-window-scene-probe-stencil":
                    System.out.println(Arrays.toString(hudWindowSwapStencil()));
                    break;
                case "hud-window-probe-end":
                    endHudWindowProbe();
                    System.out.println("ok");
                    break;
                case "swap":
                case "other":
                case "hud-frame":
                case "hud-frame-scene-blend":
                case "hud-frame-rows-blend":
                case "hud-frame-radar-blend":
                case "hud-frame-radar-scissor":
                case "hud-frame-radar-color-mask":
                case "hud-frame-sparse-output":
                case "hud-frame-compute":
                case "hud-other":
                case "unread-frame":
                case "unread-panel-frame":
                case "inventory-frame":
                case "inventory-frame-unchanged":
                case "inventory-frame-glyph-samples":
                case "inventory-frame-glyph-scissor":
                case "panel-count-frame":
                case "panel-history-frame":
                case "panel-history-frame-compute":
                case "panel-history-frame-blend":
                case "panel-history-frame-glyph-scissor":
                case "panel-chrome-frame":
                case "warning-frame":
                case "warning-frame-shifted":
                case "warning-frame-blend":
                case "warning-frame-combined":
                case "warning-frame-ortho":
                case "warning-frame-ortho-first":
                case "warning-frame-no-clear":
                case "warning-frame-swap":
                case "bed-frame":
                case "bed-frame-compute":
                case "bed-frame-blend":
                case "bed-frame-alpha-test":
                case "bed-frame-material-blend":
                case "bed-frame-scissor":
                case "bed-frame-glyph-samples":
                case "bed-frame-glyph-scissor":
                case "bed-frame-nonfinite-compute":
                case "bed-frame-primitives":
                case "bed-frame-nonfinite-primitives":
                case "bed-frame-no-clear":
                case "drops-frame":
                case "drops-frame-combined":
                case "drops-frame-depth":
                case "drops-frame-depth-tail":
                case "drops-frame-depth-tail-host":
                case "drops-frame-depth-tail-far":
                case "drops-frame-depth-tail-repeat-far":
                case "drops-frame-depth-write":
                case "drops-frame-depth-far":
                case "drops-frame-depth-near":
                case "drops-frame-depth-far-write":
                case "drops-frame-block-offset":
                case "drops-frame-world-scissor":
                case "drops-frame-rasterizer-discard":
                case "drops-frame-color-mask":
                case "drops-frame-alpha":
                case "drops-frame-alpha-off":
                case "drops-frame-subviewport":
                case "drops-frame-world-fbo":
                case "drops-frame-world-fbo-no-clear":
                case "drops-frame-world-fbo-rejected":
                case "drops-frame-world-fbo-stencil-never":
                case "drops-frame-world-fbo-stencil-always":
                case "drops-frame-cull-all":
                case "drops-frame-glyph-winding":
                case "drops-frame-glyph-blend":
                case "drops-frame-glyph-depth":
                case "drops-frame-glyph-depth-write":
                case "drops-frame-compute":
                case "drops-frame-no-clear":
                case "trajectory-frame":
                case "trajectory-frame-alpha-test":
                case "trajectory-frame-depth":
                case "trajectory-frame-depth-never":
                case "trajectory-frame-depth-handoff":
                case "trajectory-frame-depth-handoff-enabled":
                case "trajectory-frame-outline-depth":
                case "trajectory-frame-world-scissor":
                case "trajectory-frame-cull-all":
                case "trajectory-frame-offset":
                case "trajectory-frame-subviewport":
                case "trajectory-frame-reverse-blend":
                case "trajectory-frame-compute":
                case "trajectory-frame-no-clear":
                case "trajectory-frame-arrow-blend":
                case "screen-equipment-frame":
                case "screen-equipment-frame-texture-handoff":
                case "screen-equipment-frame-shifted":
                case "screen-equipment-frame-no-clear":
                case "screen-equipment-frame-depth-always":
                case "screen-equipment-frame-health":
                case "screen-equipment-frame-health-no-clear":
                case "screen-equipment-frame-health-primitives":
                case "screen-equipment-frame-box":
                case "screen-equipment-frame-box-no-clear":
                case "screen-equipment-frame-box-blend":
                    final boolean openPanel = command.equals("unread-panel-frame");
                    final boolean unread = openPanel || command.equals("unread-frame");
                    final boolean warning = command.startsWith("warning-frame");
                    final boolean bed = command.startsWith("bed-frame");
                    final boolean drops = command.startsWith("drops-frame");
                    final boolean trajectory = command.startsWith("trajectory-frame");
                    final boolean screenEquipment = command.startsWith("screen-equipment-frame");
                    final boolean checkWarningBlend = command.equals("warning-frame-blend");
                    final boolean grayScreenBackground = command.startsWith("screen-equipment-frame-health") ||
                                                         command.startsWith("screen-equipment-frame-box") ||
                                                         checkWarningBlend;
                    final boolean panelHistory = command.startsWith("panel-history-frame");
                    final boolean hud = unread || command.startsWith("hud-") || command.startsWith("inventory-frame") ||
                                        command.equals("panel-count-frame") || panelHistory ||
                                        command.equals("panel-chrome-frame") || warning || trajectory || bed || drops ||
                                        screenEquipment;
                    if (command.startsWith("inventory-frame") && !command.endsWith("-unchanged")) {
                        if (legacy) ++ave.S.q.n;
                        else ++flk.F.m.am;
                    }
                    if (hud) {
                        setCullCache(legacy, prepareGraphics(unread, openPanel, grayScreenBackground,
                                                             command.endsWith("-color-mask")));
                        reportWorldFramebuffer(legacy, 0);
                    }
                    if (command.equals("hud-frame-radar-scissor")) clipRadarFrame();
                    final boolean probeDrawBuffers = command.equals("hud-frame-sparse-output");
                    if (probeDrawBuffers && !probeHudDrawBuffers(true)) {
                        throw new AssertionError("Could not seed sparse default draw buffers");
                    }
                    if (warning && !command.equals("warning-frame-swap")) prepareWarningProjection(legacy, command);
                    if (bed && !command.equals("bed-frame-no-clear")) {
                        final float[] projection = command.startsWith("bed-frame-nonfinite-")
                            ? nonfiniteBedProjection : perspective;
                        prepareWorldProjection(legacy, 0x100, projection);
                    }
                    if (bed && legacy) auz.c.put(0, identity);
                    final boolean countCompute = command.endsWith("-compute");
                    final boolean countSwapCompute = panelHistory || bed || command.equals("hud-frame-compute");
                    final boolean checkGlyphTextures = countCompute && trajectory;
                    if (checkGlyphTextures && !worldGlyphTextureProbe(true, ScratchTextureExit.CLEARED.ordinal())) {
                        throw new AssertionError("Could not seed glyph texture and sampler bindings");
                    }
                    final boolean checkHudStorage = countCompute && countSwapCompute && supportsCompute();
                    if (checkHudStorage && !hudGlyphStorageProbe(true)) {
                        throw new AssertionError("Could not seed HUD glyph shader storage bindings");
                    }
                    final int computeQuery = countCompute ? beginWorldComputeQuery() : 0;
                    final boolean subviewport = command.equals("drops-frame-subviewport") ||
                                                command.equals("trajectory-frame-subviewport");
                    if (subviewport && !worldViewportProbe(true)) {
                        throw new AssertionError("Could not seed world viewport and framebuffer bindings");
                    }
                    final boolean checkWorldScissor = command.endsWith("-world-scissor");
                    final boolean checkWorldDiscard = command.equals("drops-frame-rasterizer-discard");
                    if (checkWorldDiscard) seedWorldRasterizerDiscard();
                    final boolean checkWorldSamples = checkWorldScissor || checkWorldDiscard;
                    final int worldSampleQuery = checkWorldSamples ? hudGlyphSamples(0, checkWorldScissor) : 0;
                    if (checkWorldSamples && worldSampleQuery <= 0) {
                        throw new AssertionError("Could not start the world sample query");
                    }
                    final boolean checkDroppedAlpha = drops && legacy && command.startsWith("drops-frame-alpha");
                    final int[] droppedAlphaCache = checkDroppedAlpha ? legacyAlphaCache() : null;
                    if (checkDroppedAlpha) {
                        final boolean enabled = !command.endsWith("-off");
                        seedLegacyAlphaCache(enabled ? 1 : 0, 0x0200, Float.floatToRawIntBits(0.25f));
                        seedDroppedItemAlpha(enabled);
                    }
                    if (drops) {
                        final boolean checkDepthTail = command.startsWith("drops-frame-depth-tail");
                        if (command.equals("drops-frame-depth")) {
                            seedDroppedItemDepth(false, 0.25);
                        } else if (checkDepthTail) {
                            final double hostClear = command.equals("drops-frame-depth-tail") ? 1.0 : 0.625;
                            seedDroppedItemDepth(true, command.endsWith("-far") ? 1.0 : hostClear);
                            seedClearValues(hostClear);
                        }
                        final boolean checkGlyphDepth = command.startsWith("drops-frame-glyph-depth");
                        if (command.equals("drops-frame-depth-write") || command.equals("drops-frame-depth-far-write") ||
                            (checkGlyphDepth && command.endsWith("-write"))) {
                            enableDroppedItemDepthWrite();
                        }
                        if (command.equals("drops-frame-block-offset")) seedPolygonOffset(false);
                        if (command.equals("drops-frame-cull-all")) seedTrajectoryCullAll();
                        if (command.equals("drops-frame-glyph-winding")) seedWorldGlyphState(true);
                        if (command.equals("drops-frame-glyph-blend")) seedWorldGlyphState(false);
                        final int mask = command.endsWith("-no-clear") ? 0
                                         : command.equals("drops-frame-combined") ? 0x4100 : 0x100;
                        final int glyphDepthQuery = checkGlyphDepth ? worldGlyphDepthSamples(0) : 0;
                        if (checkGlyphDepth && glyphDepthQuery <= 0) {
                            throw new AssertionError("Could not start the world glyph depth sample query");
                        }
                        final boolean nearDepth = command.equals("drops-frame-depth-near");
                        if (command.startsWith("drops-frame-world-fbo")) {
                            final int stencilFunction = command.endsWith("-stencil-never") ? 0x0200
                                                        : command.endsWith("-stencil-always") ? 0x0207 : 0;
                            seedClearValues(1.0);
                            final int target = beginWorldFramebufferProbe(command.endsWith("-rejected"), stencilFunction);
                            if (target == 0) throw new AssertionError("Could not seed world framebuffer targets");
                            reportWorldFramebuffer(legacy, target);
                            setCullCache(legacy, false);
                            try {
                                prepareWorldProjection(legacy, mask);
                                worldClearResult = clearValues();
                            } finally {
                                reportWorldFramebuffer(legacy, 0);
                                worldFramebufferResult = endWorldFramebufferProbe(
                                    legacy ? bfl.h.a.b : GlStateManager.isCullEnabled());
                            }
                        } else if (nearDepth || command.startsWith("drops-frame-depth-far")) {
                            final float[] shiftedDepth = perspective.clone();
                            shiftedDepth[14] += nearDepth ? -0.1f : 0.1f;
                            prepareWorldProjection(legacy, mask, shiftedDepth);
                        } else {
                            prepareWorldProjection(legacy, mask);
                        }
                        if (checkDepthTail) {
                            worldClearResult = clearValues();
                            if (command.equals("drops-frame-depth-tail-repeat-far")) {
                                if (legacy) GL11.nglClear(0x100, 0);
                                else GL11C.glClear(0x100);
                                repeatedWorldClearResult = new double[][]{worldClearResult, clearValues()};
                            }
                        }
                        if (checkGlyphDepth) {
                            glyphSamples = worldGlyphDepthSamples(glyphDepthQuery);
                            if (glyphSamples < 0) {
                                throw new AssertionError("World drawing changed the host depth state");
                            }
                        }
                    }
                    if (trajectory) {
                        final boolean checkOutlineClear = command.equals("trajectory-frame-outline-depth");
                        if (command.equals("trajectory-frame-depth")) seedTrajectoryDepth();
                        if (command.equals("trajectory-frame-depth-never")) seedTrajectoryDepthNever();
                        if (checkOutlineClear) seedClearValues(0.0);
                        if (command.equals("trajectory-frame-cull-all")) seedTrajectoryCullAll();
                        if (command.equals("trajectory-frame-reverse-blend")) seedWorldGlyphState(false);
                        if (command.equals("trajectory-frame-offset")) seedPolygonOffset(true);
                        final boolean checkWorldAlpha = command.equals("trajectory-frame-alpha-test");
                        final int[] hostAlphaCache = checkWorldAlpha && legacy ? legacyAlphaCache() : null;
                        if (hostAlphaCache != null) seedLegacyAlphaCache(1, 0x0200, Float.floatToRawIntBits(0.375f));
                        final int alphaQuery = checkWorldAlpha ? hudAlphaSamples(0, AlphaSampleExit.INHERITED.ordinal()) : 0;
                        if (checkWorldAlpha && alphaQuery <= 0) {
                            throw new AssertionError("Could not start the world Alpha sample query");
                        }
                        final boolean checkWorldDepth = command.startsWith("trajectory-frame-depth-handoff");
                        final int depthSeed = command.endsWith("-enabled") ? 1 : 0;
                        final int hostDepth = checkWorldDepth ? exchangeWorldDepthFlags(depthSeed) : -1;
                        if (checkWorldDepth) {
                            Arrays.fill(worldDepthAtClip, -1);
                            worldDepthAtClip[0] = 0;
                            observeWorldDepth = true;
                        }
                        try {
                            prepareTrajectoryProjection(legacy, !command.equals("trajectory-frame-no-clear") &&
                                                                !command.equals("trajectory-frame-arrow-blend"));
                        } finally {
                            if (checkWorldDepth) {
                                observeWorldDepth = false;
                                worldDepthAtClip[2] = exchangeWorldDepthFlags(hostDepth);
                            }
                        }
                        if (checkOutlineClear) worldClearResult = clearValues();
                        if (checkWorldAlpha) {
                            final var alphaExit = legacy ? AlphaSampleExit.WORLD_PLAYERS : AlphaSampleExit.INHERITED;
                            worldAlphaSamples = hudAlphaSamples(alphaQuery, alphaExit.ordinal());
                            if (hostAlphaCache != null) seedLegacyAlphaCache(hostAlphaCache[0], hostAlphaCache[1], hostAlphaCache[2]);
                        }
                    }
                    if (checkWorldSamples) glyphSamples = hudGlyphSamples(worldSampleQuery, false);
                    if (subviewport && !worldViewportProbe(false)) {
                        throw new AssertionError("World draw changed the viewport or framebuffer bindings");
                    }
                    final boolean checkEquipmentStorage = screenEquipment && supportsCompute();
                    final boolean checkScreenBlend = command.equals("screen-equipment-frame-box-blend") ||
                                                     command.equals("bed-frame-blend") ||
                                                     command.equals("hud-frame-radar-blend") ||
                                                     command.equals("panel-history-frame-blend");
                    if (screenEquipment) {
                        prepareScreenEquipmentProjection(legacy, !command.endsWith("no-clear"), command.endsWith("shifted"));
                        if (captureScreenEquipmentBeforeSwap(command.endsWith("depth-always")) != 0) {
                            throw new AssertionError("Screen equipment changed the back buffer before swap");
                        }
                        if (!worldGlyphTextureProbe(true, ScratchTextureExit.CLEARED.ordinal()) ||
                            (checkEquipmentStorage && !hudGlyphStorageProbe(true))) {
                            throw new AssertionError("Could not seed the screen equipment texture and storage bindings");
                        }
                    }
                    // World draws run in the projection setup. HUD rows and panel history draw in the swap hook.
                    if (countCompute && !countSwapCompute) computeInvocations = endWorldComputeQuery(computeQuery);
                    if (checkGlyphTextures && !worldGlyphTextureProbe(false, ScratchTextureExit.CLEARED.ordinal())) {
                        throw new AssertionError("World glyph draw did not clear scratch units and preserve samplers");
                    }
                    final boolean countBedPrimitives = bed && command.endsWith("-primitives");
                    final boolean countScreenEquipmentPrimitives = command.equals("screen-equipment-frame-health-primitives");
                    final int primitiveQuery = countBedPrimitives || countScreenEquipmentPrimitives ? beginPrimitiveQuery() : 0;
                    final boolean checkAlphaReverseBlend = command.equals("bed-frame-material-blend") ||
                                                           command.equals("trajectory-frame-arrow-blend");
                    if (checkAlphaReverseBlend && !hudAlphaReverseBlendEquations(true)) {
                        throw new AssertionError("Could not set reverse-subtract HUD alpha blend equation");
                    }
                    if (checkWarningBlend && !warningBlendEquations(true)) {
                        throw new AssertionError("Could not set warning blend equations");
                    }
                    final boolean checkAlphaMaxBlend = command.equals("hud-frame-scene-blend") ||
                                                       command.equals("hud-frame-rows-blend");
                    if (checkScreenBlend && !screenBlendEquations(true)) {
                        throw new AssertionError("Could not set split screen blend equations");
                    }
                    if (checkAlphaMaxBlend && !hudAlphaMaxBlendEquations(true)) {
                        throw new AssertionError("Could not set GL_MAX for the Alpha equation");
                    }
                    final boolean checkBedAlphaSamples = command.equals("bed-frame-alpha-test");
                    final int[] hostAlphaCache = checkBedAlphaSamples && legacy ? legacyAlphaCache() : null;
                    if (hostAlphaCache != null) seedLegacyAlphaCache(1, 0x0200, Float.floatToRawIntBits(0.375f));
                    final int bedAlphaQuery = checkBedAlphaSamples ? hudAlphaSamples(0, AlphaSampleExit.INHERITED.ordinal()) : 0;
                    if (checkBedAlphaSamples && bedAlphaQuery <= 0) {
                        throw new AssertionError("Could not start the bed Alpha sample query");
                    }
                    final boolean checkBedScissor = legacy && command.equals("bed-frame-scissor");
                    if (checkBedScissor) {
                        clipBedFrame(true);
                        bqs.widenBedScissor = true;
                    }
                    final boolean clipGlyphs = command.endsWith("-glyph-scissor");
                    final boolean countGlyphSamples = clipGlyphs || command.endsWith("-glyph-samples");
                    final int glyphQuery = countGlyphSamples ? hudGlyphSamples(0, clipGlyphs) : 0;
                    if (countGlyphSamples && glyphQuery <= 0) {
                        throw new AssertionError("Could not start the HUD glyph sample query");
                    }
                    if (command.equals("trajectory-frame-no-clear") && refillInventory != null) {
                        // Let the mock host handle keydown before the next timed input dispatch.
                        refillInventory.processClosePress();
                    }
                    captureSwapBlend(checkGlyphTextures);
                    bqs.hudSceneDispatch = true;
                    try {
                        fixtureSwap(legacy, command.endsWith("other") ? otherAddress : swapAddress);
                    } finally {
                        bqs.hudSceneDispatch = false;
                        if (checkBedScissor) bqs.widenBedScissor = false;
                        if (droppedAlphaCache != null) {
                            seedLegacyAlphaCache(droppedAlphaCache[0], droppedAlphaCache[1], droppedAlphaCache[2]);
                        }
                    }
                    if (countGlyphSamples) glyphSamples = hudGlyphSamples(glyphQuery, false);
                    if (countBedPrimitives) bedPrimitives = endPrimitiveQuery(primitiveQuery);
                    if (checkBedAlphaSamples) {
                        final var alphaExit = legacy && supportsCompute() ? AlphaSampleExit.HUD_GLYPHS : AlphaSampleExit.INHERITED;
                        bedAlphaSamples = hudAlphaSamples(bedAlphaQuery, alphaExit.ordinal());
                        if (hostAlphaCache != null) seedLegacyAlphaCache(hostAlphaCache[0], hostAlphaCache[1], hostAlphaCache[2]);
                    }
                    if (countScreenEquipmentPrimitives) screenEquipmentPrimitives = endPrimitiveQuery(primitiveQuery);
                    if (checkAlphaReverseBlend && !hudAlphaReverseBlendEquations(false)) {
                        throw new AssertionError("HUD changed the host blend equations");
                    }
                    if (checkWarningBlend && !warningBlendEquations(false)) {
                        throw new AssertionError("Warning changed the host blend equations");
                    }
                    if (checkScreenBlend && !screenBlendEquations(false)) {
                        throw new AssertionError("HUD changed the host blend equations");
                    }
                    if (checkAlphaMaxBlend && !hudAlphaMaxBlendEquations(false)) {
                        throw new AssertionError("HUD changed the host blend equations");
                    }
                    if (countCompute && countSwapCompute) computeInvocations = endWorldComputeQuery(computeQuery);
                    if (probeDrawBuffers && !probeHudDrawBuffers(false)) {
                        throw new AssertionError("HUD draw changed the default draw buffer layout");
                    }
                    if (screenEquipment) {
                        final var textureExit = command.equals("screen-equipment-frame-texture-handoff")
                            ? ScratchTextureExit.CLEARED : ScratchTextureExit.EITHER;
                        final boolean texturesMatch = worldGlyphTextureProbe(false, textureExit.ordinal());
                        final boolean storageMatches = !checkEquipmentStorage || hudGlyphStorageProbe(false);
                        if (!texturesMatch || !storageMatches) {
                            throw new AssertionError("Screen equipment texture or storage handoff did not match");
                        }
                    }
                    if (checkHudStorage && !hudGlyphStorageProbe(false)) {
                        throw new AssertionError("HUD glyphs changed the shader storage bindings or ranges");
                    }
                    final long count = legacy ? peer.getLong(0) : JNI.calls();
                    System.out.println(gamma(legacy) + " " + count +
                                       (hud ? " " + graphicsPixels() + " " + noticePixels() : ""));
                    break;
                case "graphics":
                case "inventory-graphics":
                case "panel-count-graphics":
                case "panel-history-graphics":
                case "panel-chrome-graphics":
                case "radar-graphics":
                    final int graphicsMode = command.equals("graphics") ? 0
                            : command.equals("inventory-graphics") ? 1 : command.equals("panel-count-graphics") ? 2
                            : command.equals("panel-history-graphics") ? 3 : command.equals("panel-chrome-graphics") ? 4 : 5;
                    System.out.println(beginGraphics(legacy, graphicsMode));
                    break;
                case "graphics-core":
                case "panel-history-graphics-core":
                    System.out.println(beginGraphics(legacy, command.equals("graphics-core") ? 0 : 3, true));
                    break;
                case "graphics-error-seed":
                case "graphics-error-read":
                    System.out.println(graphicsError(command.equals("graphics-error-seed")));
                    break;
                case "hud-clear-seed-zero":
                case "hud-clear-seed-nonzero":
                    setCullCache(legacy, prepareGraphics(false, false, false, false));
                    bfl.l = command.equals("hud-clear-seed-zero")
                        ? new bfl.d(0, 0, 0, 0) : new bfl.d(0.875f, 0.75f, 0.625f, 0.5f);
                    seedClearValues(0.625);
                    System.out.println("ok");
                    break;
                case "hud-clear-cache":
                    final bfl.e clearColor = bfl.l.b;
                    System.out.println(Arrays.toString(new float[]{clearColor.a, clearColor.b, clearColor.c,
                                                                    clearColor.d}));
                    break;
                case "hud-clear-live":
                    System.out.println(Arrays.toString(clearValues()));
                    break;
                case "hud-clear-pixels":
                    System.out.println(graphicsPixels());
                    break;
                case "hud-clear-reset-cache":
                    bfl.l = null;
                    System.out.println("ok");
                    break;
                case "hud-texture-cache-begin":
                case "hud-texture-cache-begin-scene":
                    final boolean observeHudScene = command.endsWith("-scene");
                    if (hudTextureProbe != null || (observeHudScene && !legacy)) {
                        throw new IllegalStateException(command);
                    }
                    hudTextureProbe = new HudTextureProbe(legacy, observeHudScene);
                    System.out.println("ok");
                    break;
                case "hud-texture-cache-end":
                    if (hudTextureProbe == null) throw new IllegalStateException(command);
                    final int[][] hudTextureResult;
                    try {
                        hudTextureResult = hudTextureProbe.result();
                    } finally {
                        hudTextureProbe.restore();
                        hudTextureProbe = null;
                    }
                    System.out.println(Arrays.deepToString(hudTextureResult));
                    break;
                case "panel-history-scissor-graphics":
                    System.out.println(beginGraphics(legacy, 11));
                    break;
                case "panel-badge-graphics":
                case "panel-badge-graphics-core":
                    System.out.println(beginGraphics(legacy, 12, command.endsWith("-core")));
                    break;
                case "warning-graphics":
                    System.out.println(beginGraphics(legacy, 6));
                    break;
                case "trajectory-graphics":
                case "trajectory-graphics-compat":
                    System.out.println(beginGraphics(legacy, 7, false, command.endsWith("-compat")));
                    break;
                case "graphics-compute":
                    System.out.println(supportsCompute());
                    break;
                case "graphics-version":
                    System.out.println(graphicsVersion());
                    break;
                case "world-compute-invocations":
                case "hud-compute-invocations":
                case "panel-history-compute-invocations":
                    System.out.println(computeInvocations);
                    break;
                case "bed-primitives":
                    System.out.println(bedPrimitives);
                    break;
                case "bed-alpha-samples":
                    System.out.println(bedAlphaSamples);
                    break;
                case "hud-glyph-samples":
                    System.out.println(glyphSamples);
                    break;
                case "world-alpha-samples":
                    System.out.println(worldAlphaSamples);
                    break;
                case "screen-equipment-primitives":
                    System.out.println(screenEquipmentPrimitives);
                    break;
                case "position-trail-scene":
                    visualScene(legacy, 0);
                    System.out.println("ok");
                    break;
                case "position-trail-peer":
                    radarEntity(legacy, RadarEntity.PLAYER, 0.2, 0, -4, 0.2, 0, -4);
                    System.out.println("ok");
                    break;
                case "drops-add-depth-sample":
                    addDroppedItem(legacy, FixtureItem.EMERALD, 7, -1.4, 0.6, -3.5);
                    System.out.println("ok");
                    break;
                case "position-trail-name-reads":
                    System.out.println(legacy ? ave.S.f.f.stream().map(entity -> entity.radarNameReads).toList()
                                             : flk.F.s.entities.stream().map(entity -> entity.radarNameReads).toList());
                    break;
                case "position-trail-position-off":
                    if (legacy) throw new IllegalArgumentException(command);
                    flk.F.t.t = null;
                    System.out.println("ok");
                    break;
                case "native-delay-scene":
                    visualScene(legacy, 0);
                    radarPosition(legacy ? ave.S.h : flk.F.t, 0, 0, 0, 0, 0, 0);
                    radarEntity(legacy, RadarEntity.PLAYER, 0, 0, 4, 0, 0, 4);
                    if (legacy) {
                        ave.S.h.y = 0;
                        ave.S.h.W = 100;
                        ave.S.f.f.get(1).c = 41;
                    } else {
                        flk.F.t.aA = 0;
                        flk.F.t.af = 100;
                        flk.F.s.entities.get(1).p = 41;
                    }
                    System.out.println("ok");
                    break;
                case "native-delay-query":
                case "native-delay-invalid-query":
                    System.out.println(Arrays.toString(queryNativeDelays(command.equals("native-delay-invalid-query"))));
                    break;
                case "bed-graphics":
                    System.out.println(beginGraphics(legacy, 8));
                    break;
                case "bed-graphics-core":
                    System.out.println(beginGraphics(legacy, 8, true));
                    break;
                case "drops-graphics":
                    System.out.println(beginGraphics(legacy, 9));
                    break;
                case "trajectory-focus":
                    System.out.println(focusTrajectoryWindow());
                    break;
                case "trajectory-foreground":
                    System.out.println(trajectoryForeground());
                    break;
                case "view-prepare":
                    ave.S.ad.y = 50;
                    ave.S.ad.A = 20;
                    ave.S.ad.z = -5;
                    ave.S.ad.B = -15;
                    ave.S.ad.P = 10;
                    ave.S.ad.s = 14;
                    ave.S.ad.Q = 20;
                    ave.S.ad.t = 24;
                    ave.S.ad.R = 30;
                    ave.S.ad.u = 34;
                    ave.S.Y.c = 0.5f;
                    ave.S.t.aB = 2;
                    System.out.println("ok");
                    break;
                case "view-state":
                    System.out.println(ave.S.t.aB + " " + ave.S.ad.y + " " + ave.S.ad.z + " " +
                                       ave.S.ad.A + " " + ave.S.ad.B);
                    break;
                case "view-cache":
                    System.out.println(ave.S.aa.e + " " + ave.S.aa.f);
                    break;
                case "view-terrain":
                    System.out.println(Long.toHexString(Double.doubleToRawLongBits(ave.S.g.M)) + " " +
                                       Long.toHexString(Double.doubleToRawLongBits(ave.S.g.L)));
                    break;
                case "view-camera-cache":
                    System.out.println(ave.S.renderer.cameraCacheYaw + " " + ave.S.renderer.cameraCachePitch);
                    break;
                case "view-replace":
                    oldLegacy = ave.S.t;
                    oldViewCamera = ave.S.ad;
                    ave.S.t = new avh();
                    ave.S.ad = new pk();
                    ave.S.ad.y = 70;
                    ave.S.ad.A = 60;
                    ave.S.ad.z = 10;
                    System.out.println("ok");
                    break;
                case "view-old-state":
                    System.out.println(oldLegacy.aB + " " + oldViewCamera.y + " " + oldViewCamera.z + " " +
                                       oldViewCamera.A + " " + oldViewCamera.B);
                    break;
                case "view-draw":
                case "view-draw-without-end":
                    ave.S.renderer.a(command.equals("view-draw") ? 1 : 0, ave.S.Y.c, 0);
                    System.out.println(ave.S.renderer.yaw + " " + ave.S.renderer.pitch);
                    break;
                case "view-distance-off":
                    System.out.println(setViewDistance(false, 0, false, false));
                    break;
                case "view-distance-draw":
                    final int previousClips = ave.S.f.trajectoryClips;
                    ave.S.renderer.a(1, ave.S.Y.c, 0);
                    System.out.println(ave.S.renderer.cameraZ + " " + ave.S.renderer.unrelatedZ + " " +
                                       (ave.S.f.trajectoryClips - previousClips));
                    break;
                case "view-transforms":
                    System.out.println(Arrays.toString(GL11.cameraTransforms()));
                    break;
                case "associated-cyan-pixels":
                    System.out.println(associatedCyanPixels());
                    break;
                case "associated-bottom":
                    System.out.println(associatedBottom());
                    break;
                case "associated-score":
                case "associated-crouch":
                case "associated-normal":
                    final boolean scoreboard = command.equals("associated-score");
                    final boolean crouched = command.equals("associated-crouch");
                    if (legacy) {
                        final wn peer = (wn) ave.S.f.f.get(1);
                        peer.belowName = scoreboard;
                        peer.sneaking = crouched;
                    } else {
                        final coy peer = (coy) flk.F.s.entities.get(1);
                        peer.belowName = scoreboard;
                        peer.crouching = crouched;
                    }
                    System.out.println("ok");
                    break;
                case "associated-close-view":
                    if (legacy) {
                        // Look down -Z in the fixed legacy matrix while preserving the tick launch yaw.
                        ave.S.h.A = 450;
                        radarPosition(ave.S.ad, 106, 66.6, 201.25, 106, 66.6, 201.25);
                    } else {
                        radarPosition(flk.F.u, 106, 66.6, 198.75, 106, 66.6, 198.75);
                    }
                    System.out.println("ok");
                    break;
                case "graphics-stop":
                    bqs.measureHudLayer = false;
                    stopGraphics();
                    System.out.println("ok");
                    break;
                case "leave":
                    if (legacy) ave.S.h = null;
                    else flk.F.t = null;
                    System.out.println("ok");
                    break;
                case "enter":
                    if (legacy) ave.S.h = new bew();
                    else flk.F.t = new gkx();
                    System.out.println("ok");
                    break;
                case "replace":
                    if (legacy) {
                        oldLegacy = ave.S.t;
                        ave.S.t = new avh();
                    } else {
                        oldModern = flk.F.n;
                        flk.F.n = new flo();
                    }
                    System.out.println("ok");
                    break;
                case "previous":
                    System.out.println(oldGamma(legacy));
                    break;
                case "gamma-box-off":
                    if (legacy) throw new IllegalArgumentException(command);
                    flk.F.n.ck.k = null;
                    System.out.println("ok");
                    break;
                default:
                    throw new IllegalArgumentException(command);
            }
        }
    }
}
