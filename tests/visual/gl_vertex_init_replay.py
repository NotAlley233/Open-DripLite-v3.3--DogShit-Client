"""Record vertex resource calls from an original initialization block."""

from unicorn.x86_const import (
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

from tests.visual.notifications_differential import Sample


class VertexInitReplay(Sample):
    def __init__(self, image):
        super().__init__(image)
        self.calls = []
        self.names = iter(range(100, 110))
        self.frame = self.stack - 8
        self.put("Q", 0x4a4e70, self.context)
        self.put("Q", 0x4a4e80, self.objects)
        callbacks = (
            (0x00, lambda: self.generate("generate buffer")),
            (0x10, lambda: self.record("upload", UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R9)),
            (0x20, lambda: self.record("bind buffer", UC_X86_REG_RCX, UC_X86_REG_RDX)),
            (0x28, lambda: self.generate("generate VAO")),
            (0x38, lambda: self.record("bind VAO", UC_X86_REG_RCX)),
            (0x40, lambda: self.record("enable attribute", UC_X86_REG_RCX)),
            (0x50, self.attribute),
        )
        self.cpu.mem_write(self.context, bytes(0x400))
        for slot, callback in callbacks:
            address = self.exit + 0x200 + slot * 4
            self.put("Q", self.context + slot, address)
            self.stub(address, lambda *_, fn=callback: fn())

    def record(self, operation, *registers):
        self.calls.append((operation, *(self.reg(register) for register in registers)))

    def generate(self, operation):
        assert self.reg(UC_X86_REG_RCX) == 1
        name = next(self.names)
        self.put("I", self.reg(UC_X86_REG_RDX), name)
        self.calls.append((operation, name))

    def attribute(self):
        registers = (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        self.calls.append(("attribute", *(self.reg(register) for register in registers),
                           *self.get("I4xQ", self.reg(UC_X86_REG_RSP) + 0x28)))

    def run(self, start, end, *, max_instructions=500):
        self.set(UC_X86_REG_RSP, self.frame)
        self.cpu.emu_start(start, end, count=max_instructions)
        assert self.reg(UC_X86_REG_RIP) == end
        return self.calls
