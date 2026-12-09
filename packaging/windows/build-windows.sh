#!/bin/sh
# Compila TornaDJ para Windows desde Linux (clang-cl + el SDK de Windows descargado con «xwin»)
# y arma el instalador con NSIS. Uso: build-windows.sh <carpeta-de-compilación> <carpeta-de-salida> <versión> <pdf del manual>
# Necesita: clang-cl-20, lld-link-20, llvm-20, nsis, cmake, ninja; xwin en $XWIN; SQLite compilado; FFmpeg (compartido) en $FFMPEG_WIN.
set -e
BUILD="$1"; OUT="$2"; VERSION="$3"; PDF="$4"
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
STAGE="$BUILD/stage"
rm -rf "$STAGE"; mkdir -p "$STAGE/licencias" "$OUT"
cp "$BUILD/TornaDJ_artefacts/Release/TornaDJ.exe" "$STAGE/"
cp "$SRC/packaging/windows/tornadj.ico" "$STAGE/"
cp "$SRC/LICENSE" "$STAGE/LICENSE.txt"
cp "$PDF" "$STAGE/Manual-TornaDJ.pdf"
cp "$FFMPEG_WIN"/bin/ffmpeg.exe "$FFMPEG_WIN"/bin/ffprobe.exe "$FFMPEG_WIN"/bin/*.dll "$STAGE/"
cp "$FFMPEG_WIN/LICENSE.txt" "$STAGE/licencias/FFmpeg-LICENCIA.txt"
# fpcalc (Chromaprint, LGPL): la huella del sonido para «Identificar en Internet» (en Linux viene del sistema)
FPCALC_WIN="${FPCALC_WIN:-$SRC/../win-deps/fpcalc/chromaprint-fpcalc-1.5.1-windows-x86_64}"
cp "$FPCALC_WIN/fpcalc.exe" "$STAGE/"
cat > "$STAGE/licencias/LEEME-licencias.txt" <<TXT
TornaDJ es software libre bajo la licencia AGPL-3.0-or-later (LICENSE.txt).
Incluye FFmpeg (compilación de BtbN/FFmpeg-Builds, licencia GPL): el código fuente está en
https://github.com/FFmpeg/FFmpeg y la receta de compilación en https://github.com/BtbN/FFmpeg-Builds
Incluye fpcalc 1.5.1 de Chromaprint (LGPL-2.1; https://github.com/acoustid/chromaprint).
Incluye JUCE (AGPLv3) y SQLite (dominio público).
TXT
printf 'TornaDJ %s para Windows\r\n\r\nEl manual completo está en Manual-TornaDJ.pdf (también en el menú Ayuda del programa).\r\nTus canciones, ajustes y grabaciones se guardan en %%APPDATA%%\\TornaDJ y no se borran al desinstalar.\r\n' "$VERSION" > "$STAGE/LEEME.txt"
NUM=$(echo "$VERSION" | sed 's/[^0-9.].*//')
makensis -V2 -DVERSION="$VERSION" -DVERSION_NUM="$NUM" -DSTAGE="$STAGE" -DOUTFILE="$OUT/TornaDJ-$VERSION-windows-x64-instalador.exe" "$SRC/packaging/windows/tornadj.nsi"
