<#
.SYNOPSIS
  Builds AbsensCraft in Release mode, runs the tests, and packages a distributable zip.
.DESCRIPTION
  Run from a Visual Studio Developer PowerShell (or any shell where cmake, ninja and cl are on PATH).
  Output: dist/AbsensCraft-<version>-win64.zip
#>
param(
    [string]$BuildDir = "build-release",
    [switch]$SkipTests
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not (Test-Path "imgui/imgui.h")) { throw "Dear ImGui submodule missing. Run: git submodule update --init" }

$version = (Select-String -Path CMakeLists.txt -Pattern 'project\(AbsensCraft VERSION ([0-9.]+)').Matches[0].Groups[1].Value
Write-Host "Packaging AbsensCraft $version"

cmake -S . -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }
cmake --build $BuildDir --target AbsensCraft AbsensCraftVoxelTests
if ($LASTEXITCODE -ne 0) { throw "Build failed" }
if (-not $SkipTests) {
    ctest --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed" }
}

$name = "AbsensCraft-$version-win64"
$stage = Join-Path "dist" $name
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force "$stage/resources", "$stage/licenses", "$stage/docs" | Out-Null

Copy-Item "$BuildDir/bin/AbsensCraft.exe" $stage
Copy-Item "resources/absenscraft.ico" "$stage/resources/"
Copy-Item README.md, CHANGELOG.md, LICENSE, ACKNOWLEDGEMENTS.md $stage
Copy-Item "imgui/LICENSE.txt" "$stage/licenses/imgui-LICENSE.txt"
Copy-Item "docs/*.md" "$stage/docs/"

$zip = "dist/$name.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $stage -DestinationPath $zip
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
"$hash  $name.zip" | Set-Content -Encoding ascii "$zip.sha256"
Write-Host "Created $zip"
Write-Host "SHA256 $hash"
