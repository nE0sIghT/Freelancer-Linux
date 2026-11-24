# dr_mp3 decoder source

Unmodified `dr_mp3.h` and `LICENSE` from
https://github.com/mackron/dr_libs/commit/e381981afa52800b9a3864df548353ff67252fbc.
`manifest.json` records the exact source paths and SHA-256 values. Both files
were compared byte-for-byte with the pinned upstream files.

The header identifies itself as dr_mp3 v0.7.5 (unreleased); the commit pin,
not a released-version assumption, defines this dependency. David Reid's
notices and the original minimp3 attribution remain in the header. This
project selects the MIT No Attribution (MIT-0) license option; both original
license alternatives are retained unchanged in the header and LICENSE.

This import supplies decoder source for the native ACM adapter. It does not
add an ACM implementation, enable playback or prove compressed game-audio
compatibility. Implementation and runtime acceptance are separate changes.
