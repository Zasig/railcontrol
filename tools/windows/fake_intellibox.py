#!/usr/bin/env python3
# Fake Intellibox II on a pseudo terminal: echoes every LocoNet message RailControl sends (like the LocoNet bus)
# and sends the messages of a script file.
# usage: fake_intellibox.py PTYFILE SCRIPTDIR
#   writes the name of the pty slave to PTYFILE
#   each file SCRIPTDIR/*.cmd is executed once and renamed to *.done, lines:
#     lissy <receiver> <loco address> [category 1-4] [south]   loco passes a LISSY receiver
#     sensor <pin> <0|1>                                       OPC_INPUT_REP of a feedback (pin 1-based)
#     sleep <seconds>
import os, sys, time, tty, select, glob

def checksum(msg):
    c = 0xFF
    for b in msg:
        c ^= b
    return c

def lissy(receiver, address, category=1, south=False):
    msg = [0xE4, 0x08, (category - 1) & 0x7F,
           0x40 | (0x20 if south else 0) | ((receiver >> 7) & 0x1F), receiver & 0x7F,
           (address >> 7) & 0x7F, address & 0x7F]
    return bytes(msg + [checksum(msg)])

def sensor(pin, on):
    a = pin - 1
    msg = [0xB2, (a >> 1) & 0x7F, 0x40 | (0x20 if a & 1 else 0) | (0x10 if on else 0) | ((a >> 8) & 0x0F)]
    return bytes(msg + [checksum(msg)])

master, slave = os.openpty()
tty.setraw(slave)
tty.setraw(master)
name = os.ttyname(slave)
with open(sys.argv[1], "w") as f:
    f.write(name + "\n")
print("pty", name, flush=True)
scriptdir = sys.argv[2]
while True:
    r, _, _ = select.select([master], [], [], 0.2)
    if r:
        data = os.read(master, 256)
        os.write(master, data)  # LocoNet echo
        print("rx", data.hex(" "), flush=True)
    for cmd in sorted(glob.glob(os.path.join(scriptdir, "*.cmd"))):
        os.rename(cmd, cmd[:-4] + ".done")
        for line in open(cmd[:-4] + ".done"):
            p = line.split()
            if not p:
                continue
            if p[0] == "lissy":
                out = lissy(int(p[1]), int(p[2]), int(p[3]) if len(p) > 3 else 1, len(p) > 4 and p[4] == "south")
            elif p[0] == "sensor":
                out = sensor(int(p[1]), p[2] == "1")
            elif p[0] == "sleep":
                time.sleep(float(p[1]))
                continue
            else:
                continue
            os.write(master, out)
            print("tx", line.strip(), out.hex(" "), flush=True)
            time.sleep(0.3)
