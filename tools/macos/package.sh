#!/bin/sh
# Local packaging only: no upload, publishing, or notarization submission.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
mkdir -p build/macos dist/macos
stage=$(mktemp -d "${TMPDIR:-/tmp}/jotilla-package.XXXXXX")
trap 'rm -rf "$stage"' EXIT HUP INT TERM
app="$stage/install/Jotilla MD.app"
portable="$stage/portable/Jotilla MD.app"
ditto "build/macos/arm64/Jotilla MD.app" "$app"
lipo -create "build/macos/arm64/Jotilla MD.app/Contents/MacOS/Jotilla" \
    "build/macos/x86_64/Jotilla MD.app/Contents/MacOS/Jotilla" -output "$app/Contents/MacOS/Jotilla"
lipo "$app/Contents/MacOS/Jotilla" -verify_arch arm64 x86_64
ditto "$app" "$portable"
/usr/libexec/PlistBuddy -c 'Add :JotillaPortable bool true' "$portable/Contents/Info.plist"
# Separate identity prevents Launch Services from routing a portable launch to
# an already-running installed app. Archive locking still protects the data.
/usr/libexec/PlistBuddy -c 'Set :CFBundleIdentifier io.github.jotilla-md.app.portable' "$portable/Contents/Info.plist"
for bundle in "$app" "$portable"; do
    xattr -cr "$bundle" 2>/dev/null || true
    codesign --force --sign "${SIGN_IDENTITY:--}" --options runtime "$bundle"
    codesign --verify --strict "$bundle"
done
mkdir -p "$stage/portable/Notes"
cp LICENSE "$stage/portable/LICENSE"
cat > "$stage/portable/README.txt" <<'EOF'
Jotilla MD for macOS — Markdown Sticky Notes with Cloud Sync

An open-source (MIT) fork of GarauGarau/Jotilla by Alessio Garau.
Notes are stored as plain UTF-8 Markdown (.md) files with YAML frontmatter.

Run "Jotilla MD.app" and choose the Notes folder (or any folder).
The portable app asks for the folder each launch; it writes no location
to your user preferences. Keep the app and folder together when moving drives.
You can also use --portable --archive PATH.

Global new note: Control+Option+Command+N. In the app: Command+N new note,
Command+E explorer, Command+F search, Command+T tags, Command+D date,
Command+P color palette, Command+S save, Command+, Sync & Folders,
and Command+R reload external edits.
Command+B/I/U, Command+Shift+X, Command+1/2/3/0, and Command+L format text
and checklists. Click "?" in any note's title bar for all shortcuts.

Requires macOS 13 or later (Apple Silicon or Intel).
EOF
ditto -c -k --sequesterRsrc --keepParent "$stage/portable" dist/macos/Jotilla-MD-portable-universal.zip
version=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$app/Contents/Info.plist")
pkgbuild --analyze --root "$stage/install" "$stage/components.plist"
/usr/libexec/PlistBuddy -c 'Set :0:BundleIsRelocatable false' "$stage/components.plist" 2>/dev/null || \
    /usr/libexec/PlistBuddy -c 'Add :0:BundleIsRelocatable bool false' "$stage/components.plist"
if [ -n "${INSTALLER_IDENTITY:-}" ]; then
    pkgbuild --root "$stage/install" --component-plist "$stage/components.plist" --install-location /Applications --identifier io.github.jotilla-md.app \
        --version "$version" --sign "$INSTALLER_IDENTITY" dist/macos/Jotilla-MD-Setup-universal.pkg
else
    pkgbuild --root "$stage/install" --component-plist "$stage/components.plist" --install-location /Applications --identifier io.github.jotilla-md.app \
        --version "$version" dist/macos/Jotilla-MD-Setup-universal.pkg
fi
(cd dist/macos && LC_ALL=C shasum -a 256 Jotilla-MD-portable-universal.zip Jotilla-MD-Setup-universal.pkg > SHA256SUMS.txt)
printf 'Downloads prepared in %s/dist/macos\n' "$root"
