// platform_fp.cpp -- contract tests for the MSVC x86 FP-control adapter
// (linux/include/linux_port/win32_fp.h). All hardware expectations are written
// with glibc's own <fpu_control.h> macros (_FPU_MASK_*, _FPU_*, plus direct
// fnstsw), NOT with the adapter's tables: the adapter's mappings are verified
// against the system header, and a table never checks itself.
//
// Build/run (native host verification; see README.md for the real i686 build):
//   see README.md
#include "linux_port/win32_fp.h"
#include "portable_fp_environment.h"
#include <cfenv>
#include <cstdio>
#include <fpu_control.h>

namespace
{
    int Failures = 0;
    void Check(bool Cond, const char* Msg)
    {
        if (!Cond) { std::fprintf(stderr, "FAIL: %s\n", Msg); ++Failures; }
    }

    // Every fixture saves the control state first and restores it on
    // destruction, so a fixture that fails still leaves the x87 control word
    // as the process started it with.
    struct StateRestorer
    {
        std::fenv_t SavedEnvironment;
        StateRestorer() { Check(std::fegetenv(&SavedEnvironment) == 0, "save floating environment"); }
        ~StateRestorer()
        {
            Check(std::fesetenv(&SavedEnvironment) == 0, "restore control and sticky flags");
        }
    };

    constexpr unsigned int HwRcAll = 0xC00u; // control-word bits 10-11
    constexpr unsigned int HwPcAll = 0x300u; // control-word bits 8-9
    constexpr unsigned int HwIc = 0x1000u;   // control-word bit 12
    constexpr unsigned int HwEmAll = 0x3Fu;  // control-word mask bits 0-5
}

static void QueryFixture()
{
    StateRestorer Save;
    const unsigned int Cw = linux_port_fp::detail::RawCw();
    // glibc default is 0x037f: all six exception masks set (bits 0-5),
    // PC = extended (0x300), RC = nearest. Verify via glibc's own macros.
    Check((Cw & _FPU_MASK_IM) != 0 && (Cw & _FPU_MASK_DM) != 0 &&
          (Cw & _FPU_MASK_ZM) != 0 && (Cw & _FPU_MASK_OM) != 0 &&
          (Cw & _FPU_MASK_UM) != 0 && (Cw & _FPU_MASK_PM) != 0,
          "default: all six x87 exception masks set (bits 0-5)");
    Check((Cw & HwPcAll) == _FPU_EXTENDED, "default PC = _FPU_EXTENDED");
    Check((Cw & HwRcAll) == _FPU_RC_NEAREST, "default RC = _FPU_RC_NEAREST");
    Check((Cw & HwIc) == 0, "default IC (bit 12) clear");
    const unsigned int Q = _control87(0, 0);
    Check((Q & _MCW_EM) == _MCW_EM, "query: all six MSVC _EM_* bits reported set");
    Check((Q & _MCW_RC) == _RC_NEAR, "query: _RC_NEAR");
    Check((Q & _MCW_PC) == _PC_64, "query: extended -> _PC_64");
    Check((Q & _MCW_IC) == 0u, "query: IC projective");
    Check((Q & _MCW_DN) == 0u, "query: no _MCW_DN bits (no x87 hardware)");
}

