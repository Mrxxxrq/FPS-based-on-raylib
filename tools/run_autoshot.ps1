# Build and run the screenshot / regression harness (developer helper, not shipped).
# Requires the release raylib.lib built by: mingw32-make config=release_x64
param([switch]$BuildRelease)
$ErrorActionPreference = 'Continue'
Set-Location (Split-Path $PSScriptRoot -Parent)
if ($BuildRelease) {
    mingw32-make config=release_x64 FPS 2>&1 | Select-String -Pattern 'error|warning|Error|undefined' | Select-Object -First 40
    Write-Output "release_exit=$LASTEXITCODE"
}
$srcs = Get-ChildItem src/*.c | ForEach-Object { $_.FullName }
& gcc -O2 -std=c17 -DAUTOSHOT -DPLATFORM_DESKTOP -DGRAPHICS_API_OPENGL_33 -D_WIN32 -Isrc -Ibuild/external/raylib-master/src $srcs bin/Release/raylib.lib -lwinmm -lgdi32 -lopengl32 -o bin/Release/FPS_autoshot.exe 2>&1 | Select-Object -Last 15
Write-Output "compile_exit=$LASTEXITCODE"
if ($LASTEXITCODE -eq 0) {
    & .\bin\Release\FPS_autoshot.exe *> screenshots/autoshot_v2.log
    Write-Output "run_exit=$LASTEXITCODE"
    Select-String -Path screenshots/autoshot_v2.log -Pattern 'ERROR|WARNING|INTERACT TEST|HEIGHT TEST|STEP TEST|PROP TEST|LEDGE TEST|ASSET3D TEST|GROUND TEST|PORTAL TEST|FEEL TEST|ZOMBIE|Enemy3D|Fatal|Content pack loaded|Level loaded|3D asset registry' | Select-Object -First 60 | ForEach-Object { $_.Line }
}
