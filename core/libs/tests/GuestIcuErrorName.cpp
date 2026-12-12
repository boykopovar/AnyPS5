#include "prx/libSceIcu/libSceIcu.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <string>

namespace {

constexpr const char* Bogus = "[BOGUS UErrorCode]";

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU error name: %s\n", message);
    std::abort();
}

bool Named(std::int32_t code, const char* expected) {
    const char* name = u_errorName_nid_postfix(code);
    return name && std::strcmp(name, expected) == 0;
}

using Handler = void (APS5_VABI*)(const Icu::ErrorCode*);

struct RecordingError {
    const Handler* vtable;
    std::int32_t status = 0;
    std::int32_t calls = 0;
    std::int32_t lastError = 0;

    Icu::ErrorCode* Guest() { return reinterpret_cast<Icu::ErrorCode*>(this); }

    bool Named(const char* expected) {
        const char* name = _ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(Guest());
        return name && std::strcmp(name, expected) == 0;
    }
};

static_assert(offsetof(RecordingError, status) == 8 && offsetof(RecordingError, calls) == 12);

void APS5_VABI RecordFailure(const Icu::ErrorCode* self) {
    auto& error = *reinterpret_cast<RecordingError*>(const_cast<Icu::ErrorCode*>(self));
    ++error.calls;
    error.lastError = _ZN6icu_689ErrorCode5resetEv_nid_postfix(error.Guest());
}

void ErrorCode() {
    const Handler recording[] = {nullptr, nullptr, RecordFailure};
    RecordingError error{recording};
    char16_t output[2]{};
    u_strFromUTF8_nid_postfix(output, 2, nullptr, "a", 1, &error.status);
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(error.Guest());
    Require(error.status == 0 && error.calls == 0, "success skips handler");

    u_strFromUTF8_nid_postfix(output, 2, nullptr, "ab", 2, &error.status);
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(error.Guest());
    Require(error.status == -124 && error.calls == 0, "warning skips handler");
    Require(_ZN6icu_689ErrorCode5resetEv_nid_postfix(error.Guest()) == -124 && error.status == 0, "reset warning");

    u_strFromUTF8_nid_postfix(output, 2, nullptr, "abc", 3, &error.status);
    Require(error.Named("U_BUFFER_OVERFLOW_ERROR") && error.status == 15, "overflow name preserves status");
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(error.Guest());
    Require(error.calls == 1 && error.lastError == 15 && error.status == 0 && error.vtable == recording,
            "override receives the object and resets only its status");

    error.status = 0x10113;
    Require(error.Named("U_NUMBER_SKELETON_SYNTAX_ERROR"), "last ICU 68 format error");
    for (std::int32_t code = 0x10114; code < 0x10200; ++code) {
        error.status = code;
        Require(error.Named(Bogus) && error.status == code, "ICU 68 format error limit");
    }
    error.status = 0x10200;
    Require(error.Named("U_BRK_INTERNAL_ERROR"), "first ICU 68 break iterator error");

    error.status = 1;
    _ZN6icu_689ErrorCodeD2Ev_nid_postfix(error.Guest());
    Require(error.calls == 1, "base destructor skips override");

    const Handler base[] = {nullptr, nullptr, _ZNK6icu_689ErrorCode13handleFailureEv_nid_postfix};
    RecordingError plain{base, 1};
    _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(plain.Guest());
    Require(plain.status == 1 && plain.vtable == base, "base handler preserves the object");
    _ZN6icu_689ErrorCodeD1Ev_nid_postfix(plain.Guest());
}

void Boundaries() {
    Require(Named(-130, Bogus) && Named(-129, Bogus) && Named(-128, "U_USING_FALLBACK_WARNING") && Named(-124, "U_STRING_NOT_TERMINATED_WARNING"), "warning start");
    Require(Named(-120, "U_PLUGIN_CHANGED_LEVEL_WARNING") && Named(-119, Bogus) && Named(-1, Bogus), "warning limit");
    Require(Named(0, "U_ZERO_ERROR") && Named(1, "U_ILLEGAL_ARGUMENT_ERROR") && Named(15, "U_BUFFER_OVERFLOW_ERROR"), "standard errors");
    Require(Named(31, "U_INPUT_TOO_LONG_ERROR") && Named(32, Bogus) && Named(0xffff, Bogus), "standard limit");
    Require(Named(0x10000, "U_BAD_VARIABLE_DEFINITION") && Named(0x10022, "U_INVALID_FUNCTION") && Named(0x10023, Bogus), "transliterator errors");
    Require(Named(0x10100, "U_UNEXPECTED_TOKEN") && Named(0x1010d, "U_DUPLICATE_KEYWORD") && Named(0x10120, "U_MF_BAD_OPTION") && Named(0x10121, Bogus), "format errors");
    Require(Named(0x10200, "U_BRK_INTERNAL_ERROR") && Named(0x10206, "U_BRK_VARIABLE_REDFINITION") && Named(0x1020d, "U_BRK_MALFORMED_RULE_TAG") && Named(0x1020e, Bogus), "break iterator errors");
    Require(Named(0x10300, "U_REGEX_INTERNAL_ERROR") && Named(0x10315, "U_REGEX_INVALID_CAPTURE_GROUP_NAME") && Named(0x10316, Bogus), "regular expression errors");
    Require(Named(0x10400, "U_STRINGPREP_PROHIBITED_ERROR") && Named(0x10408, "U_IDNA_DOMAIN_NAME_TOO_LONG_ERROR") && Named(0x10409, Bogus), "IDNA errors");
    Require(Named(0x10500, "U_PLUGIN_TOO_HIGH") && Named(0x10501, "U_PLUGIN_DIDNT_SET_LEVEL") && Named(0x10502, Bogus), "plugin errors");
    Require(Named(std::numeric_limits<std::int32_t>::min(), Bogus) && Named(std::numeric_limits<std::int32_t>::min() + 1, Bogus), "minimum extreme codes");
    Require(Named(std::numeric_limits<std::int32_t>::max(), Bogus) && Named(std::numeric_limits<std::int32_t>::max() - 1, Bogus), "maximum extreme codes");
}

void Coverage() {
    std::set<std::string> names;
    std::int32_t named = 0;
    const char* const bogusPtr = u_errorName_nid_postfix(-1);
    Require(bogusPtr != nullptr && std::strcmp(bogusPtr, Bogus) == 0, "bogus code string");
    for (std::int32_t code = -0x200; code < 0x10600; ++code) {
        const char* name = u_errorName_nid_postfix(code);
        Require(name != nullptr, "every code has a name");
        Require(name == u_errorName_nid_postfix(code), "names are static strings");
        if (std::strcmp(name, Bogus) == 0) {
            Require(name == bogusPtr, "every unknown code returns the shared bogus literal");
            continue;
        }
        ++named;
        Require(std::strncmp(name, "U_", 2) == 0, "names start with U_");
        names.insert(name);
    }
    Require(named == 156 && names.size() == 156, "156 distinct named codes");
}

}

int main() {
    Boundaries();
    Coverage();
    ErrorCode();
    return 0;
}
