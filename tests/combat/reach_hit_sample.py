"""Replay the reach combo gate and JNI write order in the two original images."""

import argparse
import sys
from pathlib import Path
import subprocess
from typing import NamedTuple

from unicorn.x86_const import UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R9

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.movement.fake_lag_sample import TrailSample


class Step(NamedTuple):
    label: str
    allowed: bool
    target: int = 4
    hurt: int = 0
    local_hurt: int = 0
    age: int = 200
    last_attack: int = 100
    combo_only: bool = True
    limit: int = 0
    available: bool = True

    def native(self):
        return " ".join(map(str, (int(self.available), self.target, self.hurt, self.local_hurt, self.age,
                                  self.last_attack, int(self.combo_only), self.limit)))


STEPS = (
    Step("first target", False, hurt=1),
    Step("counter rises with hurt time", True, hurt=2),
    Step("same hurt time retains the count", True, hurt=2),
    Step("limit is exclusive", False, hurt=2, limit=1),
    Step("a larger limit accepts the same count", True, hurt=2, limit=2),
    Step("age difference 101 resets", False, hurt=3, last_attack=99),
    Step("age difference 100 resumes", True, hurt=3),
    Step("hurt time 9 resets", False, hurt=4, local_hurt=9),
    Step("reset did not advance the target hurt time", True, hurt=4, local_hurt=8),
    Step("changed entity resets", False, target=7, hurt=4),
    Step("local damage allowed without combo", True, target=7, local_hurt=10, combo_only=False),
    Step("no target allowed without combo", True, available=False, combo_only=False),
    Step("first target after absence", False, target=7, hurt=1),
    Step("wrapped signed age difference", True, target=7, hurt=2, age=-2147483648, last_attack=2147483647),
    Step("negative limit applies to matching target", False, target=7, hurt=2, combo_only=False, limit=-1),
    Step("absence clears the combo again", False, available=False),
)


class ReachHitImage(TrailSample):
    target = TrailSample.candidates + 0x100
    bridge = TrailSample.player + 0xA00
    table = TrailSample.player + 0xB00
    jni = TrailSample.player + 0xC00

    def __init__(self, image):
        super().__init__(image)
        self.frame()
        self.put("iii", self.hud + 0xAFC, 0, -1, 0)
        self.stub(0xE8D90, self.select_target)
        self.put("Q", self.bridge + 8, self.table)
        self.put("Q", self.table + 0x18, self.jni)
        self.put("Q", self.jni, self.camera)
        self.put("Q", self.camera + 0x340, self.exit + 0x260)
        self.stub(self.exit + 0x260, self.write_field)

    def select_target(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.target if self.available else 0, 0)

    def write_field(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        self.writes.append((self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_R9)))

    def combo(self, step):
        self.available = step.available
        self.put("i", self.target + 0xE0, step.target)
        self.put("i", self.target + 0xDC, step.hurt)
        self.put("i", self.player + 0xDC, step.local_hurt)
        self.put("i", self.player + 0xD0, step.age)
        self.put("i", self.player + 0xC8, step.last_attack)
        self.put("B", self.config + 0x2D2, step.combo_only)
        self.put("i", self.config + 0x2D4, step.limit)
        self.call(0xB7F90, self.hud, self.context, self.config + 0x2C8)
        return bool(self.reg(UC_X86_REG_RAX) & 0xFF)

    def verify_writes(self):
        tests = ((8, 9, 22, 33, 44), (0, 9, 22, 33, 44), (8, 0, 22, 33, 44),
                 (0, 0, 22, 33, 44), (8, 9, 22, 0, 44), (8, 9, 0, 33, 44))
        for crosshair, pointed, client, hit, entity in tests:
            self.writes = []
            self.put("2Q", self.bridge + 0x48, crosshair, pointed)
            self.call(0x265410, self.bridge, client, hit, entity)
            expected = [(client, field, value) for field, value in ((crosshair, hit), (pointed, entity))
                        if client and field]
            assert self.writes == expected, (self.writes, expected)
        return len(tests)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    native = None
    if args.native:
        native = subprocess.run([str(args.native.resolve())], input="\n".join(s.native() for s in STEPS) + "\n",
                                check=True, capture_output=True, text=True).stdout.splitlines()
        assert len(native) == len(STEPS), native
    for path in args.images:
        image = ReachHitImage(path.read_bytes())
        for index, step in enumerate(STEPS):
            result = image.combo(step)
            assert result == step.allowed, (step, result)
            if native is not None:
                assert int(native[index]) == result, (step, native[index], result)
        writes = image.verify_writes()
        print(f"{path}: {len(STEPS)} combo cases and {writes} JNI field write sequences verified")


if __name__ == "__main__":
    main()
