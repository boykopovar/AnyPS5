#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <source_location>
#include <string>
#include <thread>

static constexpr std::int16_t EvfiltVnode = -4;
static constexpr std::uint16_t EvAdd = 0x0001;
static constexpr std::uint16_t EvClear = 0x0020;
static constexpr std::uint32_t NoteDelete = 0x0001;
static constexpr std::uint32_t NoteWrite = 0x0002;
static constexpr std::uint32_t NoteExtend = 0x0004;
static constexpr std::uint32_t NoteAttrib = 0x0008;
static constexpr std::uint32_t NoteLink = 0x0010;
static constexpr std::uint32_t AllNotes = 0x003f;
static constexpr int ReadWrite = 0x0002;
static constexpr int Create = 0x0200;
static constexpr int Directory = 0x00020000;

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "vnode notes check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
        std::abort();
    }
}

static std::string TemporaryName(const char* stem) {
    return std::string("anyps5-vnode-") + stem + "-" + std::to_string(getpid_nid_postfix()) + "-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}

static int Watch(int descriptor, std::uint32_t notes) {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    KernelEvent change{};
    change.ident = static_cast<std::uintptr_t>(descriptor);
    change.filter = EvfiltVnode;
    change.flags = EvAdd | EvClear;
    change.fflags = notes;
    Require(kevent_nid_postfix(kq, &change, 1, nullptr, 0, nullptr) == 0);
    return kq;
}

static std::uint32_t Next(int kq, int descriptor, std::source_location location = std::source_location::current()) {
    KernelEvent event{};
    const KernelTimespec timeout{5, 0};
    const int count = kevent_nid_postfix(kq, nullptr, 0, &event, 1, &timeout);
    if (count != 1 || event.ident != static_cast<std::uintptr_t>(descriptor) || event.filter != EvfiltVnode) {
        std::fprintf(stderr, "vnode notes: %d events, ident %ju, filter %d\n", count, static_cast<std::uintmax_t>(event.ident), event.filter);
        Require(false, location);
    }
    return event.fflags;
}

static void RequireNotes(int kq, int descriptor, std::uint32_t expected, std::source_location location = std::source_location::current()) {
    const auto notes = Next(kq, descriptor, location);
    if (notes != expected) {
        std::fprintf(stderr, "vnode notes: fflags 0x%x, expected 0x%x\n", notes, expected);
        Require(false, location);
    }
}

static int OpenFile(const std::string& path) {
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    return file;
}

static void CloseWatch(int kq, int descriptor) {
    Require(close_nid_postfix(kq) == 0);
    Require(close_nid_postfix(descriptor) == 0);
}

#ifdef __APPLE__
static int OpenDirectory(const std::string& path) {
    Require(mkdir_nid_postfix(path.c_str(), 0755) == 0);
    const int directory = open_nid_postfix(path.c_str(), Directory, 0);
    Require(directory >= 0);
    return directory;
}

static void RemovedFileReportsDeleteWithoutLink() {
    const auto path = TemporaryName("removed-file");
    int file = OpenFile(path);
    int kq = Watch(file, NoteDelete | NoteLink);
    Require(unlink_nid_postfix(path.c_str()) == 0);
    RequireNotes(kq, file, NoteDelete);
    CloseWatch(kq, file);

    const auto other = path + "-link";
    file = OpenFile(path);
    kq = Watch(file, NoteLink | NoteAttrib);
    std::filesystem::create_hard_link(path, other);
    RequireNotes(kq, file, NoteLink);
    Require(unlink_nid_postfix(other.c_str()) == 0);
    Require(fchmod_nid_postfix(file, 0600) == 0);
    RequireNotes(kq, file, NoteAttrib);
    Require(unlink_nid_postfix(path.c_str()) == 0);
    Require(fchmod_nid_postfix(file, 0644) == 0);
    RequireNotes(kq, file, NoteAttrib);
    CloseWatch(kq, file);
}

static void RemovedDirectoryReportsDeleteWithoutLink() {
    const auto path = TemporaryName("removed-directory");
    int directory = OpenDirectory(path);
    int kq = Watch(directory, NoteDelete | NoteLink);
    Require(rmdir_nid_postfix(path.c_str()) == 0);
    RequireNotes(kq, directory, NoteDelete);
    CloseWatch(kq, directory);

    directory = OpenDirectory(path);
    kq = Watch(directory, NoteLink | NoteAttrib);
    Require(rmdir_nid_postfix(path.c_str()) == 0);
    Require(fchmod_nid_postfix(directory, 0700) == 0);
    RequireNotes(kq, directory, NoteAttrib);
    CloseWatch(kq, directory);
}

static void GrowthReportsExtendOnlyWithWrite() {
    const auto path = TemporaryName("growth");
    const int file = OpenFile(path);
    std::int64_t size = 0;
    for (const std::uint32_t notes : {NoteWrite | NoteExtend | NoteAttrib, NoteExtend | NoteAttrib}) {
        const int kq = Watch(file, notes);
        for (int round = 0; round < 32; ++round) {
            size += 16;
            Require(ftruncate_nid_postfix(file, size) == 0);
            RequireNotes(kq, file, NoteAttrib);
            Require(sceKernelPwrite(file, "abcd", 4, size) == 4);
            size += 4;
            RequireNotes(kq, file, NoteWrite | NoteExtend);
        }
        Require(close_nid_postfix(kq) == 0);
    }
    Require(close_nid_postfix(file) == 0);
    Require(std::filesystem::remove(path));
}

static void BackToBackChangesKeepTheirOwnNotes() {
    const auto path = TemporaryName("coalesced");
    const int file = OpenFile(path);
    Require(write_nid_postfix(file, "abcd", 4) == 4);
    for (const std::uint32_t notes : {NoteWrite, NoteAttrib}) {
        const int kq = Watch(file, notes);
        for (int round = 0; round < 32; ++round) {
            Require(sceKernelPwrite(file, "x", 1, 0) == 1);
            Require(fchmod_nid_postfix(file, (round & 1) != 0 ? 0644 : 0600) == 0);
            RequireNotes(kq, file, notes);
        }
        Require(close_nid_postfix(kq) == 0);
    }
    Require(close_nid_postfix(file) == 0);
    Require(std::filesystem::remove(path));
}

static void MovesBetweenDirectoriesLackExtend() {
    const auto path = TemporaryName("moves");
    const auto outside = path + "-outside";
    const int directory = OpenDirectory(path);
    Require(mkdir_nid_postfix(outside.c_str(), 0755) == 0);
    Require(mkdir_nid_postfix((outside + "/sub").c_str(), 0755) == 0);
    Require(close_nid_postfix(OpenFile(outside + "/file")) == 0);
    int kq = Watch(directory, NoteWrite | NoteExtend | NoteLink);
    Require(sceKernelRename((outside + "/file").c_str(), (path + "/file").c_str()) == 0);
    RequireNotes(kq, directory, NoteWrite);
    Require(sceKernelRename((path + "/file").c_str(), (outside + "/file").c_str()) == 0);
    RequireNotes(kq, directory, NoteWrite);
    Require(sceKernelRename((outside + "/sub").c_str(), (path + "/sub").c_str()) == 0);
    RequireNotes(kq, directory, NoteWrite | NoteLink);
    Require(sceKernelRename((path + "/sub").c_str(), (outside + "/sub").c_str()) == 0);
    RequireNotes(kq, directory, NoteWrite | NoteLink);
    Require(close_nid_postfix(kq) == 0);
    kq = Watch(directory, NoteExtend | NoteAttrib);
    Require(sceKernelRename((outside + "/file").c_str(), (path + "/file").c_str()) == 0);
    Require(sceKernelRename((outside + "/sub").c_str(), (path + "/sub").c_str()) == 0);
    Require(fchmod_nid_postfix(directory, 0700) == 0);
    RequireNotes(kq, directory, NoteAttrib);
    CloseWatch(kq, directory);
    Require(std::filesystem::remove_all(path) == 3 && std::filesystem::remove_all(outside) == 1);
}

int main() {
    RemovedFileReportsDeleteWithoutLink();
    RemovedDirectoryReportsDeleteWithoutLink();
    GrowthReportsExtendOnlyWithWrite();
    BackToBackChangesKeepTheirOwnNotes();
    MovesBetweenDirectoriesLackExtend();
    return 0;
}
#else
static void RequireQuiet(int kq) {
    KernelEvent event{};
    const KernelTimespec timeout{0, 150000000};
    const int count = kevent_nid_postfix(kq, nullptr, 0, &event, 1, &timeout);
    if (count != 0) std::fprintf(stderr, "vnode notes: extra fflags 0x%x\n", event.fflags);
    Require(count == 0);
}

static void RequireOnly(int kq, int descriptor, std::uint32_t expected, std::source_location location = std::source_location::current()) {
    RequireNotes(kq, descriptor, expected, location);
    RequireQuiet(kq);
}

static constexpr int GuestEinval = 22;

static void SetattrCallsReportAttribAlone() {
    const auto path = TemporaryName("setattr");
    const int file = OpenFile(path);
    const int kq = Watch(file, AllNotes);
    for (const std::int64_t length : {8192, 8192, 100, 100, 0}) {
        Require(ftruncate_nid_postfix(file, length) == 0);
        RequireOnly(kq, file, NoteAttrib);
    }
    Require(truncate_nid_postfix(path.c_str(), 64) == 0);
    RequireOnly(kq, file, NoteAttrib);
    Require(utimes_nid_postfix(path.c_str(), nullptr) == 0);
    RequireOnly(kq, file, NoteAttrib);
    const KernelTimeval times[2]{{1000000000, 0}, {1000000000, 0}};
    Require(futimes_nid_postfix(file, times) == 0);
    RequireOnly(kq, file, NoteAttrib);
    for (const int mode : {0644, 0644, 0444, 0644}) {
        Require(fchmod_nid_postfix(file, mode) == 0);
        RequireOnly(kq, file, NoteAttrib);
    }
    Require(chmod_nid_postfix(path.c_str(), 0644) == 0);
    RequireOnly(kq, file, NoteAttrib);
    Require(sceKernelChmod_nid_postfix(path.c_str(), 0644) == 0);
    RequireOnly(kq, file, NoteAttrib);
    const int writer = OpenFile(path);
    Require(ftruncate_nid_postfix(writer, 4096) == 0);
    RequireOnly(kq, file, NoteAttrib);
    const int reader = open_nid_postfix(path.c_str(), 0, 0);
    Require(reader >= 0);
    Require(ftruncate_nid_postfix(reader, 0) == -1 && *__error_nid_postfix() == GuestEinval);
    RequireQuiet(kq);
    Require(close_nid_postfix(reader) == 0 && close_nid_postfix(writer) == 0);
    CloseWatch(kq, file);
    Require(std::filesystem::remove(path));
}

static void WritesAroundSetattrKeepTheirNotes() {
    const auto path = TemporaryName("setattr-write");
    const int file = OpenFile(path);
    const int writer = OpenFile(path);
    const int kq = Watch(file, AllNotes);
    for (int round = 0; round < 4; ++round) {
        Require(sceKernelPwrite(writer, "abcd", 4, 0) == 4);
        Require(ftruncate_nid_postfix(file, 4) == 0);
        RequireOnly(kq, file, NoteWrite | NoteExtend | NoteAttrib);
        Require(sceKernelPwrite(writer, "abcd", 4, 4) == 4);
        RequireOnly(kq, file, NoteWrite | NoteExtend);
        Require(ftruncate_nid_postfix(file, 0) == 0);
        RequireOnly(kq, file, NoteAttrib);
    }
    Require(close_nid_postfix(writer) == 0);
    CloseWatch(kq, file);
    Require(std::filesystem::remove(path));
}

static void WritesDuringPermissionChangesKeepTheirNote() {
    const auto path = TemporaryName("chmod-race");
    const int file = OpenFile(path);
    const int writer = OpenFile(path);
    Require(sceKernelPwrite(writer, "abcd", 4, 0) == 4);
    const int kq = Watch(file, NoteWrite);
    for (int round = 0; round < 200; ++round) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::atomic<bool> go{false};
        std::thread other([&] {
            while (!go) {}
            const auto start = std::chrono::steady_clock::now() + std::chrono::microseconds(round % 50 * 4);
            while (std::chrono::steady_clock::now() < start) {}
            Require(sceKernelPwrite(writer, "abcd", 4, 0) == 4);
        });
        go = true;
        Require(fchmod_nid_postfix(file, 0644) == 0);
        other.join();
        RequireNotes(kq, file, NoteWrite);
    }
    Require(close_nid_postfix(writer) == 0);
    CloseWatch(kq, file);
    Require(std::filesystem::remove(path));
}

