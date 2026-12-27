"""Check the first-launch inputs and ABI against a built portable host."""
import argparse
from pathlib import Path
import re
try:
    import tomllib
except ImportError:
    import tomli as tomllib

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("portable", type=Path, help="portable CMake build directory")
parser.add_argument("--static", type=Path, help="also compare static generated headers")
args = parser.parse_args()
compiler = args.portable / "title/compiler"
metadata = args.portable / "HeadhunterRedemption_metadata"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


abi = Path("include/app/portable_guest_abi.h")
require((compiler / abi).read_bytes() == (ROOT / "sdk/cross/runtime/app" / abi.name).read_bytes(),
        "Portable ABI header mismatch")
require("kPortableGuestAbi = 4;" in (compiler / abi).read_text(), "Expected portable ABI 4")
expected = {Path("xdk/5849/layout.toml")}
hooks = []


def read(source, staged):
    require(staged not in expected, f"Repeated include: {source}")
    expected.add(staged)
    data = source.read_bytes()
    require(data == (compiler / staged).read_bytes(), f"Staging mismatch: {source}")
    config = tomllib.loads(data.decode())
    for name in config.get("includes", []):
        read(source.parent / name, staged.parent / name)
    hooks.extend(config.get("hook", []))


read(ROOT / "config/public.toml", Path("config/game.toml"))
layout = Path("xdk/5849/layout.toml")
require((ROOT / layout).read_bytes() == (compiler / layout).read_bytes(), "Layout mismatch")
files = {p.relative_to(compiler) for folder in ("config", "xdk")
         for p in (compiler / folder).rglob("*") if p.is_file()}
require(files == expected, f"Unexpected compiler inputs: {files ^ expected}")
require(len(hooks) == len({h["at"] for h in hooks}) == 239, "Hook sites changed")
callbacks = {(h["call"], "BOOL" if "on_true" in h else "VOID") for h in hooks}
require(len(callbacks) == len({name for name, kind in callbacks}) == 87 and
        sum(kind == "BOOL" for name, kind in callbacks) == 13, "Callback counts changed")
manifest = (metadata / "insn_hooks.inc").read_bytes()
require(manifest == (compiler / "insn_hooks.inc").read_bytes(), "Staged manifest mismatch")
require(b"#define XBE_INSN_HOOK_HASH 0xab8665b706d4bbbcULL" in manifest, "ABI hash changed")
entries = re.findall(r"^XBE_INSN_HOOK_(BOOL|VOID)\((\w+)\)", manifest.decode(), re.M)
require(len(entries) == 87 and {(name, kind) for kind, name in entries} == callbacks,
        "Callback signatures changed")
if args.static:
    for name in ("insn_hooks.inc", "image_symbols.h"):
        generated = args.static / "generated/HeadhunterRedemption" / name
        require(generated.read_bytes() == (metadata / name).read_bytes(), f"Static mismatch: {name}")
print("Verified 239 sites, 87 callbacks (74 void, 13 bool), ABI hash 0xab8665b706d4bbbc")
