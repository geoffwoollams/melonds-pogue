"""The colour at a place in a PNG, as red green blue: colour.py FILE ACROSS DOWN, as parts of its size. With two more, RIGHT and BOTTOM:
how many colours there are in that part"""
import struct
import sys
import zlib

data = open(sys.argv[1], "rb").read()
across, down = float(sys.argv[2]), float(sys.argv[3])
width, height, depth, kind = struct.unpack(">IIBB", data[16:26])
at, packed = 8, b""
while at < len(data):
    size, name = struct.unpack(">I4s", data[at:at + 8])
    if name == b"IDAT": packed += data[at + 8:at + 8 + size]
    at += size + 12
each = {2: 3, 6: 4}[kind]
rows, before = zlib.decompress(packed), bytes(width * each)
right, bottom = [float(x) for x in sys.argv[4:6]] or (across, down)
colours = set()
for y in range(min(int(height * bottom) + 1, height)):
    how, row = rows[y * (width * each + 1)], bytearray(rows[y * (width * each + 1) + 1:(y + 1) * (width * each + 1)])
    for i in range(len(row)):
        a, b, c = row[i - each] if i >= each else 0, before[i], before[i - each] if i >= each else 0
        p = a + b - c
        near = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
        row[i] = row[i] + [0, a, b, (a + b) // 2, near][how] & 255
    before = row
    if y >= int(height * down): colours |= {bytes(row[x * each:x * each + 3]) for x in range(int(width * across), min(int(width * right) + 1, width))}
print(len(colours) if len(sys.argv) > 4 else " ".join(str(x) for x in colours.pop()))
