// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.

#pragma once

// Port-only user-profile extension of the Direct3D 8 pipeline (RP8.dll, Linux build only).
// NEW CODE, written for the Linux port -- not part of the retail reconstruction and not
// derived from retail binaries: the retail pipeline never saw a runtime anisotropy knob,
// [RenderPipeline] TEXTURE_MAX_ANISOTROPY (see RP8.cpp, Startup) is read once per process
// from a deployment INI. This face lets the user-profile producer (the PerfOptions
// registry, perf_options.cpp) hand a live request to the pipeline after Startup without
// touching any public IRenderPipeline slot (vtable order and slot count unchanged, as in
// every port-only addition; the pattern precedent is render/IRenderPipelineEx.h -- the
// component answers its own port-only IID only, consumers QueryInterface and keep their
// old behavior on failure: here "keep" means the ini value of the current process stands).
//
// Lifetime rules:
// - The face is owned by FDirectX8; AddRef/Release forward to the pipeline outer, so the
//   face shares the pipeline's reference count exactly like the retail inner face.
//   QueryInterface answers its own IID with the face itself and forwards every other IID
//   to the outer's QueryInterface, so a caller holding only this face can navigate to the
//   canonical component faces (IRenderPipeline et al.) under the outer's lifetime.
// - SetTextureMaxAnisotropy takes effect immediately: it re-folds the request with the
//   device capabilities cached at the last ApplyDeviceCaps (no caps re-query, no device
//   recreation) and, while a device is live, re-asserts only the states the setting owns
//   -- MAXANISOTROPY and the min/mag filters re-mapped to the new effective value. Other
//   stage state (bound textures, transforms, address modes, POINT/NONE selections) is
//   left exactly as the material system set it. Nothing persists here -- persistence is
//   the producer's PerfOptions.ini file.

#include "dacom.h"

// Anisotropy request axis, same language as the pipeline's internal state:
// 0 and 1 mean "off" (retail behavior); 2..16 are requests, and RP8 clamps them to the
// device's MaxAnisotropy. Values above 16 are treated as 16.
struct IRPTextureAniso : IDAComponent
{
    // Applies a new request and re-asserts live device state when the device is up.
    // GR_GENERIC outside the pipeline lifetime (before Startup succeeded).
    virtual GENRESULT DACOM_API SetTextureMaxAnisotropy(unsigned long Requested) = 0;

    // Reports the device-effective value (min of the last request and the device maximum;
    // 1 = off) and the device maximum itself (1 = device supports no anisotropy; reads
    // before the first caps application report the same 1). OutDeviceMax may be null;
    // OutEffective may not. GR_GENERIC outside the pipeline lifetime, like the setter.
    virtual GENRESULT DACOM_API GetTextureMaxAnisotropy(unsigned long* OutEffective,
                                                        unsigned long* OutDeviceMax) = 0;
};
