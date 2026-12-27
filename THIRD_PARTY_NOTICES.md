# Licensing and third-party notices

The [MIT License](LICENSE) covers the original contributions of the Headhunter-Redemption-PC-Port contributors, including the port's own hooks, configuration and tooling. Third-party material retains its existing terms. The original game, its executable, disc contents and trademarks remain the property of their respective owners. The project license grants no rights to those materials.

## Prompt artwork

Copyright (c) 2026 Headhunter-Redemption-PC-Port contributors.

The project team created the 40 button prompt PNGs in [icons/](icons/) in-house and distributes them under the [project MIT License](LICENSE). The set comprises 16 Xbox, 16 PlayStation and eight keyboard/mouse images. The artwork is shared with the 50 Cent: Bulletproof and Crimson Sea PC ports. Keyboard labels are rendered at runtime. The artwork license does not grant rights to third-party brands or imply endorsement.

## Recompilation and runtime

- XboxXBERecomp by TGP482 and XBER-Cross carry the [SDK](sdk/LICENSE) and [runtime](sdk/cross/LICENSE) MIT notices. The [XDK 5849 layout](xdk/5849/layout.toml) comes from `cross/xdk/5849/layout.toml` at the [bundled revision](sdk/REVISION). Retain the [import history](sdk/cross/IMPORT.md) and [50 Cent: Bulletproof PC Port MIT notice](sdk/cross/LICENSE.BULLETPROOF). XboxXBERecomp credits [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) for its overridable function layout and instruction hooks.
- SDL3, Dear ImGui, toml++, Zydis and Zycore provide platform, interface, configuration and translation support. See the [tool notices](sdk/THIRD_PARTY.txt), [runtime notices](sdk/cross/THIRD_PARTY.txt) and individual component licenses in each portable package.
- The [SMAA shader and lookup tables](sdk/cross/runtime/gpu/smaa/) retain notices for Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez. The [FidelityFX CAS headers](sdk/cross/runtime/gpu/cas/) retain the AMD and Michal Drobot notices reproduced below.

## Portable packages

Keep the `LICENSES/` directory with the corresponding binaries. It includes the project and component licenses, compiler notices and build provenance. Clang and LLD use the [LLVM license with LLVM exceptions](sdk/tools/LLVM-LICENSE.txt) and applicable component notices.

- **Linux** packages include notices for glslang, SPIRV-Tools, SPIRV-Headers and bundled shared libraries. Supply the matching GNU runtime source archive alongside the Linux binary archive. Its source package, patches and build rules correspond to the bundled libgcc and libstdc++ versions.
- **Windows** packages include Vulkan-Headers and Vulkan-Loader notices and the licenses and third-party notices for the selected DirectX Shader Compiler build. The source build includes the pinned SPIRV-Headers and SPIRV-Tools notices. Microsoft runtime files remain subject to the applicable Microsoft distribution terms. See `LICENSES/BUILD-INPUTS.txt` for their versions and origin and Microsoft's [Visual C++ redistribution guidance](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files?view=msvc-170).

## Adapted code and release tools

The release tools and launcher integration adapt work from Crimson Sea PC Port and 50 Cent: Bulletproof PC Port under the following MIT terms. The [typography code](src/game/typography.h) also credits Crimson Sea PC Port for the derivative calculation.

Copyright (c) 2026 50Cent-Bulletproof-PC-Port contributors

Copyright (c) 2026 Crimson-Sea-PC-Port contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## AMD FidelityFX CAS notice

```text
Copyright (c) 2017-2019 Advanced Micro Devices, Inc. All rights reserved.
Copyright (c) <2014> <Michal Drobot>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```
