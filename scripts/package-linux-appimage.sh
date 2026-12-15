#!/bin/sh
#
# Wraps the Linux executable in an AppImage: one file that runs on most
# distributions with nothing to unpack. SDL is linked in statically and loads
# the desktop's own X11/Wayland and audio libraries at run time, as it does in
# the .tar.gz, so the AppDir only needs the game itself.
#
# The game chdirs to the directory of its executable to find 'res', so res sits
# next to the binary in usr/bin. The settings still go to SDL's per-user
# directory, never into the read-only AppImage.
#
# appimagetool is downloaded at a pinned release unless APPIMAGETOOL names one
# already on disk.
#
# usage: package-linux-appimage.sh <binary> <arch: x86_64 | aarch64> <output>
set -eu

BIN="$1"
ARCH="$2"
OUT="$3"
TOOL_VERSION=1.9.1

if [ ! -x "$BIN" ]; then
    echo "no executable at '$BIN'" >&2
    exit 1
fi
case "$ARCH" in
    x86_64|aarch64) ;;
    *) echo "unknown architecture '$ARCH'" >&2; exit 1 ;;
esac

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
APPDIR="$WORK/DeadlyDave.AppDir"

mkdir -p "$APPDIR/usr/bin"
cp "$BIN" "$APPDIR/usr/bin/deadly-dave"
cp -R res "$APPDIR/usr/bin/res"
rm -rf "$APPDIR/usr/bin/res/screenshots"

cp assets/deadly-dave.desktop "$APPDIR/deadly-dave.desktop"
cp assets/icon.png "$APPDIR/deadly-dave.png"
cp assets/icon.png "$APPDIR/.DirIcon"

cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
HERE=$(dirname "$(readlink -f "$0")")
exec "$HERE/usr/bin/deadly-dave" "$@"
EOF
chmod +x "$APPDIR/AppRun"

TOOL="${APPIMAGETOOL:-}"
if [ -z "$TOOL" ]; then
    TOOL="$WORK/appimagetool"
    curl -fsSL -o "$TOOL" \
        "https://github.com/AppImage/appimagetool/releases/download/$TOOL_VERSION/appimagetool-$ARCH.AppImage"
    chmod +x "$TOOL"
fi

# The CI runners have no FUSE, so the tool runs from its own extracted copy.
APPIMAGE_EXTRACT_AND_RUN=1 ARCH="$ARCH" "$TOOL" --no-appstream "$APPDIR" "$OUT"