static void ExceptionMaskFixture()
{
    StateRestorer Save;
    // Pair the MSVC abstract bit with the glibc hardware macro directly.
    struct M { unsigned int Abs; unsigned int Hw; } Map[6] = {
        {_EM_INEXACT,    _FPU_MASK_PM},
        {_EM_UNDERFLOW,  _FPU_MASK_UM},
        {_EM_OVERFLOW,   _FPU_MASK_OM},
        {_EM_ZERODIVIDE, _FPU_MASK_ZM},
        {_EM_DENORMAL,   _FPU_MASK_DM},
        {_EM_INVALID,    _FPU_MASK_IM},
    };
    for (const M& m : Map)
    {
        const unsigned int Before = linux_port_fp::detail::RawCw();
        _control87(m.Abs, m.Abs); // mask this one exception (on)
        unsigned int Cw = linux_port_fp::detail::RawCw();
        Check((Cw & m.Hw) != 0u, "masking _EM_* sets its glibc hardware mask bit");
        Check((Cw & HwEmAll) == ((Before & HwEmAll) | m.Hw),
              "masking sets exactly one mask bit");
        _control87(0u, m.Abs); // unmask exactly this one
        Cw = linux_port_fp::detail::RawCw();
        Check((Cw & m.Hw) == 0u, "unmasking _EM_* clears its glibc hardware bit");
        Check((Cw & HwEmAll) == ((Before & HwEmAll) & ~m.Hw),
              "unmasking clears exactly one mask bit");
        Check((Cw & (HwRcAll | HwPcAll | HwIc)) ==
              (Before & (HwRcAll | HwPcAll | HwIc)),
              "mask write does not disturb RC/PC/IC");
        _control87(m.Abs, m.Abs); // restore
        Check((_control87(0, 0) & _MCW_EM) == _MCW_EM,
              "all six abstract bits report masked again");
    }
    // Full-field _MCW_EM write and per-bit reads agree.
    const unsigned int Before = linux_port_fp::detail::RawCw();
    _control87(0x00000000u, _MCW_EM);
    Check((linux_port_fp::detail::RawCw() & HwEmAll) == 0u,
          "_MCW_EM with 0 clears all six hw mask bits");
    _control87(_MCW_EM, _MCW_EM);
    Check((linux_port_fp::detail::RawCw() & HwEmAll) == HwEmAll,
          "_MCW_EM with _MCW_EM sets all six hw mask bits");
    (void)Before;
}

static void DenormalMaskDifferenceFixture()
{
    StateRestorer Save;
    const unsigned int Before = linux_port_fp::detail::RawCw();
    Check((Before & HwEmAll) == HwEmAll, "fixture starts all-masked");
    // _controlfp(0, _MCW_EM): documented MSVC difference -- it must NOT touch
    // _EM_DENORMAL (hardware _FPU_MASK_DM), only the other five.
    _controlfp(0u, _MCW_EM);
    unsigned int Cw = linux_port_fp::detail::RawCw();
    Check((Cw & _FPU_MASK_IM) == 0 && (Cw & _FPU_MASK_ZM) == 0 &&
          (Cw & _FPU_MASK_OM) == 0 && (Cw & _FPU_MASK_UM) == 0 &&
          (Cw & _FPU_MASK_PM) == 0,
          "_controlfp cleared the other five mask bits");
    Check((Cw & _FPU_MASK_DM) != 0u,
          "_controlfp left _FPU_MASK_DM (denormal-operand) untouched");
    // _control87 can clear it (x86 _MCW_EM includes _EM_DENORMAL for it).
    _control87(0u, _MCW_EM);
    Check((linux_port_fp::detail::RawCw() & _FPU_MASK_DM) == 0u,
          "_control87 clears _FPU_MASK_DM");
}

static void PrecisionFixture()
{
    StateRestorer Save;
    const unsigned int Before = linux_port_fp::detail::RawCw();
    struct M { unsigned int Abs; unsigned int Hw; unsigned int ReaderBits; } Tab[3]
        = {{_PC_24, _FPU_SINGLE, 24u}, {_PC_53, _FPU_DOUBLE, 53u},
           {_PC_64, _FPU_EXTENDED, 64u}};
    for (const M& m : Tab)
    {
        _control87(m.Abs, _MCW_PC);
        const unsigned int Cw = linux_port_fp::detail::RawCw();
        Check((Cw & HwPcAll) == m.Hw, "abstract PC -> glibc hardware PC field");
        Check((Cw & (HwRcAll | HwEmAll | HwIc)) ==
              (Before & (HwRcAll | HwEmAll | HwIc)), "PC write keeps RC/masks/IC");
        Check((_control87(0, 0) & _MCW_PC) == m.Abs, "PC round-trips through query");
        Check(PortableFpEnvironment::Precision() == m.ReaderBits,
              "portable_fp_environment reader sees PC");
    }
    // Reserved hardware PC value 0b01 (0x100): not a documented MSVC constant.
    // Round-trip only -- query passes it through as abstract field 3, and
    // writing that field back restores 0x100; we do not rename it to a real
    // constant. The repo reader classifies it as 53 (not 24/64), which we assert.
    {
        fpu_control_t Cw;
        _FPU_GETCW(Cw);
        const fpu_control_t Reserved = static_cast<fpu_control_t>((Cw & ~HwPcAll) | 0x100u);
        _FPU_SETCW(Reserved);
        Check((_control87(0, 0) & _MCW_PC) == 0x00030000u,
              "reserved hw PC 01 passes through as abstract field 3");
        Check(PortableFpEnvironment::Precision() == 53u,
              "reader keeps reserved value classified not-24-not-64");
        _control87(0x00030000u, _MCW_PC);
        _FPU_GETCW(Cw);
        Check((Cw & HwPcAll) == 0x100u, "abstract field 3 restores reserved hw 01");
    }
}

