#!/usr/bin/env bash
# Crea el paquete .deb y el archivo portable .tar.gz de TornaDJ a partir de una compilación.
# Uso: packaging/linux/build-packages.sh <carpeta-de-compilación> [carpeta-de-salida]
set -euo pipefail

BUILD_DIR="$(realpath "${1:?Indica la carpeta de compilación}")"
OUT_DIR="$(realpath -m "${2:-$BUILD_DIR/paquetes}")"
SRC_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
BASEVER="$(grep -oP 'project\(TornaDJ VERSION \K[0-9.]+' "$SRC_DIR/CMakeLists.txt")"
SUFFIX="$(grep -oP 'set\(TORNADJ_VERSION_SUFFIX "\K[^"]*' "$SRC_DIR/CMakeLists.txt" || true)"
# 5.0.0-beta1 → .deb 5.0.0~beta1 (anterior a 5.0.0), .rpm 5.0.0 con «release» 0.beta1, .tar.gz 5.0.0-beta1
VERSION="${BASEVER}${SUFFIX}"
DEBVER="${BASEVER}${SUFFIX:+~${SUFFIX#-}}"
RPMREL="$( [ -n "$SUFFIX" ] && echo "0.${SUFFIX#-}" || echo 1 )"
ARCH="$(dpkg --print-architecture 2>/dev/null || echo amd64)"

mkdir -p "$OUT_DIR"
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

# ---------- archivos instalados ----------
DESTDIR="$STAGE/deb" cmake --install "$BUILD_DIR" --prefix /usr --strip --component tornadj
strip --strip-unneeded "$STAGE/deb/usr/bin/tornadj" 2>/dev/null || true
install -Dm644 "$SRC_DIR/README.md" "$STAGE/deb/usr/share/doc/tornadj/README.md"
install -Dm644 "$SRC_DIR/LICENSE"   "$STAGE/deb/usr/share/doc/tornadj/LICENSE"
mkdir -p "$STAGE/deb/usr/share/doc/tornadj/manual"
cp "$SRC_DIR"/docs/manual/* "$STAGE/deb/usr/share/doc/tornadj/manual/"
mv "$STAGE/deb/usr/share/doc/tornadj/manual/manual.html" "$STAGE/deb/usr/share/doc/tornadj/manual/index.html"
cat > "$STAGE/deb/usr/share/doc/tornadj/copyright" <<EOF
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: TornaDJ
Source: incluido en el paquete de código fuente

Files: *
Copyright: 2026 Proyecto TornaDJ
License: AGPL-3.0-or-later
 Ver /usr/share/doc/tornadj/LICENSE

Files: (framework JUCE, enlazado estáticamente)
Copyright: Raw Material Software Limited
License: AGPL-3.0
EOF

# ---------- .deb ----------
INSTALLED_KB="$(du -sk "$STAGE/deb/usr" | cut -f1)"
mkdir -p "$STAGE/deb/DEBIAN"
cat > "$STAGE/deb/DEBIAN/control" <<EOF
Package: tornadj
Version: $DEBVER
Section: sound
Priority: optional
Architecture: $ARCH
Installed-Size: $INSTALLED_KB
Depends: libasound2t64 | libasound2, libfreetype6, libfontconfig1, libx11-6, libxext6, libgl1, libsqlite3-0, ffmpeg, python3, python3-venv, curl
Recommends: pipewire-alsa | pulseaudio-utils | alsa-utils, policykit-1 | pkexec, cdrskin, xorriso, libdbus-1-3, libchromaprint-tools, cdparanoia, espeak-ng
Suggests: pipewire-jack | jackd2, pipx, icecast2
Maintainer: Proyecto TornaDJ <tornadj@localhost>
Description: Software de DJ y reproductor de música
 TornaDJ permite mezclar música en directo: dos platos con detección
 automática de BPM y tonalidad, SYNC, key lock, loops, hot cues,
 ecualizador con kill, filtro, dos ranuras de efectos (eco, reverb,
 flanger, puerta, phaser, bitcrusher, repetidor, filtro LFO, freno),
 separación en stems, cambio de tono, sampler, automix con cola y
 transiciones configurables, karaoke con letras sincronizadas,
 mezcla de videoclips con salida a proyector, grabación en audio y
 vídeo, emisión en directo a Icecast y controladoras MIDI. Biblioteca
 con listas inteligentes, favoritas, historial, edición de etiquetas,
 detección de duplicados y de canciones nuevas o desaparecidas, copias
 de seguridad, exportación a USB y grabación de CD. Incluye un mini
 reproductor flotante y un manual completo en español.
EOF
cat > "$STAGE/deb/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
exit 0
EOF
cp "$STAGE/deb/DEBIAN/postinst" "$STAGE/deb/DEBIAN/postrm"
chmod 755 "$STAGE/deb/DEBIAN/postinst" "$STAGE/deb/DEBIAN/postrm"
DEB="$OUT_DIR/tornadj_${DEBVER}_${ARCH}.deb"
dpkg-deb --root-owner-group -Zxz --build "$STAGE/deb" "$DEB" >/dev/null
echo "Creado: $DEB"

# ---------- .rpm (Fedora, openSUSE, RHEL/Alma/Rocky 10…) ----------
RPM_ARCH="$( [ "$ARCH" = amd64 ] && echo x86_64 || echo "$ARCH" )"
RPM="$OUT_DIR/tornadj-${BASEVER}-${RPMREL}.${RPM_ARCH}.rpm"
POSTSCRIPT='command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || :
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || :'
mkdir -p "$STAGE/rpmroot" && cp -a "$STAGE/deb/usr" "$STAGE/rpmroot/"
python3 "$SRC_DIR/packaging/linux/make-rpm.py" --root "$STAGE/rpmroot" --out "$RPM" \
    --name tornadj --version "$BASEVER" --release "$RPMREL" --arch "$RPM_ARCH" \
    --summary "Software de DJ y reproductor de música" \
    --description "$(sed -n 's/^ //p' "$STAGE/deb/DEBIAN/control" | tr '\n' ' ')" \
    --requires 'libasound.so.2()(64bit)' --requires 'libfreetype.so.6()(64bit)' \
    --requires 'libfontconfig.so.1()(64bit)' --requires 'libX11.so.6()(64bit)' --requires 'libXext.so.6()(64bit)' \
    --requires 'libsqlite3.so.0()(64bit)' --requires /usr/bin/curl \
    --requires /usr/bin/ffmpeg --requires /usr/bin/ffprobe --requires /usr/bin/python3 \
    --recommends /usr/bin/pkexec --recommends cdrskin --recommends xorriso \
    --recommends 'libdbus-1.so.3()(64bit)' --recommends chromaprint-tools --recommends cdparanoia --recommends espeak-ng \
    --postin "$POSTSCRIPT" --postun "$POSTSCRIPT" >/dev/null
python3 "$SRC_DIR/packaging/linux/verify-rpm.py" "$RPM" >/dev/null && echo "Creado: $RPM (verificado)"

# ---------- portable .tar.gz (para cualquier distribución, sin permisos de administrador) ----------
PORT="$STAGE/TornaDJ-$VERSION-linux-$ARCH"
mkdir -p "$PORT"
cp -r "$STAGE/deb/usr/bin" "$STAGE/deb/usr/share" "$PORT/"
cp "$SRC_DIR/packaging/linux/70-tornadj-hid.rules" "$PORT/"
cat > "$PORT/instalar.sh" <<'EOF'
#!/usr/bin/env bash
# Instala TornaDJ para el usuario actual (en ~/.local), sin necesidad de sudo.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
PREFIX="${PREFIX:-$HOME/.local}"
install -Dm755 "$HERE/bin/tornadj" "$PREFIX/bin/tornadj"
mkdir -p "$PREFIX/share"
cp -r "$HERE/share/icons" "$HERE/share/applications" "$HERE/share/metainfo" "$PREFIX/share/"
sed -i "s|^Exec=tornadj|Exec=$PREFIX/bin/tornadj|" "$PREFIX/share/applications/org.tornadj.TornaDJ.desktop"
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q "$PREFIX/share/applications" || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f "$PREFIX/share/icons/hicolor" || true
echo "TornaDJ instalado en $PREFIX. Búscalo en el menú de aplicaciones o ejecuta: tornadj"
echo "Controladoras HID (Traktor Kontrol, Hercules…): sudo cp \"$HERE/70-tornadj-hid.rules\" /etc/udev/rules.d/ y vuelve a conectarla."
EOF
cat > "$PORT/desinstalar.sh" <<'EOF'
#!/usr/bin/env bash
set -e
PREFIX="${PREFIX:-$HOME/.local}"
rm -f "$PREFIX/bin/tornadj" "$PREFIX/share/applications/org.tornadj.TornaDJ.desktop" "$PREFIX/share/metainfo/org.tornadj.TornaDJ.metainfo.xml"
find "$PREFIX/share/icons/hicolor" -name 'org.tornadj.TornaDJ.*' -delete 2>/dev/null || true
echo "TornaDJ desinstalado (tu biblioteca y ajustes se conservan en ~/.local/share/TornaDJ y ~/.config/TornaDJ)."
EOF
chmod 755 "$PORT/instalar.sh" "$PORT/desinstalar.sh"
cp "$SRC_DIR/README.md" "$SRC_DIR/LICENSE" "$PORT/"
TGZ="$OUT_DIR/TornaDJ-$VERSION-linux-$ARCH.tar.gz"
tar -C "$STAGE" -czf "$TGZ" "$(basename "$PORT")"
echo "Creado: $TGZ"
