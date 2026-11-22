#include "common_cobject.h"
#include "server_gameobject.h"
#include "common_timing.h"
#include "common_server.h"
#include "rpc_iclient_args.h"
#include "font.h"
// Keep real client host-layout assertions active before the client link is ready.
#include "loading_screen.h"
#include "type_select.h"
#include "nn_news.h"
#include "hud_cruise_progress.h"
#include "client_gameobj.h"
#include <type_traits>
#include <cstdio>
#include <cwchar>

static_assert(sizeof(void*) == 4 && sizeof(wchar_t) == 4, "native i686 host ABI");
static_assert(std::is_same<LOGFONTA, tagLOGFONTA>::value, "public font ABI uses the Win32 tag");
static_assert(sizeof(std::vector<FPartMapEntry>) == 12, "libstdc++ vector control block");
static_assert(offsetof(CObject, PhysicsControlMode) == 0x74, "field after native vector");
static_assert(offsetof(Archetype::Light, bAlwaysOn) == 0x70, "base tail is not reused");
static_assert(offsetof(Reputation::Vibe::VibeValue, Rank) == 0xa4, "native wide host buffer");

static_assert(sizeof(Archetype::Root) >= offsetof(Archetype::Root, PhyParts) +
              sizeof(decltype(Archetype::Root::PhyParts)), "surface map fits object allocation");
static_assert(sizeof(CSimple) >= offsetof(CSimple, AttachedDamageObjs) +
              sizeof(decltype(CSimple::AttachedDamageObjs)), "damage set fits object allocation");

int main()
{
    // The native host type must keep the system wide-libc ABI. UTF-16 wire/resource
    // adapters are separate; -fshort-wchar would corrupt this stack buffer.
    wchar_t buffer[24]{};
    std::wcsncpy(buffer, L"Пилот", 23);
    if (std::wcscmp(buffer, L"Пилот") || std::wcslen(buffer) != 5) return 1;
    std::puts("Actual Common/Server game headers retain active layout checks on i686");
}
