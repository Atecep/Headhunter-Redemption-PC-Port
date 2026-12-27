"""Common first-launch inputs. Shared by both packagers and the archive audit."""
import hashlib
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from public_config import inputs

ICONS = {name: digest for digest, name in (
    line.split("  ", 1) for line in Path(__file__).with_name("icons.sha256").read_text().splitlines()
)}
FILES = {
    "LICENSES/HeadhunterRedemption-MIT.txt": "LICENSE",
    "LICENSES/Cross-Import.md": "sdk/cross/IMPORT.md",
    "LICENSES/HeadhunterRedemption-THIRD-PARTY.md": "THIRD_PARTY_NOTICES.md",
    "recomplauncher.json": "recomplauncher.json",
    "compiler/portable_guest_module.cc": "sdk/cross/runtime/app/portable_guest_module.cc",
    "compiler/include/app/portable_guest_abi.h": "sdk/cross/runtime/app/portable_guest_abi.h",
    "compiler/xdk/5849/layout.toml": "xdk/5849/layout.toml",
    "LICENSES/Cross.txt": "sdk/cross/LICENSE",
    "LICENSES/Cross-ThirdParty.txt": "sdk/cross/THIRD_PARTY.txt",
    "LICENSES/Bulletproof-MIT.txt": "sdk/cross/LICENSE.BULLETPROOF",
    "LICENSES/SDK-REVISION.txt": "sdk/REVISION",
}


def public_files(build):
    files = {name: (ROOT / source).read_bytes() for name, source in FILES.items()}
    for name, digest in ICONS.items():
        path = ROOT / name
        if not path.resolve().is_relative_to(ROOT / "icons") or path.is_symlink():
            raise ValueError(f"Invalid icon path: {name}")
        files[name] = path.read_bytes()
        if hashlib.sha256(files[name]).hexdigest() != digest:
            raise ValueError(f"Unexpected icon: {name}")

    for name, data in inputs().items():
        target = "game.toml" if name == "public.toml" else name
        files["compiler/config/" + target] = data
    manifest = build / "HeadhunterRedemption_metadata/insn_hooks.inc"
    files["compiler/insn_hooks.inc"] = manifest.read_bytes()
    for name, data in files.items():
        if name.startswith("compiler/") and (build / "title" / name).read_bytes() != data:
            raise ValueError(f"Staging mismatch: {name}")
    return files


if __name__ == "__main__":
    stage = Path(sys.argv[1])
    stage.mkdir()
    for name, data in public_files(Path(sys.argv[2])).items():
        path = stage / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        print(name)
