// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/transforms/TransformationMatrix.cpp
/*
 * Copyright (C) 2005, 2006, 2013 Apple Inc.  All rights reserved.
 * Copyright (C) 2009 Torch Mobile, Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#include "prx/libSceNKWebKit/include/TransformationMatrixBlendExports.hpp"

#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/TransformationMatrixBlend.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace NKWebKit::Transforms {

namespace {

using WebCore::TransformationMatrix;
using Matrix4 = double[4][4];

constexpr double Pi = 3.14159265358979323846;
constexpr double SmallNumber = 1.e-8;

double Deg2Rad(double degrees) {
    return degrees * (Pi / 180.0);
}

double Determinant2x2(double a, double b, double c, double d) {
    return a * d - b * c;
}

double Determinant3x3(double a1, double a2, double a3, double b1, double b2, double b3, double c1, double c2, double c3) {
    return a1 * Determinant2x2(b2, b3, c2, c3) - b1 * Determinant2x2(a2, a3, c2, c3) + c1 * Determinant2x2(a2, a3, b2, b3);
}

double Determinant4x4(const Matrix4& m) {
    const double a1 = m[0][0], b1 = m[0][1], c1 = m[0][2], d1 = m[0][3];
    const double a2 = m[1][0], b2 = m[1][1], c2 = m[1][2], d2 = m[1][3];
    const double a3 = m[2][0], b3 = m[2][1], c3 = m[2][2], d3 = m[2][3];
    const double a4 = m[3][0], b4 = m[3][1], c4 = m[3][2], d4 = m[3][3];
    return a1 * Determinant3x3(b2, b3, b4, c2, c3, c4, d2, d3, d4) - b1 * Determinant3x3(a2, a3, a4, c2, c3, c4, d2, d3, d4)
        + c1 * Determinant3x3(a2, a3, a4, b2, b3, b4, d2, d3, d4) - d1 * Determinant3x3(a2, a3, a4, b2, b3, b4, c2, c3, c4);
}

void Adjoint(const Matrix4& m, Matrix4& result) {
    const double a1 = m[0][0], b1 = m[0][1], c1 = m[0][2], d1 = m[0][3];
    const double a2 = m[1][0], b2 = m[1][1], c2 = m[1][2], d2 = m[1][3];
    const double a3 = m[2][0], b3 = m[2][1], c3 = m[2][2], d3 = m[2][3];
    const double a4 = m[3][0], b4 = m[3][1], c4 = m[3][2], d4 = m[3][3];

    result[0][0] = Determinant3x3(b2, b3, b4, c2, c3, c4, d2, d3, d4);
    result[1][0] = -Determinant3x3(a2, a3, a4, c2, c3, c4, d2, d3, d4);
    result[2][0] = Determinant3x3(a2, a3, a4, b2, b3, b4, d2, d3, d4);
    result[3][0] = -Determinant3x3(a2, a3, a4, b2, b3, b4, c2, c3, c4);

    result[0][1] = -Determinant3x3(b1, b3, b4, c1, c3, c4, d1, d3, d4);
    result[1][1] = Determinant3x3(a1, a3, a4, c1, c3, c4, d1, d3, d4);
    result[2][1] = -Determinant3x3(a1, a3, a4, b1, b3, b4, d1, d3, d4);
    result[3][1] = Determinant3x3(a1, a3, a4, b1, b3, b4, c1, c3, c4);

    result[0][2] = Determinant3x3(b1, b2, b4, c1, c2, c4, d1, d2, d4);
    result[1][2] = -Determinant3x3(a1, a2, a4, c1, c2, c4, d1, d2, d4);
    result[2][2] = Determinant3x3(a1, a2, a4, b1, b2, b4, d1, d2, d4);
    result[3][2] = -Determinant3x3(a1, a2, a4, b1, b2, b4, c1, c2, c4);

    result[0][3] = -Determinant3x3(b1, b2, b3, c1, c2, c3, d1, d2, d3);
    result[1][3] = Determinant3x3(a1, a2, a3, c1, c2, c3, d1, d2, d3);
    result[2][3] = -Determinant3x3(a1, a2, a3, b1, b2, b3, d1, d2, d3);
    result[3][3] = Determinant3x3(a1, a2, a3, b1, b2, b3, c1, c2, c3);
}

bool Inverse(const Matrix4& matrix, Matrix4& result) {
    Adjoint(matrix, result);
    const double determinant = Determinant4x4(matrix);
    if (std::fabs(determinant) < SmallNumber) return false;
    for (auto& row : result) {
        for (double& value : row) value = value / determinant;
    }
    return true;
}

double Length(const double (&v)[3]) {
    return Magnitude(v[0], v[1], v[2]);
}

void Normalize(double (&v)[3]) {
    const double length = Length(v);
    if (length != 0) {
        const double scale = 1.0 / length;
        for (double& value : v) value *= scale;
    }
}

double Dot(const double (&a)[3], const double (&b)[3]) {
    return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]);
}

void Subtract(double (&a)[3], const double (&b)[3], double scale) {
    for (int i = 0; i < 3; ++i) a[i] = (1.0 * a[i]) + (-scale * b[i]);
}

struct Decomposed2 {
    double scaleX, scaleY;
    double translateX, translateY;
    double angle;
    double m11, m12, m21, m22;
};

void Decompose2(const TransformationMatrix& self, Decomposed2& result) {
    if (IsIdentity(self)) {
        result = {1, 1, 0, 0, 0, 1, 0, 0, 1};
        return;
    }
    const Matrix4& matrix = self.m_matrix;
    double row0x = matrix[0][0];
    double row0y = matrix[0][1];
    double row1x = matrix[1][0];
    double row1y = matrix[1][1];
    result.translateX = matrix[3][0];
    result.translateY = matrix[3][1];
    result.scaleX = std::hypot(row0x, row0y);
    result.scaleY = std::hypot(row1x, row1y);

    if (row0x * row1y - row0y * row1x < 0) {
        if (row0x < row1y)
            result.scaleX = -result.scaleX;
        else
            result.scaleY = -result.scaleY;
    }
    if (result.scaleX) {
        row0x *= 1 / result.scaleX;
        row0y *= 1 / result.scaleX;
    }
    if (result.scaleY) {
        row1x *= 1 / result.scaleY;
        row1y *= 1 / result.scaleY;
    }

    result.angle = std::atan2(row0y, row0x);
    if (result.angle) {
        const double sn = -row0y;
        const double cs = row0x;
        const double m11 = row0x, m12 = row0y;
        const double m21 = row1x, m22 = row1y;
        row0x = cs * m11 + sn * m21;
        row0y = cs * m12 + sn * m22;
        row1x = -sn * m11 + cs * m21;
        row1y = -sn * m12 + cs * m22;
    }
    result.m11 = row0x;
    result.m12 = row0y;
    result.m21 = row1x;
    result.m22 = row1y;
    result.angle = Rad2Deg(result.angle);
}

void Slerp(double (&qa)[4], const double (&qb)[4], double t) {
    double ax = qa[0], ay = qa[1], az = qa[2], aw = qa[3];
    double bx = qb[0], by = qb[1], bz = qb[2], bw = qb[3];
    double angle = ax * bx + ay * by + az * bz + aw * bw;
    if (angle < 0.0) {
        ax = -ax;
        ay = -ay;
        az = -az;
        aw = -aw;
        angle = -angle;
    }

    double scale, inverseScale;
    if (angle + 1.0 > .05) {
        if (1.0 - angle >= .05) {
            const double theta = std::acos(angle);
            const double inverseTheta = 1.0 / std::sin(theta);
            scale = std::sin(theta * (1.0 - t)) * inverseTheta;
            inverseScale = std::sin(theta * t) * inverseTheta;
        } else {
            scale = 1.0 - t;
            inverseScale = t;
        }
    } else {
        bx = -ay;
        by = ax;
        bz = -aw;
        bw = az;
        scale = std::sin(Pi * (.5 - t));
        inverseScale = std::sin(Pi * t);
    }
    qa[0] = ax * scale + bx * inverseScale;
    qa[1] = ay * scale + by * inverseScale;
    qa[2] = az * scale + bz * inverseScale;
    qa[3] = aw * scale + bw * inverseScale;
}

double BlendValue(double from, double to, double progress, CompositeOperation operation, bool skipEqual = false) {
    if (skipEqual && from == to) return from;
    return operation == CompositeOperation::Replace ? from + (to - from) * progress : from + (from + (to - from) * progress);
}

void Recompose2(TransformationMatrix& self, const Decomposed2& decomposed) {
    self = AffineMatrix(decomposed.m11, decomposed.m12, decomposed.m21, decomposed.m22, 0, 0);
    Translate3d(self, decomposed.translateX, decomposed.translateY, 0);
    Rotate(self, decomposed.angle);
    Scale3d(self, decomposed.scaleX, decomposed.scaleY, 1);
}

void Recompose4(TransformationMatrix& self, const Decomposed4& decomposed) {
    self = TransformationMatrix{};
    for (int i = 0; i < 4; ++i) self.m_matrix[i][3] = decomposed.perspective[i];
    Translate3d(self, decomposed.translate[0], decomposed.translate[1], decomposed.translate[2]);

    const auto& q = decomposed.quaternion;
    const double xx = q[0] * q[0];
    const double xy = q[0] * q[1];
    const double xz = q[0] * q[2];
    const double xw = q[0] * q[3];
    const double yy = q[1] * q[1];
    const double yz = q[1] * q[2];
    const double yw = q[1] * q[3];
    const double zz = q[2] * q[2];
    const double zw = q[2] * q[3];
    const TransformationMatrix rotation{{
        {1 - 2 * (yy + zz), 2 * (xy - zw), 2 * (xz + yw), 0},
        {2 * (xy + zw), 1 - 2 * (xx + zz), 2 * (yz - xw), 0},
        {2 * (xz - yw), 2 * (yz + xw), 1 - 2 * (xx + yy), 0},
        {0, 0, 0, 1},
    }};
    Multiply(self, rotation);

    const auto skew = [&self](int row, int column, double amount) {
        if (!amount) return;
        TransformationMatrix matrix;
        matrix.m_matrix[row][column] = amount;
        Multiply(self, matrix);
    };
    skew(2, 1, decomposed.skewYZ);
    skew(2, 0, decomposed.skewXZ);
    skew(1, 0, decomposed.skewXY);
    Scale3d(self, decomposed.scale[0], decomposed.scale[1], decomposed.scale[2]);
}

}  // namespace

double Rad2Deg(double radians) {
    return radians * (180.0 / Pi);
}

bool IsIdentity(const TransformationMatrix& matrix) {
    return Equal(matrix, TransformationMatrix{});
}

bool IsAffine(const TransformationMatrix& matrix) {
    const auto& m = matrix.m_matrix;
    return m[0][2] == 0 && m[0][3] == 0 && m[1][2] == 0 && m[1][3] == 0 && m[2][0] == 0 && m[2][1] == 0 && m[2][2] == 1 && m[2][3] == 0
        && m[3][2] == 0 && m[3][3] == 1;
}

bool Equal(const TransformationMatrix& first, const TransformationMatrix& second) {
    return std::equal(&first.m_matrix[0][0], &first.m_matrix[0][0] + 16, &second.m_matrix[0][0]);
}

TransformationMatrix AffineMatrix(double a, double b, double c, double d, double e, double f) {
    return TransformationMatrix{{{a, b, 0, 0}, {c, d, 0, 0}, {0, 0, 1, 0}, {e, f, 0, 1}}};
}

void Multiply(TransformationMatrix& self, const TransformationMatrix& other) {
    const TransformationMatrix left = self;
    const TransformationMatrix right = other;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            self.m_matrix[i][j] = right.m_matrix[i][0] * left.m_matrix[0][j] + right.m_matrix[i][1] * left.m_matrix[1][j]
                + right.m_matrix[i][2] * left.m_matrix[2][j] + right.m_matrix[i][3] * left.m_matrix[3][j];
        }
    }
}

void Scale3d(TransformationMatrix& self, double sx, double sy, double sz) {
    const double scales[3] = {sx, sy, sz};
    for (int i = 0; i < 3; ++i) {
        for (double& value : self.m_matrix[i]) value *= scales[i];
    }
}

void Translate3d(TransformationMatrix& self, double tx, double ty, double tz) {
    auto& m = self.m_matrix;
    for (int i = 0; i < 4; ++i) m[3][i] += tx * m[0][i] + ty * m[1][i] + tz * m[2][i];
}

void Skew(TransformationMatrix& self, double angleX, double angleY) {
    Multiply(self, AffineMatrix(1, std::tan(Deg2Rad(angleY)), std::tan(Deg2Rad(angleX)), 1, 0, 0));
}

void Rotate(TransformationMatrix& self, double angle) {
    if (ProgramWebKitVersion() == WebKitVersion::V610 || std::fmod(angle, 360)) Rotate3d(self, 0, 0, 1, angle);
}

void Rotate3d(TransformationMatrix& self, double x, double y, double z, double angle) {
    const double length = Magnitude(x, y, z);
    if (length == 0) return;
    if (length != 1) {
        x /= length;
        y /= length;
        z /= length;
    }
    angle = Deg2Rad(angle);
    const double sine = std::sin(angle);
    const double cosine = std::cos(angle);

    TransformationMatrix rotation;
    auto& m = rotation.m_matrix;
    if (x == 1.0 && y == 0.0 && z == 0.0) {
        m[1][1] = cosine;
        m[1][2] = sine;
        m[2][1] = -sine;
        m[2][2] = cosine;
    } else if (x == 0.0 && y == 1.0 && z == 0.0) {
        m[0][0] = cosine;
        m[0][2] = -sine;
        m[2][0] = sine;
        m[2][2] = cosine;
    } else if (x == 0.0 && y == 0.0 && z == 1.0) {
        m[0][0] = cosine;
        m[0][1] = sine;
        m[1][0] = -sine;
        m[1][1] = cosine;
    } else {
        const double inverse = 1 - cosine;
        m[0][0] = cosine + x * x * inverse;
        m[0][1] = y * x * inverse + z * sine;
        m[0][2] = z * x * inverse - y * sine;
        m[1][0] = x * y * inverse - z * sine;
        m[1][1] = cosine + y * y * inverse;
        m[1][2] = z * y * inverse + x * sine;
        m[2][0] = x * z * inverse + y * sine;
        m[2][1] = y * z * inverse - x * sine;
        m[2][2] = cosine + z * z * inverse;
    }
    Multiply(self, rotation);
}

bool Decompose4(const TransformationMatrix& self, Decomposed4& result) {
    if (IsIdentity(self)) {
        result = {{1, 1, 1}, 0, 0, 0, {}, {}, {0, 0, 0, 1}};
        return true;
    }

    Matrix4 local;
    std::memcpy(local, self.m_matrix, sizeof(local));
    if (local[3][3] == 0) return false;
    for (auto& row : local) {
        for (double& value : row) value /= local[3][3];
    }

    Matrix4 perspective;
    std::memcpy(perspective, local, sizeof(perspective));
    for (int i = 0; i < 3; ++i) perspective[i][3] = 0;
    perspective[3][3] = 1;
    if (Determinant4x4(perspective) == 0) return false;

    if (local[0][3] != 0 || local[1][3] != 0 || local[2][3] != 0) {
        const double rightHandSide[4] = {local[0][3], local[1][3], local[2][3], local[3][3]};
        Matrix4 inverse;
        if (!Inverse(perspective, inverse) && ProgramWebKitVersion() == WebKitVersion::V616) return false;
        for (int i = 0; i < 4; ++i) {
            result.perspective[i] = (rightHandSide[0] * inverse[i][0]) + (rightHandSide[1] * inverse[i][1])
                + (rightHandSide[2] * inverse[i][2]) + (rightHandSide[3] * inverse[i][3]);
        }
        local[0][3] = local[1][3] = local[2][3] = 0;
        local[3][3] = 1;
    } else {
        result.perspective[0] = result.perspective[1] = result.perspective[2] = 0;
        result.perspective[3] = 1;
    }

    for (int i = 0; i < 3; ++i) {
        result.translate[i] = local[3][i];
        local[3][i] = 0;
    }

    double row[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) row[i][j] = local[i][j];
    }

    result.scale[0] = Length(row[0]);
    Normalize(row[0]);
    result.skewXY = Dot(row[0], row[1]);
    Subtract(row[1], row[0], result.skewXY);
    result.scale[1] = Length(row[1]);
    Normalize(row[1]);
    result.skewXY /= result.scale[1];
    result.skewXZ = Dot(row[0], row[2]);
    Subtract(row[2], row[0], result.skewXZ);
    result.skewYZ = Dot(row[1], row[2]);
    Subtract(row[2], row[1], result.skewYZ);
    result.scale[2] = Length(row[2]);
    Normalize(row[2]);
    result.skewXZ /= result.scale[2];
    result.skewYZ /= result.scale[2];

    const double cross[3] = {
        (row[1][1] * row[2][2]) - (row[1][2] * row[2][1]),
        (row[1][2] * row[2][0]) - (row[1][0] * row[2][2]),
        (row[1][0] * row[2][1]) - (row[1][1] * row[2][0]),
    };
    if (Dot(row[0], cross) < 0) {
        for (int i = 0; i < 3; ++i) {
            result.scale[i] *= -1;
            for (double& value : row[i]) value *= -1;
        }
    }

    auto& [x, y, z, w] = result.quaternion;
    const double trace = row[0][0] + row[1][1] + row[2][2] + 1.0;
    if (trace > 1e-4) {
        const double s = 0.5 / std::sqrt(trace);
        w = 0.25 / s;
        x = (row[2][1] - row[1][2]) * s;
        y = (row[0][2] - row[2][0]) * s;
        z = (row[1][0] - row[0][1]) * s;
    } else if (row[0][0] > row[1][1] && row[0][0] > row[2][2]) {
        const double s = std::sqrt(1.0 + row[0][0] - row[1][1] - row[2][2]) * 2.0;
        x = 0.25 * s;
        y = (row[0][1] + row[1][0]) / s;
        z = (row[0][2] + row[2][0]) / s;
        w = (row[2][1] - row[1][2]) / s;
    } else if (row[1][1] > row[2][2]) {
        const double s = std::sqrt(1.0 + row[1][1] - row[0][0] - row[2][2]) * 2.0;
        x = (row[0][1] + row[1][0]) / s;
        y = 0.25 * s;
        z = (row[1][2] + row[2][1]) / s;
        w = (row[0][2] - row[2][0]) / s;
    } else {
        const double s = std::sqrt(1.0 + row[2][2] - row[0][0] - row[1][1]) * 2.0;
        x = (row[0][2] + row[2][0]) / s;
        y = (row[1][2] + row[2][1]) / s;
        z = 0.25 * s;
        w = (row[1][0] - row[0][1]) / s;
    }
    return true;
}

namespace {

void Blend2(TransformationMatrix& self, const TransformationMatrix& from, double progress, CompositeOperation operation, bool skipEqual = false) {
    Decomposed2 source;
    Decomposed2 target;
    Decompose2(from, source);
    Decompose2(self, target);

    if ((source.scaleX < 0 && target.scaleY < 0) || (source.scaleY < 0 && target.scaleX < 0)) {
        source.scaleX = -source.scaleX;
        source.scaleY = -source.scaleY;
        source.angle += source.angle < 0 ? 180 : -180;
    }
    if (!source.angle) source.angle = 360;
    if (!target.angle) target.angle = 360;
    if (std::fabs(source.angle - target.angle) > 180) {
        if (source.angle > target.angle)
            source.angle -= 360;
        else
            target.angle -= 360;
    }

    const auto blend = [&](double Decomposed2::*member) { source.*member = BlendValue(source.*member, target.*member, progress, operation, skipEqual); };
    for (const auto member : {&Decomposed2::m11, &Decomposed2::m12, &Decomposed2::m21, &Decomposed2::m22, &Decomposed2::translateX, &Decomposed2::translateY,
             &Decomposed2::scaleX, &Decomposed2::scaleY, &Decomposed2::angle}) {
        blend(member);
    }
    Recompose2(self, source);
}

void Blend4(TransformationMatrix& self, const TransformationMatrix& from, double progress, CompositeOperation operation, bool skipEqual = false) {
    Decomposed4 source;
    Decomposed4 target;
    if (!Decompose4(from, source) || !Decompose4(self, target)) {
        if (progress < 0.5) self = from;
        return;
    }

    const auto blend = [&](double& value, double other) { value = BlendValue(value, other, progress, operation, skipEqual); };
    for (int i = 0; i < 3; ++i) blend(source.scale[i], target.scale[i]);
    blend(source.skewXY, target.skewXY);
    blend(source.skewXZ, target.skewXZ);
    blend(source.skewYZ, target.skewYZ);
    for (int i = 0; i < 3; ++i) blend(source.translate[i], target.translate[i]);
    for (int i = 0; i < 4; ++i) blend(source.perspective[i], target.perspective[i]);
    Slerp(source.quaternion, target.quaternion, progress);
    Recompose4(self, source);
}

void BlendLegacy(TransformationMatrix& self, const TransformationMatrix& from, double progress) {
    if (IsIdentity(from) && IsIdentity(self)) return;
    if (IsAffine(from) && IsAffine(self))
        Blend2(self, from, progress, CompositeOperation::Replace, true);
    else
        Blend4(self, from, progress, CompositeOperation::Replace, true);
}

bool InverseMatrix(const Matrix4& m, TransformationMatrix& result) {
    const bool isFlat = !m[0][2] && !m[0][3] && !m[1][2] && !m[1][3] && !m[2][3] && !m[2][0] && !m[2][1] && m[2][2] == 1 && m[3][3] == 1;
    if (isFlat && !m[0][1] && !m[1][0] && m[0][0] == 1 && m[1][1] == 1) {
        if (m[3][0] || m[3][1] || m[3][2]) {
            for (int i = 0; i < 3; ++i) result.m_matrix[3][i] = -m[3][i];
        }
        return true;
    }
    if (isFlat && !m[3][2]) {
        const double a = m[0][0], b = m[0][1], c = m[1][0], d = m[1][1], e = m[3][0], f = m[3][1];
        const double determinant = a * d - b * c;
        if (std::fabs(determinant) < SmallNumber) return false;
        const double inverse = 1 / determinant;
        result = AffineMatrix(d * inverse, -b * inverse, -c * inverse, a * inverse, (c * f - d * e) * inverse, (b * e - a * f) * inverse);
        return true;
    }
    return Inverse(m, result.m_matrix);
}

template<typename TOptional>
void StoreInverse(void* result, const TransformationMatrix& matrix, const char* caller) {
    TOptional inverse{};
    inverse.m_engaged = InverseMatrix(matrix.m_matrix, inverse.m_value);
    StoreGuest(static_cast<TOptional*>(result), inverse, caller);
}

}  // namespace

static void InvertMatrix(void* result, const TransformationMatrix& matrix, const char* caller) {
    const bool isLegacy = ProgramWebKitVersion() == WebKitVersion::V610;
    (isLegacy ? StoreInverse<WebCore::LegacyOptionalTransformationMatrix> : StoreInverse<WebCore::OptionalTransformationMatrix>)(result, matrix, caller);
}

void BlendMatrix(TransformationMatrix& self, const TransformationMatrix& from, double progress, CompositeOperation operation) {
    if (operation == CompositeOperation::Replace && !progress) {
        self = from;
        return;
    }
    if (operation == CompositeOperation::Replace && progress == 1) return;
    if (IsIdentity(from) && IsIdentity(self)) return;
    if (IsAffine(from) && IsAffine(self))
        Blend2(self, from, progress, operation);
    else
        Blend4(self, from, progress, operation);
}

}  // namespace NKWebKit::Transforms

extern "C" {

WebCore::TransformationMatrix& APS5_VABI _ZN7WebCore20TransformationMatrix7scale3dEddd(WebCore::TransformationMatrix* self, double sx, double sy, double sz) {
    auto matrix = NKWebKit::LoadGuest(self, __func__);
    NKWebKit::Transforms::Scale3d(matrix, sx, sy, sz);
    NKWebKit::StoreGuest(self, matrix, __func__);
    return *self;
}

WebCore::TransformationMatrix& APS5_VABI _ZN7WebCore20TransformationMatrix8rotate3dEdddd(WebCore::TransformationMatrix* self, double x, double y, double z, double angle) {
    auto matrix = NKWebKit::LoadGuest(self, __func__);
    NKWebKit::Transforms::Rotate3d(matrix, x, y, z, angle);
    NKWebKit::StoreGuest(self, matrix, __func__);
    return *self;
}

void* APS5_VABI _ZNK7WebCore20TransformationMatrix7inverseEv(void* result, const WebCore::TransformationMatrix* self) {
    NKWebKit::Transforms::InvertMatrix(result, NKWebKit::LoadGuest(self, __func__), __func__);
    return result;
}

void APS5_VABI _ZN7WebCore20TransformationMatrix5blendERKS0_d(WebCore::TransformationMatrix* self, const WebCore::TransformationMatrix& from, double progress) {
    const auto source = NKWebKit::LoadGuest(&from, __func__);
    auto target = NKWebKit::LoadGuest(self, __func__);
    NKWebKit::Transforms::BlendLegacy(target, source, progress);
    NKWebKit::StoreGuest(self, target, __func__);
}

void APS5_VABI _ZN7WebCore20TransformationMatrix6blend2ERKS0_d(WebCore::TransformationMatrix* self, const WebCore::TransformationMatrix& from, double progress) {
    const auto source = NKWebKit::LoadGuest(&from, __func__);
    auto target = NKWebKit::LoadGuest(self, __func__);
    NKWebKit::Transforms::Blend2(target, source, progress, NKWebKit::Transforms::CompositeOperation::Replace, true);
    NKWebKit::StoreGuest(self, target, __func__);
}

void APS5_VABI _ZN7WebCore20TransformationMatrix6blend4ERKS0_d(WebCore::TransformationMatrix* self, const WebCore::TransformationMatrix& from, double progress) {
    const auto source = NKWebKit::LoadGuest(&from, __func__);
    auto target = NKWebKit::LoadGuest(self, __func__);
    NKWebKit::Transforms::Blend4(target, source, progress, NKWebKit::Transforms::CompositeOperation::Replace, true);
    NKWebKit::StoreGuest(self, target, __func__);
}

}