static void RoundingFixture()
{
    StateRestorer Save;
    const unsigned int Before = linux_port_fp::detail::RawCw();
    struct M { unsigned int Abs; unsigned int Hw; int FeMode; } Tab[4]
        = {{_RC_NEAR, _FPU_RC_NEAREST, FE_TONEAREST},
           {_RC_DOWN, _FPU_RC_DOWN,    FE_DOWNWARD},
           {_RC_UP,   _FPU_RC_UP,      FE_UPWARD},
           {_RC_CHOP, _FPU_RC_ZERO,    FE_TOWARDZERO}};
    for (const M& m : Tab)
    {
        _control87(m.Abs, _MCW_RC);
        const unsigned int Cw = linux_port_fp::detail::RawCw();
        Check((Cw & HwRcAll) == m.Hw, "abstract RC -> glibc hardware RC field");
        Check((Cw & (HwPcAll | HwEmAll | HwIc)) ==
              (Before & (HwPcAll | HwEmAll | HwIc)), "RC write keeps PC/masks/IC");
        Check((_control87(0, 0) & _MCW_RC) == m.Abs, "RC round-trips through query");
        Check(PortableFpEnvironment::Rounding() == m.FeMode,
              "portable_fp_environment reader sees RC");
    }
    // Contract note (not asserted here): std::fegetround() reads the SSE/MXCSR
    // rounding mode on glibc, not the x87 control word -- this adapter is
    // x87-only and does not mirror MXCSR. See README.md.
}

static void InfinityControlFixture()
{
    StateRestorer Save;
    const unsigned int Before = linux_port_fp::detail::RawCw();
    _control87(_IC_AFFINE, _MCW_IC);
    Check((linux_port_fp::detail::RawCw() & HwIc) != 0u,
          "_MCW_IC/_IC_AFFINE sets hardware bit 12");
    _control87(_IC_PROJECTIVE, _MCW_IC);
    Check((linux_port_fp::detail::RawCw() & HwIc) == 0u,
          "_IC_PROJECTIVE clears hardware bit 12");
    Check((linux_port_fp::detail::RawCw() & ~HwIc) == (Before & ~HwIc),
          "IC write keeps every other control-word bit");
}

static void UnmappedNoOpFixture()
{
    StateRestorer Save;
    const unsigned int Before = linux_port_fp::detail::RawCw();
    _control87(_DN_FLUSH, _MCW_DN); // documented x86 no-op: FTZ/DAZ is MXCSR
    Check(linux_port_fp::detail::RawCw() == Before,
          "_MCW_DN: no x87 control-word bit changed (explicit no-op)");
    Check((_control87(0, 0) & _MCW_DN) == 0u,
          "query never invents _MCW_DN state");
}

static void StatusFixture()
{
    StateRestorer Save;
    // x87 long double keeps the operation on the x87 unit (SSE would set MXCSR
    // flags instead); all exceptions stay masked so this cannot trap.
    volatile long double One = 1.0L, Three = 3.0L, Out;
    Out = One / Three; // sets the x87 PE flag (status bit 5)
    (void)Out;
    Check((linux_port_fp::detail::RawStatus() & 0x20u) != 0u,
          "x87 status: PE bit set by inexact 1/3");
    const unsigned int CwBefore = linux_port_fp::detail::RawCw();
    (void)_control87(0, 0);
    Check((linux_port_fp::detail::RawStatus() & 0x20u) != 0u,
          "query (mask==0) does not clear x87 status flags");
    _control87(_RC_NEAR, _MCW_RC);
    Check((linux_port_fp::detail::RawStatus() & 0x20u) != 0u,
          "control-word write does not clear x87 status flags");
    Check(linux_port_fp::detail::RawCw() == CwBefore,
          "RC write (already near) left the control word identical");
    const unsigned int Old = _clear87();
    Check((Old & _SW_INEXACT) != 0u, "_clear87 returns pre-clear status (_SW_INEXACT)");
    Check((linux_port_fp::detail::RawStatus() & 0x20u) == 0u,
          "_clear87 cleared the x87 PE flag");
    Check(linux_port_fp::detail::RawCw() == CwBefore,
          "_clear87 left the control word identical");
    Check((_control87(0, 0) & _MCW_RC) == _RC_NEAR, "control word still readable");
}

