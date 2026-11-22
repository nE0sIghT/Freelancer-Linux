#include "include/portable_color_quantization.h"
#include "include/portable_double_load.h"
#include "include/portable_float_load.h"
#include "include/portable_fp_environment.h"
#include "include/portable_integer_conversion.h"
#include "include/portable_rpc_item_fields.h"
#include "include/portable_rpc_quantization.h"
#include "include/portable_rpc_server_quantization.h"
#include "include/portable_rpc_update_fields.h"
#include "include/portable_vector_load.h"
#include "Thorn/CompactLightMath.h"
#include "Thorn/CurvePolynomialMath.h"
#include "Thorn/ExtendedFloatStorage.h"
#include "Thorn/ExtendedProgressCodec.h"
#include "Thorn/HermiteRecord.h"
#include "Thorn/LuaPropertyMath.h"
#include "Thorn/LuaTableProbe.h"
#include "Thorn/ParamCurveMath.h"
#include "Thorn/PortableSceneMath.h"
#include "Thorn/PortableSplineMath.h"
#include "Thorn/SceneGeometryMath.h"
#include "Thorn/SceneIntegerMath.h"
#include "Thorn/SceneInterpolationMath.h"
#include "Thorn/SplineQuaternionMath.h"
#include "Thorn/SplineSamplingMath.h"
#include "x86math/ScalarMath.h"
#include "x86math/TransformMath.h"
#include "x86math/QuaternionMath.h"
#include <array>
#include <cstdio>
#include <limits>

namespace
{
    int failures = 0;
    void Check(bool condition, const char* message)
    {
        if (!condition) { std::fprintf(stderr, "%s\n", message); ++failures; }
    }
    struct Vector { float X, Y, Z; };
    struct Matrix { float D[3][3]; };
    struct Quaternion { float W, X, Y, Z; };
    struct Knot { float T, Value, MIn, MOut; };

    void IntegerAndPacketFixtures()
    {
        const double values[] = {0, -0.0, 1.99, -1.99, 2147483648.0, -9223372036854775808.0};
        const std::uint64_t expected[] = {0, 0, 1, UINT64_MAX, UINT64_C(2147483648), UINT64_C(0x8000000000000000)};
        for (unsigned i = 0; i != 6; ++i)
            Check(PortableIntegerConversion::ToInt64Bits(values + i) == expected[i], "integer truncation boundary");
        for (double invalid : {std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::quiet_NaN(), 9223372036854775808.0})
        {
            std::feclearexcept(FE_ALL_EXCEPT);
            Check(PortableIntegerConversion::ToInt64Bits(&invalid) == UINT64_C(0x8000000000000000), "invalid integer result");
            Check((std::fetestexcept(FE_INVALID) & FE_INVALID) != 0, "invalid integer exception");
        }
        const float half = 0.5f, minusHalf = -0.5f, small = 63.0f, medium = 64.0f, large = 8192.0f;
        Check(PortableRpcQuantization::QuantizeByte(&half, 255) == 127, "RPC half quantization");
        Check(PortableRpcQuantization::QuantizeByte(&minusHalf, 127) == UINT64_C(0xffffffffffffffc1), "RPC negative quantization");
        Check(PortableRpcQuantization::PickFireTier(&small, true) == 1, "small fire tier");
        Check(PortableRpcQuantization::PickFireTier(&medium, true) == 2, "medium fire tier boundary");
        Check(PortableRpcQuantization::PickFireTier(&large, true) == 0, "large fire tier boundary");
        Check(ThornParamMath::ClassifyTime(0) == 0 && ThornParamMath::ClassifyTime(1) == 1 &&
              ThornParamMath::ClassifyTime(-1) == -1, "curve endpoint classification");
    }

