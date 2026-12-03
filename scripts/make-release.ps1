# Builds the MotionForge Studio release:
#   build\release\app        the files that are installed (only what the app needs)
#   build\release\symbols    debug symbols (kept for crash reports, not shipped)
#   build\release\installer  MotionForge-Studio-<version>-Setup.exe
#                            (+ the AI packs with -AiPack: Models, Brain (setup + .bin pieces), Extra)
# Usage: powershell -File scripts\make-release.ps1 [-AiPack] [-SkipBuild]
param([switch]$AiPack, [switch]$SkipBuild)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$bin = Join-Path $root "build\bin"
$stage = Join-Path $root "build\release\app"
$symbols = Join-Path $root "build\release\symbols"
$iscc = "D:\devtools\InnoSetup\ISCC.exe"

if (-not $SkipBuild) {
    cmd /c "`"$root\scripts\build.bat`""
    if ($LASTEXITCODE -ne 0) { throw "Build failed" }
}

if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage, $symbols | Out-Null

# The program and the DLLs it loads (checked with dumpbin /dependents; the
# rest - tests, network / OpenGL / test Qt modules, unused plugins - stays out).
$files = @(
    "MotionForge.exe", "MotionForgeAI.dll",
    "Qt6Core.dll", "Qt6Gui.dll", "Qt6Widgets.dll", "Qt6Sql.dll", "Qt6Svg.dll", "Qt6Concurrent.dll",
    "platforms\qwindows.dll", "styles\qmodernwindowsstyle.dll", "sqldrivers\qsqlite.dll",
    "imageformats\qgif.dll", "imageformats\qico.dll", "imageformats\qjpeg.dll", "imageformats\qsvg.dll",
    "iconengines\qsvgicon.dll",
    "avcodec-62.dll", "avformat-62.dll", "avutil-60.dll", "swresample-6.dll", "swscale-9.dll",
    "whisper.dll", "ggml.dll", "ggml-base.dll", "ggml-cpu.dll", "onnxruntime.dll", "onnxruntime_providers_shared.dll"
)
foreach ($f in $files) {
    $src = Join-Path $bin $f
    if (-not (Test-Path $src)) { throw "Missing $src" }
    $dst = Join-Path $stage $f
    New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
    Copy-Item $src $dst
}

# Microsoft C++ runtime, next to the program (app-local; no separate install needed).
$redist = Get-ChildItem "D:\devtools\VSBuildTools\VC\Redist\MSVC" -Directory | Where-Object Name -match '^\d' |
    Sort-Object Name | Select-Object -Last 1
$crt = Join-Path $redist.FullName "x64\Microsoft.VC143.CRT"
foreach ($f in "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "vcruntime140.dll", "vcruntime140_1.dll") {
    Copy-Item (Join-Path $crt $f) $stage
}

# Licences, notices, readme, user guide.
New-Item -ItemType Directory -Force (Join-Path $stage "licenses") | Out-Null
Copy-Item (Join-Path $root "packaging\licenses\*") (Join-Path $stage "licenses")
Copy-Item (Join-Path $root "docs\THIRD-PARTY-NOTICES.md") (Join-Path $stage "licenses")
Copy-Item (Join-Path $root "packaging\README-install.txt") (Join-Path $stage "README.txt")
$guide = Start-Process -FilePath (Join-Path $stage "MotionForge.exe") -ArgumentList "--export-guide", "`"$stage\User Guide.html`"" -Wait -PassThru
if ($guide.ExitCode -ne 0 -or -not (Test-Path "$stage\User Guide.html")) { throw "Could not write the user guide" }

# Debug symbols (for reading crash reports later).
Copy-Item (Join-Path $bin "MotionForge.pdb"), (Join-Path $bin "MotionForgeAI.pdb") $symbols

$size = (Get-ChildItem $stage -Recurse -File | Measure-Object Length -Sum).Sum / 1MB
$count = (Get-ChildItem $stage -Recurse -File).Count
Write-Host ("Staged {0} files, {1:N0} MB" -f $count, $size)

& $iscc /Q (Join-Path $root "packaging\MotionForge.iss")
if ($LASTEXITCODE -ne 0) { throw "Installer build failed" }
if ($AiPack) {
    # One at a time (each reads gigabytes of models).
    foreach ($pack in "MotionForge-AI-Pack.iss", "MotionForge-AI-Brain-Pack.iss", "MotionForge-AI-Extra-Pack.iss") {
        & $iscc /Q (Join-Path $root "packaging\$pack")
        if ($LASTEXITCODE -ne 0) { throw "$pack build failed" }
    }
}
Get-ChildItem (Join-Path $root "build\release\installer") | Select-Object Name, @{n = "MB"; e = { [math]::Round($_.Length / 1MB, 1) } }
