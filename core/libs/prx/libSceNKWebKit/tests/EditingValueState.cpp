#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/EditingValueStateExports.hpp"

using namespace NKWebKit::Tests;

namespace {

void CheckCommand() {
    for (const auto construct : {_ZN7WebCore6Editor7CommandC1Ev, _ZN7WebCore6Editor7CommandC2Ev}) {
        GuestObject<48> command;
        construct(command.Data());
        Require(command.Get<void*>(0) == nullptr && command.Get<void*>(16) == nullptr && command.Get<void*>(24) == nullptr);
        for (std::size_t i = 8; i < 16; ++i) Require(command.bytes[i] == Untouched);
        for (std::size_t i = 32; i < 48; ++i) Require(command.bytes[i] == Untouched);
        RequireInvalidArgument([construct] { construct(nullptr); });
    }
}

void CheckSelection() {
    for (const auto construct : {_ZN7WebCore16VisibleSelectionC1Ev, _ZN7WebCore16VisibleSelectionC2Ev}) {
        GuestObject<112> selection;
        construct(selection.Data());
        for (std::size_t position = 0; position < 96; position += 16) {
            Require(selection.Get<void*>(position) == nullptr);
            Require(selection.Get<std::uint32_t>(position + 8) == 0);
            Require(selection.bytes[position + 12] == (Untouched & 0xf0));
        }
        Require(selection.bytes[96] == 1 && selection.bytes[97] == 0);
        Require(selection.bytes[98] == ((Untouched | 0x01) & ~0x02));
        Require(selection.bytes[99] == Untouched);
    }
}

void CheckCustomData() {
    for (const auto construct : {_ZN7WebCore20PasteboardCustomDataC1Ev, _ZN7WebCore20PasteboardCustomDataC2Ev}) {
        GuestObject<32> data;
        construct(data.Data());
        for (std::size_t i = 0; i < 24; ++i) Require(data.bytes[i] == 0);
        Require(data.bytes[24] == Untouched);
    }
    int origin = 0, entries = 0;
    for (const auto move : {_ZN7WebCore20PasteboardCustomDataC1EOS0_, _ZN7WebCore20PasteboardCustomDataC2EOS0_}) {
        GuestObject<32> source, target;
        source.Put<void*>(0, &origin);
        source.Put<void*>(8, &entries);
        source.Put<std::uint32_t>(16, 16);
        source.Put<std::uint32_t>(20, 3);
        move(target.Data(), source.Data());
        Require(target.Get<void*>(0) == &origin && target.Get<void*>(8) == &entries);
        Require(target.Get<std::uint32_t>(16) == 16 && target.Get<std::uint32_t>(20) == 3);
        for (std::size_t i = 0; i < 24; ++i) Require(source.bytes[i] == 0);
    }
    for (const auto construct : {_ZN7WebCore20PasteboardCustomDataC1EON3WTF6StringEONS1_6VectorINS0_5EntryELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE,
             _ZN7WebCore20PasteboardCustomDataC2EON3WTF6StringEONS1_6VectorINS0_5EntryELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE}) {
        GuestObject<32> target;
        GuestObject<8> string;
        GuestObject<16> vector;
        string.Put<void*>(0, &origin);
        vector.Put<void*>(0, &entries);
        vector.Put<std::uint32_t>(8, 8);
        vector.Put<std::uint32_t>(12, 2);
        construct(target.Data(), string.Data(), vector.Data());
        Require(target.Get<void*>(0) == &origin && target.Get<void*>(8) == &entries);
        Require(target.Get<std::uint32_t>(16) == 8 && target.Get<std::uint32_t>(20) == 2);
        Require(string.Get<void*>(0) == nullptr);
        for (std::size_t i = 0; i < 16; ++i) Require(vector.bytes[i] == 0);
    }
}

void CheckPath() {
    GuestObject<8> path;
    int cairo = 0;
    path.Put<void*>(0, nullptr);
    Require(_ZNK7WebCore4Path6isNullEv(path.Data()));
    path.Put<void*>(0, &cairo);
    Require(!_ZNK7WebCore4Path6isNullEv(path.Data()));
}

}

int main() {
    CheckCommand();
    CheckSelection();
    CheckCustomData();
    CheckPath();
}
