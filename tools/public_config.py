"""Resolve only approved public inputs, relative to each including TOML file."""
from pathlib import Path
import sys
try:
    import tomllib
except ImportError:  # Ubuntu 22.04
    import tomli as tomllib

ROOT = Path(__file__).resolve().parents[1] / "config"
APPROVED = {"public.toml", "bindings.toml", "patches.toml"}


def inputs(root=ROOT, approved=APPROVED):
    files = {}

    def visit(path):
        name = path.relative_to(root).as_posix()
        if name not in approved or path.resolve() != path or name in files:
            raise ValueError(f"Unapproved or repeated configuration input: {name}")
        files[name] = path.read_bytes()
        includes = tomllib.loads(files[name].decode()).get("includes", [])
        if not isinstance(includes, list):
            raise ValueError(f"Invalid includes in {name}")
        for child in includes:
            visit(path.parent / child)

    visit(root / "public.toml")
    if files.keys() != approved:
        raise ValueError(f"Unreachable public inputs: {approved - files.keys()}")
    return files


if __name__ == "__main__":
    print(";".join(inputs()))
