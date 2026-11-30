#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadStateExports.hpp"

using namespace NKWebKit::Tests;

namespace {

void CheckThread() {
    GuestObject<48> thread;
    for (const bool underlying : {false, true}) {
        for (const bool waiting : {false, true}) {
            thread.Put(42, waiting);
            thread.Put(43, underlying);
            Require(_ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(thread.Data(), nullptr) == (underlying && waiting));
        }
    }
    RequireInvalidArgument([] { _ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(nullptr, nullptr); });
}

void CheckCondition() {
    for (const auto construct : {_ZN3WTF24AutomaticThreadConditionC1Ev, _ZN3WTF24AutomaticThreadConditionC2Ev}) {
        GuestObject<32> condition;
        construct(condition.Data());
        Require(condition.Get<std::uint32_t>(0) == 1 && condition.bytes[4] == 0);
        for (std::size_t i = 5; i < 8; ++i) Require(condition.bytes[i] == Untouched);
        for (std::size_t i = 8; i < 24; ++i) Require(condition.bytes[i] == 0);
        Require(condition.bytes[24] == Untouched);
    }
}

void CheckIterator() {
    int impl = 0;
    for (const auto move : {_ZN3WTF10StringView16GraphemeClusters8IteratorC1EOS2_, _ZN3WTF10StringView16GraphemeClusters8IteratorC2EOS2_}) {
        GuestObject<16> source, target;
        source.Put<void*>(0, &impl);
        move(target.Data(), source.Data());
        Require(target.Get<void*>(0) == &impl && source.Get<void*>(0) == nullptr && target.bytes[8] == Untouched);
    }
}

}

int main() {
    CheckThread();
    CheckCondition();
    CheckIterator();
}
