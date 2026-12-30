#include "prx/libSceAgc/DcbState/include/ContextState.hpp"
#include "prx/libSceAgc/DcbState/include/Init.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/Shutdown.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename TAction>
void expectFailure(TAction action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        check(error.what()[0] != '\0', "empty exception message");
        return;
    }
    throw std::runtime_error("expected an exception");
}

void testSizes() {
    const std::array<std::uint64_t, 4> sizes{20, 108, 108, 128};
    for (std::uint32_t operation = 0; operation < sizes.size(); ++operation) {
        check(sceAgcDcbContextStateOpGetSize(operation) == sizes[operation], "context state size mismatch");
        std::array<std::uint32_t, 64> words{};
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(),
                             nullptr, nullptr, 0};
        check(sceAgcDcbContextStateOp_0100(&buffer, operation) == words.data(), "context state op did not start at the cursor");
        const auto written = static_cast<std::uint64_t>(buffer.cursor_up - words.data()) * sizeof(std::uint32_t);
        check(written == sizes[operation], "context state size differs from the written packets");
        if (operation == 1 || operation == 3) {
            continue;
        }

        std::array<std::uint32_t, 64> unversionedWords{};
        CommandBuffer unversionedBuffer{unversionedWords.data(), unversionedWords.data() + unversionedWords.size(),
                                        unversionedWords.data(), unversionedWords.data() + unversionedWords.size(),
                                        nullptr, nullptr, 0};
        check(sceAgcDcbContextStateOp(&unversionedBuffer, operation) == unversionedWords.data(), "context state op did not start at the cursor");
        const auto unversionedWritten = static_cast<std::uint64_t>(unversionedBuffer.cursor_up - unversionedWords.data()) * sizeof(std::uint32_t);
        check(unversionedWritten == sizes[operation], "context state size differs from the written packets");
        check(words == unversionedWords, "unversioned context state op mismatch with versioned op");
    }
}

void testConsolePush() {
    std::array<std::uint32_t, 8> words{};
    words.fill(0xdeadbeefu);
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
    const std::array<std::uint32_t, 5> expected{0xc0012800u, 0, 0x80018001u, 0xc0001200u, 1};
    check(sceAgcDcbContextStateOp(&buffer, 1) == words.data(), "console context push did not start at the cursor");
    check(std::equal(expected.begin(), expected.end(), words.begin()), "console context push packet mismatch");
    check(buffer.cursor_up == words.data() + expected.size() && words[expected.size()] == 0xdeadbeefu, "console context push cursor advance mismatch");
    check(sceAgcDcbContextStateOpGetSize(1) >= expected.size() * sizeof(std::uint32_t), "console context push is larger than its reported size");
    std::array<std::uint32_t, 4> small{};
    CommandBuffer full{small.data(), small.data() + small.size(), small.data(), small.data() + small.size(), nullptr, nullptr, 0};
    expectFailure([&] { sceAgcDcbContextStateOp(&full, 1); });
    check(full.cursor_up == small.data(), "a refused console context push advanced the cursor");
    expectFailure([] { sceAgcDcbContextStateOp(nullptr, 1); });
}

void testInvalidOperations() {
    for (const std::uint32_t operation : {4u, 15u, 16u, 0xffu, 0x100u, 0x103u, 0xffffffffu}) {
        check(sceAgcDcbContextStateOpGetSize(operation) == 0, "an invalid context state operation did not return size 0");
    }
    std::array<std::uint32_t, 64> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
    const auto before = words;
    check(sceAgcDcbContextStateOp_0100(&buffer, 4) == nullptr, "an invalid context state operation did not return null");
    check(words == before, "an invalid context state operation modified the buffer");
    expectFailure([] { sceAgcDcbContextStateOp_0100(nullptr, 0); });

    std::array<std::uint32_t, 64> consoleWords{};
    consoleWords.fill(0xdeadbeefu);
    CommandBuffer consoleBuffer{consoleWords.data(), consoleWords.data() + consoleWords.size(), consoleWords.data(), consoleWords.data() + consoleWords.size(), nullptr, nullptr, 0};
    check(sceAgcDcbContextStateOp(&consoleBuffer, 0x11111111u) == nullptr, "an invalid unversioned context state operation did not return null");
    check(consoleWords[0] == 0xc0001200u && consoleWords[1] == 1u, "an invalid unversioned context state operation did not write only CLEAR_STATE");
    check(consoleBuffer.cursor_up == consoleWords.data() + 2, "an invalid unversioned context state operation advanced the cursor past CLEAR_STATE");

    std::array<std::uint32_t, 64> secondWords{};
    secondWords.fill(0xdeadbeefu);
    CommandBuffer secondBuffer{secondWords.data(), secondWords.data() + secondWords.size(), secondWords.data(), secondWords.data() + secondWords.size(), nullptr, nullptr, 0};
    check(sceAgcDcbContextStateOp(&secondBuffer, 0x22222222u) == nullptr, "a second invalid unversioned context state operation did not return null");
    check(secondWords[0] == 0xc0001200u && secondWords[1] == 2u, "a second invalid unversioned context state operation did not write only CLEAR_STATE");
    expectFailure([] { sceAgcDcbContextStateOp(nullptr, 4); });
}

}

int main() {
    try {
        check(sceAgcInit(13) == 0, "context initialization failed");
        testSizes();
        testConsolePush();
        testInvalidOperations();
        LibcRunShutdown_nid_postfix();
        std::puts("AGC context state size tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try { LibcRunShutdown_nid_postfix(); }
        catch (const std::exception& shutdown) { std::fprintf(stderr, "shutdown: %s\n", shutdown.what()); }
        return 1;
    }
}
