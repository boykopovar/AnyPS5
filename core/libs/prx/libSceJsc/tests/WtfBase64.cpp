#include "prx/libSceJsc/include/WtfBase64Exports.hpp"
#include "prx/libSceJsc/include/WtfSha1Exports.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace Jsc::WtfAbi;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF base64URLDecode check failed at line %d\n", line);
        std::exit(1);
    }
}

std::set<void*> liveAllocations;
unsigned allocateCalls = 0;
unsigned deallocateCalls = 0;
std::size_t lastAllocateSize = 0;
bool failNext = false;

void* TestAllocate(std::size_t size) {
    ++allocateCalls;
    lastAllocateSize = size;
    if (failNext) {
        failNext = false;
        return nullptr;
    }
    void* ptr = std::malloc(size);
    liveAllocations.insert(ptr);
    return ptr;
}

void TestDeallocate(void* ptr) {
    ++deallocateCalls;
    Check(liveAllocations.erase(ptr) == 1, __LINE__);
    std::free(ptr);
}

const PersistenceAllocator allocator{&TestAllocate, &TestDeallocate};

struct Text {
    StringImpl impl;
    StringHandle string;
};

Text Make8(const char* text) {
    Text value{{1, static_cast<unsigned>(std::strlen(text)), text, StringImplFlag8Bit}, {}};
    return value;
}

Text Make16(const std::u16string& text) {
    Text value{{1, static_cast<unsigned>(text.size()), text.data(), 0}, {}};
    return value;
}

bool Decode(Text text, CharVector& vector, bool isSigned = false) {
    text.string.impl = &text.impl;
    return _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&text.string, {&vector, isSigned});
}

bool Holds(const CharVector& vector, const char* expected) {
    const std::size_t length = std::strlen(expected);
    return vector.size == length && (!length || std::memcmp(vector.buffer, expected, length) == 0);
}

template<typename Exception, typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

void Release(CharVector& vector) {
    if (vector.buffer) TestDeallocate(vector.buffer);
    vector = {};
}

template<typename Function>
bool GuestFaults(Function function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        const std::string_view message = error.what();
        return message.find("faults on") != std::string_view::npos;
    }
    return false;
}

void CheckGuestPointerGuards() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* const pages = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(pages != nullptr, __LINE__);
    DWORD previous = 0;
    Check(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, __LINE__);
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* const mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Check(mapped != MAP_FAILED, __LINE__);
    auto* const pages = static_cast<std::uint8_t*>(mapped);
    Check(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0, __LINE__);
#endif
    const auto* const unmappedHandle = reinterpret_cast<const StringHandle*>(static_cast<std::uintptr_t>(0x10));
    auto* const unmappedImpl = reinterpret_cast<StringImpl*>(static_cast<std::uintptr_t>(0x10));
    auto* const unmappedVector = reinterpret_cast<CharVector*>(static_cast<std::uintptr_t>(0x10));

    CharVector vector{};
    vector.buffer = static_cast<std::uint8_t*>(TestAllocate(32));
    vector.capacity = 32;
    vector.size = 4;
    void* const originalBuffer = vector.buffer;
    const unsigned allocBefore = allocateCalls;
    const unsigned freeBefore = deallocateCalls;

    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(unmappedHandle, {&vector, false});
    }) && errno == 73, __LINE__);
    Check(vector.buffer == originalBuffer && allocateCalls == allocBefore && deallocateCalls == freeBefore, __LINE__);

    StringHandle badImpl{unmappedImpl};
    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&badImpl, {&vector, false});
    }) && errno == 73, __LINE__);
    Check(vector.buffer == originalBuffer && allocateCalls == allocBefore && deallocateCalls == freeBefore, __LINE__);

    Text unmappedChars = Make8("Zm9v");
    unmappedChars.impl.data = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10));
    unmappedChars.string.impl = &unmappedChars.impl;
    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&unmappedChars.string, {&vector, false});
    }) && errno == 73, __LINE__);
    Check(vector.buffer == originalBuffer && allocateCalls == allocBefore && deallocateCalls == freeBefore, __LINE__);

    Text unmappedHuge{{1, 0x7fffffffu, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10)), StringImplFlag8Bit}, {}};
    unmappedHuge.string.impl = &unmappedHuge.impl;
    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&unmappedHuge.string, {&vector, false});
    }) && errno == 73, __LINE__);
    Check(vector.buffer == originalBuffer && allocateCalls == allocBefore && deallocateCalls == freeBefore, __LINE__);

    std::memcpy(pages + pageSize - 2, "Zm", 2);
    Text straddle8{{1, 4, pages + pageSize - 2, StringImplFlag8Bit}, {}};
    straddle8.string.impl = &straddle8.impl;
    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&straddle8.string, {&vector, false});
    }) && errno == 73, __LINE__);
    Check(vector.buffer == originalBuffer && allocateCalls == allocBefore && deallocateCalls == freeBefore, __LINE__);

    const char16_t wideInput[4] = {u'Z', u'm', u'9', u'v'};
    std::memcpy(pages + pageSize - 4, wideInput, 4);
    Text straddle16{{1, 4, pages + pageSize - 4, 0}, {}};
    straddle16.string.impl = &straddle16.impl;
    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&straddle16.string, {&vector, false});
    }) && errno == 73, __LINE__);
    Check(vector.buffer == originalBuffer && allocateCalls == allocBefore && deallocateCalls == freeBefore, __LINE__);

    Text valid = Make8("Zm9v");
    valid.string.impl = &valid.impl;
    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&valid.string, {unmappedVector, false});
    }) && errno == 73, __LINE__);

    auto* const readOnlyVector = reinterpret_cast<CharVector*>(pages + pageSize * 2);
    *readOnlyVector = vector;