    void StorageAndInterpolationFixtures()
    {
        const std::array<unsigned char, 10> one80{0, 0, 0, 0, 0, 0, 0, 0x80, 0xff, 0x3f};
        std::array<unsigned char, 10> bytes{};
        ThornExtendedProgress::StoreDouble(bytes.data(), 1.0);
        Check(bytes == one80, "canonical binary80 bytes for one");
        for (double value : {0.0, -0.0, 1.0, -1.5, std::numeric_limits<double>::denorm_min(),
                             std::numeric_limits<double>::max()})
        {
            ThornExtendedProgress::StoreDouble(bytes.data(), value);
            const double loaded = ThornExtendedProgress::LoadDouble(bytes.data());
            Check(std::memcmp(&value, &loaded, sizeof(value)) == 0, "binary80 round trip");
        }
        const float source = -0.0f;
        std::array<unsigned char, 6> unaligned{};
        PortableFloatLoad::Copy(unaligned.data() + 1, &source);
        Check(std::memcmp(unaligned.data() + 1, &source, 4) == 0, "unaligned signed zero copy");
        const Knot knots[] = {{0, 2, 0, 0}, {1, 6, 0, 0}};
        const float middle = 0.5f;
        Check(ThornCurvePolynomial::EvaluateHermite(knots, 2, &middle) == 4, "Hermite midpoint fixture");
        Check(ThornCurvePolynomial::EvaluateHermite(knots, 2, &knots[0].T) == 2, "Hermite start fixture");
        const float nan = std::numeric_limits<float>::quiet_NaN();
        std::feclearexcept(FE_ALL_EXCEPT);
        Check(!ThornPortableComparison::StrictLess(&nan, &middle), "unordered comparison result");
        Check((std::fetestexcept(FE_INVALID) & FE_INVALID) != 0, "unordered comparison exception");
    }

    void GeometryFixtures()
    {
        const Matrix rotation{{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}};
        Vector vector{2, 3, 4};
        X86MatrixMath::TransformVector(vector, rotation, vector);
        Check(vector.X == -3 && vector.Y == 2 && vector.Z == 4, "in-place quarter-turn transform");
        Quaternion identity{1, 0, 0, 0}, negativeIdentity{-1, 0, 0, 0}, result{};
        const float half = 0.5f;
        X86QuaternionMath::Nlerp(result, identity, negativeIdentity, &half);
        Check(result.W == 1 && result.X == 0 && result.Y == 0 && result.Z == 0, "quaternion hemisphere selection");
        Check(X86ScalarMath::Sqrt(4) == 2 && X86ScalarMath::InvSqrt(4) == 0.5f, "scalar square-root fixtures");
    }

    void EnvironmentFixtures()
    {
        std::fenv_t original;
        std::fegetenv(&original);
        for (int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO})
        {
            Check(std::fesetround(mode) == 0, "set rounding mode");
            Check(PortableFpEnvironment::Rounding() == mode, "read rounding mode");
            IntegerAndPacketFixtures();
        }
        std::fesetenv(&original);
#if defined(__linux__) && defined(__i386__)
        fpu_control_t saved;
        _FPU_GETCW(saved);
        const unsigned encodings[] = {_FPU_SINGLE, _FPU_DOUBLE, _FPU_EXTENDED};
        const unsigned precisions[] = {24, 53, 64};
        for (unsigned i = 0; i != 3; ++i)
        {
            fpu_control_t control = static_cast<fpu_control_t>((saved & ~_FPU_EXTENDED) | encodings[i]);
            _FPU_SETCW(control);
            Check(ThornFpEnvironment::Precision() == precisions[i], "Thorn x87 precision");
            Check(ThornLuaPropertyMath::Precision() == precisions[i], "Lua x87 precision");
            Check(PortableRpcServerQuantization::ExtendedPrecision() == (precisions[i] == 64), "RPC x87 precision");
            const double midpoint = 0x1.000001p0;
            Check(ThornSceneInterpolation::WrapIntermediate(midpoint) ==
                  (precisions[i] == 24 ? 1.0 : midpoint), "24-bit interpolation rounding boundary");
        }
        _FPU_SETCW(saved);
#endif
    }
}

int main()
{
    EnvironmentFixtures();
    StorageAndInterpolationFixtures();
    GeometryFixtures();
    if (failures) return 1;
    std::puts("Portable numeric boundary fixtures passed");
    return 0;
}
