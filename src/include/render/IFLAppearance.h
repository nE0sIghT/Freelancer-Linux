// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#pragma once

#include <cstddef>
#include <cstdint>

#include "dacom.h"
#include "engine/engbase.h"

struct ICamera;

struct FShadowInstance
{
    void* Id;
    float Radius;
};
static_assert(offsetof(FShadowInstance, Radius) == sizeof(void*));

struct FVisibleGeometryCounts
{
    std::uint32_t Draws;
    std::uint32_t IndexSpan;
    std::uint32_t Primitives;
};
static_assert(sizeof(FVisibleGeometryCounts) == 12);

// Instance values, lighting, override materials and appearance drawing.
// Instance keys carry engine pointer bits and use -1 for an invalid key.
struct IFLAppearance : IDAComponent
{
    virtual GENRESULT DACOM_API SetInstanceValue(std::intptr_t Id, void* Value) = 0;
    virtual GENRESULT DACOM_API GetInstanceValue(std::intptr_t Id, void** Out) = 0;
    virtual GENRESULT DACOM_API RemoveInstanceValue(std::intptr_t Key) = 0;
    virtual GENRESULT DACOM_API SetDirectionalLight(const float* First, const float* Second) = 0;
    virtual GENRESULT DACOM_API SetDirectionalLightEnabled(unsigned char Flag) = 0;
    virtual GENRESULT DACOM_API GetOverrideMaterial(unsigned long Index, void** Out) = 0;
    // +0x24/+0x28: Camera and engine instance passed to Renderer2 with the
    // Backdrop (066fe270) / Starsphere (066fe570) override material.
    virtual GENRESULT DACOM_API DrawBackdrop(void* A, void* Extra) = 0;
    virtual GENRESULT DACOM_API DrawStarsphere(void* A, void* Extra) = 0;
    virtual GENRESULT DACOM_API DrawFadingShadows(ICamera* Camera, const FShadowInstance* Instances,
                                              std::uint32_t Count, void* Unused) = 0;
    virtual GENRESULT DACOM_API DrawFixedShadows(ICamera* Camera, const FShadowInstance* Instances,
                                              std::uint32_t Count, void* Unused) = 0;
    virtual GENRESULT DACOM_API CountVisibleGeometry(void* Camera, void* Instance,
                                                     FVisibleGeometryCounts* Out) = 0;
};