#ifdef _WIN32
    Check(VirtualProtect(pages + pageSize * 2, pageSize, PAGE_READONLY, &previous) != 0, __LINE__);
#else
    Check(mprotect(pages + pageSize * 2, pageSize, PROT_READ) == 0, __LINE__);
#endif
    errno = 73;
    Check(GuestFaults([&] {
        _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&valid.string, {readOnlyVector, false});
    }) && errno == 73, __LINE__);
    Check(readOnlyVector->buffer == originalBuffer && allocateCalls == allocBefore && deallocateCalls == freeBefore, __LINE__);
    Check(liveAllocations.count(originalBuffer) == 1, __LINE__);

    std::memcpy(pages + pageSize - 4, "Zm9v", 4);
    Text exact8{{1, 4, pages + pageSize - 4, StringImplFlag8Bit}, {}};
    exact8.string.impl = &exact8.impl;
    CharVector decoded8{};
    errno = 73;
    Check(_ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&exact8.string, {&decoded8, false}) && errno == 73, __LINE__);
    Check(Holds(decoded8, "foo"), __LINE__);
    Release(decoded8);

    std::memcpy(pages + pageSize - sizeof(wideInput), wideInput, sizeof(wideInput));
    Text exact16{{1, 4, pages + pageSize - sizeof(wideInput), 0}, {}};
    exact16.string.impl = &exact16.impl;
    CharVector decoded16{};
    errno = 73;
    Check(_ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&exact16.string, {&decoded16, false}) && errno == 73, __LINE__);
    Check(Holds(decoded16, "foo"), __LINE__);
    Release(decoded16);

    Release(vector);
#ifdef _WIN32
    Check(VirtualFree(pages, 0, MEM_RELEASE) != 0, __LINE__);
#else
    Check(munmap(mapped, pageSize * 3) == 0, __LINE__);
#endif
}

}

