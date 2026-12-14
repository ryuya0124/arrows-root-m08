#!/usr/bin/env python3
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
release = "6.1.157-android14-11-g14047afecd8b-ab16012876"
header = (root / "native/ksu_syms_ab16012876.h").read_text()
symbols = {name: int(addr, 16) for name, addr in
           re.findall(r'\{ "([^\"]+)", (0x[0-9a-f]+)UL \},', header)}
if len(symbols) != 276 or "init_cred" in symbols:
    raise SystemExit("unexpected M08 symbol table")
symbols["init_cred"] = 0xffffffc00a031aa8
text = f"# format: 1\n# kernel_release: {release}\n# symbol_count: {len(symbols)}\n"
text += "".join(f"{name} 0x{addr:016x}\n" for name, addr in sorted(symbols.items()))
(root / "app/src/main/assets/syms.txt").write_text(text)
