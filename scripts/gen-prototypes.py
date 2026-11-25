#!/usr/bin/env python3
"""Write function prototypes for an Arduino sketch, like the Arduino IDE does.

usage: gen-prototypes.py SKETCH.ino OUTPUT.h
"""
import re
import sys

src = open(sys.argv[1]).read()
skip = {"if", "while", "for", "switch", "yield", "_getpid", "_kill", "_write"}
protos = []
for m in re.finditer(r"^((?:static\s+)?(?:unsigned\s+)?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(([^;{)]*)\))\s*\{", src, re.M):
    sig, name = m.group(1).strip(), m.group(2)
    if name in skip or sig.startswith(("else", "return")):
        continue
    protos.append(sig + ";")
with open(sys.argv[2], "w") as f:
    f.write("/* Generated from %s by gen-prototypes.py. */\n#pragma once\n#include <SoftTimer.h>\n" % sys.argv[1])
    f.write("\n".join(protos) + "\n")
