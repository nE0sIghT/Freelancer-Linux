# Native-Linux audio source provenance

The files in manifest.json were copied unchanged from
https://github.com/darkoned12000/Freelancer-Native-Linux/commit/e8592f32aea2416120ddd804c1781f462628f115.
The manifest records the initial unchanged import, whose files were compared
byte-for-byte against that pinned upstream file. Subsequent local integration
and repairs are separate commits; the maintained files can differ from those
initial hashes. The original Unlicense text is retained here; preserve notices.

Scope: PCM WAV decoder, software mixer, backend interface/null backend, ALSA
sink and their original WAV/mixer fixtures. This initial source import is
separate from native integration and independently reviewed repairs; the
upstream mixer fixture's undersized output allocation is fixed locally. It is not
evidence of game audio, streaming, device startup or sanitizer acceptance.

The native SDL sink, ring-source validation and callback/event lifetime tests
are maintained separately. DirectSound/ACM and client activation are pending;
standalone PCM output does not close those game-audio contracts. Build
integration does not require a direct PulseAudio dependency.
