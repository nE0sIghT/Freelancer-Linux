# Native-Linux audio source provenance

The files in manifest.json were copied unchanged from
https://github.com/darkoned12000/Freelancer-Native-Linux/commit/e8592f32aea2416120ddd804c1781f462628f115.
Every imported file was compared byte-for-byte against that pinned upstream
file. The original Unlicense text is retained here; preserve in-file notices.

Scope: PCM WAV decoder, software mixer, backend interface/null backend, ALSA
sink and their original WAV/mixer fixtures. This initial source import is
separate from native integration and independently reviewed repairs; the
upstream mixer fixture has a known undersized output allocation. It is not
evidence of game audio, streaming, device startup or sanitizer acceptance.

The production native sink and DirectSound/ACM adapters are maintained
separately. Build integration does not require a direct PulseAudio dependency.
