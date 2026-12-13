param([Parameter(Mandatory)][string]$GodotCpp)
$ErrorActionPreference = "Stop"
$py = python -c "import sys; assert sys.version_info[:2] == (3,12); print(sys.base_prefix)"
if ($LASTEXITCODE) { throw "Requires CPython 3.12" }
$GodotCpp = (Resolve-Path -LiteralPath $GodotCpp).Path
if (!$env:PROCESSOR_ARCHITECTURE) { $env:PROCESSOR_ARCHITECTURE = "AMD64" }
Push-Location -LiteralPath $GodotCpp
try {
    scons platform=windows arch=x86_64 use_mingw=yes target=template_release api_version=4.3 "build_profile=$PSScriptRoot/build_profile.json"
    if ($LASTEXITCODE) { throw "godot-cpp build failed" }
} finally {
    Pop-Location
}
$bin = "$PSScriptRoot/demo/addons/python_bridge/bin"
New-Item -Force -ItemType Directory $bin | Out-Null
g++ -std=c++17 -O2 -shared -static -static-libgcc -static-libstdc++ -DNDEBUG -DWINDOWS_ENABLED -I"$py/include" -I"$GodotCpp/include" -I"$GodotCpp/gen/include" -I"$GodotCpp/gdextension" "$PSScriptRoot/bridge.cpp" "$GodotCpp/bin/libgodot-cpp.windows.template_release.x86_64.a" "$py/libs/python312.lib" -o "$bin/python_bridge.dll"
if ($LASTEXITCODE) { throw "Build failed" }

Copy-Item "$py/python312.dll" $bin -Force