int main() {
    RegisterPersistenceAllocator_nid_no_patch(&allocator);

    {
        const struct {
            const char* encoded;
            const char* decoded;
        } cases[] = {
            {"Zg", "f"},
            {"Zg==", "f"},
            {"Zm8", "fo"},
            {"Zm8=", "fo"},
            {"Zm9v", "foo"},
            {"Zm9vYg", "foob"},
            {"Zm9vYmE", "fooba"},
            {"Zm9vYmFy", "foobar"},
            {"aGVsbG8sIHdvcmxkIQ", "hello, world!"},
            {"Zg=", "f"},
            {"Zg===", "f"},
        };
        for (const auto& item : cases) {
            CharVector vector{};
            Check(Decode(Make8(item.encoded), vector), __LINE__);
            Check(Holds(vector, item.decoded), __LINE__);
            const std::size_t length = std::strlen(item.encoded);
            Check(vector.capacity == (length > 16 ? length : 16), __LINE__);
            Release(vector);
        }
    }

    {
        CharVector vector{};
        Check(Decode(Make8("-_-_"), vector), __LINE__);
        const std::uint8_t expected[] = {0xFB, 0xFF, 0xBF};
        Check(vector.size == 3 && std::memcmp(vector.buffer, expected, 3) == 0, __LINE__);
        Release(vector);

        Check(!Decode(Make8("+/+/"), vector), __LINE__);
        Check(vector.size == 0 && vector.capacity == 16, __LINE__);
        Release(vector);
    }

    {
        CharVector vector{};
        const std::string longText(40, 'A');
        Check(Decode(Make8(longText.c_str()), vector), __LINE__);
        Check(vector.size == 30 && vector.capacity == 40, __LINE__);
        for (unsigned i = 0; i < 30; ++i) Check(vector.buffer[i] == 0, __LINE__);
        Release(vector);
    }

    {
        CharVector vector{};
        Check(!Decode(Make8("Zm9v YmFy"), vector), __LINE__);
        const std::uint8_t sextets[] = {0x19, 0x26, 0x3D, 0x2F};
        Check(vector.size == 4 && std::memcmp(vector.buffer, sextets, 4) == 0, __LINE__);
        Release(vector);

        Check(!Decode(Make8("Zm9v\nYmFy"), vector), __LINE__);
        Release(vector);
        Check(!Decode(Make8("Zg=A"), vector), __LINE__);
        Check(vector.size == 2, __LINE__);
        Release(vector);
        Check(!Decode(Make8("Z"), vector), __LINE__);
        Check(vector.size == 1, __LINE__);
        Release(vector);
        Check(!Decode(Make8("Zm9vY"), vector), __LINE__);
        Release(vector);
        Check(!Decode(Make8("=="), vector), __LINE__);
        Check(vector.size == 0 && vector.capacity == 16, __LINE__);
        Release(vector);
    }

    {
        CharVector vector{};
        Check(Decode(Make16(u"Zm9vYmFy"), vector, true), __LINE__);
        Check(Holds(vector, "foobar"), __LINE__);
        Release(vector);

        Check(!Decode(Make16(u"Z\u0141=="), vector), __LINE__);
        Check(vector.size == 1, __LINE__);
        Release(vector);
    }

    {
        CharVector vector{};
        vector.buffer = static_cast<std::uint8_t*>(TestAllocate(64));
        vector.capacity = 64;
        vector.size = 7;
        void* old = vector.buffer;
        const unsigned freedBefore = deallocateCalls;
        Check(Decode(Make8(""), vector), __LINE__);
        Check(deallocateCalls == freedBefore + 1 && !liveAllocations.count(old), __LINE__);
        Check(!vector.buffer && vector.capacity == 0 && vector.size == 0, __LINE__);

        Text nullString{};
        Check(_ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&nullString.string, {&vector, false}), __LINE__);
        Check(!vector.buffer && vector.size == 0, __LINE__);
    }

    {
        CharVector vector{};
        failNext = true;
        Check(Throws<std::bad_alloc>([&] { Decode(Make8("Zm9v"), vector); }), __LINE__);
        Check(!vector.buffer && vector.size == 0, __LINE__);
        Check(Throws<std::invalid_argument>([&] {
            _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(nullptr, {&vector, false});
        }), __LINE__);
        Text text = Make8("Zm9v");
        text.string.impl = &text.impl;
        Check(Throws<std::invalid_argument>([&] {
            _ZN3WTF15base64URLDecodeERKNS_6StringENS_33SignedOrUnsignedCharVectorAdapterE(&text.string, {nullptr, false});
        }), __LINE__);
    }

    CheckGuestPointerGuards();

    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    {
        CharVector vector{};
        Check(Decode(Make8(""), vector), __LINE__);
        Check(Throws<std::runtime_error>([&] { Decode(Make8("Zm9v"), vector); }), __LINE__);
        Check(!vector.buffer && vector.size == 0, __LINE__);
    }

    Check(liveAllocations.empty(), __LINE__);
    std::puts("jsc_wtf_base64: all checks passed");
    return 0;
}