static void CallSiteFixture()
{
    StateRestorer Save;
    // main.cpp SetFpuExceptionTrap: _clearfp(); _controlfp(0,0); then
    // enable: _control87(Prev & 0xffffffe3u, 0x8001fu)
    //          -> clears _EM_OVERFLOW/_EM_ZERODIVIDE/_EM_INVALID
    //          -> keeps _EM_INEXACT/_EM_UNDERFLOW/_EM_DENORMAL masked
    // disable: _control87(0x9001fu, 0x8001fu) -> all six masked, PC = _PC_53.
    _clearfp();
    const unsigned int Prev = _controlfp(0, 0);
    Check((linux_port_fp::detail::RawCw() & HwEmAll) == HwEmAll,
          "call-site: trap pattern starts all-masked");
    _control87(Prev & 0xffffffe3u, 0x8001fu);
    unsigned int Cw = linux_port_fp::detail::RawCw();
    Check((Cw & _FPU_MASK_OM) == 0 && (Cw & _FPU_MASK_ZM) == 0 &&
          (Cw & _FPU_MASK_IM) == 0, "enable unmasks OM/ZM/IM (glibc bits)");
    Check((Cw & _FPU_MASK_UM) != 0 && (Cw & _FPU_MASK_PM) != 0 &&
          (Cw & _FPU_MASK_DM) != 0, "enable keeps UM/PM/DM masked (glibc bits)");
    Check((Cw & HwPcAll) == _FPU_EXTENDED && (Cw & HwRcAll) == _FPU_RC_NEAREST,
          "trap-enable path keeps PC/RC defaults");
    _control87(0x9001fu, 0x8001fu);
    Cw = linux_port_fp::detail::RawCw();
    Check((Cw & HwEmAll) == HwEmAll, "disable re-masks all six (glibc bits)");
    // The mask here is _MCW_EM only, so the _PC_53-looking value bit (0x10000)
    // is ignored: precision is unchanged unless _MCW_PC is in the mask.
    Check((Cw & HwPcAll) == _FPU_EXTENDED, "disable path keeps PC (mask excludes _MCW_PC)");
    // engine_init.cpp / client_frame_tick.cpp: raw _control87(0x20000/0x10000,
    // 0x30000) precision restore.
    _control87(0x20000u, 0x30000u);
    Cw = linux_port_fp::detail::RawCw();
    Check((Cw & HwPcAll) == _FPU_SINGLE, "0x20000 mask 0x30000 -> _FPU_SINGLE");
    _control87(0x10000u, 0x30000u);
    Cw = linux_port_fp::detail::RawCw();
    Check((Cw & HwPcAll) == _FPU_DOUBLE, "0x10000 mask 0x30000 -> _FPU_DOUBLE");
    Check((Cw & HwEmAll) == HwEmAll && (Cw & HwRcAll) == _FPU_RC_NEAREST,
          "precision restore leaves masks/RC intact");
}

int main()
{
    QueryFixture();
    ExceptionMaskFixture();
    DenormalMaskDifferenceFixture();
    PrecisionFixture();
    RoundingFixture();
    InfinityControlFixture();
    {
        StateRestorer Save;
        _control87(_RC_UP, _MCW_RC);
        _control87(_RC_DOWN, _RC_DOWN); // set only abstract RC bit 8, preserve bit 9
        Check((linux_port_fp::detail::RawCw() & HwRcAll) == _FPU_RC_ZERO,
              "partial abstract RC mask preserves unselected bit");
        _control87(_PC_24, _MCW_PC);
        _control87(_PC_53, _PC_53); // preserve abstract bit 17 -> reserved field value 3
        Check((linux_port_fp::detail::RawCw() & HwPcAll) == 0x100u,
              "partial PC mask merges before nonlinear hardware translation");
        _control87(0, _PC_24); // clear abstract bit 17 only -> PC_53
        Check((linux_port_fp::detail::RawCw() & HwPcAll) == _FPU_DOUBLE,
              "partial PC clear preserves abstract bit 16");
    }
    UnmappedNoOpFixture();
    StatusFixture();
    CallSiteFixture();
    if (Failures)
    {
        std::fprintf(stderr, "%d failure(s)\n", Failures);
        return 1;
    }
    std::puts("platform_fp: x87 control-word adapter contract passed");
    return 0;
}
