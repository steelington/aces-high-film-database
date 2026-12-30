#!/usr/bin/env bash
# The zip for the release page, in build/: the programs, the help, the Qt parts they use and the Microsoft C++ runtime
# beside them, so it runs on a player's PC with nothing installed. Run after a Release build:
#     QT=<Qt>/msvc2022_64 bash tools/package.sh
set -euo pipefail
cd "$(dirname "$0")/.."
QT=$(cygpath -u "${QT:?set QT to your Qt msvc2022_64 folder}")
VER=$(sed -n 's/^project(ahdb VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt | tr -d '\r')
[[ -n "$VER" ]] || { echo "no version in CMakeLists.txt"; exit 1; }
VS=$(sed -n 's/^CMAKE_GENERATOR_INSTANCE:INTERNAL=//p' build/CMakeCache.txt | tr -d '\r')
CRT=$(ls -d "$(cygpath -u "$VS")"/VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT | sort | tail -1)
NAME="aces-high-film-database-$VER"; OUT="build/dist/$NAME"; ZIP="$NAME-win64.zip"
rm -rf build/dist; mkdir -p "$OUT/licenses"
cp build/Release/AHDB.exe build/Release/ahdb-mcp.exe "$OUT/"
cp -r help "$OUT/help"
cp licenses/LGPL-3.0.txt licenses/GPL-3.0.txt licenses/THIRD_PARTY.txt "$OUT/licenses/"; cp LICENSE "$OUT/licenses/LICENSE.txt"
cp licenses/READ_ME_FIRST.txt "$OUT/"
"$QT/bin/windeployqt.exe" --release --qmldir qml --no-translations --no-opengl-sw --no-system-d3d-compiler --no-compiler-runtime \
    "$OUT/AHDB.exe" "$OUT/ahdb-mcp.exe" > build/windeployqt.log 2>&1 || { cat build/windeployqt.log; exit 1; }
cp "$CRT"/*.dll "$OUT/"
rm -f "build/$ZIP" "build/$ZIP.sha256"
SZ=$(command -v 7z || true); for z in "/d/APPS/7-Zip/7z.exe" "/c/Program Files/7-Zip/7z.exe"; do [[ -n "$SZ" ]] && break; [[ -x "$z" ]] && SZ="$z"; done
[[ -n "$SZ" ]] || { echo "7-Zip not found"; exit 1; }
( cd build/dist && "$SZ" a -tzip -mx=7 "../$ZIP" "$NAME" > /dev/null )
( cd build && sha256sum "$ZIP" | sed 's/ \*/  /' > "$ZIP.sha256" && cat "$ZIP.sha256" )
echo "$(du -sh "$OUT" | cut -f1) unpacked, $(du -h "build/$ZIP" | cut -f1) zipped"
