#include "prx/libSceJsc/libSceJsc.hpp"
#include "prx/libc/include/Api.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>
#include <stdexcept>
#include <string>

using namespace Jsc::WtfAbi;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF::StackTrace check failed at line %d\n", line);
        std::exit(1);
    }
}

#define Require(value) Check((value), __LINE__)

std::set<void*> liveAllocations;
std::size_t lastAllocateSize = 0;
bool failNext = false;

void* TestAllocate(std::size_t size) {
    lastAllocateSize = size;
    if (failNext) {
        failNext = false;
        return nullptr;
    }
    void* pointer = std::malloc(size);
    std::memset(pointer, 0xa5, size);
    liveAllocations.insert(pointer);
    return pointer;
}

void TestDeallocate(void* pointer) {
    Require(liveAllocations.erase(pointer) == 1);
    std::free(pointer);
}

const PersistenceAllocator allocator{&TestAllocate, &TestDeallocate};

struct TestStream {
    const void* const* vtable;
    std::string* log;
};

void APS5_VABI Abort(TestStream*) {
    std::abort();
}

void APS5_VABI Vprintf(TestStream* self, const char* format, VaList* arguments) {
    char buffer[256];
    Require(vsnprintf_nid_postfix(buffer, sizeof(buffer), format, arguments) >= 0);
    *self->log += buffer;
}

const void* const testVtable[] = {
    reinterpret_cast<const void*>(&Abort),
    reinterpret_cast<const void*>(&Abort),
    reinterpret_cast<const void*>(&Vprintf),
    reinterpret_cast<const void*>(&Abort),
    reinterpret_cast<const void*>(&Abort),
    reinterpret_cast<const void*>(&Abort),
};

const void* const nullVprintfVtable[] = {
    reinterpret_cast<const void*>(&Abort),
    reinterpret_cast<const void*>(&Abort),
    nullptr,
};

std::string Pointer(const void* pointer) {
    char buffer[64];
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%p", pointer) > 0);
    return buffer;
}

std::string Frame(const char* indent, int number, const void* pointer) {
    char buffer[128];
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%s%-3d %p\n", indent, number, pointer) > 0);
    return buffer;
}

template<typename TException, typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
    } catch (const TException&) {
        return true;
    }
    return false;
}

StackTrace* Capture(int maxFrames, int framesToSkip) {
    StackTracePtr result{reinterpret_cast<StackTrace*>(0x1)};
    Require(_ZN3WTF10StackTrace17captureStackTraceEii(&result, maxFrames, framesToSkip) == &result);
    Require(result.pointer != nullptr);
    Require(liveAllocations.count(result.pointer) == 1);
    return result.pointer;
}

void TestCapture() {
    StackTrace* trace = Capture(5, 3);
    Require(lastAllocateSize == sizeof(StackTrace) + 4 * sizeof(void*));
    Require(trace->size == 0);
    Require(trace->capacity == 5);
    TestDeallocate(trace);

    trace = Capture(0, 0);
    Require(lastAllocateSize == sizeof(StackTrace));
    Require(trace->size == 0);
    Require(trace->capacity == 1);
    TestDeallocate(trace);

    trace = Capture(-7, -2);
    Require(lastAllocateSize == sizeof(StackTrace));
    Require(trace->capacity == 1);
    TestDeallocate(trace);

    Require(Throws<std::invalid_argument>([] { _ZN3WTF10StackTrace17captureStackTraceEii(nullptr, 4, 0); }));
    failNext = true;
    StackTracePtr result{};
    Require(Throws<std::bad_alloc>([&] { _ZN3WTF10StackTrace17captureStackTraceEii(&result, 4, 0); }));
    Require(result.pointer == nullptr);
    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    Require(Throws<std::runtime_error>([&] { _ZN3WTF10StackTrace17captureStackTraceEii(&result, 4, 0); }));
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
    Require(liveAllocations.empty());
}

void TestDemangle() {
    OptionalDemangleEntry entry{};
    std::memset(&entry, 0x5a, sizeof(entry));
    entry.hasValue = true;
    Require(_ZN3WTF10StackTrace8demangleEPv(&entry, reinterpret_cast<void*>(&TestDemangle)) == &entry);
    Require(!entry.hasValue);
    const auto* bytes = reinterpret_cast<const unsigned char*>(&entry);
    for (std::size_t i = 1; i < sizeof(entry); ++i) Require(bytes[i] == 0x5a);
    entry.hasValue = true;
    Require(_ZN3WTF10StackTrace8demangleEPv(&entry, nullptr) == &entry);
    Require(!entry.hasValue);
    Require(Throws<std::invalid_argument>([] { _ZN3WTF10StackTrace8demangleEPv(nullptr, nullptr); }));
}

void TestDump() {
    std::string log;
    TestStream stream{testVtable, &log};
    auto* out = reinterpret_cast<PrintStream*>(&stream);

    StackTrace* captured = Capture(8, 0);
    _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(captured, out, "  ");
    Require(log.empty());
    TestDeallocate(captured);

    void* frames[] = {reinterpret_cast<void*>(0x1234), nullptr, reinterpret_cast<void*>(0xfedcba98)};
    StackTrace borrowed{};
    borrowed.size = 3;
    borrowed.capacity = 0;
    borrowed.borrowedStack = frames;
    _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(&borrowed, out, ">> ");
    Require(log == Frame(">> ", 1, frames[0]) + Frame(">> ", 2, frames[1]) + Frame(">> ", 3, frames[2]));
    Require(log.find(">> 1   " + Pointer(frames[0]) + "\n") == 0);

    log.clear();
    alignas(StackTrace) unsigned char storage[sizeof(StackTrace) + sizeof(void*)];
    auto* inlineTrace = reinterpret_cast<StackTrace*>(storage);
    inlineTrace->size = 2;
    inlineTrace->capacity = 2;
    inlineTrace->stack[0] = reinterpret_cast<void*>(0xabc);
    void* second = reinterpret_cast<void*>(0xdef);
    std::memcpy(storage + offsetof(StackTrace, stack) + sizeof(void*), &second, sizeof(second));
    _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(inlineTrace, out, nullptr);
    Require(log == Frame("", 1, reinterpret_cast<void*>(0xabc)) + Frame("", 2, second));

    log.clear();
    StackTrace negative{};
    negative.size = -4;
    negative.capacity = 0;
    negative.borrowedStack = nullptr;
    _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(&negative, out, "");
    Require(log.empty());

    StackTrace missingStack{};
    missingStack.size = 1;
    missingStack.capacity = 0;
    missingStack.borrowedStack = nullptr;
    Require(Throws<std::invalid_argument>([&] { _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(&missingStack, out, ""); }));

    TestStream nullSlot{nullVprintfVtable, &log};
    Require(Throws<std::invalid_argument>([&] { _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(&borrowed, reinterpret_cast<PrintStream*>(&nullSlot), ""); }));
    TestStream nullVtable{nullptr, &log};
    Require(Throws<std::invalid_argument>([&] { _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(&borrowed, reinterpret_cast<PrintStream*>(&nullVtable), ""); }));
    _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(&negative, reinterpret_cast<PrintStream*>(&nullVtable), "");
    Require(Throws<std::invalid_argument>([&] { _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(&borrowed, nullptr, ""); }));
    Require(Throws<std::invalid_argument>([&] { _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(nullptr, out, ""); }));
    Require(liveAllocations.empty());
}

} // namespace

int main() {
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
    TestCapture();
    TestDemangle();
    TestDump();
    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    return 0;
}
