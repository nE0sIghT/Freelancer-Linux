#pragma once
// win32_fp.h -- MSVC <float.h> floating-point control adapter for the Linux i686
// build: a real x87 control-word implementation of the intrinsics the port calls
// (_control87, _controlfp; plus _clear87/_clearfp for completeness), using glibc
// <fpu_control.h> (fnstcw/fldcw) instead of the no-op stubs in win32_compat.h.
//
// Scope: Linux/glibc x86 only. The i686 client is the target; the same x87
// control-word semantics are present on x86-64 (glibc's own note: "this file
// sets on x86-64 only the x87 FPU, it does not touch the SSE unit"). Not for
// Windows/MSVC (use <float.h> there) and not for non-x86 Linux.
//
// Sources:
//  * MSVC reference "Set and get the floating-point control state" (control87 /
//    _controlfp / _control87_2) and "clear87 / clearfp",
//    https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/control87-controlfp-control87-2
//    https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/clear87-clearfp
//    -- "the mask value is used to select the bits to change"; "if mask == 0,
//    get the current control state"; mask/value fields are the <float.h> _MCW_*
//    constants; on x86 "_MCW_EM ... includes the _EM_DENORMAL bit for
//    _control87 but _controlfp never sets/clears _EM_DENORMAL".
//  * glibc <fpu_control.h> (system header, read verbatim in the build
//    environment): x87 control-word layout
//      bit 0  _FPU_MASK_IM 0x01   invalid-operation mask
//      bit 1  _FPU_MASK_DM 0x02   denormal-operand mask
//      bit 2  _FPU_MASK_ZM 0x04   zero-divide mask
//      bit 3  _FPU_MASK_OM 0x08   overflow mask
//      bit 4  _FPU_MASK_UM 0x10   underflow mask
//      bit 5  _FPU_MASK_PM 0x20   precision(inexact) mask
//      bits 8-9  _FPU_SINGLE 0x0 / _FPU_DOUBLE 0x200 / _FPU_EXTENDED 0x300
//      bits 10-11 _FPU_RC_NEAREST 0x0 / _FPU_RC_DOWN 0x400 / _FPU_RC_UP 0x800
//                   / _FPU_RC_ZERO 0xC00
//      bit 12    IC (infinity control)   ; 0x037f = hardware/glibc default
//  * Intel x87 control-word semantics and the MSVC <float.h> x86 constant block
//    (_MCW_EM 0x8001f, _EM_DENORMAL 0x80000, _MCW_RC 0x300 with _RC_NEAR 0
//    /_RC_DOWN 0x100/_RC_UP 0x200/_RC_CHOP 0x300, _MCW_PC 0x30000 with _PC_64
//    0/_PC_53 0x10000/_PC_24 0x20000, _MCW_IC 0x40000, _MCW_DN 0x03000000 --
//    cross-checked against copies of MSVC float.h via MinGW headers and
//    ReactOS/Wine float.h).
//
// Implementation choices / unsupported semantics (see README.md):
//   * mask == 0 => query (returns the control state, MSVC-abstract layout).
//   * Only fields covered by the mask are changed; all other x87 control-word
//     bits are preserved (MSVC's documented (value & mask) | (current & ~mask)).
//   * _control87/_controlfp never touch x87 exception *status* bits (no FXAM
//     side effects, no FNCLEX on the set path).
//   * _controlfp: same as _control87 but must not modify _EM_DENORMAL
//     (0x80000) -- the documented difference; _MCW_EM includes it.
//   * _MCW_DN (denormal/FTZ control, 0x03000000) has no x87 control-word
//     hardware bit (it belongs to the SSE/MXCSR DAZ/FTZ unit). No site in the
//    ported tree uses it; calls with _MCW_DN are an explicit no-op, not a fake
//     success. MXCSR is NOT mirrored (x87-only contract).
//   * __control87_2 (x87 vs SSE mirror reporting) is not provided: no site
//     calls it; it would fabricate SSE state we do not maintain.
//   * The MSVC _SW_* status layout returned by _clear87/_clearfp maps to the
//     x87 status word's bits 0-5 (IE DE ZE OE UE PE); _SW_UNEMULATED, _SW_SQRTNEG,
//     _SW_STACKOVERFLOW, _SW_STACKUNDERFLOW are MSVC-exception-handler-detected,
//     have no x87 status bit, and read 0 (never produced).
//   * Reserved hardware PC field value 0b01 (bits 8-9 = 0x100, undefined per the
//     x87 layout) is passed through as _MCW_PC field value 3 (0x30000) in the
//     abstract layout: round-trip only; it is not a documented MSVC constant and
//     is not renamed to a real one (portable_fp_environment.h classifies it as
//     "not 24/64" => 53, matching the reader).
//   * Exception masks are bits 0-5 in the control word; the adapter reads/writes
//     them through the glibc _FPU_MASK_* constants, and the return/query values
//     are the MSVC-abstract _EM_* bits.
//   * On Windows this header must not be used (real MSVC float.h intrinsics
//     apply); on non-x86 Linux it is unimplemented.
//
// Integration note (the coordinator performs the edit; this file does not): in
// linux/include/linux_port/win32_compat.h, replace the two fakes
//   line ~1028-1030: #ifndef _control87 / inline unsigned int _control87(unsigned int, unsigned int) { return 0; } / #endif
//   line ~1121:      inline unsigned int _controlfp(unsigned int, unsigned int) { return 0; }
// (and the no-op `inline void _clearfp() {}` at ~1120 if kept) with
//   #include "linux_port/win32_fp.h"
// guarded by the same host-OS conditional already used there (#if !defined(_WIN32));
// drop the fake #ifndef _control87 block so the real inline definitions win.

