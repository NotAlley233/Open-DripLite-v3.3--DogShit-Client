"""Exercise the actual DLL against small, independent JVM layouts. No game files."""
from __future__ import annotations

import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tests/shared"))
from host_profile_fixtures import ClassFile
from local_controls_host import pipe


# Client, singleton, Settings, settings, gamma, Player, player, Level, level,
# Gui, gui, tick, Option, value. These fixtures never read the generated C++.
SHORT = {
    13: "bao M bbj u aG bjk h bjf f bbv r n - -",
    15: "ave S avh t aJ bew h bdb f avo q n - -",
    23: "bib R bid t aE bud h bsb f biq q m - -",
    47: "enn F enr m cb fiy t few s eow l w enq k",
    49: "evi E evm m cb fsj s fns r ewt l aa evl k",
    50: "ffh E ffl m cd gcs s fxx r fgs l Z ffk k",
    51: "fgo E fgs m ce geb s fzf r fhy l Y fgr k",
    53: "fmg F fmk n ck gkh t gfk s fnr m am fmj k",
    54: "flk F flo n ck gkx t gga s foe m am fln k",
}
LEGACY = (13, 15, 23)
MODERN = (37, 40, 43, 44, 45, 47, 49, 50, 51, 53, 54)
MC = "net/minecraft/"
CLIENT = MC + "client/"


class Layout:
    def __init__(self, mapping, selector, corrupt=False):
        self.classes = {}
        self.fields = {}
        if mapping in (0, 3):
            client, instance, settings, options, gamma, player, actor, level, world, gui, hud, tick, \
                option, value = SHORT[selector].split()
        elif mapping in (1, 2):
            client, settings, gui = CLIENT + "Minecraft", CLIENT + "settings/GameSettings", CLIENT + "gui/GuiIngame"
            player = CLIENT + "entity/" + ("EntityClientPlayerMP" if selector == 13 else "EntityPlayerSP")
            level, option, value = CLIENT + "multiplayer/WorldClient", "-", "-"
            if mapping == 1:
                instance, actor, world = ("instance", "player", "world") if selector == 23 else \
                    ("theMinecraft", "thePlayer", "theWorld")
                options, gamma, hud, tick = "gameSettings", "gammaSetting", "ingameGUI", "updateCounter"
            else:
                instance, options, gamma = "field_71432_P", "field_71474_y", "field_74333_Y"
                actor, world, hud, tick = "field_71439_g", "field_71441_e", "field_71456_v", "field_73837_f"
                if selector == 23:
                    self.classes["Marker"] = MC + "util/NonNullList"
        elif mapping in (4, 5):
            client, settings, gui = CLIENT + "Minecraft", CLIENT + "Options", CLIENT + "gui/Gui"
            player, level, option = CLIENT + "player/LocalPlayer", CLIENT + "multiplayer/ClientLevel", CLIENT + "OptionInstance"
            if mapping == 4:
                instance, options, gamma, value = "instance", "options", "gamma", "value"
                actor, world, hud, tick = "player", "level", "gui", "tickCount"
            else:
                instance, options, gamma, value = "f_90981_", "f_91066_", "f_92071_", "f_231481_"
                actor, world, hud, tick = "f_91074_", "f_91073_", "f_91065_", "f_92989_"
        else:
            client, settings, gui, player, level, option = (
                MC + "class_" + str(i) for i in (310, 315, 329, 746, 638, 7172))
            instance, options, gamma, value = "field_1700", "field_1690", "field_1840", "field_37868"
            actor, world, hud, tick = "field_1724", "field_1687", "field_1705", "field_2042"
        self.classes.update(Client=client, Settings=settings, Player=player, Level=level, Gui=gui)
        self.fields["Client"] = dict(instance=instance, settings=options, player=actor, level=world, gui=hud)
        self.fields["Gui"] = {"ticks": tick}
        if selector >= 43:
            self.classes["Option"] = option
            self.fields["Option"] = {"value": value}
        storage = "legacy" if selector < 25 else "direct" if selector < 43 else "boxed"
        if corrupt:
            storage = "direct" if storage != "direct" else "legacy"
        self.fields["Settings"] = {storage: gamma}
        if mapping >= 4:
            intermediary = mapping == 6
            marks = {
                40: ("world/level/chunk/PalettedContainer$Data", "class_2841$class_6561"),
                45: ("world/entity/WalkAnimationState", "class_8080"),
                47: ("world/level/material/MapColor", "class_8080"),
                49: ("world/TickRateManager", "class_8921"),
                50: ("core/component/DataComponents", "class_9334"),
            }
            if selector in marks:
                self.classes["Marker"] = MC + marks[selector][int(intermediary)]
            if selector == 44 and intermediary:
                self.classes["Marker"] = "com/mojang/math/Matrix4f"
            if selector >= 43:
                if intermediary:
                    self.classes["Timer"] = MC + ("class_317" if selector < 51 else "class_9779$class_9781")
                    self.fields["Client"]["timer"] = "field_1728" if selector < 53 else "field_52750"
                    if 47 <= selector <= 50:
                        self.fields["Timer"] = {"millis": "field_1969"}
                else:
                    self.classes["Timer"] = CLIENT + ("Timer" if selector < 51 else "DeltaTracker$Timer")
                    self.fields["Client"]["timer"] = ("f_90991_" if mapping == 5 and selector < 51
                                                       else "timer" if selector < 53 else "deltaTracker")

    def class_target(self, _, name):
        return self.classes.get(name, name)

    def descriptor_target(self, _, desc):
        return re.sub(r"L([^;]+);", lambda m: "L" + self.class_target(None, m[1]) + ";", desc)

    def map_member(self, _, owner, name, desc, method):
        field = name if method else self.fields.get(owner, {}).get(name, name)
        return field, self.descriptor_target(None, desc)


