# Builds capture-probe with the MSVC toolchain (no Developer Prompt needed).
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ build tools not found.' }
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

$src = $PSScriptRoot
$build = Join-Path $src 'build'
cmake -S $src -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build $build
Write-Host "Built: $build\capture-probe.exe"