#if defined(_WIN32)
#error "win32_fp.h implements the Linux x87 adapter for the MSVC FP-control intrinsics; on Windows use <float.h>."
#endif
#if !defined(__x86_64__) && !defined(__i386__)
#error "win32_fp.h is only implemented for x86 (i686 target; x86-64 host permitted for tests); non-x86 Linux is not supported."
#endif

#include <fpu_control.h>

// --- MSVC <float.h> constants (the subset crossing into the port) -----------
// Values per MSVC's documented x86 float.h block.
#ifndef _MCW_EM
#define _MCW_EM      0x0008001Fu // exception-mask field
#define _EM_INVALID    0x00000010u
#define _EM_DENORMAL   0x00080000u
#define _EM_ZERODIVIDE 0x00000008u
#define _EM_OVERFLOW   0x00000004u
#define _EM_UNDERFLOW  0x00000002u
#define _EM_INEXACT    0x00000001u
#define _MCW_RC      0x00000300u // rounding control field
#define _RC_NEAR       0x00000000u
#define _RC_DOWN       0x00000100u // round down, toward -inf
#define _RC_UP         0x00000200u // round up, toward +inf
#define _RC_CHOP       0x00000300u // chop, toward zero
#define _MCW_PC      0x00030000u // x87 precision control field
#define _PC_24         0x00020000u
#define _PC_53         0x00010000u
#define _PC_64         0x00000000u
#define _MCW_IC      0x00040000u // infinity control field
#define _IC_AFFINE     0x00040000u
#define _IC_PROJECTIVE 0x00000000u
#define _MCW_DN      0x03000000u // denormal control: no x87 hardware bit; no-op
#define _DN_SAVE       0x00000000u
#define _DN_FLUSH      0x01000000u
#endif
#ifndef _SW_INEXACT
#define _SW_INEXACT    0x00000001u // status bits returned by _clear87/_clearfp
#define _SW_UNDERFLOW  0x00000002u
#define _SW_OVERFLOW   0x00000004u
#define _SW_ZERODIVIDE 0x00000008u
#define _SW_INVALID    0x00000010u
#define _SW_DENORMAL   0x00080000u
#endif

namespace linux_port_fp
{
namespace detail
{
    // glibc header sanity (independent constants, compile-time check):
    static_assert(_FPU_MASK_IM == 0x01 && _FPU_MASK_DM == 0x02 &&
                  _FPU_MASK_ZM == 0x04 && _FPU_MASK_OM == 0x08 &&
                  _FPU_MASK_UM == 0x10 && _FPU_MASK_PM == 0x20,
                  "glibc fpu_control.h exception-mask layout");
    static_assert(_FPU_EXTENDED == 0x300 && _FPU_DOUBLE == 0x200 &&
                  _FPU_SINGLE == 0x0,
                  "glibc fpu_control.h precision-control layout");
    static_assert(_FPU_RC_NEAREST == 0x0 && _FPU_RC_DOWN == 0x400 &&
                  _FPU_RC_UP == 0x800 && _FPU_RC_ZERO == 0xC00,
                  "glibc fpu_control.h rounding-control layout");
    // x87 IC (infinity control) is control-word bit 12 (0x1000); glibc lists
    // the bit in its layout comment, no macro -- the adapter names it once.
    inline constexpr unsigned int HwRcAll = 0xC00u;   // bits 10-11
    inline constexpr unsigned int HwPcAll = 0x300u;   // bits 8-9
    inline constexpr unsigned int HwIc   = 0x1000u;   // bit 12
    inline constexpr unsigned int HwEmAll = 0x3Fu;    // bits 0-5 (all masks)

