// platform_crt.cpp -- behavior tests for linux/include/linux_port/msvcrt_numbers.h
// (MSVC CRT number/sign intrinsics for the Linux i686 port).
//
// Expectations are anchored on PRIMARY Microsoft documentation (not on this
// header's own tables):
//  * _itoa sample output pins _itoa(-1, buffer, r), r = 2..10 (radix != 10 =>
//    unsigned 32-bit bit pattern, no sign), https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/itoa-itow
//  * _itoa_s error table: "radix < 2 or radix > 36" => EINVAL, buffer NULL =>
//    EINVAL.
//  * copysign: "combines the magnitude of x and the sign of y".
// Cross-checks (libc printf %u/%x, std::copysign, POSIX strdup + free) are
// independent implementations of the adapter.
//
// Run through the platform-crt CTest target in the native i686 presets.
#include "linux_port/msvcrt_numbers.h"
#include "linux_port/msvcrt_memory.h"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

static int Failures = 0;
static void Check(bool C, const char* Msg)
{
    if (!C) { std::fprintf(stderr, "FAIL: %s\n", Msg); ++Failures; }
}
static void ExpectStr(const char* Got, const char* Want, const char* Label)
{
    const bool Ok = Got != nullptr && Want != nullptr && std::strcmp(Got, Want) == 0;
    Check(Ok, Label);
}

// ---------------------------------------------------------------- conversions
static void DocSampleFixture()
{
    // Verbatim from the _itoa doc sample output (primary docs).
    struct Case { int value; int radix; const char* want; } Docs[] = {
        {-1, 2, "11111111111111111111111111111111"},
        {-1, 3, "102002022201221111210"},
        {-1, 4, "3333333333333333"},
        {-1, 5, "32244002423140"},
        {-1, 6, "1550104015503"},
        {-1, 7, "211301422353"},
        {-1, 8, "37777777777"},
        {-1, 9, "12068657453"},
        {-1, 10, "-1"},
    };
    char buf[40];
    for (const Case& c : Docs)
    {
        errno = 0;
        char* r = _itoa(c.value, buf, c.radix);
        ExpectStr(r, c.want, "doc sample string");
        Check(errno == 0, "valid radix leaves errno alone");
    }
}

static void ExtremeFixture()
{
    char buf[40];
    // INT_MIN: sign only at radix 10; magnitude by unsigned wrap.
    ExpectStr(_itoa(-2147483648, buf, 10), "-2147483648", "int min base 10");
    ExpectStr(_itoa(-2147483648, buf, 2),
              "10000000000000000000000000000000", "int min base 2 pattern");
    ExpectStr(_itoa(-2147483648, buf, 36), "zik0zk", "int min base 36");
    ExpectStr(_itoa(2147483647, buf, 10), "2147483647", "int max base 10");
    ExpectStr(_itoa(0, buf, 10), "0", "zero base 10");
    ExpectStr(_itoa(0, buf, 36), "0", "zero base 36");
    // 0x063ee640: the id value style at the cloot/ivp sites, radix 24 (0x18).
    ExpectStr(_itoa(0x063ee640, buf, 24), "d3jn58", "id style base 24");
}

static void Base24CapacityFixture()
{
    // common_cloot.cpp:125 uses char Name[8] with radix 24. Worst case of a
    // 32-bit pattern must fit (7 digits + NUL), otherwise the ported site is
    // broken regardless of this header.
    char name[8];
    char* r = _itoa((int)0xFFFFFFFFu, name, 24); // (int)0xFFFFFFFF == -1
    Check(r != nullptr && std::strlen(name) == 7, "base-24 uint32 fits char[8]");
    ExpectStr(name, "mb994af", "max uint32 base 24");
    Check(name[7] == '\0', "NUL at index 7; no byte written past char[8]");
}

