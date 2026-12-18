#include "prx/libSceNKWebKit/include/TransformationMatrixScale3dExports.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"

#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "TransformationMatrix scale3d check failed at %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template <typename TFunction>
static void Throws(TFunction function) {
    bool threw = false;
    try { function(); } catch (const std::runtime_error&) { threw = true; }
    Require(threw);
}

static unsigned char* Map() {
#ifdef _WIN32
    auto* result = static_cast<unsigned char*>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(result != nullptr);
#else
    auto* result = static_cast<unsigned char*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0));
    Require(result != MAP_FAILED);
#endif
    return result;
}

static void ReadOnly(void* address) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(address, 4096, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(address, 4096, PROT_READ) == 0);
#endif
}

int main() {
    WebCore::TransformationMatrix matrix;
    const std::array<double, 16> input{1, -2, 3, 4, 5, 6, -7, 8, 9, 10, 11, -12, 13, 14, 15, 16};
    const std::array<double, 16> expected{2, -4, 6, 8, -15, -18, 21, -24, 4.5, 5, 5.5, -6, 13, 14, 15, 16};
    std::memcpy(&matrix, input.data(), sizeof(matrix));
    errno = EDOM;
    Require(&_ZN7WebCore20TransformationMatrix7scale3dEddd(&matrix, 2, -3, 0.5) == &matrix);
    Require(errno == EDOM);
    Require(std::memcmp(&matrix, expected.data(), sizeof(matrix)) == 0);
    WebCore::TransformationMatrix identity;
    Require(&_ZN7WebCore20TransformationMatrix7scale3dEddd(&identity, -2, 3, 4) == &identity);
    Require(identity.m_matrix[0][0] == -2 && identity.m_matrix[1][1] == 3 && identity.m_matrix[2][2] == 4);
    Require(identity.m_matrix[3][3] == 1 && identity.m_matrix[3][0] == 0);
    Require(std::signbit(identity.m_matrix[0][1]));
    const auto transformed = identity;
    _ZN7WebCore20TransformationMatrix7scale3dEddd(&identity, 1, 1, 1);
    Require(std::memcmp(&identity, &transformed, sizeof(identity)) == 0);
    _ZN7WebCore20TransformationMatrix7scale3dEddd(&matrix, 0, -0.0, 0);
    Require(matrix.m_matrix[0][0] == 0 && !std::signbit(matrix.m_matrix[0][0]));
    Require(matrix.m_matrix[0][1] == 0 && std::signbit(matrix.m_matrix[0][1]));
    Require(matrix.m_matrix[1][0] == 0 && !std::signbit(matrix.m_matrix[1][0]));
    Require(matrix.m_matrix[1][2] == 0 && std::signbit(matrix.m_matrix[1][2]));
    Require(matrix.m_matrix[2][3] == 0 && std::signbit(matrix.m_matrix[2][3]));
    Require(std::memcmp(matrix.m_matrix[3], input.data() + 12, 4 * sizeof(double)) == 0);
    const double infinity = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    matrix = WebCore::TransformationMatrix{};
    matrix.m_matrix[3][0] = nan;
    std::array<unsigned char, 32> translation;
    std::memcpy(translation.data(), matrix.m_matrix[3], translation.size());
    _ZN7WebCore20TransformationMatrix7scale3dEddd(&matrix, infinity, nan, -infinity);
    Require(matrix.m_matrix[0][0] == infinity && std::isnan(matrix.m_matrix[0][1]));
    Require(std::isnan(matrix.m_matrix[1][0]) && std::isnan(matrix.m_matrix[1][1]));
    Require(matrix.m_matrix[2][2] == -infinity && std::isnan(matrix.m_matrix[2][3]));
    Require(std::memcmp(translation.data(), matrix.m_matrix[3], translation.size()) == 0);
    Throws([&] { _ZN7WebCore20TransformationMatrix7scale3dEddd(nullptr, 1, 1, 1); });
    auto* mapping = Map();
    auto* partial = reinterpret_cast<WebCore::TransformationMatrix*>(mapping + 4032);
    std::memcpy(partial, input.data(), sizeof(*partial));
    ReadOnly(mapping + 4096);
    errno = ERANGE;
    Throws([&] { _ZN7WebCore20TransformationMatrix7scale3dEddd(partial, 2, 3, 4); });
    Require(errno == ERANGE);
    Require(std::memcmp(partial, input.data(), sizeof(*partial)) == 0);
#ifdef _WIN32
    Require(VirtualFree(mapping, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(mapping, 8192) == 0);
#endif
}
