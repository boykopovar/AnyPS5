#pragma once

#include <cstddef>

namespace WebCore {

struct ScaleTransformOperation {
    std::byte m_base[16];
    double m_x;
    double m_y;
    double m_z;
};

static_assert(sizeof(ScaleTransformOperation) == 40);
static_assert(offsetof(ScaleTransformOperation, m_x) == 16);
static_assert(offsetof(ScaleTransformOperation, m_y) == 24);
static_assert(offsetof(ScaleTransformOperation, m_z) == 32);

}
