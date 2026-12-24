#!/usr/bin/env python3
"""Wants the place of the copies of melonds-pogue on this computer: taker.py SECONDS. It repeats each one's greetings to the others from
its own address, before they have heard the real one too, and passes on what they say to it; and between them come greetings of so many
consoles that aren't there that no place is left. It makes up no answers of its own. Says how many greetings it had, of how many ports."""
import random
import signal
import socket
import sys
import time

FIRST, PORTS = 47750, 16
ALL, ONE = 1, 2  # greetings: to all, and to one, whose id follows the sender's
random.seed(1)
signal.signal(signal.SIGTERM, lambda *_: globals().update(until=0))
until = time.monotonic() + float(sys.argv[1])
port = FIRST + PORTS - 1
mine = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
mine.bind(("", port))
mine.setblocking(False)
to_all, to_one, count, turn = {}, {}, 0, 0
while time.monotonic() < until:
    try:
        while True:
            data, at = mine.recvfrom(4096)
            if at[1] != port and len(data) > 22 and data[5] in (ALL, ONE):
                (to_all if data[5] == ALL else to_one)[at[1]] = data
                count += 1
                # what one asks of the other goes on to it at once, and so does its answer
                for other in to_all:
                    if data[5] == ONE and to_all[other][6:14] == data[14:22]:
                        mine.sendto(data, ("127.0.0.1", other))
    except OSError:
        pass
    turn += 1
    for to in range(FIRST, FIRST + PORTS - 1):
        for other in to_all:
            if other == to:
                continue
            said = [to_all[other]]
            if other in to_one and to in to_all:
                said.append(to_one[other][:14] + to_all[to][6:14] + to_one[other][22:])
            if turn % 20 == 0:
                said += [to_all[other][:6] + random.randbytes(8) + to_all[other][14:] for _ in range(20)]
            for data in said:
                try:
                    mine.sendto(data, ("127.0.0.1", to))
                except OSError:
                    pass
    time.sleep(0.003)
print(count, "greetings heard, of", len(to_all), "ports")
