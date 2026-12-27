#include "prx/libSceNKWebKit/include/WtfDataFileExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSystemExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libcairo/include/Context.hpp"
#include "prx/libcairo/include/Surface.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void* APS5_VABI HeapAllocate_nid_no_patch(std::size_t size) { return std::malloc(size ? size : 1); }
void APS5_VABI HeapFree_nid_no_patch(void* pointer) { std::free(pointer); }
void* APS5_VABI HeapCallocate_nid_no_patch(std::size_t count, std::size_t size) { return std::calloc(count ? count : 1, size ? size : 1); }
void* APS5_VABI HeapReallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size ? size : 1); }
void* APS5_VABI HeapAlign_nid_no_patch(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI HeapRealign_nid_no_patch(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI HeapPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { std::abort(); }

void RegisterHeap() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(HeapAllocate_nid_no_patch),
        reinterpret_cast<void*>(HeapFree_nid_no_patch),
        reinterpret_cast<void*>(HeapCallocate_nid_no_patch),
        reinterpret_cast<void*>(HeapReallocate_nid_no_patch),
        reinterpret_cast<void*>(HeapAlign_nid_no_patch),
        reinterpret_cast<void*>(HeapRealign_nid_no_patch),
        reinterpret_cast<void*>(HeapPosixAlign_nid_no_patch),
    };
    ApplicationHeapRegister_nid_no_patch(api.data());
}

int destroyedSurfaces = 0;

void APS5_VABI CountDestroyed_nid_no_patch(void*) {
    ++destroyedSurfaces;
}

void TestCairoReferences() {
    static const CairoUserDataKey key{};
    CairoSurface* surface = cairo_image_surface_create(0, 4, 4);
    Require(cairo_surface_set_user_data(surface, &key, surface, CountDestroyed_nid_no_patch) == 0, "user data");
    CairoContext* context = cairo_create(surface);
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(surface);
    _ZN3WTF12refIfNotNullI6_cairoEEvPT_(context);
    cairo_surface_destroy(surface);
    cairo_destroy(context);
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(surface);
    Require(destroyedSurfaces == 0, "the context still holds the surface");
    _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(context);
    Require(destroyedSurfaces == 1, "the last reference frees both");
    CairoSurface* alone = cairo_image_surface_create(0, 4, 4);
    Require(cairo_surface_set_user_data(alone, &key, alone, CountDestroyed_nid_no_patch) == 0, "user data");
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(alone);
    cairo_surface_destroy(alone);
    Require(destroyedSurfaces == 1, "the added reference keeps the surface");
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(alone);
    Require(destroyedSurfaces == 2, "the last reference frees the surface");
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(nullptr);
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(nullptr);
    _ZN3WTF12refIfNotNullI6_cairoEEvPT_(nullptr);
    _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(nullptr);
}

void TestMemoryFootprint() {
    constexpr std::size_t Size = 64 << 20;
    const std::size_t before = _ZN3WTF15memoryFootprintEv();
    Require(before > 0, "a running process uses memory");
    std::vector<unsigned char> block(Size);
    volatile unsigned char* bytes = block.data();
    for (std::size_t offset = 0; offset < Size; offset += 4096) bytes[offset] = 1;
    const std::size_t after = _ZN3WTF15memoryFootprintEv();
    Require(after > before + Size / 2, "touched memory counts");
}

