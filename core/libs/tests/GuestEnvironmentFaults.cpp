#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace {

char** storage = nullptr;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "guest environment faults: %s\n", message);
    std::abort();
}

template<class TAction>
void RequireFault(TAction action, const char* message) {
    char** const before = storage;
    bool faulted = false;
    try {
        action();
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted, message);
    Require(storage == before, "a fault replaced the table");
}

template<class T>
T* Place(GuardedBuffer& buffer, const T* values, std::size_t count) {
    T* const placed = buffer.At<T>(count);
    std::memcpy(placed, values, count * sizeof(T));
    return placed;
}

char* Place(GuardedBuffer& buffer, std::string_view text) {
    return Place(buffer, text.data(), text.size());
}

void RequireValue(const char* name, const char* expected) {
    errno = 73;
    const char* const value = getenv_nid_postfix(name);
    Require(value && std::strcmp(value, expected) == 0, "getenv value");
    std::string copy;
    Require(CopyGuestEnvironment_nid_no_patch(name, copy) && copy == expected, "copied value");
    Require(errno == 73, "a lookup changed errno");
}

void RequireAbsent(const char* name) {
    errno = 73;
    std::string copy = "unchanged";
    Require(getenv_nid_postfix(name) == nullptr, "getenv found an absent name");
    Require(!CopyGuestEnvironment_nid_no_patch(name, copy) && copy == "unchanged", "copy found an absent name");
    Require(errno == 73, "an absent lookup changed errno");
}

void RequireEveryAccessFaults(const char* name) {
    std::string added = std::string(name) + "=x";
    std::string copy = "unchanged";
    RequireFault([&] { getenv_nid_postfix(name); }, "getenv");
    RequireFault([&] { CopyGuestEnvironment_nid_no_patch(name, copy); }, "CopyGuestEnvironment");
    Require(copy == "unchanged", "a fault changed the copy");
    RequireFault([&] { setenv_nid_postfix(name, "x", 1); }, "setenv");
    RequireFault([&] { unsetenv_nid_postfix(name); }, "unsetenv");
    RequireFault([&] { putenv_nid_postfix(added.data()); }, "putenv");
}

void TextBeforeInaccessiblePage() {
    using namespace std::string_view_literals;
    GuardedBuffer value;
    GuardedBuffer bare;
    char last[] = "LAST=end";
    char* table[] = {Place(value, "EDGE=value\0"sv), Place(bare, "BARE\0"sv), last, nullptr};
    storage = table;
    RequireValue("EDGE", "value");
    RequireValue("LAST", "end");
    for (const char* name : {"EDG", "EDGE_", "EDGE_LONGER_THAN_THE_WHOLE_ENTRY", "BARE", "BAR", "BARE_", "edge"}) RequireAbsent(name);
}

void LongTextAcrossPages() {
    const std::string name(5000, 'N');
    const std::string value(9000, 'v');
    std::string entry = name + '=' + value;
    char* table[] = {entry.data(), nullptr};
    storage = table;
    RequireValue(name.c_str(), value.c_str());
    RequireAbsent((name + 'N').c_str());
    RequireAbsent(name.substr(1).c_str());
}

void InaccessibleText() {
    using namespace std::string_view_literals;
    GuardedBuffer buffer;
    char first[] = "FIRST=1";
    char* table[] = {first, Place(buffer, "HIDDEN=value\0"sv), nullptr};
    storage = table;
    RequireValue("HIDDEN", "value");
    buffer.NoAccess();
    RequireValue("FIRST", "1");
    RequireEveryAccessFaults("HIDDEN");
    RequireEveryAccessFaults("ABSENT");
    char* wild[] = {reinterpret_cast<char*>(std::uintptr_t{0x10}), nullptr};
    storage = wild;
    RequireEveryAccessFaults("ABSENT");
}

void FaultAfterMatchKeepsValue() {
    using namespace std::string_view_literals;
    GuardedBuffer buffer;
    char* empty[] = {nullptr};
    storage = empty;
    Require(setenv_nid_postfix("OWNED", "old", 1) == 0, "setenv of an owned value");
    char* table[] = {storage[0], Place(buffer, "HIDDEN=value\0"sv), nullptr};
    storage = table;
    buffer.NoAccess();
    RequireFault([] { setenv_nid_postfix("OWNED", "new", 1); }, "setenv past its match");
    RequireValue("OWNED", "old");
    RequireFault([] { unsetenv_nid_postfix("OWNED"); }, "unsetenv past its match");
    RequireValue("OWNED", "old");
}

void UnterminatedText() {
    using namespace std::string_view_literals;
    GuardedBuffer value;
    char* const entry = Place(value, "OPEN=value"sv);
    char* valueTable[] = {entry, nullptr};
    storage = valueTable;
    Require(getenv_nid_postfix("OPEN") == entry + 5, "getenv read the value");
    std::string copy;
    RequireFault([&] { CopyGuestEnvironment_nid_no_patch("OPEN", copy); }, "copy of an unterminated value");
    GuardedBuffer name;
    char* nameTable[] = {Place(name, "OPEN"sv), nullptr};
    storage = nameTable;
    RequireAbsent("OTHER");
    RequireEveryAccessFaults("OPEN");
    RequireEveryAccessFaults("OPENED");
}

void InaccessibleTable() {
    GuardedBuffer buffer;
    char first[] = "FIRST=1";
    char second[] = "SECOND=2";
    char* const entries[] = {first, second};
    storage = Place(buffer, entries, 2);
    RequireValue("SECOND", "2");
    RequireEveryAccessFaults("ABSENT");
    buffer.NoAccess();
    RequireEveryAccessFaults("FIRST");
}

void InaccessibleZone() {
    using namespace std::string_view_literals;
    GuardedBuffer buffer;
    char* table[] = {Place(buffer, "TZ=UTC0\0"sv), nullptr};
    char* empty[] = {nullptr};
    const std::int64_t timer = 0;
    storage = table;
    Require(localtime_nid_postfix(&timer) != nullptr, "localtime");
    buffer.NoAccess();
    RequireFault([&] { localtime_nid_postfix(&timer); }, "localtime with an inaccessible TZ");
    storage = empty;
    Require(localtime_nid_postfix(&timer) != nullptr, "localtime after a fault");
}

}

int main() {
    BindGuestEnvironment_nid_no_patch(&storage);
    char** const original = storage;
    TextBeforeInaccessiblePage();
    LongTextAcrossPages();
    InaccessibleText();
    FaultAfterMatchKeepsValue();
    UnterminatedText();
    InaccessibleTable();
    InaccessibleZone();
    storage = original;
    Require(setenv_nid_postfix("AFTER", "fault", 1) == 0, "setenv after the faults");
    RequireValue("AFTER", "fault");
    Require(unsetenv_nid_postfix("AFTER") == 0, "unsetenv after the faults");
    RequireAbsent("AFTER");
    BindGuestEnvironment_nid_no_patch(nullptr);
}
