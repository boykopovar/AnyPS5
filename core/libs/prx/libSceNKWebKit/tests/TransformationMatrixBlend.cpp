#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <utility>

using NKWebKit::Transforms::BlendMatrix;
using WebCore::TransformationMatrix;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "TransformationMatrixBlend check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

static bool Near(const TransformationMatrix& matrix, const TransformationMatrix& expected) {
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            if (!(std::fabs(matrix.m_matrix[row][column] - expected.m_matrix[row][column]) < 1e-9)) return false;
        }
    }
    return true;
}

static TransformationMatrix Rotation(double x, double y, double z, double angle) {
    TransformationMatrix matrix;
    Require(&_ZN7WebCore20TransformationMatrix8rotate3dEdddd(&matrix, x, y, z, angle) == &matrix);
    return matrix;
}

static void TestRotateAndScale() {
    const double half = std::sqrt(0.5);
    Require(Near(Rotation(3, 0, 0, 45), {{{1, 0, 0, 0}, {0, half, half, 0}, {0, -half, half, 0}, {0, 0, 0, 1}}}));
    Require(Near(Rotation(0, 1, 0, 90), {{{0, 0, -1, 0}, {0, 1, 0, 0}, {1, 0, 0, 0}, {0, 0, 0, 1}}}));
    Require(Near(Rotation(1, 1, 1, 120), {{{0, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 0, 0}, {0, 0, 0, 1}}}));
    Require(Near(Rotation(0, 0, 0, 33), {}));
    Require(Near(Rotation(1e-200, 0, 0, 90), {}));

    TransformationMatrix matrix = Rotation(1, 1, 1, 120);
    Require(&_ZN7WebCore20TransformationMatrix7scale3dEddd(&matrix, 2, 3, 4) == &matrix);
    Require(Near(matrix, {{{0, 2, 0, 0}, {0, 0, 3, 0}, {4, 0, 0, 0}, {0, 0, 0, 1}}}));
}

static void TestInverse() {
    TransformationMatrix matrix;
    matrix.m_matrix[0][0] = 2;
    matrix.m_matrix[2][2] = 4;
    matrix.m_matrix[3][0] = 6;
    matrix.m_matrix[3][2] = 8;
    WebCore::OptionalTransformationMatrix result{};
    Require(_ZNK7WebCore20TransformationMatrix7inverseEv(&result, &matrix) == &result && result.m_engaged);
    Require(Near(result.m_value, {{{0.5, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0.25, 0}, {-3, 0, -2, 1}}}));
    const auto* const bytes = reinterpret_cast<const unsigned char*>(&result);
    Require(bytes[128] == 1 && *reinterpret_cast<const double*>(bytes + 80) == 0.25);
    matrix.m_matrix[1][1] = 0;
    _ZNK7WebCore20TransformationMatrix7inverseEv(&result, &matrix);
    Require(!result.m_engaged);
}