static void UlongFixture()
{
    char buf[40];
    errno = 0;
    ExpectStr(_ultoa(0x00000000UL, buf, 10), "0", "zero");
    ExpectStr(_ultoa(0x00000001UL, buf, 10), "1", "one");
    ExpectStr(_ultoa(0xFFFFFFFFUL, buf, 10), "4294967295", "max uint32 dec");
    ExpectStr(_ultoa(0xFFFFFFFFUL, buf, 2),
              "11111111111111111111111111111111", "max uint32 bin");
    ExpectStr(_ultoa(0xFFFFFFFFUL, buf, 16), "ffffffff", "max uint32 hex lower");
    ExpectStr(_ultoa(0xFFFFFFFFUL, buf, 24), "mb994af", "max uint32 base 24");
    // Independent libc cross-checks of the same uint32 (printf is another
    // implementation; %u/%x use unsigned int == the 32-bit word).
    char ref[40];
    std::snprintf(ref, sizeof ref, "%u", (unsigned)0xFFFFFFFFu);
    ExpectStr(_ultoa(0xFFFFFFFFUL, buf, 10), ref, "ultoa dec == libc %u");
    std::snprintf(ref, sizeof ref, "%x", 0xFFFFFFFFu);
    ExpectStr(_ultoa(0xFFFFFFFFUL, buf, 16), ref, "ultoa hex == libc %x");
    // Win32 `unsigned long` is a 32-bit word: the header masks the value to
    // 32 bits, so an LP64 verification host cannot widen it; on the i686
    // target the parameter is already 32-bit and the same literal wraps at the
    // call site, so the expectation is identical on both ABIs.
    ExpectStr(_ultoa(0x100000000UL, buf, 10), "0", "32-bit word semantics");
    ExpectStr(_ultoa(0x100000001UL, buf, 16), "1", "low 32 bits kept");
    static_assert(sizeof(unsigned long) == 4 || sizeof(unsigned long) == 8,
                  "ILP32 i686 target / LP64 verification host");
}

static void InvalidRadixFixture()
{
    char buf[40];
    std::memset(buf, 0x7e, sizeof buf);
    const int Bad[] = {1, 0, -5, 37, 100};
    for (int r : Bad)
    {
        errno = 0;
        char* out = _itoa(42, buf, r);
        Check(out == nullptr, "invalid radix _itoa => nullptr");
        Check(errno == EINVAL, "invalid radix sets errno=EINVAL");
        bool Untouched = true;
        for (unsigned i = 0; i < sizeof buf; ++i)
            if (static_cast<unsigned char>(buf[i]) != 0x7e) Untouched = false;
        Check(Untouched, "invalid radix leaves buffer untouched");
        (void)out;
    }
    for (int r : Bad)
    {
        errno = 0;
        char* out = _ultoa(42UL, buf, r);
        Check(out == nullptr, "invalid radix _ultoa => nullptr");
        Check(errno == EINVAL, "invalid radix sets errno=EINVAL (_ultoa)");
        bool Untouched = true;
        for (unsigned i = 0; i < sizeof buf; ++i)
            if (static_cast<unsigned char>(buf[i]) != 0x7e) Untouched = false;
        Check(Untouched, "invalid radix leaves buffer untouched (_ultoa)");
        (void)out;
    }
    Check(_itoa(42, nullptr, 10) == nullptr, "null buffer _itoa => nullptr");
    Check(errno == EINVAL, "null buffer sets EINVAL");
    Check(_ultoa(42UL, nullptr, 16) == nullptr, "null buffer _ultoa => nullptr");
    Check(errno == EINVAL, "null buffer sets EINVAL (_ultoa)");
    // Success leaves errno alone (MSVC "no error return").
    errno = 7;
    char b[16];
    char* ok = _itoa(7, b, 10);
    Check(ok != nullptr && std::strcmp(b, "7") == 0, "success writes result");
    Check(errno == 7, "success leaves errno alone");
}