    // MSVC abstract bit <-> x87 hardware mask bit (bits 0-5, glibc layout).
    struct Em_Bit_Map { unsigned int Abs; unsigned int Hw; };
    inline constexpr Em_Bit_Map EmMap[6] = {
        {_EM_INEXACT,    _FPU_MASK_PM}, // 0x1   <-> 0x20 (bit 5)
        {_EM_UNDERFLOW,  _FPU_MASK_UM}, // 0x2   <-> 0x10 (bit 4)
        {_EM_OVERFLOW,   _FPU_MASK_OM}, // 0x4   <-> 0x08 (bit 3)
        {_EM_ZERODIVIDE, _FPU_MASK_ZM}, // 0x8   <-> 0x04 (bit 2)
        {_EM_DENORMAL,   _FPU_MASK_DM}, // 0x80000 <-> 0x02 (bit 1)
        {_EM_INVALID,    _FPU_MASK_IM}, // 0x10  <-> 0x01 (bit 0)
    };

    inline unsigned int HwCwGet()
    {
        fpu_control_t cw = 0;
        _FPU_GETCW(cw);
        return static_cast<unsigned int>(cw);
    }
    inline void HwCwSet(unsigned int HwCw)
    {
        const fpu_control_t v = static_cast<fpu_control_t>(HwCw & 0xffffu);
        _FPU_SETCW(v);
    }

    // Hardware field values <-> MSVC abstract field values.
    // RC: MSVC (_MCW_RC >> 8 = 0..3: NEAR/DOWN/UP/CHOP) is exactly the x87
    // bits 10-11 value (00 NEAR, 01 DOWN(-inf), 10 UP(+inf), 11 toward zero).
    // PC: MSVC field value 0=_PC_64, 1=_PC_53, 2=_PC_24 <-> x87 PC value
    // 11 extended(0x300), 10 double(0x200), 00 single(0x0); x87 value 01 (0x100)
    // is reserved/undefined -> MSVC field 3 passthrough (see notes).
    inline unsigned int AbsRcToHw(unsigned int AbsField) // (New & _MCW_RC) >> 8
    { return AbsField; }
    inline unsigned int AbsPcToHw(unsigned int AbsField) // (New & _MCW_PC) >> 16
    {
        static constexpr unsigned int Tab[4] = {0x3u /*EXTENDED*/, 0x2u /*DOUBLE*/,
                                                0x0u /*SINGLE*/, 0x1u /*reserved*/};
        return Tab[AbsField & 3u];
    }
    inline unsigned int HwRcToAbs(unsigned int HwField) { return HwField; }
    inline unsigned int HwPcToAbs(unsigned int HwField)
    {
        static constexpr unsigned int Tab[4] = {0x2u /*SINGLE->24*/, 0x3u /*reserved*/,
                                                0x1u /*DOUBLE->53*/, 0x0u /*EXT->64*/};
        return Tab[HwField & 3u];
    }

    // Abstract MSVC control word -> hardware control word (read-modify-write
    // happens at the caller; this builds (hw-new, hw-mask) from (new, mask)).
    // Mask bits with no x87 hardware state (_MCW_DN, reserved holes) are
    // dropped: an explicit no-op, never a silent "success" over an unrelated
    // field.
    inline void AbsToHw(unsigned int New, unsigned int Mask, unsigned int& HwNew,
                        unsigned int& HwMask)
    {
        HwNew = 0; HwMask = 0;
        if (Mask & _MCW_RC)
        {
            HwMask |= HwRcAll;
            HwNew |= AbsRcToHw((New & _MCW_RC) >> 8u) << 10u;
        }
        if (Mask & _MCW_PC)
        {
            HwMask |= HwPcAll;
            HwNew |= AbsPcToHw((New & _MCW_PC) >> 16u) << 8u;
        }
        if (Mask & _MCW_IC)
        {
            HwMask |= HwIc;
            HwNew |= (New & _MCW_IC) ? HwIc : 0u;
        }
        for (const Em_Bit_Map& M : EmMap)
        {
            if (Mask & M.Abs)
            {
                HwMask |= M.Hw;
                if (New & M.Abs) HwNew |= M.Hw;
            }
        }
    }

