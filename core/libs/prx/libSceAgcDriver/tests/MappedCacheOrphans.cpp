#include "prx/libSceAgcDriver/Graphics/src/MappedCacheFile.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>

namespace {

using AgcDriver::Graphics::MappedCacheFile;

void Check(bool value, const char* reason) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", reason);
    std::fflush(stderr);
    std::_Exit(1);
}

bool HasTemporary(const std::filesystem::path& directory) {
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().filename().string().find(".tmp") != std::string::npos) return true;
    }
    return false;
}

PROCESS_INFORMATION StartMappedChild(const std::filesystem::path& root, DWORD flags) {
    std::wstring self(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
    Check(size != 0 && size < self.size(), "could not locate the test executable");
    self.resize(size);
    auto command = L"\"" + self + L"\" mapped-orphan-child";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    Check(CreateProcessW(self.c_str(), command.data(), nullptr, nullptr, FALSE, flags, nullptr, root.c_str(), &startup, &process) != 0,
          "could not start the mapped save owner");
    return process;
}

void FinishMappedChild(const PROCESS_INFORMATION& process, DWORD expectedCode) {
    auto stopped = WaitForSingleObject(process.hProcess, 5000);
    if (stopped != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 7);
        stopped = WaitForSingleObject(process.hProcess, 5000);
    }
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Check(stopped == WAIT_OBJECT_0 && code == expectedCode, "the mapped save owner did not exit as expected");
}

int RunMappedOrphan(const std::filesystem::path& root) {
    const auto child = StartMappedChild(root, 0);
    FinishMappedChild(child, 3);
    Check(!HasTemporary(root), "a process that ended during a mapped save left its temporary file");
    auto kept = MappedCacheFile::Create(root / "committed", 8192, 4096, {});
    Check(kept != nullptr, "could not create a mapped save");
    std::memset(kept->Data(), 0x6b, 8192);
    Check(kept->Commit(8192), "could not commit a mapped save");
    kept.reset();
    Check(std::filesystem::file_size(root / "committed") == 8192 && !HasTemporary(root), "the committed save was not kept");
    return 0;
}

int RunMappedSweep(const std::filesystem::path& root) {
    const auto destination = root / "cache.bin";
    const auto abandoned = root / "cache.bin.tmp.map.guarded.4294967001.7.18446744073709551615";
    const auto legacy = root / "cache.bin.tmp.map.4294967001.7.3";
    const auto other = root / "other.bin.tmp.map.guarded.4294967001.7.4";
    const auto malformed = root / "cache.bin.tmp.map.guarded.4294967001.7.18446744073709551616";
    for (const auto& file : {abandoned, legacy, other, malformed}) std::ofstream(file, std::ios::binary) << 'x';
    auto writer = MappedCacheFile::Create(destination, 8192, 4096, {});
    Check(writer != nullptr, "could not start a mapped save");
    const auto busy = MappedCacheFile::RemoveOrphans(destination);
    Check(!busy.complete && busy.removed == 0 && std::filesystem::exists(abandoned), "a sweep ran while a mapped writer held the guard");
    std::memset(writer->Data(), 0x5a, 8192);
    Check(writer->Commit(8192), "could not commit while the writer held the guard");
    writer.reset();
    const HANDLE reader = CreateFileW(abandoned.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(reader != INVALID_HANDLE_VALUE, "could not open a temporary file to interrupt cleanup");
    const auto partial = MappedCacheFile::RemoveOrphans(destination);
    CloseHandle(reader);
    Check(!partial.complete && partial.removed == 0 && std::filesystem::exists(abandoned), "a blocked cleanup was reported as complete");
    const auto retried = MappedCacheFile::RemoveOrphans(destination);
    Check(retried.complete && retried.removed == 1 && !std::filesystem::exists(abandoned), "the retry did not remove the abandoned mapped save");
    Check(std::filesystem::exists(legacy) && std::filesystem::exists(other) && std::filesystem::exists(malformed), "the sweep removed an unrelated file");
    return 0;
}

}

int main(int argc, char** argv) {
    Check(argc == 2, "expected a mapped cache cleanup test mode");
    const std::string_view mode(argv[1]);
    if (mode == "mapped-orphan-child") {
        auto file = MappedCacheFile::Create(std::filesystem::current_path() / "orphan", 8192, 4096, {});
        if (file == nullptr) return 2;
        std::memset(file->Data(), 0x5a, 8192);
        TerminateProcess(GetCurrentProcess(), 3);
        return 4;
    }
    Check(mode == "mapped-orphan" || mode == "mapped-sweep", "unknown mapped cache cleanup test mode");
    const auto root = std::filesystem::temp_directory_path() / ("aps5-mapped-cache-cleanup-" + std::to_string(std::random_device{}()));
    Check(std::filesystem::create_directory(root), "test cache directory already exists");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{root};
    return mode == "mapped-orphan" ? RunMappedOrphan(root) : RunMappedSweep(root);
}
