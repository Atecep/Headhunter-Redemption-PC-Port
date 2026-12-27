# Headhunter: Redemption PC Port

![Windows x64](https://img.shields.io/badge/Windows-x64-0078D4?style=flat-square)
![Linux x64](https://img.shields.io/badge/Linux-x64-FCC624?style=flat-square)
![Vulkan](https://img.shields.io/badge/Renderer-Vulkan-AC162C?style=flat-square)

![Steam Deck Compatible](https://img.shields.io/badge/Steam%20Deck-Compatible-1a9fff?style=flat-square)
![120 FPS](https://img.shields.io/badge/120%20FPS-15803d?style=flat-square)
![MIT License](https://img.shields.io/badge/MIT%20License-7c3aed?style=flat-square)

**An unofficial native PC port of the original Xbox game for Windows, Linux and Steam Deck.**

Experience *Headhunter: Redemption* with **native widescreen and ultrawide support, up to 120 FPS, enhanced graphics, mouse aiming and fully remappable controls**. Modern PC settings are integrated directly into the original IRIS menus.

Powered by XBER-Cross, static recompilation and Vulkan. No emulator required.

**[Releases](https://github.com/Atecep/Headhunter-Redemption-PC-Port/releases) · [Installation](#installation) · [Compatibility](#compatibility-and-known-limitations) · [Report a bug](https://github.com/Atecep/Headhunter-Redemption-PC-Port/issues)**

> **v0.8.0 requires your own copy of the original Xbox game.** No disc image, game executable or translated game code is included. Check the [verified executable](#verified-executable) before installing.

## Key Features

### Enhanced Graphics

- **High-resolution rendering:** adjustable internal render scale from 50% to 200%.
- **Native widescreen:** classic 4:3, 16:9 widescreen and 21:9 ultrawide support with Hor+ rendering.
- **Up to 120 FPS:** selectable 30, 60 and 120 FPS caps with adapted game timing.
- **SMAA anti-aliasing:** smoother edges.
- **AMD FidelityFX CAS:** adjustable image sharpening.
- **Anisotropic filtering:** up to 16×.
- Windowed, borderless and fullscreen modes, VSync and an optional FPS counter.

### Controls & Interface

- **Mouse and keyboard:** mouse aiming, target switching and remappable controls.
- **Controller support:** remappable buttons, adjustable deadzones and axis inversion.
- **HD typography:** sharper in-game text and menus.
- **High-resolution input icons:** keyboard, mouse, Xbox and PlayStation button prompts.
- **Native IRIS menus:** PC settings integrated into the original interface, including during gameplay.
- English, French, German, Italian and Spanish language options.
- Persistent settings and save data.

### Native PC Experience

- Automatic local recompilation on first launch.
- Portable installation with no external compiler or development tools required.
- Native Vulkan rendering on Windows and Linux, including Steam Deck.

## Installation

### Standalone

1. Choose the portable archive for your system from [GitHub Releases](https://github.com/Atecep/Headhunter-Redemption-PC-Port/releases). The GNU source archive is for runtime library sources only.
2. Extract **the entire archive** to a writable folder. Keep the compiler, libraries and icons alongside the game.
3. Put your Xbox disc image in the empty `assets/` folder beside the executable. For example, use `assets/Headhunter - Redemption.iso`.
4. Start the game from the extracted folder using the program below.

| Platform | v0.8.0 archive | Start |
| --- | --- | --- |
| Windows | `HeadhunterRedemption-v0.8.0-windows-x86_64.zip` | `HeadhunterRedemption.exe` |
| Linux | `HeadhunterRedemption-v0.8.0-linux-x86_64.tar.xz` | `./HeadhunterRedemption` |

The first launch prepares the game offline using the bundled compiler. No development tools are required. Later launches reuse the compiled code. **Keep the ISO available** because the game still reads data from it.

You can also put the complete extracted game tree in `assets/`, with `default.xbe` at its root, or set `XBER_ASSETS` to the directory containing the ISO or extracted tree.

### Steam Deck

Supports native Linux execution on Steam Deck without requiring Proton.

1. Download and extract the Linux package in Desktop Mode.
2. Place your supported game ISO in the `assets/` folder.
3. Add `HeadhunterRedemption` to Steam as a non-Steam game.
4. Return to Gaming Mode and launch the game.

**Recommended starting settings:**

| Setting | Recommended value |
| --- | --- |
| Resolution | 1280 × 720 |
| Frame rate cap | 60 FPS |
| Internal render scale | 100% |
| Anti-aliasing | SMAA |
| Display mode | Fullscreen |

### Saves and updates

For a standalone installation, back up `userdata/settings.toml` and `userdata/hdd/`. Extract updates into a fresh folder and copy your existing `assets/` and `userdata/` into it. Incompatible code rebuilds automatically. To force a rebuild, close the game and remove only the profile's `guest/` directory.

## System requirements

- An x86-64-v2 processor and a Vulkan-capable GPU with a working driver.
- **Windows** — Windows 11 x64.
- **Linux** — A desktop session with glibc 2.35 or newer, the system C++ runtime, zlib and the Vulkan loader.

## Compatibility and known limitations

### Verified executable

| Original Xbox file | Title ID | SHA-1 |
| --- | --- | --- |
| `default.xbe` | `53450025` | `77d0d1fff682f719b36d6557b49f8b5f589062e9` |

This hash identifies the extracted executable only. To compare your copy, run `sha1sum default.xbe` on Linux or `Get-FileHash default.xbe -Algorithm SHA1` in PowerShell. A different executable needs separate verification. The tested disc's region is unconfirmed. Neither US nor EU variants have been independently verified.

- **Linux** — Gameplay reached HQ at 2560×1440 with a 60 FPS cap. The portable package also passed first launch, cached startup and regeneration checks with settings and a test save marker preserved.
- **Windows** — An earlier native portable build reached HQ. The v0.8.0 ZIP layout and dependencies were checked with existing binaries. A fresh native build and play test with the public configuration are still pending.

Full campaign compatibility is still to be verified. Performance depends on your hardware and graphics settings.

Community testing is welcome. Report bugs through [GitHub Issues](https://github.com/Atecep/Headhunter-Redemption-PC-Port/issues), including your OS, GPU, driver, game executable hash and steps to reproduce. Remove personal information from logs before sharing them. Do not upload original game files or generated game code.

## Building from source

Use Git, CMake 3.25 or newer, Ninja, LLVM with Clang and LLD, and a Vulkan-capable GPU and driver. Use Python 3.11+ for either build (Python 3.10 with tomli also works for portable builds). CMake fetches SDL3, Dear ImGui, Zydis with Zycore, and toml++ on first configure. No external XBER-Cross checkout or signature database is needed.

Portable builds use the public configuration and bundled SDK. For a static build, first place your verified executable at `assets/default.xbe` in the source tree. Both modes need the full game at runtime.

### Linux

Install the Vulkan, glslang and zlib development packages, plus SDL build dependencies for your desktop and audio system (X11 or Wayland, ALSA or PulseAudio). Choose one build.

```sh
./build.sh --portable
./build/portable/title/HeadhunterRedemption
```

```sh
./build.sh
./build/native/title/HeadhunterRedemption
```

### Windows

Use PowerShell with Visual Studio 2022 x64 C++ Build Tools, a Windows SDK, the Vulkan SDK and LLVM including `llvm-nm` and `lld-link`. The script initializes the MSVC environment and fetches a checksum-verified DXC unless you supply `XBE_DXC_ROOT`. Choose one build.

```powershell
.\build.ps1 -Portable
.\build\windows-portable\title\HeadhunterRedemption.exe
```

```powershell
.\build.ps1
.\build\windows\title\HeadhunterRedemption.exe
```

## Credits and licenses

- The original Headhunter: Redemption development team for the game.
- **XBER-Cross**, the cross-platform runtime and recompilation SDK powering this port.
- [XboxXBERecomp](https://github.com/TGP482/XboxXBERecomp) by TGP482.
- [50 Cent: Bulletproof PC Port](https://github.com/Atecep/50Cent-Bulletproof-PC-Port) and [Crimson Sea PC Port](https://github.com/Atecep/Crimson-Sea-PC-Port) for shared technology and infrastructure.

This is an unofficial project, unaffiliated with the original game's creators and publishers. The original game and trademarks belong to their respective owners. Headhunter-specific contributions and the in-house button prompt artwork are licensed under the [MIT License](LICENSE). See [third-party notices and redistribution requirements](THIRD_PARTY_NOTICES.md).
