# DirectPlay, DirectSound, DirectInput and ACM SDK declarations

Unmodified headers from mingw-w64 v12.0.0, commit
819a6ec2ea87c19814b287e21d65e0dc7f05abba. Each header was compared byte-for-byte
with its upstream Git blob; manifest.json records paths and SHA-256 hashes.
The source inventory matches the Debian mingw-w64-common 12.0.0-5 package.

DirectPlay declarations carry Raphael Junqueira's notices; DirectSound headers
and DirectInput headers carry Wine project notices. Preserve the in-file copyright and LGPL-2.1-or-later
terms. The project-wide ZPL-2.1 and MinGW-w64 notices apply as specified in their
COPYING files; public-domain exceptions are marked in the individual headers.
The complete LGPL-2.1 text is included alongside the upstream notices.

Native resolver headers and COM vocabulary are under linux/include. They are
separate from these unchanged SDK files. These declarations provide no network
transport, COM activation, DirectSound mixer or audio device implementation.

The unmodified `mmreg.h`, `mmsyscom.h` and `msacm.h` headers provide audio
format and ACM stream declarations for native sound integration; `pshpack1.h`
provides their repeated packing scope. Runtime DISCLAIMER and DISCLAIMER.PD
files accompany the per-file notices. These declarations do not implement a
codec, mixer, device or COM runtime. Native resolver integration is separate.