// -------------------------------------------------------------------- strdup
static void StrdupFixture()
{
    // ivp_active_value.cpp: ctor _strdup(NameIn); dtor free(Name). The
    // ASan/UBSan run (see README) would flag any mismatched allocation/free
    // pair here.
    const char* s = "active-name-0xdeadbeef";
    char* c = _strdup(s);
    Check(c != nullptr, "_strdup allocates");
    Check(std::strcmp(c, s) == 0, "_strdup copies contents exactly");
    std::free(c);
    Check(_strdup(nullptr) == nullptr, "_strdup(null) => null");
    char* e = _strdup("");
    Check(e != nullptr && *e == '\0', "_strdup(\"\") => allocated terminator");
    std::free(e);
}

// ----------------------------------------------------------------- copysign
static bool SignBitOf(double d) { return std::signbit(d) != 0; }

static void CopysignFixture()
{
    Check(_copysign(1.0, -1.0) == -1.0 && SignBitOf(_copysign(1.0, -1.0)),
          "magnitude + negative sign");
    Check(_copysign(-3.25, 7.5) == 3.25 && !SignBitOf(_copysign(-3.25, 7.5)),
          "negative magnitude, positive sign => positive");
    // Signed zero (pathfind sites: Src[axis] can be -0.0f).
    Check(_copysign(2.5, -0.0) == -2.5 && SignBitOf(_copysign(2.5, -0.0)),
          "sign of negative zero is negative");
    Check(_copysign(2.5, 0.0) == 2.5 && !SignBitOf(_copysign(2.5, 0.0)),
          "sign of positive zero is positive");
    Check(_copysign(-7.0, -0.0) == -7.0, "negative magnitude kept");
    // NaN: copysign selects/copies the sign bit even for NaN operands.
    const double PosNan = std::copysign(std::nan("1"), +1.0);
    const double NegNan = std::copysign(std::nan("1"), -1.0);
    Check(std::isnan(_copysign(PosNan, -1.0)) && SignBitOf(_copysign(PosNan, -1.0)),
          "NaN magnitude, negative sign");
    Check(std::isnan(_copysign(NegNan, 1.0)) && !SignBitOf(_copysign(NegNan, 1.0)),
          "NaN magnitude, positive sign");
    Check(_copysign(4.0, NegNan) == -4.0 && SignBitOf(_copysign(4.0, NegNan)),
          "sign taken from negative NaN");
    Check(_copysign(-4.0, PosNan) == 4.0 && !SignBitOf(_copysign(-4.0, PosNan)),
          "sign taken from positive NaN");
    // Infinities.
    const double Inf = std::numeric_limits<double>::infinity();
    Check(_copysign(Inf, -2.0) == -Inf, "inf magnitude, negative sign");
    Check(_copysign(-Inf, 2.0) == Inf, "negative inf magnitude -> +inf");
    // Site pattern from common_pathfind.cpp: float args promote to double,
    // result cast back to float.
    const float HalfExtent = 0.5f, In = -1.0f;
    const float Site = static_cast<float>(_copysign(HalfExtent, In));
    Check(Site == -0.5f, "site expression reproduces -halfextent under -src");
}

int main()
{
    DocSampleFixture();
    ExtremeFixture();
    Base24CapacityFixture();
    UlongFixture();
    InvalidRadixFixture();
    StrdupFixture();
    CopysignFixture();
    Check(_memicmp("F01bP", "f01Bp", 5) == 0, "script names compare ignoring case");
    Check(_memicmp("a\0B", "A\0b", 3) == 0, "memory comparison includes embedded NUL");
    Check(_memicmp("a\0B", "A\0c", 3) < 0, "comparison continues beyond embedded NUL");
    Check(_memicmp("ab", "ac", 1) == 0, "comparison honors the byte count");
    const unsigned char highA[] = {0x80, 'A'}, highB[] = {0xff, 'a'};
    Check(_memicmp(highA, highB, 2) < 0, "high bytes compare unsigned without ctype UB");
    errno = 0;
    Check(_memicmp(nullptr, "a", 1) == _NLSCMPERROR && errno == EINVAL,
          "invalid memory comparison fails with the documented errno");
    if (Failures) { std::fprintf(stderr, "%d failure(s)\n", Failures); return 1; }
    std::puts("platform_crt: number/sign intrinsic contract passed");
    return 0;
}
