#include "prx/libSceNKWebKit/include/AxisRotationExports.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>

static void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "axis rotation failure at %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool Near(double a, double b) { return std::abs(a - b) < 1e-12; }

int main() {
    const auto rotate = _ZN7WebCore20TransformationMatrix8rotate3dEdddd;
    WebCore::TransformationMatrix matrix;
    Require(&rotate(&matrix, 0, 0, 2, 90) == &matrix);
    Require(Near(matrix.m_matrix[0][0], 0) && Near(matrix.m_matrix[0][1], 1));
    Require(Near(matrix.m_matrix[1][0], -1) && Near(matrix.m_matrix[1][1], 0));
    Require(matrix.m_matrix[2][2] == 1 && matrix.m_matrix[3][3] == 1);
    matrix = {};
    matrix.m_matrix[3][0] = 4;
    matrix.m_matrix[3][1] = -3;
    rotate(&matrix, 1, 0, 0, 90);
    Require(Near(matrix.m_matrix[1][2], 1) && Near(matrix.m_matrix[2][1], -1));
    Require(matrix.m_matrix[3][0] == 4 && matrix.m_matrix[3][1] == -3);
    matrix = {};
    rotate(&matrix, 0, 1, 0, 90);
    Require(Near(matrix.m_matrix[0][2], -1) && Near(matrix.m_matrix[2][0], 1));
    matrix = {};
    rotate(&matrix, -1, 0, 0, 90);
    Require(Near(matrix.m_matrix[1][2], -1) && Near(matrix.m_matrix[2][1], 1));
    matrix = {};
    rotate(&matrix, 1, 1, 1, 120);
    Require(Near(matrix.m_matrix[0][1], 1) && Near(matrix.m_matrix[1][2], 1) && Near(matrix.m_matrix[2][0], 1));
    matrix = {};
    const double hugeAngle = std::numeric_limits<double>::max();
    const double hugeRadians = hugeAngle * (3.14159265358979323846 / 180.0);
    rotate(&matrix, 0, 0, 1, hugeAngle);
    Require(Near(matrix.m_matrix[0][0], std::cos(hugeRadians)));
    Require(Near(matrix.m_matrix[0][1], std::sin(hugeRadians)));
    matrix = {};
    rotate(&matrix, 1, 1, 1, 120);
    const auto saved = matrix;
    rotate(&matrix, 0, 0, 0, std::numeric_limits<double>::quiet_NaN());
    Require(std::memcmp(&saved, &matrix, sizeof(matrix)) == 0);
    rotate(&matrix, 1, 1, 1, -120);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            Require(Near(matrix.m_matrix[i][j], i == j ? 1.0 : 0.0));
    auto* invalid = reinterpret_cast<WebCore::TransformationMatrix*>(0x10);
    bool threw = false;
    try { rotate(invalid, 0, 0, 1, 45); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw);
    Require(&rotate(invalid, 0, 0, 0, 45) == invalid);
}