static void SetattrWithoutAttribInterestIsSilent() {
    const auto path = TemporaryName("setattr-quiet");
    const int file = OpenFile(path);
    const int kq = Watch(file, AllNotes & ~NoteAttrib);
    Require(ftruncate_nid_postfix(file, 4096) == 0);
    Require(utimes_nid_postfix(path.c_str(), nullptr) == 0);
    RequireQuiet(kq);
    CloseWatch(kq, file);
    Require(std::filesystem::remove(path));
}

static void LockedTruncatingOpenIsToldFromHost() {
    constexpr int WriteOnly = 0x0001;
    constexpr int Exclusive = 0x0020;
    constexpr int Truncate = 0x0400;
    const auto path = TemporaryName("locked-truncate");
    const int file = OpenFile(path);
    const int kq = Watch(file, NoteAttrib);
    const int locked = open_nid_postfix(path.c_str(), WriteOnly | Truncate | Exclusive, 0);
    Require(locked >= 0);
    RequireQuiet(kq);
    Require(close_nid_postfix(locked) == 0);
    CloseWatch(kq, file);
    Require(std::filesystem::remove(path));
}

int main() {
    LockedTruncatingOpenIsToldFromHost();
    SetattrCallsReportAttribAlone();
    WritesAroundSetattrKeepTheirNotes();
    WritesDuringPermissionChangesKeepTheirNote();
    SetattrWithoutAttribInterestIsSilent();
    return 0;
}
#endif
