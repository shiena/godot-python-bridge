#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
case "$(uname -m)" in
    x86_64) arch=x86_64 ;;
    aarch64) arch=arm64 ;;
    *) echo "Unsupported architecture" >&2; exit 1 ;;
esac
if (( $# == 0 )); then
    editors=$(godothub --no-color versions)
    for version in 4.3 4.8; do
        editor=$(awk -v tag="$version-stable" '$1 == tag { sub(/^[[:space:]]*[^[:space:]]+[[:space:]]+/, ""); print; exit }' <<< "$editors")
        [[ -x "$editor" ]] || { echo "Install Godot $version with GodotHub" >&2; exit 1; }
        set -- "$@" "$editor"
    done
fi

project=$(mktemp -d)
trap 'rm -rf "$project"' EXIT
addon=addons/python_bridge
library=$addon/bin/libpython_bridge.$arch.so
mkdir -p "$project/$addon/bin" "$project/.godot"
cp demo/*.gd demo/project.godot "$project/"
cp demo/$addon/*.gd demo/$addon/*.gdextension "$project/$addon/"
cp "demo/$library" "$project/$library"
echo "res://$addon/python_bridge.gdextension" > "$project/.godot/extension_list.cfg"
checksum=$(sha256sum "$project/$library")
unset PYTHONHOME PYTHONPATH PYTHONNET_PYDLL PYTHONBRIDGE_PATH
for version in 3.11 3.12 3.13; do
    venv=".venv/linux-$arch-$version"
    uv venv --allow-existing --python "$version" "$venv"
    python="$venv/bin/python"
    uv pip install --python "$python" numpy==2.3.5 packaging==26.3
    prefix=$("$python" -I -c 'import sys; print(sys.base_prefix)')
    runtime=$("$python" -I -c 'import sysconfig as s, os; print(os.path.join(s.get_config_var("LIBDIR"), s.get_config_var("INSTSONAME")))')
    packages=$("$python" -I -c 'import sysconfig; print(sysconfig.get_path("platlib"))')
    test -f "$runtime"
    for editor in "$@"; do
        echo "$editor / CPython $version"
        for script in runtime_config_test packages_test inspection_test wrapper_test runtime_test test objects interop deferred logging_test jobs threads bench; do
            sha256sum --check --status <<< "$checksum"
            log="$project/output.log"
            script_args=("$runtime" "$packages")
            if [[ $script == runtime_config_test ]]; then script_args=("$packages" "$PWD/$venv"); fi
            status=0
            PYTHONNET_PYDLL="$runtime" PYTHONHOME="$prefix" PYTHONBRIDGE_PATH="$packages" \
                "$editor" --headless --path "$project" --script "$script.gd" -- "${script_args[@]}" >"$log" 2>&1 || status=$?
            cat "$log"
            if (( status )) || grep -Eq 'ERROR:|Assertion failed|ObjectDB instances leaked' "$log"; then exit 1; fi
            if [[ $script != bench ]]; then grep -q '^PASS ' "$log"; fi
            if [[ $script == test ]]; then grep -Fq "CPython $version." "$log"; fi
        done
    done
done
