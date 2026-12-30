#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

struct Item {
    int name;
    unsigned hash;
};

struct ItemTraits {
    using Entry = Item;
    using Key = Item;

    static bool IsEmpty(const Item& item) { return item.name == 0; }
    static bool IsDeleted(const Item& item) { return item.name == -1; }
    static void MarkDeleted(Item& item) { item = {-1, 0}; }
    static const Item& KeyOf(const Item& item) { return item; }
    static void Store(Item& item, const Item& key) { item = key; }
    static unsigned Hash(const Item& key) { return key.hash; }
    static bool Matches(const Item& item, const Item& key) { return item.name == key.name; }
};

using Table = NKWebKit::WtfAbi::HashTable<ItemTraits>;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "WTF hash table check failed at line %d\n", line);
    std::abort();
}

#define Require(...) Check((__VA_ARGS__), __LINE__)

std::vector<int> Names(const Table& table) {
    std::vector<int> names;
    for (unsigned index = 0; index < table.TableSize(); ++index) names.push_back(table.table[index].name);
    return names;
}

void TestProbeOrder() {
    Table table;
    for (int name = 1; name <= 5; ++name) Require(table.Add({name, 1}).isNewEntry);
    Require(Names(table) == std::vector{4, 1, 0, 3, 0, 5, 2, 0});
    for (int name = 1; name <= 5; ++name) Require(table.Find({name, 1})->name == name && !table.Add({name, 1}).isNewEntry);
    Require(!table.Find({6, 1}) && !table.Find({6, 7}));

    const Item* const sixth = table.Add({6, 1}).entry;
    Require(sixth == table.table + 11);
    Require(Names(table) == std::vector{3, 4, 0, 0, 0, 5, 1, 0, 0, 0, 2, 6, 0, 0, 0, 0});

    table.Remove(table.Find({1, 1}));
    table.Remove(table.Find({3, 1}));
    Require(table.KeyCount() == 4 && table.DeletedCount() == 2 && table.Find({2, 1})->name == 2);
    const Item* const seventh = table.Add({7, 1}).entry;
    Require(seventh == table.table && table.DeletedCount() == 1);
    table.Destroy();
}

void TestProbeOrderOfOtherHashes() {
    const struct {
        unsigned hash;
        std::vector<int> names;
    } rows[] = {
        {7, {4, 0, 2, 5, 0, 3, 0, 1}},
        {0xdeadbeef, {4, 0, 2, 5, 0, 3, 0, 1}},
        {0x00ffffff, {0, 3, 0, 5, 2, 0, 4, 1}},
        {0x80000001, {0, 1, 2, 3, 4, 5, 0, 0}},
    };
    for (const auto& row : rows) {
        Table table;
        for (int name = 1; name <= 5; ++name) table.Add({name, row.hash});
        Require(Names(table) == row.names);
        table.Destroy();
    }
}

}

int main() {
    TestProbeOrder();
    TestProbeOrderOfOtherHashes();
    std::puts("WTF hash table tests passed");
    return 0;
}
