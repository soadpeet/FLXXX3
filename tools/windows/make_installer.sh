#!/usr/bin/env bash
# AI disclaimer: this file was written autonomously by an AI agent (Claude).
#
# Builds the Windows installer of FLXXX3 (run in WSL):
#   1. tools/windows/build.bat            the program (C:\Dev\FLXXX3-win\build)
#   2. tools/windows/stage_windows.py     the folder it installs (C:\Dev\FLXXX3-win\stage\FLXXX3)
#   3. Inno Setup (ISCC.exe)              Releases/v<version>/FLXXX3-v<version>-windows-setup.exe
#
# --private: with the weights of Keysh (CC BY-NC-SA 4.0), only for the own computer:
#   Releases/v<version>/private/FLXXX3-v<version>-private-windows-setup.exe
# Without it the build has to be without Keysh (build.bat configure with FLXXX3_KEYSH=OFF).
#
# Needs Inno Setup 7 (https://jrsoftware.org/isinfo.php), by default in
# C:\Dev\FLXXX3-win\tools\InnoSetup (ISCC=... for another place).
# The version comes from packaging/android/AndroidManifest.xml (versionName).
set -euo pipefail

SRC="$(cd "$(dirname "$0")/../.." && pwd)"
ISCC="${ISCC:-/mnt/c/Dev/FLXXX3-win/tools/InnoSetup/ISCC.exe}"
STAGE="/mnt/c/Dev/FLXXX3-win/stage/FLXXX3"

[ -f "$ISCC" ] || { echo "Inno Setup not found: $ISCC" >&2; exit 1; }
VERSION="$(sed -n 's/.*android:versionName="\([^"]*\)".*/\1/p' "$SRC/packaging/android/AndroidManifest.xml")"
[ -n "$VERSION" ] || { echo "no versionName in the Android manifest" >&2; exit 1; }
OUT="$SRC/Releases/v$VERSION"
NAME="FLXXX3-v$VERSION-windows-setup"
KIND=()
BUILD_FIRST=1
for arg in "$@"; do
  case "$arg" in
    --no-build) BUILD_FIRST=0 ;;
    --private) KIND=(--private); OUT="$OUT/private"; NAME="FLXXX3-v$VERSION-private-windows-setup" ;;
    *) echo "unknown option: $arg" >&2; exit 1 ;;
  esac
done
mkdir -p "$OUT"

if [ "$BUILD_FIRST" = 1 ]; then
  cmd.exe /c "$(wslpath -w "$SRC/tools/windows/build.bat")"
fi
python3 "$SRC/tools/windows/stage_windows.py"
python3 "$SRC/tools/check_public.py" "${KIND[@]}" "$STAGE"

"$ISCC" /Q "/F$NAME" "/DAppVersion=$VERSION" "/DStageDir=$(wslpath -w "$STAGE")" "/DOutputDir=$(wslpath -w "$OUT")" \
  "$(wslpath -w "$SRC/packaging/windows/flxxx3.iss")"
echo "Installer: $OUT/$NAME.exe"
