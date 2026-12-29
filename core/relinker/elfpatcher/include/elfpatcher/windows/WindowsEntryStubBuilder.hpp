#ifndef ELFPATCHER_WINDOWS_ENTRYSTUBBUILDER_HPP
#define ELFPATCHER_WINDOWS_ENTRYSTUBBUILDER_HPP

#include <elfpatcher/windows/WindowsImportBuilder.hpp>
#include <set>

namespace Elfpatcher::Windows {

struct WindowsLazyStub {
    std::uint32_t TargetRva;
    std::uint32_t StubRva;
};

struct PeRelroRange {
    std::uint32_t Rva;
    std::uint32_t Size;
};

struct WindowsEntryStub {
    PeSection Data;
    PeSection Code;
    PeDirectory ExceptionDirectory;
    std::vector<WindowsLazyStub> LazyStubs;
};

class WindowsEntryStubBuilder {
public:
    WindowsEntryStub Build(std::uint32_t dataRva, std::uint32_t entryRva, const WindowsImports& nativeImports, const std::vector<std::string>& libraries, const std::vector<PeImport>& imports, const std::string& runPath, bool lazyBinding, bool dependencyDiagnostics, const std::vector<Domain::GuestRuntime>& guestModules = {}, const std::set<std::string>& unmatchedImportModules = {}, bool traceImports = false, const std::set<std::string>& executableModules = {}, const WindowsTlsLayout& tlsLayout = {}, const std::vector<PeRelroRange>& relroRanges = {}) const;
};

}

#endif