def cases():
    for selector in SHORT:
        yield (0 if selector < 25 else 3), selector, None, 1, False
    for mapping in (1, 2):
        for selector in LEGACY:
            yield mapping, selector, None, 2 if mapping == 2 and selector != 13 else 1, False
    for mapping in (4, 5, 6):
        for selector in MODERN:
            yield mapping, selector, str(selector), 3, False
            if selector == 53 or (selector == 44 and mapping != 6):
                continue  # indistinguishable from an adjacent core signature
            yield mapping, selector, None, 2, False
    yield 2, 23, "23", 3, False
    for mapping, selector in ((0, 13), (4, 40), (6, 49)):
        yield mapping, selector, None, 0, True
    for forced in ("0", "26", "55", "54x", "-1", "256", "15", "37", "53"):
        yield 3, 54, forced, 0, False


def check(java, dll, fixture, classes, mapping, selector, forced, source):
    env = dict(os.environ, OPENDRIP_AUTOSTART="0", OPENDRIP_WATERMARK="0", OPENDRIP_SELF_STATUS="0")
    if forced is None:
        env.pop("OPENDRIP_HOST_SELECTION", None)
    else:
        env["OPENDRIP_HOST_SELECTION"] = forced
    command = [java, "-Xcheck:jni", "-XX:+DisableAttachMechanism", "-XX:-EnableDynamicAgentLoading",
               "-cp", classes, "Fixture", fixture, dll, str(selector), "accept" if source else "reject"]
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, env=env, cwd=classes) as proc:
        try:
            if source:
                deadline = time.monotonic() + 10
                while proc.poll() is None and time.monotonic() < deadline:
                    try:
                        tokens = pipe(proc.pid, "FIELDS 29\n")
                    except AssertionError as error:
                        if error.args[0] not in (2, 231):  # pipe not yet created / busy
                            raise
                        time.sleep(0.02)
                        continue
                    if tokens[-4:] == ["HOST", str(selector), str(mapping), str(source)]:
                        break
                    if tokens[-4:-3] == ["HOST"] and tokens[-3] != "0":
                        raise AssertionError(tokens[-4:])
                    time.sleep(0.02)
                else:
                    proc.kill()
                    raise AssertionError(proc.communicate()[0] or "control probe timed out")
                previous = pipe(proc.pid, "FIELDS 28\n")
                assert previous[-2] == "NIO" and "HOST" not in previous, previous[-5:]
            output, _ = proc.communicate("continue\n" if source else None, timeout=12)
            assert proc.returncode == 0 and "WARNING in native method" not in output, output
            assert ("ready" in output.splitlines()) == bool(source), output
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.communicate()


def main(jdk, dll, fixture):
    java, javac = [jdk / "bin" / name for name in ("java.exe", "javac.exe")]
    lwjgl = ROOT / "tests/jvm/org/lwjgl"
    with tempfile.TemporaryDirectory(prefix="host-profiles-") as tmp:
        base = Path(tmp) / "base"
        subprocess.run([javac, "-g:none", "-d", base, Path(__file__).with_name("Fixture.java"),
                        lwjgl / "system/JNI.java", lwjgl / "opengl/WindowsContextImplementation.java",
                        lwjgl / "opengl/GL11.java", lwjgl / "opengl/GL11C.java"], check=True)
        sources = [p.read_bytes() for p in base.rglob("*.class")]
        failures = []
        for count, case in enumerate(cases(), 1):
            mapping, selector, forced, source, corrupt = case
            classes = Path(tmp) / str(count)
            layout = Layout(mapping, selector, corrupt)
            for raw in sources:
                cf = ClassFile(raw)
                target = classes / (cf.rewrite(layout, "") + ".class")
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(cf.serialize())
            try:
                check(java, dll, fixture, classes, mapping, selector, forced, source)
            except AssertionError as error:
                failures.append(case)
                print(f"FAIL {case} {error}", flush=True)
                if len(failures) >= 4:
                    break
        if failures:
            raise SystemExit(f"{len(failures)} failures in {count} cases")
        print(f"PASS {count} independent JVM layouts, overrides and rejection cases")


if __name__ == "__main__":
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
