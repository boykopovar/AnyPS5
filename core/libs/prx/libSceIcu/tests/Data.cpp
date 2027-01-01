#include "prx/libSceIcu/libSceIcu.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

void Registration() {
    std::int32_t status = 15;
    udata_setCommonData_nid_postfix(nullptr, &status);
    Expect(status == 15, "common data preserves failure");
    udata_setCommonData_nid_postfix(nullptr, nullptr);
    status = 0;
    udata_setCommonData_nid_postfix(nullptr, &status);
    Expect(status == 1, "null common data");
    alignas(16) unsigned char invalid[64] = {};
    status = 0;
    udata_setCommonData_nid_postfix(invalid, &status);
    Expect(status == 3, "invalid common data header");
    std::ifstream input(ANYPS5_ICU_PACKAGED_DATA, std::ios::binary);
    Expect(input.good(), "packaged data file");
    const std::vector<char> bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    std::vector<std::max_align_t> aligned((bytes.size() + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    std::memcpy(aligned.data(), bytes.data(), bytes.size());
    status = 0;
    udata_setCommonData_nid_postfix(aligned.data(), &status);
    Expect(status == 0, "register valid source-built common data");
    status = 15;
    udata_setFileAccess_nid_postfix(3, &status);
    Expect(status == 15, "file access ignores failed status");
    udata_setFileAccess_nid_postfix(3, nullptr);
    status = 0;
    auto* iterator = ubrk_open(0, "en", u"a\u0301", 2, &status);
    Expect(iterator && status <= 0 && ubrk_next(iterator) == 2, "registered data supports break iteration with no file access");
    ubrk_close(iterator);
    udata_setFileAccess_nid_postfix(0, nullptr);
    u_cleanup_nid_postfix();
}

}

int main() {
    Registration();
}
