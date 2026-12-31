#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

std::uint32_t programVersion;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Page context menu check failed at line %u for version %08x\n", static_cast<unsigned>(location.line()), programVersion);
    std::abort();
}

template <typename TException, typename TCall>
bool Throws(TCall call) {
    try {
        call();
    } catch (const TException&) {
        return true;
    }
    return false;
}

void TestProgram(bool checksSuspension) {
    const auto page = NKWebKit::Make<NKWebKit::Page>();
    const void* const pageRef = page.Get();
    const auto* const unreadable = reinterpret_cast<const void*>(std::uintptr_t{16});
    for (const void* target : {pageRef, static_cast<const void*>(nullptr)}) {
        for (const void* client : {static_cast<const void*>(nullptr), unreadable}) WKPageSetPageContextMenuClient(target, client);
    }
    page->isSuspended = true;
    Require(Throws<std::logic_error>([&] { WKPageSetPageContextMenuClient(pageRef, nullptr); }) == checksSuspension);
    page->isSuspended = false;
    const auto text = NKWebKit::Make<NKWebKit::String>(std::u16string());
    Require(Throws<std::invalid_argument>([&] { WKPageSetPageContextMenuClient(text.Get(), nullptr); }) == checksSuspension);
}

}  // namespace

int main() {
    struct Program {
        std::uint32_t version;
        bool checksSuspension;
    };
    constexpr Program kPrograms[] = {{0, true}, {0x03000000, false}, {0x05ffffff, false}, {0x06000000, true}, {0x08600000, true}, {0x09000000, true}, {0x13400000, true}, {0, true}};
    for (const auto& [version, checksSuspension] : kPrograms) {
        programVersion = version;
        ProgramSdkVersion::Set(version);
        TestProgram(checksSuspension);
    }
    return 0;
}
