param(
    [hashtable]$Embedded = @{},
    [string[]]$Versions = @("3.11", "3.12", "3.13"),
    [string[]]$GodotVersions = @("4.3", "4.8"),
    [hashtable]$GodotEditors = @{}
)
$ErrorActionPreference = "Stop"
$originalDll = $env:PYTHONNET_PYDLL
$originalSearch = $env:PYTHONBRIDGE_PATH
$originalHome = $env:PYTHONHOME
$originalPackages = $env:PYTHONPATH
Push-Location $PSScriptRoot
try {
    $dll = "demo/addons/python_bridge/bin/python_bridge.dll"
    $hash = (Get-FileHash $dll).Hash
    Write-Host "PythonBridge SHA256 $hash"
    if (!$GodotEditors.Count) {
        $editors = godothub --no-color versions | Out-String -Stream
        foreach ($version in $GodotVersions) {
            foreach ($line in $editors) {
                if ($line -match "^\s*$([regex]::Escape($version))-stable\s+(.+)\.exe$") {
                    $GodotEditors[$version] = $Matches[1] + "_console.exe"
                }
            }
        }
    }
    foreach ($version in $Versions) {
        $venv = ".venv/abi-$version"
        uv venv --allow-existing --python $version $venv
        if ($LASTEXITCODE) { throw "Cannot create $venv" }
        $python = "$venv/Scripts/python.exe"
        uv pip install --python $python numpy==2.3.5 packaging==26.3
        if ($LASTEXITCODE) { throw "NumPy installation failed" }
        $prefix = & $python -I -c "import sys; print(sys.base_prefix)"
        if ($LASTEXITCODE) { throw "Cannot query $python" }
        $env:PYTHONHOME = $prefix
        $env:PYTHONPATH = (Resolve-Path "$venv/Lib/site-packages").Path
        $tag = "python" + $version.Replace('.', '')
        $project = if ($Embedded[$version]) { "bin/external-embed-$version" } else { "bin/external-$version" }
        $addon = "$project/addons/python_bridge"
        $bin = "$addon/bin"
        New-Item -Type Directory -Path $bin -Force | Out-Null
        Copy-Item demo/project.godot $project -Force
        Copy-Item demo/addons/python_bridge/*.gd $addon -Force
        Copy-Item demo/addons/python_bridge/*.gdextension $addon -Force
        Copy-Item $dll $bin -Force
        if ($Embedded[$version]) {
            $runtime = (Resolve-Path $Embedded[$version]).Path
            $env:PYTHONNET_PYDLL = Join-Path $runtime "$tag.dll"
            $env:PYTHONBRIDGE_PATH = $env:PYTHONPATH
            $env:PYTHONHOME = $null
            $env:PYTHONPATH = $null
        } else {
            $env:PYTHONNET_PYDLL = $null
            $env:PYTHONBRIDGE_PATH = $null
        }
        # Register the extension directly for headless scripts without launching the editor.
        New-Item -Type Directory -Path "$project/.godot" -Force | Out-Null
        Set-Content "$project/.godot/extension_list.cfg" "res://addons/python_bridge/python_bridge.gdextension"
        Copy-Item demo/*.gd $project -Force
        foreach ($godot in $GodotVersions) {
            $editor = $GodotEditors[$godot]
            if (!$editor -or !(Test-Path -LiteralPath $editor)) { throw "Missing Godot $godot stable console executable" }
            Write-Host "Godot $godot / CPython $version"
            $configPath = if ($Embedded[$version]) { $runtime } else { (Resolve-Path $venv).Path }
            $packages = (Resolve-Path "$venv/Lib/site-packages").Path
            foreach ($script in "runtime_config_test.gd", "packages_test.gd", "inspection_test.gd", "wrapper_test.gd", "test.gd", "objects.gd", "interop.gd", "deferred.gd", "logging_test.gd", "jobs.gd", "threads.gd", "bench.gd") {
                if ((Get-FileHash "$bin/python_bridge.dll").Hash -ne $hash) { throw "Bridge DLL changed" }
                $output = & $editor --headless --path $project --script $script -- $packages $configPath 2>&1 | Out-String -Stream
                $output | Write-Output
                if ($LASTEXITCODE -or $output -match "ERROR:|Assertion failed|ObjectDB instances leaked") { throw "$script failed" }
                if ($script -ne "bench.gd" -and !($output -like "PASS *")) { throw "No test results from $script" }
                if ($script -eq "test.gd" -and !($output -like "CPython $version.*")) { throw "Wrong Python runtime" }
            }
        }
        $env:PYTHONHOME = $originalHome
        $env:PYTHONPATH = $originalPackages
    }
} finally {
    $env:PYTHONNET_PYDLL = $originalDll
    $env:PYTHONBRIDGE_PATH = $originalSearch
    $env:PYTHONHOME = $originalHome
    $env:PYTHONPATH = $originalPackages
    Pop-Location
}
