# PE Bliss 2 source dependency

Pinned upstream: https://github.com/dragon-dreamer/pe_bliss2
Commit: e4d56862f2ccd9ed33fa5d4f6c51dfc4d075996f
License: MIT; copyright and full license are preserved in LICENSE.

The original include/src trees for buffers, utilities and pe_bliss2 are copied
unchanged. UPSTREAM.json records the exact scope and every file hash. Upstream
external dependencies, tools, tests and build metadata are not bundled.

Freelancer's native resource reader will compile the needed image/resource
components with a separate integration file. The dependency parses PE files as
data; it does not load or execute entry points. Windows retains its original
resource APIs. No game files or proprietary binaries are included here.
