#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t RunBytes = 0x200000;
constexpr std::size_t TailBytes = 0x10000;
constexpr std::size_t TransferBytes = RunBytes - TailBytes;
constexpr int ReadWrite = 3;
constexpr int Rounds = 25;
constexpr const char* FileName = "guest-file-transfer-remap.bin";

enum class Change { None, UnmapTail, MapTailAgain, UnmapTailOfSharedView };

struct Transfer {
    const char* name;
    bool stores;
    std::function<std::int64_t(std::uint8_t*)> run;
};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint8_t* Map(std::int64_t physical, std::size_t bytes) {
    void* address = nullptr;
    Require(sceKernelMapDirectMemory(&address, bytes, ReadWrite, 0, physical, TailBytes) == 0, "sceKernelMapDirectMemory failed");
    return static_cast<std::uint8_t*>(address);
}

void Unmap(std::uint8_t* address, std::size_t bytes) {
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), bytes) == 0, "sceKernelMunmap failed");
}

int CheckTransfer(const Transfer& transfer, Change change, const std::vector<std::uint8_t>& pattern) {
    int failures = 0;
    for (int round = 0; round < Rounds; ++round) {
        std::int64_t physical = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x300000000, RunBytes, RunBytes, 0, &physical) == 0, "sceKernelAllocateDirectMemory failed");
        auto* const other = change == Change::UnmapTailOfSharedView ? Map(physical, RunBytes) : nullptr;
        auto* const run = Map(physical, RunBytes);
        if (transfer.stores) std::memset(run, 0, TransferBytes);
        else std::memcpy(run, pattern.data(), TransferBytes);
        std::atomic<bool> started{false};
        std::atomic<bool> changed{false};
        bool failed = false;
        std::thread worker([&] {
            bool last = false;
            do {
                last = changed.load();
                started.store(true);
                if (transfer.run(run) != static_cast<std::int64_t>(TransferBytes)) failed = true;
            } while (!last);
        });
        while (!started.load()) std::this_thread::yield();
        std::uint8_t* alias = nullptr;
        if (change == Change::MapTailAgain) alias = Map(physical + static_cast<std::int64_t>(RunBytes - TailBytes), TailBytes);
        else if (change != Change::None) Unmap(run + RunBytes - TailBytes, TailBytes);
        changed.store(true);
        worker.join();
        if (failed || std::memcmp(run, pattern.data(), TransferBytes) != 0) ++failures;
        const bool tailUnmapped = change == Change::UnmapTail || change == Change::UnmapTailOfSharedView;
        Unmap(run, tailUnmapped ? RunBytes - TailBytes : RunBytes);
        if (alias != nullptr) Unmap(alias, TailBytes);
        if (other != nullptr) Unmap(other, RunBytes);
        Require(sceKernelReleaseDirectMemory(physical, RunBytes) == 0, "sceKernelReleaseDirectMemory failed");
    }
    return failures;
}

std::vector<std::uint8_t> FileContents(int descriptor) {
    std::vector<std::uint8_t> contents(TransferBytes);
    Require(sceKernelPread(descriptor, contents.data(), contents.size(), 0) == static_cast<std::int64_t>(contents.size()), "cannot read the file back");
    return contents;
}

int Run() {
    std::vector<std::uint8_t> pattern(TransferBytes);
    for (std::size_t i = 0; i < pattern.size(); ++i) pattern[i] = static_cast<std::uint8_t>(1 + (i * 7 + (i >> 12)) % 250);
    const int descriptor = sceKernelOpen(FileName, SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0666);
    Require(descriptor >= 0, "cannot create the file");
    Require(sceKernelPwrite(descriptor, pattern.data(), pattern.size(), 0) == static_cast<std::int64_t>(pattern.size()), "cannot fill the file");
    const std::vector<std::uint8_t> zeros(TransferBytes);
    auto* const stream = fopen_nid_postfix(FileName, "r+b");
    Require(stream != nullptr, "cannot open the file as a stream");

    const Transfer transfers[] = {
        {"sceKernelPread", true, [&](std::uint8_t* at) { return sceKernelPread(descriptor, at, TransferBytes, 0); }},
        {"sceKernelRead", true, [&](std::uint8_t* at) { sceKernelLseek(descriptor, 0, 0); return sceKernelRead(descriptor, at, TransferBytes); }},
        {"sceKernelReadv", true, [&](std::uint8_t* at) {
            const KernelIovec vectors[] = {{at, TransferBytes / 2}, {at + TransferBytes / 2, TransferBytes / 2}};
            sceKernelLseek(descriptor, 0, 0);
            return sceKernelReadv(descriptor, vectors, 2);
        }},
        {"fread", true, [&](std::uint8_t* at) {
            fseek_nid_postfix(stream, 0, 0);
            return static_cast<std::int64_t>(fread_nid_postfix(at, 1, TransferBytes, stream));
        }},
        {"sceKernelPwrite", false, [&](std::uint8_t* at) { return sceKernelPwrite(descriptor, at, TransferBytes, 0); }},
        {"sceKernelWrite", false, [&](std::uint8_t* at) { sceKernelLseek(descriptor, 0, 0); return sceKernelWrite(descriptor, at, TransferBytes); }},
        {"fwrite", false, [&](std::uint8_t* at) {
            fseek_nid_postfix(stream, 0, 0);
            return static_cast<std::int64_t>(fwrite_nid_postfix(at, 1, TransferBytes, stream));
        }},
    };
    const std::pair<Change, const char*> changes[] = {
        {Change::None, "no mapping change"},
        {Change::UnmapTail, "the end of the block unmapped"},
        {Change::MapTailAgain, "the end of the block mapped a second time"},
        {Change::UnmapTailOfSharedView, "the end of a block mapped twice unmapped"},
    };
    int failed = 0;
    for (const auto& [change, text] : changes) {
        for (const auto& transfer : transfers) {
            if (!transfer.stores) {
                Require(sceKernelPwrite(descriptor, zeros.data(), zeros.size(), 0) == static_cast<std::int64_t>(zeros.size()), "cannot clear the file");
            }
            const int failures = CheckTransfer(transfer, change, pattern);
            Require(fflush_nid_postfix(stream) == 0, "cannot flush the stream");
            const bool written = FileContents(descriptor) == pattern;
            if (failures == 0 && written) continue;
            std::fprintf(stderr, "%s with %s: %d of %d rounds failed%s\n", transfer.name, text, failures, Rounds, written ? "" : ", the file is damaged");
            ++failed;
            Require(sceKernelPwrite(descriptor, pattern.data(), pattern.size(), 0) == static_cast<std::int64_t>(pattern.size()), "cannot restore the file");
        }
    }
    fclose_nid_postfix(stream);
    sceKernelClose(descriptor);
    std::remove(FileName);
    return failed == 0 ? 0 : 1;
}

}

int main() {
    try {
        return Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "GuestFileTransferRemap: %s\n", error.what());
        return 1;
    }
}
