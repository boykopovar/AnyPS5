#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PageDigest.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using AgcDriver::GuestMemory::DigestPageBytes;
using AgcDriver::GuestMemory::DigestPages;
using AgcDriver::GuestMemory::PageDigest;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint64_t DigestOf(std::string_view text) {
    return PageDigest(reinterpret_cast<const std::byte*>(text.data()), text.size());
}

std::vector<std::byte> Pattern(std::size_t bytes) {
    std::vector<std::byte> pattern(bytes);
    for (std::size_t index = 0; index < bytes; ++index) pattern[index] = static_cast<std::byte>(index * 31 >> 3);
    return pattern;
}

void DigestTests() {
    Require(DigestOf("") == 0xef46db3751d8e999ull, "the digest of no bytes is not XXH64's");
    Require(DigestOf("abc") == 0x44bc2cf5ad770999ull, "the digest of 3 bytes is not XXH64's");
    Require(DigestOf("xxhash") == 0x32dd38952c4bc720ull, "the digest of 6 bytes is not XXH64's");
    Require(DigestOf("Nobody inspects the spammish repetition") == 0xfbcea83c8a378bf1ull, "the digest of 39 bytes is not XXH64's");
    auto page = Pattern(DigestPageBytes);
    const auto whole = PageDigest(page.data(), page.size());
    Require(whole == 0x7b33511ad9b862a7ull, "the digest of a 4 KiB page is not XXH64's");
    Require(PageDigest(page.data(), page.size() - 1) == 0x28a35e743c2a4a43ull, "the digest of a page less one byte is not XXH64's");
    std::vector<std::byte> zeros(DigestPageBytes);
    Require(PageDigest(zeros.data(), zeros.size()) == 0xac869b6f32d8bbdbull, "the digest of a zero page is not XXH64's");
    for (std::size_t index = 0; index < page.size(); ++index) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            page[index] ^= static_cast<std::byte>(1u << bit);
            Require(PageDigest(page.data(), page.size()) != whole, "one changed bit at byte " + std::to_string(index) + " left the page digest unchanged");
            page[index] ^= static_cast<std::byte>(1u << bit);
        }
    }
    for (std::size_t length = 0; length < 100; ++length) {
        const auto base = PageDigest(page.data(), length);
        Require(length == 0 || PageDigest(page.data() + 1, length) != base, "a run moved by one byte kept its digest");
        Require(PageDigest(page.data(), length + 1) != base, "a run one byte longer kept its digest");
    }
    Require(DigestPages(0x1000, 0) == 0 && DigestPages(0x1000, 1) == 1 && DigestPages(0x1000, 4096) == 1 && DigestPages(0x1000, 4097) == 2, "an aligned range has the wrong number of digest pages");
    Require(DigestPages(0x1ff0, 0x10) == 1 && DigestPages(0x1ff0, 0x11) == 2 && DigestPages(0x1123, 3 * 4096) == 4, "an unaligned range has the wrong number of digest pages");

    constexpr std::uint64_t address = 0x7000 + 0x123;
    const auto bytes = Pattern(3 * DigestPageBytes + 77);
    std::vector<std::uint64_t> digests{1, 2, 3};
    AgcDriver::GuestMemory::PageDigests(address, bytes, digests);
    Require(digests.size() == DigestPages(address, bytes.size()) && digests.size() == 4, "the digests of an unaligned snapshot do not count its pages");
    const std::size_t head = DigestPageBytes - 0x123;
    Require(digests[0] == PageDigest(bytes.data(), head), "the first digest does not cover the snapshot's bytes up to the first page boundary");
    Require(digests[1] == PageDigest(bytes.data() + head, DigestPageBytes) && digests[2] == PageDigest(bytes.data() + head + DigestPageBytes, DigestPageBytes), "a middle digest does not cover one whole page");
    Require(digests[3] == PageDigest(bytes.data() + head + 2 * DigestPageBytes, bytes.size() - head - 2 * DigestPageBytes), "the last digest does not cover the snapshot's bytes after the last page boundary");
    AgcDriver::GuestMemory::PageDigests(address, {}, digests);
    Require(digests.empty(), "an empty snapshot kept digests");
    Require(AgcDriver::GuestMemory::EqualsCommittedDigests(address, 0, digests) && AgcDriver::GuestMemory::EqualsCommittedDigestsUnsynced(address, 0, digests), "an empty range did not compare equal");
    std::puts("page digest CPU tests passed");
}

