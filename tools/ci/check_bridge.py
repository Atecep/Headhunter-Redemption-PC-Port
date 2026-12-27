"""Compile the ABI bridge from an extracted package without a system toolchain."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def check(compiler):
    windows = os.name == "nt"
    clang = compiler / ("clang.exe" if windows else "clang")
    linker = compiler / ("lld-link.exe" if windows else "ld.lld")
    flags = (["--target=x86_64-pc-windows-msvc", "--no-default-config",
              "-include", "guest_hook_defines.h"] if windows else
             ["--target=x86_64-linux-gnu", "-fPIC", "-nostdinc++"])
    env = dict(os.environ, PATH=str(compiler))
    with tempfile.TemporaryDirectory() as work:
        subprocess.run([clang, *flags, "-std=c++20", "-march=x86-64-v2", "-fexceptions",
                        "-nostdinc", "-Iinclude", "-I.", "-isystem", "freestanding",
                        "-c", "portable_guest_module.cc", "-o", Path(work) / "bridge.o"],
                       cwd=compiler, env=env, check=True)
        subprocess.run([linker, "--version"], cwd=compiler, env=env, check=True)


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve() / "compiler")
