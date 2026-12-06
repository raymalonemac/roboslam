#!/bin/sh
# Builds an (unsigned) macOS installer package from the Release artefacts.
# Usage: sh plugin/installer/make_pkg.sh <artefacts dir> <version> <output.pkg>
set -e
ART="$1"; VER="$2"; OUT="$3"
WORK="$(mktemp -d)"

stage() {  # stage <name> <source bundle> <install dir>
  mkdir -p "$WORK/$1/root$3"
  cp -R "$2" "$WORK/$1/root$3/"
  # Keep bundles where we put them (no relocation to an older copy elsewhere).
  pkgbuild --analyze --root "$WORK/$1/root" "$WORK/$1/comp.plist"
  i=0
  while /usr/libexec/PlistBuddy -c "Print :$i" "$WORK/$1/comp.plist" >/dev/null 2>&1; do
    /usr/libexec/PlistBuddy -c "Delete :$i:BundleIsRelocatable" "$WORK/$1/comp.plist" >/dev/null 2>&1 || true
    /usr/libexec/PlistBuddy -c "Add :$i:BundleIsRelocatable bool false" "$WORK/$1/comp.plist"
    i=$((i + 1))
  done
  pkgbuild --root "$WORK/$1/root" --component-plist "$WORK/$1/comp.plist" \
           --identifier "com.raymalonemac.roboslam.$1" --version "$VER" \
           --install-location / "$WORK/$1.pkg"
}

stage au   "$ART/AU/RoboSlam.component"   "/Library/Audio/Plug-Ins/Components"
stage vst3 "$ART/VST3/RoboSlam.vst3"      "/Library/Audio/Plug-Ins/VST3"
stage app  "$ART/Standalone/RoboSlam.app" "/Applications"

cat > "$WORK/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
  <title>RoboSlam $VER</title>
  <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
  <choices-outline>
    <line choice="au"/><line choice="vst3"/><line choice="app"/>
  </choices-outline>
  <choice id="au" title="Audio Unit (Logic, GarageBand, MainStage)"><pkg-ref id="com.raymalonemac.roboslam.au"/></choice>
  <choice id="vst3" title="VST3 (Ableton Live, Bitwig, Reaper...)"><pkg-ref id="com.raymalonemac.roboslam.vst3"/></choice>
  <choice id="app" title="Standalone app"><pkg-ref id="com.raymalonemac.roboslam.app"/></choice>
  <pkg-ref id="com.raymalonemac.roboslam.au">au.pkg</pkg-ref>
  <pkg-ref id="com.raymalonemac.roboslam.vst3">vst3.pkg</pkg-ref>
  <pkg-ref id="com.raymalonemac.roboslam.app">app.pkg</pkg-ref>
</installer-gui-script>
EOF
productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK" "$OUT"
echo "built $OUT"
