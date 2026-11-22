// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "alchemy_math.h"

#include <cmath>
#include <float.h>
#if defined(__linux__)
#include "linux_port/win32_fp.h"
#endif

// These private numeric kernels use /O2 /Oi /fp:fast in every configuration.
// The actual MSVC output must inherit the caller's x87 control word: the three
// math instructions, FILD qword, and one FSTP dword to the final destination.
// The CRT math alternatives change precision or select SSE; unoptimized float
// assignments can reload an intermediate float and signal a denormal operand.
#pragma intrinsic(sin, cos, sqrt)

namespace AlchemyImpl
{
    __declspec(noinline) double ComputeAlchemyFpuSine(const double& Angle)
    {
        return std::sin(Angle);
    }

    __declspec(noinline) double ComputeAlchemyFpuCosine(const double& Angle)
    {
        return std::cos(Angle);
    }

    // 06243c80..06243c88: publish the raw zero after FCOS, before a waiting
    // store of its result can deliver a pending x87 exception.
    __declspec(noinline) double ComputeAlchemyFpuCosineAndClear(const double& Angle, float& ZeroOut)
    {
        const double Result = std::cos(Angle);
        volatile unsigned long* const ZeroBits = reinterpret_cast<volatile unsigned long*>(&ZeroOut);
        *ZeroBits = 0;
        return Result;
    }

    __declspec(noinline) double ComputeAlchemyFpuSquareRoot(const double& Value)
    {
        return std::sqrt(Value);
    }

    __declspec(noinline) double ComputeAlchemyFpuWideInteger(const std::int64_t& Value)
    {
        return static_cast<double>(Value);
    }

    __declspec(noinline) void StoreAlchemyFpuFloat(float& Out, const double& Value)
    {
        Out = Value;
    }

    // Retail _ftol converts to int64 with x87 RC_CHOP and restores RC only after
    // successful conversion. A null SSE output leaves MXCSR untouched. Native
    // __ftol2 alone inherits the old RC on its unmasked exception path.
    __declspec(noinline) std::int64_t ConvertAlchemyFpuInteger(const double& Value)
    {
#if defined(__linux__)
        const unsigned int SavedControl = _control87(0, 0);
        _control87(_RC_CHOP, _MCW_RC);
        std::int64_t Converted;
        // Keep the x87 integer-indefinite result and exception flags without
        // an undefined out-of-range C++ cast.
        __asm__ __volatile__("fldl %1; fistpll %0"
                             : "=m"(Converted) : "m"(Value) : "st");
        _control87(SavedControl, _MCW_RC);
        return Converted;
#else
        unsigned int SavedControl;
        unsigned int CurrentControl;
        __control87_2(0, 0, &SavedControl, nullptr);
        __control87_2(_RC_CHOP, _MCW_RC, &CurrentControl, nullptr);
        const std::int64_t Converted = static_cast<std::int64_t>(Value);
        __control87_2(SavedControl, _MCW_RC, &CurrentControl, nullptr);
        return Converted;
#endif
    }
}
