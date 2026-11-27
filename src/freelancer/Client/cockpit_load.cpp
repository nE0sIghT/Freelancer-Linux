// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "cockpit_load.h"

#include "client_cliobj.h"
#include "common_archetype.h"
#include "common_cobject.h"
#include "common_misc.h" // GetFileSysPath
#include "dacom.h"
#include "hud_element_list.h"
#include "player_spawn.h"
#include "space_camera.h"

#include <windows.h>

namespace
{
    // .rdata 0x005e07bc -- the fallback when the ship archetype names no cockpit.
    static const char kDefaultCockpitIniRel[] = "cockpits\\cockpit.ini";
    // .rdata 0x005e0704 and the line FUN_0054ab40 reports the fallback from.
    static const char kSpaceCpp[] = "E:\\FL\\Scratch\\Source\\Client\\space\\space.cpp";
    static const int kNoCockpitWarningLine = 0x5d5;

    // player_spawn.cpp's fallback when it has no manager object; never bound.
    static FCockpitMeshHolder GCockpitMeshHolder;

    // FUN_004c7290 — .data:00673560.
    bool GCockpitResourceStringLoading = false;
}

const FCockpitMeshHolder& GetCockpitMeshHolder()
{
    return GCockpitMeshHolder;
}

bool InitPlayerCockpitSlice()
{
    auto const* const Ship = static_cast<CShip const*>(GetPlayerShipObject());
    auto const* const Arch = Ship != nullptr ? Ship->get_archetype() : nullptr;
    const char* const CockpitPath =
        Arch != nullptr ? Archetype::CliShipCockpitPath(Arch->Companion) : nullptr;

    char FullPath[MAX_PATH];
    if (CockpitPath == nullptr || CockpitPath[0] == '\0')
    {
        // 0x0054ace6: warn, and fall back to the stock cockpit.
        FDUMP(0x100002, "%s(%d) : *** WARNING: %s", kSpaceCpp, kNoCockpitWarningLine,
              "ship has no cockpit definition");
        GetFileSysPath(FullPath, kDefaultCockpitIniRel, nullptr);
    }
    else
    {
        // 0x0054ad19.
        GetFileSysPath(FullPath, CockpitPath, nullptr);
    }

    // 0x0054ad25 .. 0x0054ad5d: the four cockpit camera loaders, same path, in order -- the
    // first-person one (FUN_005173c0) is what loads the cockpit mesh.
    SpaceCameraLoadCockpit(FullPath);

    // 0x0054ad62: FUN_004c73d0.
    LoadHudElementsFromIni();

    // 0x0054ad67.. (+0xbaa, RefreshLoadingProgress, FUN_00549bc0(this, 0, 0)) continue in the
    // space init itself (space_state.cpp InitSpaceState).
    return true;
}

void SetCockpitResourceStringLoading(bool bLoading)
{
    GCockpitResourceStringLoading = bLoading;
}

bool IsCockpitResourceStringLoading()
{
    return GCockpitResourceStringLoading;
}