static void TestBlend() {
    const TransformationMatrix from{{{2, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {10, 0, 0, 1}}};
    const TransformationMatrix to{{{4, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 1, 0}, {20, 8, 0, 1}}};
    const TransformationMatrix expected{{{2.5, 0, 0, 0}, {0, 1.5, 0, 0}, {0, 0, 1, 0}, {12.5, 2, 0, 1}}};
    const auto withDepth = [](TransformationMatrix matrix) {
        matrix.m_matrix[2][2] = 2;
        return matrix;
    };
    TransformationMatrix matrix = to;
    BlendMatrix(matrix, from, 0.25);
    Require(Near(matrix, expected));
    matrix = withDepth(to);
    BlendMatrix(matrix, withDepth(from), 0.25);
    Require(Near(matrix, withDepth(expected)));

    TransformationMatrix turned = Rotation(0, 1, 0, 90);
    BlendMatrix(turned, Rotation(0, 1, 0, 30), 0.5);
    Require(Near(turned, Rotation(0, 1, 0, 60)));
    turned = Rotation(0, 1, 0, 250);
    BlendMatrix(turned, Rotation(0, 1, 0, 150), 0.25);
    Require(Near(turned, Rotation(0, 1, 0, 175)));
    TransformationMatrix flat = Rotation(0, 0, 1, 10);
    BlendMatrix(flat, Rotation(0, 0, 1, 350), 0.75);
    Require(Near(flat, Rotation(0, 0, 1, 5)));

    TransformationMatrix flipped{{{1, 0, 0, 0}, {0, -1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    const TransformationMatrix mirrored{{{-1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    BlendMatrix(flipped, mirrored, 0.5);
    Require(Near(flipped, {{{0, -1, 0, 0}, {-1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}}));

    const TransformationMatrix singular{{{0, 0, 0, 0}, {0, 2, 0, 0}, {0, 0, 2, 0}, {5, 0, 0, 1}}};
    for (const double progress : {0.25, 0.5}) {
        matrix = to;
        BlendMatrix(matrix, singular, progress);
        Require(Near(matrix, progress < 0.5 ? singular : to));
        matrix = singular;
        BlendMatrix(matrix, from, progress);
        Require(Near(matrix, progress < 0.5 ? from : singular));
    }
}

static void TestBlendExports() {
    TransformationMatrix identity{};
    _ZN7WebCore20TransformationMatrix5blendERKS0_d(&identity, TransformationMatrix{}, 0.5);
    Require(Near(identity, {}));

    const TransformationMatrix from2d{{{2, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {10, 4, 0, 1}}};
    const TransformationMatrix to2d{{{4, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 1, 0}, {20, 8, 0, 1}}};
    const TransformationMatrix half2d{{{3, 0, 0, 0}, {0, 2, 0, 0}, {0, 0, 1, 0}, {15, 6, 0, 1}}};
    for (const auto& [progress, expected] : {std::pair{0.0, from2d}, std::pair{0.5, half2d}, std::pair{1.0, to2d}}) {
        TransformationMatrix matrix = to2d;
        _ZN7WebCore20TransformationMatrix5blendERKS0_d(&matrix, from2d, progress);
        Require(Near(matrix, expected));
        matrix = to2d;
        _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(&matrix, from2d, progress);
        Require(Near(matrix, expected));
        matrix = to2d;
        _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(&matrix, from2d, progress);
        Require(Near(matrix, expected));
    }

    TransformationMatrix flat = Rotation(0, 0, 1, 10);
    _ZN7WebCore20TransformationMatrix5blendERKS0_d(&flat, Rotation(0, 0, 1, 350), 0.75);
    Require(Near(flat, Rotation(0, 0, 1, 5)));
    flat = Rotation(0, 0, 1, 10);
    _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(&flat, Rotation(0, 0, 1, 350), 0.75);
    Require(Near(flat, Rotation(0, 0, 1, 5)));

    const TransformationMatrix from3d{{{2, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 2, 0}, {10, 0, 4, 1}}};
    const TransformationMatrix to3d{{{4, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 6, 0}, {20, 8, 12, 1}}};
    const TransformationMatrix half3d{{{3, 0, 0, 0}, {0, 2, 0, 0}, {0, 0, 4, 0}, {15, 4, 8, 1}}};
    TransformationMatrix matrix = to3d;
    _ZN7WebCore20TransformationMatrix5blendERKS0_d(&matrix, from3d, 0.5);
    Require(Near(matrix, half3d));
    matrix = to3d;
    _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(&matrix, from3d, 0.5);
    Require(Near(matrix, half3d));
    matrix = to3d;
    _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(&matrix, from3d, 0.5);
    Require(Near(matrix, {{{3, 0, 0, 0}, {0, 2, 0, 0}, {0, 0, 1, 0}, {15, 4, 0, 1}}}));

    TransformationMatrix turned = Rotation(0, 1, 0, 90);
    _ZN7WebCore20TransformationMatrix5blendERKS0_d(&turned, Rotation(0, 1, 0, 30), 0.5);
    Require(Near(turned, Rotation(0, 1, 0, 60)));
    turned = Rotation(0, 1, 0, 90);
    _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(&turned, Rotation(0, 1, 0, 30), 0.5);
    Require(Near(turned, Rotation(0, 1, 0, 60)));

    const TransformationMatrix singular{{{0, 0, 0, 0}, {0, 2, 0, 0}, {0, 0, 2, 0}, {5, 0, 0, 1}}};
    for (const double progress : {0.0, 0.25, 0.5, 1.0}) {
        matrix = to3d;
        _ZN7WebCore20TransformationMatrix5blendERKS0_d(&matrix, singular, progress);
        Require(Near(matrix, progress < 0.5 ? singular : to3d));
        matrix = to3d;
        _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(&matrix, singular, progress);
        Require(Near(matrix, progress < 0.5 ? singular : to3d));
        matrix = singular;
        _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(&matrix, from3d, progress);
        Require(Near(matrix, progress < 0.5 ? from3d : singular));
    }

    matrix = to3d;
    _ZN7WebCore20TransformationMatrix5blendERKS0_d(&matrix, matrix, 0.5);
    Require(Near(matrix, to3d));

    const double inf = std::numeric_limits<double>::infinity();
    TransformationMatrix infiniteShift{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {inf, 0, 0, 1}}};
    TransformationMatrix copy = infiniteShift;
    _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(&copy, infiniteShift, 0.5);
    Require(std::isinf(copy.m_matrix[3][0]) && copy.m_matrix[3][0] > 0);
    copy = infiniteShift;
    _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(&copy, infiniteShift, 0.5);
    Require(std::isinf(copy.m_matrix[3][0]) && copy.m_matrix[3][0] > 0);
}

template<typename TFunction>
static bool IsRefused(TFunction function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

template<typename TObject>
static TObject* Unmapped() {
    return reinterpret_cast<TObject*>(std::uintptr_t{0x10});
}

static void TestGuestPointers() {
    TransformationMatrix matrix;
    WebCore::OptionalTransformationMatrix inverse{};
    for (TransformationMatrix* const bad : {static_cast<TransformationMatrix*>(nullptr), Unmapped<TransformationMatrix>()}) {
        Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix7scale3dEddd(bad, 1, 2, 3); }));
        Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix8rotate3dEdddd(bad, 1, 2, 3, 4); }));
        Require(IsRefused([&] { _ZNK7WebCore20TransformationMatrix7inverseEv(&inverse, bad); }));
        Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix5blendERKS0_d(bad, matrix, 0.5); }));
        Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(bad, matrix, 0.5); }));
        Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(bad, matrix, 0.5); }));
    }
    const auto& badRef = *Unmapped<TransformationMatrix>();
    Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix5blendERKS0_d(&matrix, badRef, 0.5); }));
    Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(&matrix, badRef, 0.5); }));
    Require(IsRefused([&] { _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(&matrix, badRef, 0.5); }));
    Require(Near(matrix, {}));
}

