#!/usr/bin/env python3
"""Preflight checks that do not require downloading a toolchain."""
from pathlib import Path
import json
import re

root = Path(__file__).resolve().parent.parent
manifest = json.loads((root / "openrac-mod.json").read_text(encoding="utf-8"))
source = (root / "src/mod.cpp").read_text(encoding="utf-8")

assert manifest["id"] == "vendor-buy-all"
assert manifest["games"] == {"rac1": ["pal", "ntsc"], "rac2": ["ntsc", "pal", "ntsc2"]}
assert re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?", manifest["version"])
assert f'OPENRAC_MOD_CPP("{manifest["id"]}", "{manifest["version"]}", load)' in source
assert manifest["api"] == "1.42"
lock = json.loads((root / "sdk.lock").read_text(encoding="utf-8"))
assert lock["version"] == "1.42.0"
assert lock["sha256"] == "f16093e5bc93a697be5a69bdf80c2cb87b9c8d8e2f0105af9d76cc0e8ee7bcf1"
for hook in manifest["hooks"]:
    assert re.fullmatch(r"rac[12]\.(vendor|text)\.[a-z_.]+", hook)
taken = len(re.findall(r"mod\.hook<", source + (root / "src/rac1.cpp").read_text(encoding="utf-8")))
assert len(manifest["hooks"]) == taken, "The manifest names every hook point the mod takes"
assert (root / "src/purchase_plan.hpp").is_file()
assert [setting["key"] for setting in manifest["settings"]] == ["style", "show_hud"]
assert manifest["settings"][0]["type"] == "choice"
assert manifest["settings"][0]["default"] == "item"
assert manifest["settings"][1]["type"] == "bool"
assert manifest["settings"][1]["default"] is True
assert "prompt_position" not in source
rac1_source = (root / "src/rac1.cpp").read_text(encoding="utf-8")
assert f'Vendor Buy All {manifest["version"]}:' in source
assert f'Vendor Buy All {manifest["version"]}:' in rac1_source
assert manifest["license"] == "MIT"
assert (root / "LICENSE").is_file(), "Ship the declared MIT license with all releases"
print(f'Preflight passed: {manifest["id"]} {manifest["version"]}')
