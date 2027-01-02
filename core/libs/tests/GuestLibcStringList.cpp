#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#include "GuardedBuffer.hpp"

#define Require(condition) do { if (!(condition)) { std::fprintf(stderr, "stringlist: line %d: %s\n", __LINE__, #condition); std::abort(); } } while (0)

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    StringList* list = sl_init_nid_postfix();
    Require(list != nullptr);
    Require(list->sl_cur == 0 && list->sl_max == 20);
    Require(sl_find_nid_postfix(list, "absent") == nullptr);
    Require(sl_find_nid_postfix(list, nullptr) == nullptr);

    char* stored[45];
    for (int i = 0; i < 45; ++i) {
        const std::string text = "entry" + std::to_string(i);
        stored[i] = strdup_nid_postfix(text.c_str());
        Require(stored[i] != nullptr);
        Require(sl_add_nid_postfix(list, stored[i]) == 0);
    }
    Require(list->sl_cur == 45);
    Require(list->sl_max == 60);
    for (int i = 0; i < 45; ++i) {
        const std::string text = "entry" + std::to_string(i);
        Require(sl_find_nid_postfix(list, text.c_str()) == stored[i]);
    }
    Require(sl_find_nid_postfix(list, "entry45") == nullptr);
    Require(sl_find_nid_postfix(nullptr, "entry0") == nullptr);
    sl_free_nid_postfix(list, 1);
    sl_free_nid_postfix(nullptr, 1);

    StringList* borrowed = sl_init_nid_postfix();
    Require(borrowed != nullptr);
    char name[] = "borrowed";
    Require(sl_add_nid_postfix(borrowed, name) == 0);
    Require(sl_find_nid_postfix(borrowed, "borrowed") == name);

    auto faults = [](auto&& call, const char* exportName, const char* what) {
        (void)what;
        errno = 71;
        try {
            call();
        } catch (const std::runtime_error& error) {
            const std::string message = error.what();
            Require(message.starts_with(exportName) && message.find("faults on") != std::string::npos && errno == 71);
            return;
        }
        Require(false);
    };
    faults([&] { sl_add_nid_postfix(reinterpret_cast<StringList*>(0x10), name); },
           "sl_add_nid_postfix", "sl_add faults on an unreadable list");
    faults([&] { sl_free_nid_postfix(reinterpret_cast<StringList*>(0x10), 1); },
           "sl_free_nid_postfix", "sl_free faults on an unreadable list");
    faults([&] { sl_find_nid_postfix(reinterpret_cast<StringList*>(0x10), "borrowed"); },
           "sl_find_nid_postfix", "sl_find faults on an unreadable list");
    faults([&] { sl_find_nid_postfix(borrowed, reinterpret_cast<const char*>(0x10)); },
           "sl_find_nid_postfix", "sl_find faults on an unreadable name");
    {
        StringList probe{};
        char wanted[] = "borrowed";
        probe.sl_str = reinterpret_cast<char**>(0x10);
        probe.sl_max = 20;
        probe.sl_cur = 1;
        faults([&] { sl_find_nid_postfix(&probe, wanted); },
               "sl_find_nid_postfix", "sl_find faults on an unreadable element array");
        faults([&] { sl_free_nid_postfix(&probe, 1); },
               "sl_free_nid_postfix", "sl_free faults on an unreadable element array");
        probe.sl_cur = 0;
        faults([&] { sl_add_nid_postfix(&probe, wanted); },
               "sl_add_nid_postfix", "sl_add faults on an unreadable element array");
    }
    {
        char* elements[1] = {reinterpret_cast<char*>(0x10)};
        StringList probe{};
        char wanted[] = "borrowed";
        probe.sl_str = elements;
        probe.sl_max = 1;
        probe.sl_cur = 1;
        faults([&] { sl_find_nid_postfix(&probe, wanted); },
               "sl_find_nid_postfix", "sl_find faults on an unreadable stored string");
    }
    {
        GuardedBuffer headerPage;
        GuardedBuffer arrayPage;
        auto* header = headerPage.At<StringList>(1);
        auto* entries = arrayPage.At<char*>(21);
        char rolled[] = "rolled";
        for (std::size_t index = 0; index < 21; ++index) entries[index] = nullptr;
        entries[20] = rolled;
        header->sl_str = entries;
        header->sl_max = 21;
        header->sl_cur = 20;
        headerPage.ReadOnly();
        faults([&] { sl_add_nid_postfix(header, rolled); },
               "sl_add_nid_postfix", "sl_add faults on an unwritable list before it grows the array");
        Require(header->sl_str == entries && header->sl_max == 21 && header->sl_cur == 20);
    }
    {
        GuardedBuffer arrayPage;
        auto* entries = arrayPage.At<char*>(21);
        char rolled[] = "rolled";
        for (std::size_t index = 0; index < 21; ++index) entries[index] = nullptr;
        StringList header{};
        header.sl_str = entries;
        header.sl_max = 21;
        header.sl_cur = 20;
        arrayPage.ReadOnly();
        faults([&] { sl_add_nid_postfix(&header, rolled); },
               "sl_add_nid_postfix", "sl_add faults on an unwritable array before it grows it");
        Require(header.sl_str == entries && header.sl_max == 21 && header.sl_cur == 20);
    }
    sl_free_nid_postfix(borrowed, 0);

    StringList* longList = sl_init_nid_postfix();
    Require(longList != nullptr);
    const std::string longText(65537, 'x');
    char* storedLong = strdup_nid_postfix(longText.c_str());
    Require(storedLong != nullptr);
    Require(sl_add_nid_postfix(longList, storedLong) == 0);
    Require(sl_find_nid_postfix(longList, longText.c_str()) == storedLong);
    sl_free_nid_postfix(longList, 1);
    return 0;
}