static void TestVersions() {
    TransformationMatrix perspective;
    perspective.m_matrix[0][3] = 1;
    perspective.m_matrix[0][0] = 1e-9;
    perspective.m_matrix[1][1] = 2;
    NKWebKit::Transforms::Decomposed4 decomposed{};

    ProgramSdkVersion::Set(0x05000000);
    TransformationMatrix matrix;
    matrix.m_matrix[2][2] = 4;
    alignas(16) unsigned char result[145];
    std::memset(result, 0xA5, sizeof(result));
    Require(_ZNK7WebCore20TransformationMatrix7inverseEv(result, &matrix) == result);
    double depth;
    std::memcpy(&depth, result + 16 + 80, sizeof(depth));
    Require(result[0] == 1 && depth == 0.25 && result[144] == 0xA5);
    matrix.m_matrix[1][1] = 0;
    _ZNK7WebCore20TransformationMatrix7inverseEv(result, &matrix);
    Require(!result[0]);
    matrix = {};
    NKWebKit::Transforms::Rotate(matrix, 360);
    Require(matrix.m_matrix[0][1] && Near(matrix, {}));
    matrix = {};
    _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(&matrix, TransformationMatrix{}, 0.5);
    Require(matrix.m_matrix[0][1] && Near(matrix, {}));

    for (const std::uint32_t version : {0x08000000U, 0x09000000U}) {
        ProgramSdkVersion::Set(version);
        matrix = {};
        NKWebKit::Transforms::Rotate(matrix, 360);
        Require(!matrix.m_matrix[0][1]);
        matrix = {};
        _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(&matrix, TransformationMatrix{}, 0.5);
        Require(!matrix.m_matrix[0][1]);
        Require(NKWebKit::Transforms::Decompose4(perspective, decomposed) == (version == 0x08000000U));
    }
}

int main() {
    ProgramSdkVersion::Set(0x08000000);
    TestGuestPointers();
    TestRotateAndScale();
    TestInverse();
    TestBlend();
    TestBlendExports();
    TestVersions();
    return 0;
}
