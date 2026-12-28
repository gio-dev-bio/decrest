#!/bin/bash
# Makes Decrest-<version>.pkg from a signed Decrest.vst3. Usage: make_pkg.sh path/to/Decrest.vst3 output-folder
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
plugin=$1 out=$2
version=$(/usr/libexec/PlistBuddy -c "Print :CFBundleShortVersionString" "$plugin/Contents/Info.plist")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir -p "$work/root" "$work/resources" "$out"
ditto "$plugin" "$work/root/Decrest.vst3"
cp "$here/welcome.html" "$here/../LICENSE" "$work/resources/"

# Always install into the plug-in folder, even when macOS knows a copy elsewhere.
pkgbuild --analyze --root "$work/root" "$work/components.plist"
buddy() { /usr/libexec/PlistBuddy -c "$1" "$work/components.plist"; }
if buddy "Print :0" > /dev/null 2>&1; then
    buddy "Set :0:BundleIsRelocatable false" 2> /dev/null || buddy "Add :0:BundleIsRelocatable bool false"
fi
buddy "Print"
pkgbuild --root "$work/root" --component-plist "$work/components.plist" \
         --identifier audio.guybiorg.decrest.vst3 --version "$version" \
         --install-location /Library/Audio/Plug-Ins/VST3 "$work/Decrest-VST3.pkg"

sed "s/@VERSION@/$version/" "$here/distribution.xml" > "$work/distribution.xml"
productbuild --distribution "$work/distribution.xml" --package-path "$work" --resources "$work/resources" "$out/Decrest-$version.pkg"
