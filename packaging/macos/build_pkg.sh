#!/bin/bash
# Builds the macOS installer (.pkg) from a staged directory containing .vst3, .component, .clap, and .app bundles.
# Usage: packaging/macos/build_pkg.sh <staged-dir> <output.pkg> [version]
set -euo pipefail

if [ "$#" -lt 2 ]; then
    echo "Usage: $0 <staged-dir> <output.pkg> [version]" >&2
    exit 1
fi

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
src="$1"
out="$2"
version="${3:-}"
[ -d "$src" ] || { echo "staged dir not found: $src" >&2; exit 1; }
[ -n "$version" ] || [ ! -f "$root/VERSION" ] || version=$(tr -d ' \r\n' < "$root/VERSION")
[ -n "$version" ] || { echo "no version found" >&2; exit 1; }

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/pkgs" "$work/resources"

product="OpenAM-VirusClassic"
choices=""
refs=""

component() {
    local id="$1" bundle="$2" dest="$3" title="$4" desc="$5" name pid
    [ ! -d "$work/root-$id" ] || { echo "duplicate $id bundle in $src" >&2; exit 1; }
    name="$(basename "$bundle")"
    pid="com.alanmarcero.openamvirusclassic.pkg.$id"

    mkdir -p "$work/root-$id" "$work/scripts-$id"
    ditto "$bundle" "$work/root-$id/$name"
    xattr -cr "$work/root-$id/$name"
    codesign --force --deep -s "${CODESIGN_IDENTITY:--}" "$work/root-$id/$name"

    cat > "$work/scripts-$id/preinstall" <<EOF
#!/bin/sh
[ -n "\$2" ] && [ -e "\$2/$name" ] && rm -rf "\$2/$name"
exit 0
EOF
    if [ "$id" = au ]; then
        printf '#!/bin/sh\nkillall -9 AudioComponentRegistrar 2>/dev/null || true\nexit 0\n' > "$work/scripts-$id/postinstall"
    fi
    chmod +x "$work/scripts-$id"/*

    pkgbuild --analyze --root "$work/root-$id" "$work/$id.plist" >/dev/null
    plutil -replace 0.BundleIsRelocatable -bool NO "$work/$id.plist"

    pkgbuild --quiet --root "$work/root-$id" --component-plist "$work/$id.plist" \
        --identifier "$pid" --version "$version" \
        --install-location "$dest" --scripts "$work/scripts-$id" "$work/pkgs/$id.pkg"

    choices="$choices    <line choice=\"$id\"/>
"
    refs="$refs    <choice id=\"$id\" title=\"$title\" description=\"$desc\">
        <pkg-ref id=\"$pid\"/>
    </choice>
    <pkg-ref id=\"$pid\" version=\"$version\" onConclusion=\"none\">$id.pkg</pkg-ref>
"
}

shopt -s nullglob
n=0
for b in "$src"/*.vst3; do
    component vst3 "$b" /Library/Audio/Plug-Ins/VST3 "VST3 plugin" \
        "$(basename "$b"), for Ableton Live, Cubase, Bitwig, Reaper, FL Studio and other VST3 hosts."
    n=$((n + 1))
done
for b in "$src"/*.component; do
    component au "$b" /Library/Audio/Plug-Ins/Components "Audio Unit" \
        "$(basename "$b"), for Logic Pro, GarageBand, MainStage and other AU hosts."
    n=$((n + 1))
done
for b in "$src"/*.clap; do
    component clap "$b" /Library/Audio/Plug-Ins/CLAP "CLAP plugin" \
        "$(basename "$b"), for Bitwig Studio, Reaper and other CLAP hosts."
    n=$((n + 1))
done
for b in "$src"/*.app; do
    component app "$b" /Applications "Standalone App" "$(basename "$b"), runs on its own without a DAW."
    n=$((n + 1))
done
[ "$n" -gt 0 ] || { echo "no .vst3, .component, .clap or .app in $src" >&2; exit 1; }

cat > "$work/resources/welcome.html" <<EOF
<!DOCTYPE html>
<html><head><meta charset="utf-8"></head>
<body style="font-family: -apple-system, Helvetica, sans-serif; font-size: 13px;">
<h2>$product $version</h2>
<p>Installs $product by Alan Marcero with the bundled Access Virus Classic OS 4.90 Build 061 firmware and all 1,024 factory Single + 128 Multi presets ready to play.</p>
<p>Use <b>Customize</b> to select which formats to install.</p>
</body></html>
EOF

cat > "$work/resources/conclusion.html" <<EOF
<!DOCTYPE html>
<html><head><meta charset="utf-8"></head>
<body style="font-family: -apple-system, Helvetica, sans-serif; font-size: 13px;">
<h2>$product is installed</h2>
<p>Restart your DAW or rescan plugins. Issues and source: github.com/alanmarcero/OpenAM-VirusClassic.</p>
</body></html>
EOF

ofl_files=("$root/fonts"/OFL-*.txt)
[ "${#ofl_files[@]}" -gt 0 ] || { echo "no OFL-*.txt files in $root/fonts" >&2; exit 1; }
cat "$root/LICENSE" "$root/roms/README.md" "${ofl_files[@]}" > "$work/resources/LICENSE.txt"

cat > "$work/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>$product $version</title>
    <organization>com.alanmarcero</organization>
    <welcome file="welcome.html" mime-type="text/html"/>
    <license file="LICENSE.txt" mime-type="text/plain"/>
    <conclusion file="conclusion.html" mime-type="text/html"/>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <domains enable_anywhere="false" enable_currentUserHome="true" enable_localSystem="true"/>
    <volume-check>
        <allowed-os-versions>
            <os-version min="10.13"/>
        </allowed-os-versions>
    </volume-check>
    <choices-outline>
$choices    </choices-outline>
$refs</installer-gui-script>
EOF

sign=()
[ -n "${INSTALLER_IDENTITY:-}" ] && sign=(--sign "$INSTALLER_IDENTITY")
mkdir -p "$(dirname "$out")"
productbuild --distribution "$work/distribution.xml" --package-path "$work/pkgs" \
    --resources "$work/resources" --version "$version" ${sign[@]+"${sign[@]}"} "$out"
echo "$out ($product $version)"
