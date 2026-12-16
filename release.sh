#!/bin/bash
# Copyright (c) 2026 MidiShip
# SPDX-License-Identifier: AGPL-3.0-or-later
# MidiShip Link Host: release build for other Macs.
#   universal (Apple silicon + Intel) AU + VST3, macOS 11+
#   -> signed bundles, .pkg installer, notarized and stapled, .zip
# Signing and notarization run only when the identities / the keychain profile exist;
# otherwise the bundles are ad-hoc signed and the .pkg is unsigned (works, but Gatekeeper warns).
#
# One-time setup (Nick, by hand):
#   1. Apple Developer Program membership.
#   2. Xcode -> Settings -> Accounts -> Manage Certificates -> "+" ->
#      "Developer ID Application" and "Developer ID Installer".
#   3. App-specific password at account.apple.com, then in Terminal:
#      xcrun notarytool store-credentials "MidiShipNotary" --apple-id <Apple ID> --team-id <Team ID>
#      (it asks for the app-specific password itself)
set -euo pipefail
cd "$(dirname "$0")"

# --- settings -----------------------------------------------------------------
APP_IDENTITY="${APP_IDENTITY:-Developer ID Application}"     # name (or part of it) of the signing identity
INSTALLER_IDENTITY="${INSTALLER_IDENTITY:-Developer ID Installer}"
NOTARY_PROFILE="${NOTARY_PROFILE:-MidiShipNotary}"            # xcrun notarytool store-credentials name
PKG_ID="com.midiship.linkhost"
# ------------------------------------------------------------------------------

