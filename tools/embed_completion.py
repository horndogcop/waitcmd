#!/usr/bin/env python3
import pathlib
import sys

if len(sys.argv) != 3:
    raise SystemExit("usage: embed_completion.py INPUT OUTPUT")

data = pathlib.Path(sys.argv[1]).read_bytes()
values = [*data, 0]

output = pathlib.Path(sys.argv[2])
with output.open("w", encoding="ascii", newline="\n") as f:
    f.write("#ifndef WAITCMD_BASH_COMPLETION_H\n")
    f.write("#define WAITCMD_BASH_COMPLETION_H\n\n")
    f.write("static const unsigned char waitcmd_bash_completion[] = {\n")
    for start in range(0, len(values), 16):
        row = values[start:start + 16]
        f.write("    " + ", ".join(map(str, row)) + ",\n")
    f.write("};\n\n#endif\n")
