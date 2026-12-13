# Builds the Reference Checker plugin (VST3 + Standalone) with MSVC.
#   .\build.ps1            Release build
#   .\build.ps1 -Debug     Debug build
param([switch]$Debug)
$ErrorActionPreference = 'Stop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ build tools not found.' }
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

# Native tools write warnings to stderr; rely on exit codes instead.
$ErrorActionPreference = 'Continue'

$config = if ($Debug) { 'Debug' } else { 'Release' }
$build = Join-Path $PSScriptRoot "build\$config"
cmake -S $PSScriptRoot -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$config"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $build
if ($LASTEXITCODE) { exit $LASTEXITCODE }

Write-Host ""
Write-Host "VST3:       $build\ReferenceChecker_artefacts\$config\VST3\Reference Checker.vst3"
Write-Host "Standalone: $build\ReferenceChecker_artefacts\$config\Standalone\Reference Checker.exe"
