#include "prx/libSceMetadataReaderWriter/libSceMetadataReaderWriter.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include "prx/libc/include/GuestHeap.hpp"

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libSceMetadataReaderWriter check failed at line %u\n", location.line());
    std::abort();
}

template <typename Callable>
bool ThrowsInvalidArgument(Callable&& callable) {
    try {
        callable();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template <typename Callable>
bool ThrowsInvalidArgumentWith(Callable&& callable, const char* text) {
    try {
        callable();
    } catch (const std::invalid_argument& error) {
        return std::string(error.what()).find(text) != std::string::npos;
    }
    return false;
}

template <typename Callable>
bool ThrowsGuestFault(Callable&& callable, const char* function) {
    try {
        callable();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strncmp(message, function, std::strlen(function)) == 0 && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

constexpr const char* ParserInterfaceC1 = "_ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_";
constexpr const char* ParserInterfaceC2 = "_ZN23sceMetadataReaderWriter15ParserInterfaceC2ERKS0_";
constexpr const char* GetFieldCount = "_ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv";
constexpr const char* ValueAssign = "_ZN23sceMetadataReaderWriter5ValueaSERS0_";

struct Fields {
    std::uint32_t reserved;
    std::uint32_t count;
};

struct Value {
    std::uint32_t type;
    std::uint32_t padding;
    std::uint64_t word;
    std::uint64_t payload;
};

static_assert(sizeof(Fields) == 0x8);
static_assert(sizeof(Value) == 0x18);

} // namespace

int main() {
    std::array<std::byte, 0x40> metadata;
    metadata.fill(std::byte{0x5A});
    const std::uint64_t noFields = 0;
    std::memcpy(metadata.data() + 0x28, &noFields, sizeof(noFields));
    Require(_ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(metadata.data()) == 0);

    Fields fields{0x11223344u, 7u};
    std::uint64_t pointer = reinterpret_cast<std::uint64_t>(&fields);
    std::memcpy(metadata.data() + 0x28, &pointer, sizeof(pointer));
    Require(_ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(metadata.data()) == 7);
    fields.count = 0;
    Require(_ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(metadata.data()) == 0);
    Require(ThrowsGuestFault([] { _ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(nullptr); }, GetFieldCount));

    std::array<std::byte, 0x38> source;
    for (std::size_t index = 0; index < source.size(); ++index) source[index] = static_cast<std::byte>(index + 1u);
    std::array<std::byte, 0x38> destination;
    destination.fill(std::byte{0xA5});
    _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(destination.data(), source.data());
    Require(destination == source);
    destination.fill(std::byte{0xA5});
    _ZN23sceMetadataReaderWriter15ParserInterfaceC2ERKS0_(destination.data(), source.data());
    Require(destination == source);
    _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(source.data(), source.data());
    Require(source[0] == std::byte{1});
    Require(ThrowsGuestFault([] { _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(nullptr, nullptr); }, ParserInterfaceC1));

    Value original{2u, 0xDEADBEEFu, 0x1122334455667788ull, 0x99AABBCCDDEEFF00ull};
    Value assigned{9u, 0xAAAA5555u, 0xBBBBCCCCDDDDEEEEull, 0x0123456789ABCDEFull};
    Require(_ZN23sceMetadataReaderWriter5ValueaSERS0_(&assigned, &original) == &assigned);
    Require(assigned.type == original.type);
    Require(assigned.padding == 0xAAAA5555u);
    Require(assigned.word == original.word);
    Require(assigned.payload == original.payload);

    Value self{3u, 1u, 2u, 3u};
    Require(_ZN23sceMetadataReaderWriter5ValueaSERS0_(&self, &self) == &self);
    Require(self.type == 3u && self.padding == 1u && self.word == 2u && self.payload == 3u);

    Value numeric{1u, 0x42u, 0x1234567890ABCDEFull, 0xCAFEBABEDEADBEEFull};
    Value target{};
    Require(_ZN23sceMetadataReaderWriter5ValueaSERS0_(&target, &numeric) == &target);
    Require(target.type == numeric.type && target.padding == 0u && target.word == numeric.word && target.payload == numeric.payload);

    Value invalid{4u, 0x11u, 0x22u, 0x33u};
    Value untouched{0u, 0u, 0u, 0xAAAAAAAA55555555ull};
    Require(_ZN23sceMetadataReaderWriter5ValueaSERS0_(&untouched, &invalid) == &untouched);
    Require(untouched.type == 4u && untouched.padding == 0u && untouched.word == 0x22u && untouched.payload == 0xAAAAAAAA55555555ull);

    Value zeroType{0u, 0x1234u, 0x5555AAAA5555AAAAull, 0x7777BBBB7777BBBBull};
    Value zeroTarget{};
    Require(_ZN23sceMetadataReaderWriter5ValueaSERS0_(&zeroTarget, &zeroType) == &zeroTarget);
    Require(zeroTarget.type == 0u && zeroTarget.word == zeroType.word && zeroTarget.payload == zeroType.payload);

    Value wideType{0xFFFFFFFFu, 0x77u, 0x88889999AAAABBBBull, 0xCCCCDDDDEEEEFFFFull};
    Value wideTarget{};
    Require(_ZN23sceMetadataReaderWriter5ValueaSERS0_(&wideTarget, &wideType) == &wideTarget);
    Require(wideTarget.type == 0xFFFFFFFFu && wideTarget.word == wideType.word && wideTarget.payload == 0u);

    Value readFailure{};
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter5ValueaSERS0_(&readFailure, reinterpret_cast<const void*>(1)); }, ValueAssign));
    Require(readFailure.type == 0u && readFailure.word == 0u && readFailure.payload == 0u);
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter5ValueaSERS0_(reinterpret_cast<void*>(1), &original); }, ValueAssign));
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter5ValueaSERS0_(&assigned, nullptr); }, ValueAssign));
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter5ValueaSERS0_(nullptr, &original); }, ValueAssign));
    Require(ThrowsGuestFault([] { _ZN23sceMetadataReaderWriter5ValueaSERS0_(nullptr, nullptr); }, ValueAssign));

    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter15ParserInterfaceC2ERKS0_(nullptr, source.data()); }, ParserInterfaceC2));
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter15ParserInterfaceC2ERKS0_(destination.data(), nullptr); }, ParserInterfaceC2));
    Require(ThrowsGuestFault([] { _ZN23sceMetadataReaderWriter15ParserInterfaceC2ERKS0_(nullptr, nullptr); }, ParserInterfaceC2));
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(reinterpret_cast<void*>(1), source.data()); }, ParserInterfaceC1));
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(destination.data(), reinterpret_cast<const void*>(1)); }, ParserInterfaceC1));
    {
        auto* source38 = static_cast<std::byte*>(GuestHeap::GuestHeapAllocate_nid_postfix(0x38));
        auto* destination38 = static_cast<std::byte*>(GuestHeap::GuestHeapAllocate_nid_postfix(0x38));
        Require(source38 != nullptr && destination38 != nullptr);
        for (std::size_t index = 0; index < 0x38; ++index) source38[index] = static_cast<std::byte>(index + 1u);
        std::memset(destination38, 0xA5, 0x38);
        _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(destination38, source38);
        Require(std::memcmp(destination38, source38, 0x38) == 0);
        GuestHeap::GuestHeapFree_nid_postfix(source38);
        GuestHeap::GuestHeapFree_nid_postfix(destination38);

        auto* source30 = static_cast<std::byte*>(GuestHeap::GuestHeapAllocate_nid_postfix(0x30));
        auto* destination30 = static_cast<std::byte*>(GuestHeap::GuestHeapAllocate_nid_postfix(0x38));
        Require(source30 != nullptr && destination30 != nullptr);
        for (std::size_t index = 0; index < 0x30; ++index) source30[index] = static_cast<std::byte>(index + 1u);
        std::memset(destination30, 0xA5, 0x38);
        _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(destination30, source30);
        Require(std::memcmp(destination30, source30, 0x30) == 0);
        Require(destination30[0x30] == std::byte{0xA5} && destination30[0x37] == std::byte{0xA5});
        GuestHeap::GuestHeapFree_nid_postfix(source30);
        GuestHeap::GuestHeapFree_nid_postfix(destination30);
    }

    std::memcpy(metadata.data() + 0x28, &pointer, sizeof(pointer));
    errno = 1234;
    Require(_ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(metadata.data()) == 0);
    Require(errno == 1234);
    pointer = reinterpret_cast<std::uint64_t>(&fields);
    fields.count = 5u;
    std::memcpy(metadata.data() + 0x28, &pointer, sizeof(pointer));
    errno = 4321;
    Require(_ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(metadata.data()) == 5);
    Require(errno == 4321);
    pointer = 1u;
    std::memcpy(metadata.data() + 0x28, &pointer, sizeof(pointer));
    errno = 5678;
    Require(ThrowsGuestFault([&] { _ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(metadata.data()); }, GetFieldCount));
    Require(errno == 5678);
    pointer = UINTPTR_MAX - 2u;
    std::memcpy(metadata.data() + 0x28, &pointer, sizeof(pointer));
    Require(ThrowsGuestFault([&] { _ZNK23sceMetadataReaderWriter8Metadata13getFieldCountEv(metadata.data()); }, GetFieldCount));

    errno = 2468;
    _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(destination.data(), source.data());
    Require(errno == 2468);
    errno = 1357;
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter15ParserInterfaceC1ERKS0_(nullptr, nullptr); }, ParserInterfaceC1));
    Require(errno == 1357);

    Value errnoValue{1u, 0u, 2u, 3u};
    Value errnoTarget{};
    errno = 9999;
    _ZN23sceMetadataReaderWriter5ValueaSERS0_(&errnoTarget, &errnoValue);
    Require(errno == 9999);
    errno = 1111;
    Require(ThrowsGuestFault([&] { _ZN23sceMetadataReaderWriter5ValueaSERS0_(nullptr, &errnoValue); }, ValueAssign));
    Require(errno == 1111);
    return 0;
}
