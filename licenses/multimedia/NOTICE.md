# Slideshow audio runtime

JanusPic dynamically loads Qt Multimedia 6.10.1 and the FFmpeg backend shipped
by the Qt online installer for Windows x64 / MSVC 2022. These libraries remain
separate DLLs and are not modified by JanusPic. The accompanying
`runtime-manifest.json` records their exact redistribution hashes; packaging
fails if another binary set is present, until its provenance is reviewed.

## Qt Multimedia

Copyright (C) The Qt Company Ltd. and contributors. The open-source runtime
code is available under LGPL-3.0-only (with the alternative licenses stated
in the original files). The LGPL and its referenced GPL text are included.

- Source: <https://code.qt.io/cgit/qt/qtmultimedia.git/tree/?h=v6.10.1>
- Qt source release: <https://download.qt.io/official_releases/qt/6.10/6.10.1/single/>
- Local audit source: `Qt/6.10.1/Src/qtmultimedia` from the Qt installer.

The included Signalsmith Stretch / DSP MIT notices, DR Libs MIT-0 notice and
TLSF BSD notice cover additional audio code identified by that source tree.
Their original Qt attribution records are included. Runtime libraries can be
replaced by compatible user-built versions; the packaging hash check is a
release preparation check, not a restriction in the running application.

## FFmpeg 7.1.2

Copyright (c) 2000-2023 the FFmpeg developers (as recorded in Qt's bundled
attribution), and the individual authors identified in the upstream sources.
The original `FFmpeg-qt_attribution.json` identifies the precise source release,
component copyrights and license expression. Its license texts are included,
together with BSD-3-Clause and MPL-2.0 texts from the Qt source distribution.

- Exact release source: <https://github.com/FFmpeg/FFmpeg/archive/refs/tags/n7.1.2.tar.gz>
- Qt build scripts: <https://code.qt.io/cgit/qt/qt5.git/tree/coin/provisioning?h=v6.10.1>
- Upstream license information: <https://ffmpeg.org/legal.html>

All five installed DLLs were queried through their exported `*_license()` and
`*_configuration()` functions. Each reports **LGPL version 2.1 or later**;
`av_version_info()` reports **7.1.2**. The configuration is preserved in the
manifest: MSVC, shared libraries, no `--enable-gpl` or `--enable-nonfree`.
The installed Qt attribution independently states that the online installer
binaries exclude FFmpeg's optional GPL/LGPLv3 components. This statement applies
to the audited DLLs, not to arbitrary FFmpeg builds.

The runtime comprises `avcodec-61.dll`, `avformat-61.dll`, `avutil-59.dll`,
`swresample-5.dll` and `swscale-8.dll`. PE imports were checked: their additional
dependencies are Windows system libraries, with no separate zlib DLL.
The bundled zlib/IJG/Boost and other component notices are retained alongside
the principal LGPL text.

When publishing a binary distribution, retain these notices and make the
corresponding library source and build information available under the
accompanying licenses. This directory records provenance and notices; it is
not itself a copy of the full Qt or FFmpeg source release.
