param(
    [string]$Sdk = '',
    [string]$BuildDir = '',
    [string]$DepsDir = '',
    [string]$Target = 'HeadhunterRedemption',
    [string]$IsoPath = '',
    [int]$Jobs = 8,
    [switch]$Portable,
    [Parameter(ValueFromRemainingArguments)][string[]]$CmakeOptions
)
$ErrorActionPreference = 'Stop'

$IsWin = ($env:OS -eq 'Windows_NT')
if (-not $IsWin) {
    throw 'build.ps1 is for native Windows builds; use ./build.sh on Linux.'
}

function Import-VcVars64 {
    if ($env:VCToolsInstallDir) { return }
    $vsPath = ''
    $vsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vsWhere) {
        $vsPath = (& $vsWhere -latest -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
    }
    if (-not $vsPath) {
        foreach ($root in @("$env:ProgramFiles\Microsoft Visual Studio\2022", "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022")) {
            foreach ($edition in @('Enterprise', 'Professional', 'Community', 'BuildTools')) {
                $candidate = Join-Path $root $edition
                if (Test-Path (Join-Path $candidate 'VC\Auxiliary\Build\vcvars64.bat')) {
                    $vsPath = $candidate
                    break
                }
            }
            if ($vsPath) { break }
        }
    }
    if (-not $vsPath) {
        throw 'Visual Studio 2022 x64 build tools are required.'
    }
    $vcVars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
    $envDump = & cmd.exe /c "`"$vcVars`" >nul && set"
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to initialize Visual Studio environment from $vcVars"
    }
    foreach ($line in $envDump) {
        $idx = $line.IndexOf('=')
        if ($idx -gt 0) {
            [System.Environment]::SetEnvironmentVariable($line.Substring(0, $idx), $line.Substring($idx + 1), 'Process')
        }
    }
}

Import-VcVars64

$llvmBin = Join-Path $env:ProgramFiles 'LLVM\bin'
if (Test-Path (Join-Path $llvmBin 'clang++.exe')) {
    $env:PATH = "$llvmBin;$env:PATH"
}
foreach ($tool in @('clang', 'clang++', 'lld-link', 'cmake', 'ninja')) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "Missing required tool on PATH: $tool"
    }
}
$clangExe = (Get-Command clang | Select-Object -First 1).Source.Replace('\', '/')
$clangxxExe = (Get-Command clang++ | Select-Object -First 1).Source.Replace('\', '/')

# Resolve Python 3.11+ without hitting the Windows Store python3 alias.
function Resolve-TitlePython {
    foreach ($candidate in @('python', 'python3')) {
        $cmd = Get-Command $candidate -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($cmd -and $cmd.Source -notlike '*\Microsoft\WindowsApps\*') {
            $path = & $cmd.Source -c 'import sys; print(sys.executable) if sys.version_info >= (3, 11) else sys.exit(1)'
            if ($LASTEXITCODE -eq 0) { return $path.Trim() }
        }
    }
    throw 'Python 3.11 or newer is required for static builds.'
}

if (-not $Sdk) { $Sdk = Join-Path $PSScriptRoot 'sdk' }
if (-not $DepsDir) { $DepsDir = Join-Path $PSScriptRoot 'build\windows-deps' }
$sdkFull = (Resolve-Path $Sdk).Path
if (-not $BuildDir) {
    $folder = if ($Portable) { 'windows-portable' } else { 'windows' }
    $BuildDir = Join-Path $PSScriptRoot "build\$folder"
}
$buildFull = [System.IO.Path]::GetFullPath($BuildDir)
$mode = if ($Portable) { 'ON' } else { 'OFF' }
$buildTarget = if ($Portable) { "${Target}_compiler" } else { $Target }
$depsFull = [System.IO.Path]::GetFullPath($DepsDir)

$cmakeArgs = @(
    '-S', $PSScriptRoot,
    '-B', $buildFull,
    '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release',
    "-DCMAKE_C_COMPILER=$clangExe",
    "-DCMAKE_CXX_COMPILER=$clangxxExe",
    '-DCMAKE_C_FLAGS=-march=x86-64-v2',
    '-DCMAKE_CXX_FLAGS=-march=x86-64-v2',
    '-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld',
    "-DHEADHUNTER_SDK=$($sdkFull.Replace('\', '/'))",
    "-DXBER_TITLE_TARGET=$Target",
    '-DBUILD_TESTING=OFF'
)

if (-not $Portable) {
    $pythonExe = Resolve-TitlePython
    $cmakeArgs += "-DPython3_EXECUTABLE=$($pythonExe.Replace('\', '/'))"
}

# Phase 9.2 configured the external SDK as the source root. Refresh that
# CMake cache once, keeping the existing title directory and userdata.
$cache = Join-Path $buildFull 'CMakeCache.txt'
if ((Test-Path $cache) -and (Select-String -Quiet -LiteralPath $cache -Pattern '^XBER_TITLE_DIR:PATH=')) {
    if ($Portable) { throw 'Use a separate build directory for the portable host.' }
    $cmakeArgs += '--fresh'
} elseif (Test-Path $cache) {
    $wasPortable = Select-String -Quiet -LiteralPath $cache -Pattern '^XBE_WINDOWS_PORTABLE:BOOL=ON$'
    if ($wasPortable -ne $Portable.IsPresent) {
        throw 'Static and portable builds require separate build directories.'
    }
}

# Reuse local dependency source mirrors when present.
$depMap = @{
    'zydis-src'        = 'FETCHCONTENT_SOURCE_DIR_ZYDIS'
    'tomlplusplus-src' = 'FETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS'
    'imgui-src'        = 'FETCHCONTENT_SOURCE_DIR_IMGUI'
    'sdl3-src'         = 'FETCHCONTENT_SOURCE_DIR_SDL3'
}
foreach ($name in $depMap.Keys) {
    $path = Join-Path $depsFull $name
    if (Test-Path $path) {
        $cmakeArgs += "-D$($depMap[$name])=$($path.Replace('\', '/'))"
    }
}

# Build vulkan-1.lib from local Vulkan-Loader def if local Vulkan-Headers are staged.
$vkInclude = Join-Path $depsFull 'vulkan-headers\include'
$vkDef = Join-Path $depsFull 'vulkan-loader\loader\vulkan-1.def'
$vkLib = Join-Path $depsFull 'vulkan-1.lib'
if ((Test-Path (Join-Path $vkInclude 'vulkan\vulkan.h')) -and (Test-Path $vkDef)) {
    if (-not (Test-Path $vkLib)) {
        & lld-link /lib /machine:x64 "/def:$vkDef" "/out:$vkLib"
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
    $cmakeArgs += "-DVulkan_INCLUDE_DIR=$($vkInclude.Replace('\', '/'))"
    $cmakeArgs += "-DVulkan_LIBRARY=$($vkLib.Replace('\', '/'))"
}

# Use XBE_DXC_ROOT when provided, otherwise download and verify DXC 1.9.2609 into DepsDir.
$dxcRoot = $env:XBE_DXC_ROOT
if (-not $dxcRoot) {
    $dxcRoot = Join-Path $depsFull 'dxc'
}
$haveDxc = (Test-Path (Join-Path $dxcRoot 'inc\dxcapi.h')) -or (Test-Path (Join-Path $dxcRoot 'include\dxc\dxcapi.h'))
if (-not $haveDxc) {
    New-Item -ItemType Directory -Force -Path $depsFull | Out-Null
    $dxcZip = Join-Path $depsFull 'dxc.zip'
    Invoke-WebRequest 'https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.9.2609/dxc_2026_09_29.zip' -OutFile $dxcZip
    $actualHash = (Get-FileHash -Algorithm SHA256 $dxcZip).Hash
    if ($actualHash -ne 'AD31B1FC8443175D204F77A611FDB3EF2EC42759BDC2F1167368DE24A4A7E7F1') {
        Remove-Item -LiteralPath $dxcZip -Force -ErrorAction SilentlyContinue
        throw "DXC SHA-256 mismatch: $actualHash"
    }
    Expand-Archive -LiteralPath $dxcZip -DestinationPath $dxcRoot -Force
    Remove-Item -LiteralPath $dxcZip -Force
}
$cmakeArgs += '-DXBE_SHADER_BACKEND=dxc'
$cmakeArgs += "-DXBE_DXC_ROOT=$($dxcRoot.Replace('\', '/'))"

if ($CmakeOptions) {
    $cmakeArgs += $CmakeOptions
}

& cmake @cmakeArgs "-DXBE_WINDOWS_PORTABLE=$mode"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& cmake --build $buildFull --target $buildTarget --parallel $Jobs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Stage VC143 CRT DLLs beside the executable for self-contained execution.
$outDir = Join-Path $buildFull 'title'
$crtDir = ''
if ($env:VCToolsRedistDir) {
    $candidate = Join-Path $env:VCToolsRedistDir 'x64\Microsoft.VC143.CRT'
    if (Test-Path $candidate) { $crtDir = $candidate }
}
if (-not $crtDir -and $env:VSINSTALLDIR) {
    $redistRoot = Join-Path $env:VSINSTALLDIR 'VC\Redist\MSVC'
    if (Test-Path $redistRoot) {
        $crtDir = (Get-ChildItem $redistRoot -Directory |
            Sort-Object Name -Descending |
            ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC143.CRT' } |
            Where-Object { Test-Path $_ } |
            Select-Object -First 1)
    }
}
if ($crtDir) {
    foreach ($dll in @('msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')) {
        $src = Join-Path $crtDir $dll
        if (Test-Path $src) {
            Copy-Item -LiteralPath $src -Destination (Join-Path $outDir $dll) -Force
        }
    }
}

# Optional: hardlink a local retail ISO into <out>\assets without Linux symlinks.
if ($IsoPath) {
    $isoFull = (Resolve-Path $IsoPath).Path
    $assetsOut = Join-Path $outDir 'assets'
    New-Item -ItemType Directory -Force -Path $assetsOut | Out-Null
    $isoDst = Join-Path $assetsOut 'Headhunter - Redemption.iso'
    if (-not (Test-Path $isoDst)) {
        $srcRoot = [System.IO.Path]::GetPathRoot($isoFull)
        $dstRoot = [System.IO.Path]::GetPathRoot($isoDst)
        if ($srcRoot -ieq $dstRoot) {
            & fsutil hardlink create $isoDst $isoFull | Out-Null
            if ($LASTEXITCODE -ne 0) {
                throw "Failed to create hardlink from $isoFull to $isoDst"
            }
        } else {
            Write-Warning "ISO is on a different volume ($srcRoot vs $dstRoot); set XBER_ASSETS or copy the ISO into $assetsOut."
        }
    }
}

Write-Host "Build ready: $(Join-Path $outDir "$Target.exe")"
exit 0
