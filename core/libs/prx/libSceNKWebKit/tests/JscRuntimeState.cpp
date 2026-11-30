#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/JscRuntimeStateExports.hpp"

using namespace NKWebKit::Tests;

namespace {

void CheckMarks() {
    static GuestObject<16384> block;
    GuestObject<512> vm;
    GuestObject<96> handle;
    block.Put<void*>(16080 + 8, vm.Data());
    handle.Put<void*>(88, block.Data());
    vm.Put<std::uint32_t>(360, 5);
    for (const std::uint32_t version : {5u, 4u, 0u}) {
        block.Put(16080 + 32, version);
        Require(_ZN3JSC11MarkedBlock13areMarksStaleEv(block.Data()) == (version != 5));
        Require(_ZN3JSC11MarkedBlock6Handle13areMarksStaleEv(handle.Data()) == (version != 5));
    }
    RequireInvalidArgument([] { _ZN3JSC11MarkedBlock13areMarksStaleEv(nullptr); });
}

void CheckCells() {
    GuestObject<16> cell;
    for (unsigned type = 0; type < 256; ++type) {
        cell.Put(5, static_cast<std::uint8_t>(type));
        Require(_ZN3JSC6JSCell9getObjectEv(cell.Data()) == (type >= 23 ? cell.Data() : nullptr));
    }
}

void CheckRuntime() {
    Require(_ZN3JSC11FuzzerAgent13getPredictionEPNS_9CodeBlockERKNS_10CodeOriginEm(nullptr, nullptr, nullptr, 0x1234567890ull) == 0x1234567890ull);

    GuestObject<640> globalObject;
    int object = 0, function = 0;
    globalObject.Put<void*>(600, &object);
    globalObject.Put<void*>(608, &function);
    Require(_ZN3JSC8Bindings13RuntimeObject15createPrototypeERNS_2VMERNS_14JSGlobalObjectE(nullptr, globalObject.Data()) == &object);
    Require(_ZN3JSC13RuntimeMethod15createPrototypeERNS_2VMERNS_14JSGlobalObjectE(nullptr, globalObject.Data()) == &function);
}

}

int main() {
    CheckMarks();
    CheckCells();
    CheckRuntime();
}
