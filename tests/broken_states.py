"""Makes five states from a good one, each broken in another way: broken_states.py STATE FOLDER"""
import os
import struct
import sys
import zlib

source, folder = sys.argv[1:]
os.makedirs(folder, exist_ok=True)
data = open(source, "rb").read()
state = zlib.decompress(data[16:])
for slot in range(1, 6):
    broken, whole = bytearray(state), bytearray(data)
    if slot == 1: broken = broken[:len(broken) // 2]
    elif slot == 2: broken = broken[:20]
    elif slot == 3: broken[:4] = b"else"
    if slot < 4: whole = data[:12] + struct.pack("<I", len(broken)) + zlib.compress(bytes(broken), 1)
    elif slot == 4: whole = whole[:len(whole) // 2]
    else: whole[len(whole) // 2] ^= 255
    with open(f"{folder}/slot{slot}.state", "wb") as file: file.write(whole)
