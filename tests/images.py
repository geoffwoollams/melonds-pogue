"""Makes the games the tests play, from nothing: images.py FOLDER
The game shows a colour on each screen. The upper one: how often A was pressed, eight more each time, kept in the cartridge's
memory (red), and time (blue). The lower one: the pen's place across (red), whether it is down (green), and A, B, Select and Start (blue)."""
import os
import random
import struct
import subprocess
import sys
import zipfile

folder = sys.argv[1]


class Arm:
    """As much of an assembler as that needs"""
    ALWAYS, EQUAL, OTHER = 0xE, 0, 1

    def __init__(self):
        self.words, self.labels, self.jumps, self.constants = [], {}, [], []

    def put(self, word): self.words.append(word)
    def label(self, name): self.labels[name] = len(self.words)

    def const(self, to, value):
        self.constants.append((len(self.words), value))
        self.put(0xE59F0000 | to << 12)

    def imm(self, how, to, at, value): self.put(how << 20 | at << 16 | to << 12 | value)
    def mov(self, to, value): self.imm(0xE3A, to, 0, value)
    def add(self, to, at, value): self.imm(0xE28, to, at, value)
    def and_(self, to, at, value): self.imm(0xE20, to, at, value)
    def tst(self, at, value): self.imm(0xE31, 0, at, value)
    def cmp(self, at, value): self.imm(0xE35, 0, at, value)
    def shift(self, to, at, by): self.put(0xE1A00000 | to << 12 | abs(by) << 7 | (0x20 if by < 0 else 0) | at) # to the left, or right
    def orr(self, to, one, two, by=0): self.put(0xE1800000 | one << 16 | to << 12 | by << 7 | two)
    def bic(self, to, one, two): self.put(0xE1C00000 | one << 16 | to << 12 | two)
    def not_(self, to, at): self.put(0xE1E00000 | to << 12 | at)
    def half(self, store, to, at, by=0): self.put((0xE1C000B0 if store else 0xE1D000B0) | at << 16 | to << 12 | (by & 0xF0) << 4 | by & 15)
    def word(self, store, to, at, by=0): self.put((0xE5800000 if store else 0xE5900000) | at << 16 | to << 12 | by)

    def jump(self, name, when=ALWAYS, call=False):
        self.jumps.append((len(self.words), name))
        self.put(when << 28 | (0x0B000000 if call else 0x0A000000))

    def back(self): self.put(0xE12FFF1E)

    def done(self):
        for at, name in self.jumps: self.words[at] |= (self.labels[name] - at - 2) & 0xFFFFFF
        for at, value in self.constants:
            self.words[at] |= (len(self.words) - at - 2) * 4
            self.words.append(value)
        return struct.pack(f"<{len(self.words)}I", *self.words)


IO, SHARED = 0x04000000, 0x02300000


def main_program(address_bytes, flash):
    a = Arm()
    a.const(10, IO); a.const(5, IO + 0x100); a.const(11, 0x05000000); a.const(4, 0x05000400); a.const(9, SHARED); a.const(12, IO + 0x1A0)
    a.const(0, IO + 0x304); a.const(1, 0x8203); a.half(1, 1, 0)
    a.const(1, 0x10000); a.word(1, 1, 10); a.const(0, IO + 0x1000); a.word(1, 1, 0)
    a.const(1, 0x20000000); a.word(1, 1, 12, 4); a.const(1, 0xE080); a.half(1, 1, 12, 0x64) # the cartridge is on, and this processor's
    a.jump("read", call=True)
    a.mov(7, 0); a.mov(6, 0)
    a.label("frame")
    a.half(0, 0, 10, 6); a.cmp(0, 192); a.jump("frame", a.EQUAL)
    a.label("wait")
    a.half(0, 0, 10, 6); a.cmp(0, 192); a.jump("wait", a.OTHER)
    a.half(0, 0, 5, 0x30); a.not_(0, 0); a.shift(0, 0, 22); a.shift(0, 0, -22)
    a.bic(1, 0, 7); a.shift(7, 0, 0); a.tst(1, 1); a.jump("same", a.EQUAL)
    a.add(8, 8, 8); a.and_(8, 8, 0xF8); a.jump("write", call=True)
    a.label("same")
    a.add(6, 6, 1); a.shift(1, 6, -3); a.and_(1, 1, 31); a.shift(0, 8, -3); a.orr(0, 0, 1, 10); a.half(1, 0, 11)
    a.half(0, 1, 9); a.half(0, 2, 9, 4); a.shift(2, 2, -7); a.and_(2, 2, 31)
    a.tst(1, 0x40); a.jump("up", a.OTHER)
    a.mov(3, 31); a.orr(2, 2, 3, 5)
    a.label("up")
    a.and_(3, 7, 15); a.orr(2, 2, 3, 10); a.half(1, 2, 4)
    a.jump("frame")

    # r0 goes out and comes back; the chip stays selected while r2 is 0x40
    a.label("send")
    a.const(3, 0xA000); a.orr(3, 3, 2); a.half(1, 3, 12); a.half(1, 0, 12, 2)
    a.label("busy")
    a.half(0, 3, 12); a.tst(3, 0x80); a.jump("busy", a.OTHER)
    a.half(0, 0, 12, 2); a.back()

    def command(*data): # the last lets go; None is r8
        for i, each in enumerate(data):
            a.mov(2, 0 if i == len(data) - 1 else 0x40)
            a.shift(0, 8, 0) if each is None else a.mov(0, each)
            a.jump("send", call=True)

    address = [0] * (address_bytes - 1) + [16]
    a.label("read")
    a.put(0xE92D4000)
    command(3, *address, 0, 0, 0, 0); a.and_(8, 0, 0xFF); a.cmp(8, 0xFF); a.jump("used", a.OTHER); a.mov(8, 0)
    a.label("used")
    a.put(0xE8BD8000)
    a.label("write")
    a.put(0xE92D4000)
    if flash: command(6); command(0xDB, *address)
    command(6); command(2, *address, None, None, None, None)
    a.put(0xE8BD8000)
    return a.done()


