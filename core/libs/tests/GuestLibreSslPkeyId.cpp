#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string>


namespace {
void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::terminate();
}

bool Faults(const void* key) {
    errno = 71;
    try {
        EVP_PKEY_id_nid_postfix(key);
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        return message.starts_with("EVP_PKEY_id_nid_postfix") && message.find("faults on") != std::string::npos && errno == 71;
    }
    return false;
}
}

int main() {
    alignas(8) std::array<std::byte, 64> pkey{};
    constexpr int ids[] = {0, 1, 6, 408, 0x7fffffff, std::numeric_limits<int>::min()};
    for (const int expected : ids) {
        std::memcpy(pkey.data(), &expected, sizeof(expected));
        Require(EVP_PKEY_id_nid_postfix(pkey.data()) == expected, "returns the key's stored type unchanged");
    }
    Require(Faults(nullptr), "a null key faults with errno preserved");
    Require(Faults(reinterpret_cast<const void*>(0x10)), "an unreadable key faults with errno preserved");
    return 0;
}