    // Hardware control word -> MSVC-abstract control word (query view). Reserved
    // PC field 01 maps to abstract field 3 (round-trip passthrough).
    inline unsigned int HwToAbs(unsigned int HwCw)
    {
        unsigned int Abs = 0;
        Abs |= HwRcToAbs((HwCw >> 10u) & 3u) << 8u;
        Abs |= HwPcToAbs((HwCw >> 8u) & 3u) << 16u;
        if (HwCw & HwIc) Abs |= _MCW_IC;
        for (const Em_Bit_Map& M : EmMap)
            if (HwCw & M.Hw) Abs |= M.Abs;
        return Abs;
    }

    // x87 status word (fnstsw) bits 0-5 = IE DE ZE OE UE PE; MSVC _SW_* layout.
    inline unsigned int HwStatusGet()
    {
        unsigned short sw = 0;
        // FNSTSW's register form is AX-only; "=a" pins the output to eax and
        // records the register as written.
        __asm__ __volatile__("fnstsw" : "=a"(sw));
        return sw;
    }
    inline void HwClearExceptionStatus()
    {
        // FNCLEX clears x87 exception status bits (documented _clearfp); it is
        // only used on the _clear87/_clearfp path.
        __asm__ __volatile__("fnclex");
    }
    inline unsigned int HwStatusToMs(unsigned int HwStatus)
    {
        unsigned int Abs = 0;
        if (HwStatus & 0x01u) Abs |= _SW_INVALID;    // IE
        if (HwStatus & 0x02u) Abs |= _SW_DENORMAL;   // DE
        if (HwStatus & 0x04u) Abs |= _SW_ZERODIVIDE; // ZE
        if (HwStatus & 0x08u) Abs |= _SW_OVERFLOW;   // OE
        if (HwStatus & 0x10u) Abs |= _SW_UNDERFLOW;  // UE
        if (HwStatus & 0x20u) Abs |= _SW_INEXACT;    // PE
        return Abs;
    }
} // namespace detail

// --- the MSVC entry points (global scope, drop-in for win32_compat.h) --------
inline unsigned int _control87(unsigned int New, unsigned int Mask)
{
    if (Mask == 0u) // documented: mask == 0 gets the control state
        return detail::HwToAbs(detail::HwCwGet());
    const unsigned int Cur = detail::HwCwGet();
    unsigned int HwNew = 0, HwMask = 0;
    // The abstract PC encoding is not a linear mapping of the hardware bits.
    // Merge partial abstract masks first, then translate the complete field.
    const unsigned int Merged = (detail::HwToAbs(Cur) & ~Mask) | (New & Mask);
    detail::AbsToHw(Merged, Mask, HwNew, HwMask);
    detail::HwCwSet((Cur & ~HwMask) | (HwNew & HwMask)); // MSVC's documented rule
    return detail::HwToAbs(detail::HwCwGet());          // fresh read-back
}

// _controlfp: same as _control87 except that it never modifies the DENORMAL
// OPERAND exception mask (documented difference; _MCW_EM includes _EM_DENORMAL
// 0x80000 for _control87 on x86, but _controlfp must not touch it).
inline unsigned int _controlfp(unsigned int New, unsigned int Mask)
{
    if (Mask == 0u)
        return detail::HwToAbs(detail::HwCwGet());
    Mask &= ~_EM_DENORMAL; // never touch the denormal-operand mask bit
    return _control87(New, Mask);
}

// _clear87/_clearfp: return the status word before clearing (documented), in
// the MSVC _SW_* layout; clears the x87 exception status bits.
inline unsigned int _clear87()
{
    const unsigned int S = detail::HwStatusGet();
    detail::HwClearExceptionStatus();
    return detail::HwStatusToMs(S);
}
inline unsigned int _clearfp() { return _clear87(); }

namespace detail
{
    // Exposed for tests only: the raw x87 words, to verify the translation
    // against the glibc header's own constants.
    inline unsigned int RawCw() { return HwCwGet(); }
    inline unsigned int RawStatus() { return HwStatusGet(); }
}
} // namespace linux_port_fp

// The ported sites call these at global (unqualified) scope, matching the
// win32_compat.h stubs they replace.
using linux_port_fp::_control87;
using linux_port_fp::_controlfp;
using linux_port_fp::_clear87;
using linux_port_fp::_clearfp;
