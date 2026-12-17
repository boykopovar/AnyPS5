#include "prx/libc/include/WindowsMappings.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) throw std::runtime_error("Windows shared write notice regression at line " + std::to_string(location.line()));
}

std::array<std::pair<std::uintptr_t, std::uintptr_t>, 64> notices{};
std::size_t noticeCount = 0;

void Notice(std::uintptr_t begin, std::uintptr_t end) {
    if (noticeCount < notices.size()) notices[noticeCount] = {begin, end};
    ++noticeCount;
}

bool Noticed(std::uintptr_t begin, std::uintptr_t end) {
    for (std::size_t index = 0; index < std::min(noticeCount, notices.size()); ++index) {
        if (notices[index].first == begin && notices[index].second == end) return true;
    }
    return false;
}

}

int main() {
    try {
        constexpr std::size_t region = 65536;
        constexpr std::size_t view = 0x4000;
        constexpr std::size_t subpage = 0x1000;
        auto& mappings = GuestArena::WindowsMappings::Get();
        mappings.SetWriteNotice(&Notice);
        auto* reserved = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * region));
        Require(reserved != nullptr);
        const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, region, nullptr);
        Require(section != nullptr);
        auto* first = reserved;
        auto* second = reserved + region;
        mappings.Map(first, region, section, 0, PAGE_READWRITE, true);
        mappings.Map(second, region, section, 0, PAGE_READWRITE, true);
        const auto firstAddress = reinterpret_cast<std::uintptr_t>(first);
        const auto secondAddress = reinterpret_cast<std::uintptr_t>(second);
        Require(!mappings.NoticeArmed(firstAddress, view));
        Require(mappings.ArmNotice(firstAddress + 3u * subpage, subpage));
        std::array<void*, 16> pages{};
        std::size_t count = pages.size();
        Require(mappings.Collect(firstAddress, view, pages.data(), &count, true));
        Require(mappings.NoticeArmed(firstAddress, view));
        Require(mappings.NoticeArmed(secondAddress, view));
        Require(mappings.HandleWrite(secondAddress + subpage + 8));
        Require(Noticed(firstAddress + subpage, firstAddress + 2 * subpage));
        Require(Noticed(secondAddress + subpage, secondAddress + 2 * subpage));
        Require(noticeCount == 2);
        Require(!mappings.NoticeArmed(firstAddress, view));
        Require(mappings.NoticeArmed(firstAddress, subpage));
        count = pages.size();
        Require(mappings.Collect(firstAddress, view, pages.data(), &count, true));
        Require(mappings.NoticeArmed(firstAddress, view));
        noticeCount = 0;
        Require(mappings.BeginHostWrite(firstAddress + 2 * subpage, 16));
        Require(noticeCount == 2);
        Require(Noticed(firstAddress + 2 * subpage, firstAddress + 3 * subpage));
        Require(Noticed(secondAddress + 2 * subpage, secondAddress + 3 * subpage));
        noticeCount = 0;
        mappings.EndHostWrite(firstAddress + 2 * subpage, 16);
        Require(noticeCount == 2);
        Require(Noticed(firstAddress + 2 * subpage, firstAddress + 3 * subpage));
        Require(Noticed(secondAddress + 2 * subpage, secondAddress + 3 * subpage));
        mappings.CompareWhenShared(firstAddress, view);
        Require(!mappings.NoticeArmed(firstAddress, view));
        auto* watched = static_cast<unsigned char*>(mappings.Reserve(nullptr, 3 * region));
        Require(watched != nullptr);
        const auto other = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, region, nullptr);
        Require(other != nullptr);
        const auto one = reinterpret_cast<std::uintptr_t>(watched);
        const auto two = one + region;
        const auto three = two + region;
        mappings.Map(watched, region, other, 0, PAGE_READWRITE, true);
        mappings.Map(watched + region, region, other, 0, PAGE_READWRITE, true);
        Require(!mappings.NoticeArmed(one, view));
        Require(mappings.ArmNotice(one + subpage, 2 * subpage));
        Require(mappings.NoticeArmed(one + subpage, 2 * subpage));
        Require(mappings.NoticeArmed(two + subpage, 2 * subpage));
        Require(!mappings.NoticeArmed(two, view));
        mappings.Map(watched + 2 * region, region, other, 0, PAGE_READWRITE, true);
        Require(mappings.NoticeArmed(three + subpage, 2 * subpage));
        noticeCount = 0;
        Require(mappings.HandleWrite(three + 2 * subpage + 4));
        Require(noticeCount == 3);
        Require(Noticed(one + 2 * subpage, one + 3 * subpage));
        Require(Noticed(two + 2 * subpage, two + 3 * subpage));
        Require(Noticed(three + 2 * subpage, three + 3 * subpage));
        Require(mappings.NoticeArmed(one + subpage, subpage));
        Require(!mappings.NoticeArmed(one + subpage, 2 * subpage));
        Require(mappings.ArmNotice(one, view));
        noticeCount = 0;
        auto* host = mappings.MapAlias(one, view);
        Require(host != nullptr);
        Require(noticeCount == 3);
        Require(Noticed(one, one + view) && Noticed(two, two + view) && Noticed(three, three + view));
        Require(!mappings.NoticeArmed(one, view));
        Require(!mappings.ArmNotice(one, view));
        mappings.UnmapAlias(host);
        Require(mappings.NoticeArmed(one, view));
        mappings.Pin(one, view);
        Require(!mappings.ArmNotice(one, view));
        mappings.SetWriteNotice(nullptr);
        std::printf("windows shared write notice tests passed\n");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
