# Compilar en Fedora desde el código:  rpmbuild -ba --build-in-place packaging/linux/tornadj.spec
Name:           tornadj
Version:        5.0.22
Release:        1%{?dist}
Summary:        Software de DJ de dos platos
License:        AGPL-3.0-or-later
BuildRequires:  cmake ninja-build gcc-c++ git alsa-lib-devel jack-audio-connection-kit-devel freetype-devel
BuildRequires:  fontconfig-devel libX11-devel libXcomposite-devel libXcursor-devel libXext-devel
BuildRequires:  libXinerama-devel libXrandr-devel libXrender-devel libXi-devel sqlite-devel
BuildRequires:  mesa-libGL-devel mesa-libEGL-devel
Requires:       /usr/bin/ffmpeg /usr/bin/ffprobe /usr/bin/python3 /usr/bin/curl sqlite-libs
Recommends:     /usr/bin/pkexec cdrskin xorriso dbus-libs chromaprint-tools espeak-ng

%description
TornaDJ: dos platos con BPM y tonalidad automáticos, SYNC, key lock, loops, hot cues,
ecualizador con kill, filtro, efectos, stems, cambio de tono, sampler, automix,
auriculares, grabación y controladoras MIDI.

%build
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=%{_prefix}
cmake --build build

%check
./build/TornaDJTests_artefacts/Release/TornaDJTests

%install
DESTDIR=%{buildroot} cmake --install build --component tornadj

%files
%license LICENSE
%doc README.md docs/manual
%{_bindir}/tornadj
%{_datadir}/applications/org.tornadj.TornaDJ.desktop
%{_datadir}/metainfo/org.tornadj.TornaDJ.metainfo.xml
/usr/lib/udev/rules.d/70-tornadj-hid.rules
%{_datadir}/icons/hicolor/*/apps/org.tornadj.TornaDJ.*

%changelog
* Wed Dec 09 2026 TornaDJ <frcprr-tech@users.noreply.github.com> - 5.0.22-1
- Biblioteca: quitar canciones y carpetas de la biblioteca o mandarlas a la papelera (Supr / Mayús+Supr).

* Wed Dec 09 2026 TornaDJ <frcprr-tech@users.noreply.github.com> - 5.0.21-1
- Arreglos para Windows: canciones desaparecidas o movidas, artista y título desde el nombre.
- Control remoto: desde la cola del automix, sonar ya, a continuación, reordenar y quitar.

* Wed Dec 09 2026 TornaDJ <frcprr-tech@users.noreply.github.com> - 5.0.20-1
- Ver el capítulo «Novedades» del manual.