VERSION=$(sed -n 's/^ *project(MIDISHIP_LINK_HOST VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt | head -1)
NAME="MidiShip Link Host"
DIST="release"
WORK="$DIST/work"
ART="build/MidiShipLinkHost_artefacts/Release"

echo "== MidiShip Link Host $VERSION"
cmake -B build -G Xcode ${JUCE_DIR:+-DFETCHCONTENT_SOURCE_DIR_JUCE="$JUCE_DIR"} >/dev/null
cmake --build build --config Release --target MidiShipLinkHost_AU MidiShipLinkHost_VST3 MidiShipLinkHostFX_AU LinkHostScanner -- -quiet

rm -rf "$DIST"
mkdir -p "$WORK/au" "$WORK/vst3"
ditto "$ART/AU/$NAME.component" "$WORK/au/$NAME.component"
ditto "$ART/VST3/$NAME.vst3"    "$WORK/vst3/$NAME.vst3"
# the same plug-in as a Logic MIDI FX (AU aumi), installed next to the instrument component
FXNAME="$NAME (MIDI FX)"
FXB="$WORK/au/$FXNAME.component"
ditto "build/MidiShipLinkHostFX_artefacts/Release/AU/$FXNAME.component" "$FXB"
mkdir -p "$FXB/Contents/Resources"
cp LICENSE THIRD_PARTY_NOTICES.md "$FXB/Contents/Resources/"
cp -R licenses "$FXB/Contents/Resources/"
# VST3 scan helper (separate process) inside each bundle; signed before the bundle
for b in "$WORK/au/$NAME.component" "$WORK/vst3/$NAME.vst3"; do
    mkdir -p "$b/Contents/Resources"
    cp build/LinkHostScanner_artefacts/Release/LinkHostScanner "$b/Contents/Resources/"
    cp LICENSE THIRD_PARTY_NOTICES.md docs/USER_GUIDE.pdf docs/USER_GUIDE.ru.pdf "$b/Contents/Resources/"     # licence notices travel with the binary
    cp -R licenses "$b/Contents/Resources/"
done
lipo -info build/LinkHostScanner_artefacts/Release/LinkHostScanner

for b in "$WORK/au/$NAME.component" "$WORK/vst3/$NAME.vst3"; do
    lipo -info "$b/Contents/MacOS/$(basename "${b%.*}")"
done

# --- code signing ---------------------------------------------------------------
if security find-identity -v -p codesigning | grep -q "$APP_IDENTITY"; then
    SIGNED=1
    for b in "$WORK/au/$NAME.component" "$WORK/vst3/$NAME.vst3"; do
        codesign --force --options runtime --timestamp --sign "$APP_IDENTITY" "$b/Contents/Resources/LinkHostScanner"
        codesign --force --deep --options runtime --timestamp --sign "$APP_IDENTITY" "$b"
    done
    codesign --force --deep --options runtime --timestamp --sign "$APP_IDENTITY" "$FXB"
    echo "Signed with: $APP_IDENTITY"
else
    SIGNED=0
    for b in "$WORK/au/$NAME.component" "$WORK/vst3/$NAME.vst3"; do
        codesign --force --sign - "$b/Contents/Resources/LinkHostScanner"
        codesign --force --deep --sign - "$b"
    done
    codesign --force --deep --sign - "$FXB"
    echo "WARNING: no '$APP_IDENTITY' identity: ad-hoc signature only"
fi
for b in "$WORK/au/$NAME.component" "$WORK/vst3/$NAME.vst3" "$FXB"; do
    codesign --verify --deep --strict "$b"
done

# --- installer -------------------------------------------------------------------
make_component_pkg () {   # root, install location, id, out
    local plist="$WORK/$(basename "$4").plist"
    pkgbuild --analyze --root "$1" "$plist" >/dev/null
    # never "relocate" into another copy of the bundle found on the disk
    local i=0
    while /usr/libexec/PlistBuddy -c "Print :$i" "$plist" >/dev/null 2>&1; do
        /usr/libexec/PlistBuddy -c "Delete :$i:BundleIsRelocatable" "$plist" >/dev/null 2>&1 || true
        /usr/libexec/PlistBuddy -c "Add :$i:BundleIsRelocatable bool false" "$plist"
        i=$((i + 1))
    done
    pkgbuild --root "$1" --component-plist "$plist" --install-location "$2" \
             --identifier "$3" --version "$VERSION" "$4" >/dev/null
}
make_component_pkg "$WORK/au"   "/Library/Audio/Plug-Ins/Components" "$PKG_ID.au"   "$WORK/au.pkg"
make_component_pkg "$WORK/vst3" "/Library/Audio/Plug-Ins/VST3"       "$PKG_ID.vst3" "$WORK/vst3.pkg"

cat > "$WORK/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>$NAME $VERSION</title>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <os-version min="11.0"/>
    <choices-outline>
        <line choice="au"/>
        <line choice="vst3"/>
    </choices-outline>
    <choice id="au" title="Audio Unit + MIDI FX (Logic Pro, GarageBand, MainStage)"><pkg-ref id="$PKG_ID.au"/></choice>
    <choice id="vst3" title="VST3 (Ableton Live, Cubase, Reaper, ...)"><pkg-ref id="$PKG_ID.vst3"/></choice>
    <pkg-ref id="$PKG_ID.au"   version="$VERSION">au.pkg</pkg-ref>
    <pkg-ref id="$PKG_ID.vst3" version="$VERSION">vst3.pkg</pkg-ref>
</installer-gui-script>
EOF

PKG="$DIST/MidiShip-Link-Host-$VERSION.pkg"
if [ "$SIGNED" = 1 ] && security find-identity -v | grep -q "$INSTALLER_IDENTITY"; then
    productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK" \
                 --sign "$INSTALLER_IDENTITY" --timestamp "$PKG"
    PKG_SIGNED=1
else
    productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK" "$PKG"
    PKG_SIGNED=0
    echo "WARNING: no '$INSTALLER_IDENTITY' identity: installer not signed"
fi

# --- notarization ------------------------------------------------------------------
NOTARIZED=0
if [ "$PKG_SIGNED" = 1 ]; then
    if xcrun notarytool history --keychain-profile "$NOTARY_PROFILE" >/dev/null 2>&1; then
        xcrun notarytool submit "$PKG" --keychain-profile "$NOTARY_PROFILE" --wait
        xcrun stapler staple "$PKG"
        # the bundles inside the zip are covered by the same notarization ticket
        for b in "$WORK/au/$NAME.component" "$WORK/vst3/$NAME.vst3" "$FXB"; do xcrun stapler staple "$b" || true; done
        NOTARIZED=1
    else
        echo "WARNING: keychain profile '$NOTARY_PROFILE' not found: not notarized"
    fi
fi

# --- zip (manual install) -------------------------------------------------------------
ZIPDIR="$WORK/zip/MidiShip-Link-Host-$VERSION"
mkdir -p "$ZIPDIR"
ditto "$WORK/au/$NAME.component" "$ZIPDIR/$NAME.component"
ditto "$WORK/vst3/$NAME.vst3"    "$ZIPDIR/$NAME.vst3"
ditto "$FXB" "$ZIPDIR/$FXNAME.component"
python3 make_pdf.py >/dev/null || true
python3 make_pdf.py README.ru.md docs/USER_GUIDE.ru.pdf ru "Руководство пользователя" >/dev/null || true
cp README.md CHANGELOG.md LICENSE THIRD_PARTY_NOTICES.md docs/USER_GUIDE.pdf "$ZIPDIR/"
cp README.ru.md docs/USER_GUIDE.ru.pdf "$ZIPDIR/"   # Russian translation
cp -R licenses "$ZIPDIR/"
mkdir -p "$ZIPDIR/cubase"
cp cubase/MidiShip_LinkHost.midiremote "$ZIPDIR/cubase/"
cp "$DIST/MidiShip-Link-Host-$VERSION.pkg" "$ZIPDIR/" 2>/dev/null || true
ditto -c -k --norsrc --noextattr --keepParent "$ZIPDIR" "$DIST/MidiShip-Link-Host-$VERSION.zip"
rm -rf "$WORK"

echo
echo "== Result"
ls -la "$DIST"
echo "signed: $SIGNED  installer signed: $PKG_SIGNED  notarized: $NOTARIZED"
spctl -a -vvv -t install "$PKG" 2>&1 || true