constexpr std::size_t Page = 4096;

class Fixture {
public:
    explicit Fixture(std::size_t bytes) : bytes(bytes), pattern(Pattern(bytes)) {
#ifdef _WIN32
        source = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
        Require(source != nullptr, "cannot reserve the digest fixture");
        GuestArena::GuestArenaCommit_nid_postfix(source, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "cannot map the digest fixture");
        source = static_cast<std::byte*>(mapped);
#endif
        { GuestAllocations::Mutation mutation; mutation.Add(source, bytes, true, true, false); }
        Fill();
    }

    ~Fixture() {
        { GuestAllocations::Mutation mutation; mutation.Remove(source); }
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(source, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(source, bytes);
#else
        munmap(source, bytes);
#endif
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    void Fill() {
        std::memcpy(source, pattern.data(), bytes);
        Known();
    }

    void Forget() {
        GuestAllocations::Mutation mutation;
        mutation.Protect(source, bytes, true, true, false, [] {});
    }

    void Known() {
        Forget();
        Require(AgcDriver::GuestMemory::Accessible(source, bytes), "the digest fixture is not readable");
    }

#ifdef _WIN32
    void Release(std::size_t offset) { Require(VirtualFree(source + offset, Page, MEM_DECOMMIT), "cannot release a fixture page"); }
    void Restore(std::size_t offset) { Require(VirtualAlloc(source + offset, Page, MEM_COMMIT, PAGE_READWRITE) != nullptr, "cannot restore a fixture page"); }
    void AfterRelease() {}
#else
    void Release(std::size_t offset) { Require(mmap(source + offset, Page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0) != MAP_FAILED, "cannot release a fixture page"); }
    void Restore(std::size_t offset) { Require(mmap(source + offset, Page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED, "cannot restore a fixture page"); }
    void AfterRelease() { Forget(); }
#endif
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(source); }

    std::size_t bytes;
    std::vector<std::byte> pattern;
    std::byte* source = nullptr;
};

#ifdef _WIN32
void GuardedDigestTests() {
    using namespace AgcDriver::GuestMemory;
    Fixture fixture(2 * Page);
    const auto address = fixture.Address() + Page - DigestStripeBytes;
    auto lanes = DigestStart();
    Require(GuestArena::GuestArenaDigestGuarded_nid_no_patch(address, lanes.data(), DigestStripeBytes), "cannot hash the last stripe of a committed page");
    const auto* expected = fixture.pattern.data() + Page - DigestStripeBytes;
    Require(DigestFinish(lanes, expected, 0, DigestStripeBytes) == PageDigest(expected, DigestStripeBytes), "the guarded stripe differs from the copied stripe");
    fixture.Release(Page);
    lanes = DigestStart();
    Require(!GuestArena::GuestArenaDigestGuarded_nid_no_patch(address, lanes.data(), 2 * DigestStripeBytes), "the guarded digest accepted a released stripe");
    Require(lanes == DigestStart(), "a failed guarded digest changed its input lanes");
    fixture.Restore(Page);
}
#endif

bool BothEqual(std::uint64_t address, std::span<const std::byte> snapshot, std::span<const std::uint64_t> digests, const char* what) {
    const bool byBytes = AgcDriver::GuestMemory::EqualsCommittedUnsynced(address, snapshot);
    const bool byDigests = AgcDriver::GuestMemory::EqualsCommittedDigestsUnsynced(address, snapshot.size(), digests);
    Require(byBytes == byDigests, std::string("the digest compare answered ") + (byDigests ? "equal" : "changed") + " where the byte compare answered " + (byBytes ? "equal" : "changed") + ": " + what);
    return byDigests;
}

void ReadableTests() {
    constexpr std::size_t bytes = 1u << 20u;
    Fixture fixture(bytes);
    struct Window {
        std::size_t offset;
        std::size_t length;
    };
    for (const auto window : {Window{0, bytes}, Window{0x123, bytes - 0x123}, Window{0x123, 5 * Page + 9}, Window{3 * Page, 4 * Page}, Window{Page - 16, 32}, Window{7, 9}, Window{0x123, 70 * Page}}) {
        const auto address = fixture.Address() + window.offset;
        std::vector<std::byte> snapshot(window.length);
        fixture.Known();
        AgcDriver::GuestMemory::ReadCommittedUnsynced(address, snapshot);
        Require(std::memcmp(snapshot.data(), fixture.pattern.data() + window.offset, window.length) == 0, "the fixture snapshot does not hold the guest bytes");
        std::vector<std::uint64_t> digests;
        AgcDriver::GuestMemory::PageDigests(address, snapshot, digests);
        Require(BothEqual(address, snapshot, digests, "unchanged guest memory"), "unchanged guest memory did not match its page digests");
        Require(AgcDriver::GuestMemory::EqualsCommittedDigests(address, window.length, digests), "unchanged guest memory did not match its page digests behind the flush hook");
        for (const std::size_t at : {std::size_t{0}, std::size_t{1}, Page - window.offset % Page - 1, Page - window.offset % Page, window.length / 2, 64 * Page - window.offset % Page - 1, 64 * Page - window.offset % Page, 65 * Page + 5, window.length - 2, window.length - 1}) {
            if (at >= window.length) continue;
            auto* byte = fixture.source + window.offset + at;
            *byte ^= std::byte{0x10};
            Require(!BothEqual(address, snapshot, digests, "one changed guest byte"), "a guest byte changed at offset " + std::to_string(at) + " of a " + std::to_string(window.length) + "-byte snapshot still matched its page digests");
            *byte ^= std::byte{0x10};
            Require(BothEqual(address, snapshot, digests, "a guest byte changed back"), "guest memory changed back did not match its page digests");
        }
        if (window.offset != 0) {
            fixture.source[window.offset - 1] ^= std::byte{0xff};
            Require(BothEqual(address, snapshot, digests, "a byte before the snapshot"), "a byte changed before the snapshot's first byte was compared");
            fixture.source[window.offset - 1] ^= std::byte{0xff};
        }
        if (window.offset + window.length < bytes) {
            fixture.source[window.offset + window.length] ^= std::byte{0xff};
            Require(BothEqual(address, snapshot, digests, "a byte after the snapshot"), "a byte changed after the snapshot's last byte was compared");
            fixture.source[window.offset + window.length] ^= std::byte{0xff};
        }
    }
    std::puts("page digests over readable guest memory passed");
}

void ReleasedPageTests() {
    constexpr std::size_t bytes = 80 * Page;
    constexpr std::size_t middle = 5 * Page;
    constexpr std::size_t second = 70 * Page;
    constexpr std::size_t last = bytes - Page;
    Fixture fixture(bytes);
    const auto hole = [&](std::size_t index) { return (index >= middle && index < middle + Page) || (index >= second && index < second + Page) || index >= last; };
    const auto prepare = [&] {
        for (const auto offset : {middle, second, last}) fixture.Restore(offset);
        fixture.Fill();
        for (const auto offset : {middle, second, last}) fixture.Release(offset);
        fixture.AfterRelease();
    };
    for (const std::size_t offset : {std::size_t{0}, std::size_t{0x123}}) {
        const auto address = fixture.Address() + offset;
        const auto length = bytes - offset;
        std::vector<std::byte> snapshot(fixture.pattern.begin() + offset, fixture.pattern.end());
        for (std::size_t index = 0; index < length; ++index) {
            if (hole(offset + index)) snapshot[index] = std::byte{0x77};
        }
        std::vector<std::uint64_t> digests;
        AgcDriver::GuestMemory::PageDigests(address, snapshot, digests);
        prepare();
        Require(BothEqual(address, snapshot, digests, "released pages, first walk"), "the digest compare did not leave out released pages");
        Require(BothEqual(address, snapshot, digests, "released pages, second walk"), "the digest compare did not leave out released pages on the second walk");
        for (const std::size_t mismatch : {Page - 1, middle - 1, middle + Page, second - 1, second + Page, last - 1}) {
            prepare();
            fixture.source[mismatch] ^= std::byte{1};
            Require(!BothEqual(address, snapshot, digests, "a change beside a released page"), "the digest compare missed a difference beside a released page at " + std::to_string(mismatch));
            Require(!BothEqual(address, snapshot, digests, "a change beside a released page, second walk"), "the digest compare missed a difference beside a released page on the second walk");
        }

        prepare();
        std::vector<std::byte> read(length, std::byte{0xff});
        AgcDriver::GuestMemory::ReadCommittedUnsynced(address, read);
        for (std::size_t index = 0; index < length; ++index) Require(read[index] == (hole(offset + index) ? std::byte{} : fixture.pattern[offset + index]), "the fixture read did not zero its released pages");
        AgcDriver::GuestMemory::PageDigests(address, read, digests);
        Require(BothEqual(address, read, digests, "a snapshot read over released pages"), "a snapshot read over released pages did not match its page digests");
        fixture.Restore(middle);
        std::memset(fixture.source + middle, 0, Page);
        fixture.Forget();
        Require(BothEqual(address, read, digests, "a released page committed again as zeros"), "a page committed again with zeros did not match the digest of its zero snapshot");
        fixture.source[middle + 17] = std::byte{0x42};
        Require(!BothEqual(address, read, digests, "a released page committed again with content"), "a page committed again with new content matched the digest of its zero snapshot");
        fixture.Release(middle);
        fixture.AfterRelease();
        Require(BothEqual(address, read, digests, "the page released again"), "the page released again was compared");
    }
    for (const auto offset : {middle, second, last}) fixture.Restore(offset);
    std::puts("page digests over released guest pages passed");
}

void CutPageTests() {
    constexpr std::size_t bytes = 8 * Page;
    Fixture fixture(bytes);
    struct Case {
        std::size_t offset;
        std::size_t length;
        std::vector<std::size_t> released;
        std::vector<std::size_t> beside;
        const char* what;
    };
    const std::vector<Case> cases{
        {0x123, 5 * Page + 0x200 - 0x123, {5 * Page}, {5 * Page - 1}, "its cut last page"},
        {Page + 0x123, 3 * Page, {Page}, {2 * Page}, "its cut first page"},
        {Page + 0x123, 4 * Page - 0x246, {Page, 4 * Page}, {2 * Page, 4 * Page - 1}, "its cut first and last pages"},
        {2 * Page + 0x40, 0x80, {2 * Page}, {}, "the one page it lies in"},
        {3 * Page, Page, {3 * Page}, {}, "its one whole page"},
    };
    for (const auto& test : cases) {
        const auto address = fixture.Address() + test.offset;
        const std::string what = std::string("a snapshot with ") + test.what + " released";
        for (std::size_t page = 0; page < bytes; page += Page) fixture.Restore(page);
        fixture.Fill();
        std::vector<std::byte> snapshot(test.length);
        AgcDriver::GuestMemory::ReadCommittedUnsynced(address, snapshot);
        std::vector<std::uint64_t> digests;
        AgcDriver::GuestMemory::PageDigests(address, snapshot, digests);
        Require(digests.size() == DigestPages(address, test.length), what + ": the digests do not count the pages the snapshot touches");
        for (const auto page : test.released) fixture.Release(page);
        fixture.AfterRelease();
        Require(BothEqual(address, snapshot, digests, "pages released after the snapshot, first walk"), what + " after the snapshot was taken was compared");
        fixture.Forget();
        Require(BothEqual(address, snapshot, digests, "pages released after the snapshot, second walk"), what + " after the snapshot was taken was compared on the second walk");
        for (const auto at : test.beside) {
            fixture.source[at] ^= std::byte{0x08};
            Require(!BothEqual(address, snapshot, digests, "a change beside a released cut page"), what + ": a change at " + std::to_string(at) + " beside a released page was missed");
            fixture.source[at] ^= std::byte{0x08};
        }
        std::vector<std::byte> read(test.length, std::byte{0xff});
        AgcDriver::GuestMemory::ReadCommittedUnsynced(address, read);
        AgcDriver::GuestMemory::PageDigests(address, read, digests);
        Require(BothEqual(address, read, digests, "a snapshot read over released cut pages"), what + ": a snapshot read over the released pages did not match its digests");
        const auto page = test.released.back();
        fixture.Restore(page);
        std::memset(fixture.source + page, 0, Page);
        fixture.Forget();
        Require(BothEqual(address, read, digests, "a released cut page committed again as zeros"), what + ": the page committed again as zeros did not match the digest of its zero snapshot");
        const auto end = test.offset + test.length;
        if (page + Page > end) {
            fixture.source[page + Page - 1] = std::byte{0x42};
            Require(BothEqual(address, read, digests, "a byte after the snapshot in its cut last page"), what + ": a byte after the snapshot's end in its cut last page was compared");
            fixture.source[page + Page - 1] = std::byte{0};
        }
        if (page < test.offset) {
            fixture.source[page] = std::byte{0x42};
            Require(BothEqual(address, read, digests, "a byte before the snapshot in its cut first page"), what + ": a byte before the snapshot's start in its cut first page was compared");
            fixture.source[page] = std::byte{0};
        }
        const auto inside = std::max(page, test.offset);
        fixture.source[inside] = std::byte{0x42};
        Require(!BothEqual(address, read, digests, "a released cut page committed again with content"), what + ": the page committed again with content inside the snapshot matched the digest of its zero snapshot");
    }
    for (std::size_t page = 0; page < bytes; page += Page) fixture.Restore(page);
    std::puts("page digests over released cut pages passed");
}

void ThreadTests() {
    constexpr std::size_t threads = 4;
    constexpr std::size_t window = 64 * Page;
    constexpr std::size_t rounds = 200;
    Fixture fixture(threads * window);
    std::vector<std::string> failures(threads);
    std::vector<std::thread> workers;
    for (std::size_t index = 0; index < threads; ++index) {
        workers.emplace_back([&fixture, &failures, index] {
            try {
                const auto offset = index * window + (0x123 * (index + 1)) % Page;
                const auto length = window - Page;
                const auto address = fixture.Address() + offset;
                const std::vector<std::byte> snapshot(fixture.pattern.begin() + static_cast<std::ptrdiff_t>(offset), fixture.pattern.begin() + static_cast<std::ptrdiff_t>(offset + length));
                std::vector<std::uint64_t> digests;
                AgcDriver::GuestMemory::PageDigests(address, snapshot, digests);
                for (std::size_t round = 0; round < rounds; ++round) {
                    const auto at = round * 4099u % length;
                    Require(AgcDriver::GuestMemory::EqualsCommittedDigestsUnsynced(address, length, digests), "its unchanged window did not match its page digests");
                    fixture.source[offset + at] ^= std::byte{0x01};
                    Require(!AgcDriver::GuestMemory::EqualsCommittedDigestsUnsynced(address, length, digests), "a change at " + std::to_string(at) + " of its window was missed");
                    fixture.source[offset + at] ^= std::byte{0x01};
                }
            } catch (const std::exception& error) {
                failures[index] = error.what();
            }
        });
    }
    for (auto& worker : workers) worker.join();
    for (std::size_t index = 0; index < threads; ++index) Require(failures[index].empty(), "thread " + std::to_string(index) + " comparing page digests at the same time as the others: " + failures[index]);
    std::puts("page digests compared on 4 threads at once passed");
}

}

int main() {
    try {
        DigestTests();
#ifdef _WIN32
        GuardedDigestTests();
#endif
        ReadableTests();
        ReleasedPageTests();
        CutPageTests();
        ThreadTests();
        std::puts("snapshot page digest tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
