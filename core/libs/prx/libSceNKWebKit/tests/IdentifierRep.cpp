#include "prx/libSceNKWebKit/include/IdentifierRepExports.hpp"

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <thread>

#include "prx/libSceNKWebKit/tests/GuestPages.hpp"

namespace {

using WebCore::IdentifierRep;
const auto Number = &_ZN7WebCore13IdentifierRep3getEi;
const auto Name = &_ZN7WebCore13IdentifierRep3getEPKc;
const auto Valid = &_ZN7WebCore13IdentifierRep7isValidEPS0_;

void Require(bool condition, std::source_location where = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "IdentifierRep check failed at line %u\n", static_cast<unsigned>(where.line()));
    std::abort();
}

void CheckNumbers() {
    Require(!Valid(nullptr));
    for (int value : {0, -1, 1, -2, INT_MIN, INT_MAX}) {
        auto* id = Number(value);
        Require(id && !id->isString && id->number == value);
        Require(Number(value) == id);
        Require(Valid(id) == (value != 0 && value != -1));
    }
    Require(!Valid(nullptr));
    Require(Number(-1) != Number(0));
    Require(Name("0") != Number(0) && Valid(Name("0")));
    Require(Name("-1") != Number(-1) && Valid(Name("-1")));
    Require(Name("1") != Number(1) && Valid(Number(1)));
    IdentifierRep foreign = *Number(1);
    Require(!Valid(&foreign));
}

void CheckNames() {
    Require(!Name(nullptr));
    auto* empty = Name("");
    Require(empty && empty->isString && empty->string && !*empty->string && Valid(empty));
    char input[] = "alpha\0ignored";
    auto* alpha = Name(input);
    input[0] = 'X';
    Require(alpha && alpha->isString && alpha->string && std::strcmp(alpha->string, "alpha") == 0);
    Require(Valid(alpha) && Name("alpha") == alpha && Name("Alpha") != alpha);
    Require(Name(alpha->string) == alpha);
    auto* number = Number(2);
    for (int i = 3; i < 130; ++i) {
        char key[16];
        std::snprintf(key, sizeof(key), "entry-%d", i);
        Require(Valid(Number(i)) && Valid(Name(key)));
    }
    Require(Number(2) == number && number->number == 2);
    Require(Name("alpha") == alpha && Name("") == empty && !Valid(Number(-1)) && !Valid(Number(0)));
}

void CheckAlias(const char* first, const char* second) {
    auto* id = Name(first);
    Require(id && Valid(id) && id->isString);
    Require(Name(second) == id && id->string && std::strcmp(id->string, first) == 0);
}

void CheckGuardedName() {
    GuestPages page;
    auto* name = reinterpret_cast<char*>(page.LastBytes(5));
    std::memcpy(name, "edge", 5);
    auto* id = Name(name);
    Require(id && Valid(id) && id == Name("edge"));
    name[4] = 'x';
    page.MakeReadOnly();
    Require(!Valid(reinterpret_cast<IdentifierRep*>(page.LastBytes(0))));
    bool rejected = false;
    try {
        Name(name);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && Name("edge") == id && std::strcmp(id->string, "edge") == 0);
}

}

int main() {
    CheckNumbers();
    CheckNames();
    CheckAlias("latin-\xe9", "latin-\xc3\xa9");
    CheckAlias("utf-\xc3\xa9", "utf-\xe9");
    CheckAlias("mixed-\xc3\xa9\xff", "mixed-\xc3\x83\xc2\xa9\xc3\xbf");
    Require(Name("mixed-\xc3\xa9\xff") != Name("mixed-\xc3\xa9\xc3\xbf"));
    CheckGuardedName();
    auto* id = Name("alpha");
    decltype(id) fromWorker = nullptr;
    std::thread worker([id, &fromWorker] {
        Require(Valid(id) && Name("alpha") == id);
        fromWorker = Name("worker-owned");
    });
    worker.join();
    Require(Valid(fromWorker) && Name("worker-owned") == fromWorker);
    return 0;
}
