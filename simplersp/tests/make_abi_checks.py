#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Makes src/abi_checks.inc and tests/defaults.inc from the specification and the PDF, not
from the code they check.

usage: pdftotext -layout SDRplay_API_Specification_v3.15.pdf pdf.txt
       make_abi_checks.py ../../doc/simplersp-spec.md pdf.txt > ../src/abi_checks.inc
       make_abi_checks.py defaults pdf.txt > defaults.inc

Only needed when the specification changes. The result is in the repository.
"""
import re
import sys

pdf = open(sys.argv[2], encoding="utf-8").read()

if sys.argv[1] == "defaults":
    print("/* Made by make_abi_checks.py: the defaults printed beside the fields in SDRplay's API")
    print(" * specification 3.15.")
    print(" * SPDX-License-Identifier: GPL-2.0-or-later */\n")
    n = 0
    for fields, name in re.findall(r"typedef struct\s*\{([^{}]*)\}\s*sdrplay_api_(\w+)", pdf):
        for field, value in re.findall(r"^\s*[\w ]+?\s+(\w+);\s*//\s*default:\s*(-?[\w.]+)", fields, re.M):
            n += 1
            print(f"DEFAULT({name}, {field}, {value})")
    print(f"{n} defaults", file=sys.stderr)
    sys.exit()

spec = open(sys.argv[1], encoding="utf-8").read()

print("/* Made by tests/make_abi_checks.py: sizes and offsets from the table in section 3.3 of")
print(" * doc/simplersp-spec.md, values from the text of SDRplay's API specification 3.15.")
print(" * SPDX-License-Identifier: GPL-2.0-or-later */\n")

table = spec.split("### 3.3")[1].split("### 3.4")[0]
structs = 0
for name, size, offsets in re.findall(r"^\| `(\w+)`[^|]*\| (\d+) \| (.+?) \|$", table, re.M):
    structs += 1
    print(f"SIZE({name}, {size})")
    if offsets.startswith("all members"):
        for m in ("gainParams", "powerOverloadParams", "rspDuoModeParams"):
            print(f"OFFSET({name}, {m}, 0)")
        continue
    for part in offsets.split(", "):
        field, at = part.split(" ")
        print(f"OFFSET({name}, {field}, {at})")

# the data types only, before the function descriptions
body = pdf[pdf.index("2.1.2 Constant Definitions\n"):] if "2.1.2 Constant Definitions\n" in pdf else \
       pdf[[m.start() for m in re.finditer(r"2\.1\.2\s+Constant Definitions", pdf)][-1]:]
body = body[:[m.start() for m in re.finditer(r"3\s+Function Descriptions", body)][-1]]

print()
defines = re.findall(r"^\s*#define\s+(\w+)\s+\(?(\d+)\)?(?=\s|$)", body, re.M)
for name, value in defines:
    print(f"VALUE({name}, {value})")

print()
enums = re.findall(r"^\s*(sdrplay_api_\w+)\s*=\s*(-?\d+|0x[0-9A-Fa-f]+)\s*,?\s*(?://.*)?$", body, re.M)
for name, value in enums:
    # through hex first: "0" of "0x..." must not match alone
    print(f"VALUE({name}, {value})")

print(f"{structs} structures, {len(defines)} constants, {len(enums)} enumerators", file=sys.stderr)