def second_program(): # the console's other processor has the pen
    a = Arm()
    a.const(10, IO + 0x100); a.const(12, IO + 0x1C0); a.const(9, SHARED)
    a.label("again")
    a.half(0, 0, 10, 0x36); a.half(1, 0, 9)
    a.const(2, 0x8A01); a.mov(0, 0xD1); a.jump("send", call=True); a.mov(0, 0); a.jump("send", call=True); a.shift(4, 0, 5)
    a.const(2, 0x8201); a.mov(0, 0); a.jump("send", call=True); a.shift(0, 0, -3); a.orr(0, 4, 0); a.half(1, 0, 9, 4)
    a.const(0, 0x2000)
    a.label("rest")
    a.put(0xE2500001); a.jump("rest", a.OTHER); a.jump("again")
    a.label("send")
    a.half(1, 2, 12); a.half(1, 0, 12, 2)
    a.label("busy")
    a.half(0, 3, 12); a.tst(3, 0x80); a.jump("busy", a.OTHER)
    a.half(0, 0, 12, 2); a.back()
    return a.done()


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8): crc = crc >> 1 ^ (0xA001 if crc & 1 else 0)
    return crc


def banner():
    icon = bytes((0x11 if (i // 32) % 2 else 0x20) for i in range(512))
    palette = struct.pack("<16H", 0, 31, 31 << 5, *[0] * 13)
    names = ["テスト", "Test Game\nThe Second Line\nNobody", "Jeu d'essai\nPersonne", "Prüfspiel\nNiemand", "", "Juego\nNadie"]
    titles = b"".join(name.encode("utf-16-le").ljust(256, b"\0") for name in names)
    body = icon + palette + titles
    return struct.pack("<HH", 1, crc16(body)) + bytes(28) + body


def game(code=b"TSTE", address_bytes=2, flash=False, unit=0, homebrew=False, name=True):
    main, second = main_program(address_bytes, flash), second_program()
    first = 0x200 if homebrew else 0x8000
    after = first + len(main) + 0x1FF & ~0x1FF
    picture = after + len(second) + 0x1FF & ~0x1FF
    header = bytearray(0x200)
    header[0:12] = b"TESTGAME".ljust(12, b"\0"); header[12:16] = code; header[0x12] = unit
    struct.pack_into("<4I", header, 0x20, first, 0x02000000, 0x02000000, len(main))
    struct.pack_into("<4I", header, 0x30, after, 0x02380000, 0x02380000, len(second))
    struct.pack_into("<I", header, 0x68, picture if name else 0)
    whole = picture + 0x840
    struct.pack_into("<II", header, 0x80, whole, 0x200)
    struct.pack_into("<H", header, 0x15E, crc16(header[:0x15E]))
    data = bytes(header).ljust(first, b"\0") + main
    data = data.ljust(after, b"\0") + second
    return (data.ljust(picture, b"\0") + banner()).ljust(max(whole, 0x2000), b"\0")


def write(name, data):
    path = os.path.join(folder, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as file: file.write(data)


test = game()
write("Test Game.nds", test)
write("flash.nds", game(b"FLSP", 3, True))
write("small.nds", game(b"SMLJ", 1))
write("homebrew.nds", game(b"####", homebrew=True))
write("both.nds", game(b"BTHE", unit=2))
write("sub/No Name.nds", game(b"NNME", name=False))
changed = bytearray(test); changed[0] ^= 1; struct.pack_into("<H", changed, 0x15C, 0xCF56)
write("changed.nds", changed)
with zipfile.ZipFile(os.path.join(folder, "packed.zip"), "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("readme.txt", "x"); z.writestr("Inside.nds", test)
subprocess.run(["7z", "a", "-bso0", os.path.join(folder, "packed.7z"), os.path.join(folder, "Test Game.nds")], check=False)
# the same games packed in other ways, with something ahead of them that doesn't get smaller; and with damage after what tells what they are
noise = random.Random(1).randbytes(400000)
write("ways/0.txt", noise); write("ways/Test Game.nds", bytes(test) + random.Random(2).randbytes(400000)); write("homebrew/0.txt", noise); write("homebrew/homebrew.nds", game(b"####", homebrew=True))
for name, what, how in (("lzma2", "ways", ["-m0=lzma2", "-ms=on"]), ("lzma", "ways", ["-m0=lzma", "-ms=on"]), ("ppmd", "ways", ["-m0=ppmd"]),
                        ("filter", "ways", ["-m0=bcj", "-m1=lzma"]), ("copy", "ways", ["-m0=copy"]), ("own", "homebrew", ["-ms=on"])):
    subprocess.run(["7z", "a", "-bso0", *how, os.path.join(folder, "ways", name + ".7z"), os.path.join(folder, what, "0.txt"),
                    os.path.join(folder, what, "Test Game.nds" if what == "ways" else "homebrew.nds")], check=False)
for name, kind in (("deflate", zipfile.ZIP_DEFLATED), ("stored", zipfile.ZIP_STORED)):
    with zipfile.ZipFile(os.path.join(folder, "ways", name + ".zip"), "w", kind) as z: z.write(os.path.join(folder, "ways/Test Game.nds"), "Test Game.nds")
with zipfile.ZipFile(os.path.join(folder, "ways/own.zip"), "w", zipfile.ZIP_DEFLATED) as z: z.write(os.path.join(folder, "homebrew/homebrew.nds"), "homebrew.nds")
for name, end in (("deflate.zip", lambda data: data.rindex(b"PK\1\2")), ("lzma2.7z", lambda data: 32 + struct.unpack_from("<Q", data, 12)[0])):
    if not os.path.exists(os.path.join(folder, "ways", name)): continue
    data = bytearray(open(os.path.join(folder, "ways", name), "rb").read())
    data[end(data) - 5000] ^= 0xFF
    write("ways/late/" + name, data)
write("odd/dsi.nds", game(b"DSIE", unit=3))
write("odd/cut.nds", test[:0x8100])
write("odd/empty.nds", b"")
write("odd/noise.nds", bytes(i * 37 & 255 for i in range(100000)))
wild = bytearray(test); struct.pack_into("<4I", wild, 0x20, 0x8000, 0xFFFFFFF0, 0xFFFFFFF0, 0x3BFE00)
write("odd/wild.nds", wild)
write("odd/text.txt", b"no game")


def at_the_end(size, first, program, code): # whose program is the last thing in it
    data = bytearray(size)
    data[0:12] = b"TESTGAME".ljust(12, b"\0"); data[12:16] = code
    struct.pack_into("<4I", data, 0x20, first, 0x02000000, 0x02000000, len(program))
    struct.pack_into("<4I", data, 0x30, 0x200, 0x02380000, 0x02380000, 4)
    struct.pack_into("<I", data, 0x200, 0xEAFFFFFE)
    struct.pack_into("<H", data, 0x15E, crc16(data[:0x15E]))
    data[first:first + len(program)] = program
    return data


stay = struct.pack("<I", 0xEAFFFFFE)
write("end/protected.nds", at_the_end(0x8000, 0x7F00, struct.pack("<II", 0xE7FFDEFF, 0xE7FFDEFF) + stay * 62, b"ENDE"))
driver = stay * 60 + struct.pack("<I", 0xBF8DA5ED) + b" Chishm\0" + bytes([1, 15, 0, 15]) # a place for homebrew's SD card driver
outside = bytearray(game(b"DSIO", unit=2)) # and its part for the DSi, which isn't used, is somewhere else altogether
struct.pack_into("<I", outside, 0x1B0, 1); struct.pack_into("<4I", outside, 0x1C0, 0x30000000, 0, 0, 0x4000); struct.pack_into("<4I", outside, 0x1D0, 0x8000, 0, 0, 0x7FFFFFFF)
write("end/outside.nds", outside)
write("end/driver.nds", at_the_end(0x2000, 0x1F00, driver, b"####"))
write("end/room.nds", at_the_end(0x2000, 0x1800, (driver + b"no driver").ljust(0x800, b"\0"), b"####"))
write("odd/noise.zip", b"PK\3\4" + bytes(5000))
write("odd/noise.7z", b"7z\xBC\xAF\x27\x1C" + bytes(i * 91 & 255 for i in range(5000)))
with zipfile.ZipFile(os.path.join(folder, "odd/two.zip"), "w") as z:
    z.writestr("a.nds", test); z.writestr("b.nds", test)
with zipfile.ZipFile(os.path.join(folder, "odd/none.zip"), "w") as z: z.writestr("a.txt", "x")
packed = open(os.path.join(folder, "packed.zip"), "rb").read()
write("odd/cut.zip", packed[:len(packed) // 2])