std::string ReadAll(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

using Vprintf = void (APS5_VABI*)(Jsc::WtfAbi::PrintStream*, const char*, VaList*);
using Begin = Jsc::WtfAbi::PrintStream* (APS5_VABI*)(Jsc::WtfAbi::PrintStream*);
using End = void (APS5_VABI*)(Jsc::WtfAbi::PrintStream*);

void Print(const char* text) {
    Jsc::WtfAbi::PrintStream* stream = &_ZN3WTF8dataFileEv();
    VaList arguments{};
    reinterpret_cast<Vprintf>(const_cast<void*>(stream->vtable[2]))(stream, text, &arguments);
}

Jsc::WtfAbi::FilePrintStream* BeginDataFile() {
    Jsc::WtfAbi::PrintStream* stream = &_ZN3WTF8dataFileEv();
    return reinterpret_cast<Jsc::WtfAbi::FilePrintStream*>(reinterpret_cast<Begin>(const_cast<void*>(stream->vtable[4]))(stream));
}

void EndDataFile() {
    Jsc::WtfAbi::PrintStream* stream = &_ZN3WTF8dataFileEv();
    reinterpret_cast<End>(const_cast<void*>(stream->vtable[5]))(stream);
}

FileStream* DataFileStream() {
    auto* target = BeginDataFile();
    EndDataFile();
    return target->file;
}

void TestDataFileMovesWhileItIsLocked(const std::filesystem::path& directory) {
    _ZN3WTF11setDataFileEPKc("/nkwebkit-system-helpers/locked.txt");
    const auto* stream = &_ZN3WTF8dataFileEv();
    BeginDataFile();
    _ZN3WTF11setDataFileEPKc("/nkwebkit-system-helpers/moved.txt");
    std::atomic<bool> hasPrinted{false};
    std::thread other([&] {
        Print("other");
        hasPrinted = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const bool hasPrintedWhileLocked = hasPrinted;
    Print("own ");
    EndDataFile();
    other.join();
    Require(!hasPrintedWhileLocked, "another thread waits for the lock after the log moved");
    Require(&_ZN3WTF8dataFileEv() == stream, "the log stream stays the same");
    Require(ReadAll(directory / "locked.txt").empty() && ReadAll(directory / "moved.txt") == "own other", "both threads print to the new file");
}

void TestDataFileMovesWhileAThreadPrints(const std::filesystem::path& directory) {
    constexpr int Lines = 20000;
    constexpr int Files = 8;
    std::atomic<int> failures{0};
    std::atomic<int> printed{0};
    _ZN3WTF11setDataFileEPKc("/nkwebkit-system-helpers/lines0.txt");
    std::thread other([&] {
        for (int line = 0; line < Lines; ++line) {
            try {
                Print("line\n");
            } catch (const std::exception&) {
                ++failures;
            }
            ++printed;
        }
    });
    for (int file = 1; file < Files; ++file) {
        while (printed < file * Lines / Files) std::this_thread::yield();
        _ZN3WTF11setDataFileEPKc(("/nkwebkit-system-helpers/lines" + std::to_string(file) + ".txt").c_str());
    }
    other.join();
    std::string lines;
    for (int file = 0; file < Files; ++file) {
        const auto text = ReadAll(directory / ("lines" + std::to_string(file) + ".txt"));
        Require(text.ends_with("line\n"), "every file gets whole lines");
        lines += text;
    }
    std::string expected;
    for (int line = 0; line < Lines; ++line) expected += "line\n";
    Require(failures == 0 && lines == expected, "no line is lost while the log moves");
}

void TestDataFile() {
    const std::string process = std::to_string(getpid_nid_postfix());
    const auto directory = std::filesystem::temp_directory_path() / ("nkwebkit-system-helpers-" + std::to_string(reinterpret_cast<std::uintptr_t>(&process) & 0xffffff) + "-" + process);
    std::filesystem::create_directory(directory);
    const auto native = directory.u8string();
    AddPathAlias_nid_no_patch("/nkwebkit-system-helpers", reinterpret_cast<const char*>(native.c_str()));

    _ZN3WTF11setDataFileEPKc("/nkwebkit-system-helpers/first.txt");
    Print("first");
    Require(ReadAll(directory / "first.txt") == "first", "output is not buffered");
    _ZN3WTF11setDataFileEPKc("/nkwebkit-system-helpers/log.%pid.txt");
    Print("second");
    Require(ReadAll(directory / ("log." + process + ".txt")) == "second", "the process number replaces %pid");
    Require(ReadAll(directory / "first.txt") == "first", "the first file is left alone");
    _ZN3WTF11setDataFileEPKc("/nkwebkit-system-helpers/missing/log.txt");
    Require(DataFileStream() == &_Stdout_nid_postfix, "an unusable path falls back to stdout");
    _ZN3WTF11setDataFileEPKc("/nkwebkit-system-helpers/third.txt");
    Require(DataFileStream() != &_Stdout_nid_postfix, "a path can follow stdout");
    TestDataFileMovesWhileItIsLocked(directory);
    TestDataFileMovesWhileAThreadPrints(directory);
    _ZN3WTF11setDataFileEPKc(nullptr);
    Require(DataFileStream() == &_Stdout_nid_postfix, "a null path selects stdout");

    std::error_code error;
    std::filesystem::remove_all(directory, error);
}

}

int main() {
    try {
        RegisterHeap();
        TestCairoReferences();
        TestMemoryFootprint();
        TestDataFile();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "WTF system helper tests passed\n";
    return 0;
}
