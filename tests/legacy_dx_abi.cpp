// legacy-dx-interfaces-01: independent ABI assertions for the vendored
// wine/mingw DirectPlay8/DirectSound SDK headers. Run/compile on i686.
#include <cstddef>
#include <type_traits>
#include <dplay8.h>
#include <dsound.h>
#include <unknwn.h>
#include <msacm.h>
#include <mmsystem.h>

// Multimedia headers must restore an including consumer's default packing.
struct MultimediaPackingProbe { char first; double aligned; };
static_assert(offsetof(MultimediaPackingProbe, aligned) == alignof(double));

// --- structure layout (hand-written from the DX8/8.1 SDK docs) -------------
static_assert(sizeof(GUID) == 16, "GUID layout");
static_assert(sizeof(DPNHANDLE) == 4, "DPNHANDLE is a DWORD handle");
static_assert(sizeof(DPNID) == 4, "DPNID is a DWORD handle");
static_assert(sizeof(HRESULT) == 4, "HRESULT width");
static_assert(offsetof(DPN_APPLICATION_DESC, dwSize) == 0x00, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, dwFlags) == 0x04, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, guidInstance) == 0x08, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, guidApplication) == 0x18, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, dwMaxPlayers) == 0x28, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, dwCurrentPlayers) == 0x2c, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, pwszSessionName) == 0x30, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, pwszPassword) == 0x34, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, pvReservedData) == 0x38, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, dwReservedDataSize) == 0x3c, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, pvApplicationReservedData) == 0x40, "SDK field order");
static_assert(offsetof(DPN_APPLICATION_DESC, dwApplicationReservedDataSize) == 0x44, "SDK field order");
static_assert(sizeof(DPN_APPLICATION_DESC) == 0x48, "SDK size");

static_assert(offsetof(DSCBCAPS, dwSize) == 0, "SDK field order");
static_assert(offsetof(DSCBCAPS, dwFlags) == 4, "SDK field order");
static_assert(offsetof(DSCBCAPS, dwBufferBytes) == 8, "SDK field order");
static_assert(offsetof(DSCBCAPS, dwReserved) == 12, "SDK field order");
static_assert(sizeof(DSCBCAPS) == 16, "SDK size");
static_assert(offsetof(DSCAPS, dwReserved1) == 0x58, "SDK field order");
static_assert(offsetof(DSCAPS, dwReserved2) == 0x5c, "SDK field order");
static_assert(sizeof(DSCAPS) == 0x60, "SDK size");
static_assert(sizeof(WAVEFORMATEX) == 18, "RIFF WAVE format prefix");
static_assert(offsetof(WAVEFORMATEX, cbSize) == 16);
static_assert(sizeof(MPEGLAYER3WAVEFORMAT) == 30, "MP3 extension in game WAV files");
static_assert(offsetof(MPEGLAYER3WAVEFORMAT, nBlockSize) == 24);
static_assert(sizeof(MPEG1WAVEFORMAT) == 40, "MPEG format extension");
static_assert(sizeof(ACMSTREAMHEADER) == 84, "native i686 ACM stream descriptor");
static_assert(offsetof(ACMSTREAMHEADER, pbSrc) == 12);
static_assert(offsetof(ACMSTREAMHEADER, pbDst) == 28);
static_assert(offsetof(ACMSTREAMHEADER, dwReservedDriver) == 44);
static_assert(WAVE_FORMAT_MPEGLAYER3 == 0x55);
static_assert(WAVE_FORMAT_PCM == 1 && WAVE_FORMAT_IEEE_FLOAT == 3);
static_assert(ACMDRIVERDETAILS_FCCTYPE_AUDIOCODEC == 0x63647561u,
              "ACM audio codec FOURCC uses little-endian character order");
static_assert(ACMDRIVERDETAILS_FCCCOMP_UNDEFINED == 0);

// The old (rejected) glue design invented a non-SDK pHostAddress member;
// assert it is absent so the vendored header cannot drift back.
// Real SFINAE probe (C++17 detection idiom) for the invented field name:
template <typename T, typename = void> struct has_pHostAddress : std::false_type {};
template <typename T>
struct has_pHostAddress<T, std::void_t<decltype(std::declval<T &>().pHostAddress)>> : std::true_type {};
static_assert(!has_pHostAddress<DPN_APPLICATION_DESC>::value, "SDK has no host-address extension");

// --- slot signatures (generated, see tests/sdk_sig_asserts.inc) -----------
#include "legacy_dx_signatures.inc"

// Every SDK COM slot must stay pure: nothing was accidentally defined, and
// the interface classes remain abstract (factories/runtime stay pending).
static_assert(std::is_abstract<IDirectPlay8Client>::value, "declared-only boundary");
static_assert(std::is_abstract<IDirectPlay8Server>::value, "declared-only boundary");
static_assert(std::is_abstract<IDirectPlay8Address>::value, "declared-only boundary");
static_assert(std::is_abstract<IDirectSound>::value, "declared-only boundary");
static_assert(std::is_abstract<IDirectSoundBuffer>::value, "declared-only boundary");

int main() { return 0; }
