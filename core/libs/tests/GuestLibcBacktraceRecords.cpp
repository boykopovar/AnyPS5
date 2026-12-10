#include "prx/libc/include/Api.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

constexpr std::size_t NameOffset = 0x10;
constexpr unsigned char Guard = 0xa5;

struct RecordHeader {
    const RecordHeader* next;
    std::uint32_t offset;
    std::uint32_t reserved;
};
static_assert(sizeof(RecordHeader) == NameOffset);

int failures = 0;

void Fail(const char* label) {
    std::fprintf(stderr, "FAIL: %s\n", label);
    ++failures;
}

std::size_t PaddedNameSize(std::size_t nameLength) {
    return (NameOffset + nameLength + 1 + 7) & ~std::size_t{7};
}

bool CheckChain(int limit, int& reported, std::size_t& reportedSize, std::size_t& firstRecord) {
    int count = -1;
    std::size_t size = 0;
    if (sceLibcBacktraceGetBufferSize_nid_postfix(limit, &count, &size) != 0) {
        Fail("get-buffer-size did not return 0");
        return false;
    }
    if (count < 0) {
        Fail("negative frame count");
        return false;
    }
    if (limit >= 0 && count > limit) {
        Fail("limit exceeded");
        return false;
    }
    reported = count;
    reportedSize = size;

    std::vector<unsigned char> buffer(size == 0 ? 8 : size, Guard);
    int selfCount = -1;
    if (sceLibcBacktraceSelf_nid_postfix(limit, buffer.data(), size, &selfCount) != 0) {
        Fail("self did not return 0");
        return false;
    }
    if (selfCount != count) {
        Fail("self count differs from reported count");
        return false;
    }

    const auto base = buffer.data();
    std::size_t used = 0;
    for (int index = 0; index < count; ++index) {
        if (used + sizeof(RecordHeader) > buffer.size()) {
            Fail("record header beyond the reported size");
            return false;
        }
        RecordHeader header{};
        for (std::size_t byte = 0; byte < sizeof(RecordHeader); ++byte)
            reinterpret_cast<unsigned char*>(&header)[byte] = base[used + byte];
        if (header.reserved != 0) {
            Fail("reserved word is not zero");
            return false;
        }
        std::size_t nameLength = 0;
        bool terminated = false;
        while (used + NameOffset + nameLength < buffer.size()) {
            if (base[used + NameOffset + nameLength] == 0) {
                terminated = true;
                break;
            }
            ++nameLength;
        }
        if (!terminated) {
            Fail("module name is not terminated inside its record");
            return false;
        }
        const auto recordSize = PaddedNameSize(nameLength);
        if (index == 0) firstRecord = recordSize;
        if (used + recordSize > buffer.size()) {
            Fail("record exceeds the reported size");
            return false;
        }
        if (index + 1 < count) {
            if (header.next != reinterpret_cast<const RecordHeader*>(base + used + recordSize)) {
                Fail("next pointer skips a record");
                return false;
            }
        } else if (header.next != nullptr) {
            Fail("last record does not end the chain");
            return false;
        }
        for (std::size_t byte = used + NameOffset + nameLength + 1; byte < used + recordSize; ++byte) {
            if (base[byte] != 0) {
                Fail("padding inside a record is not zero");
                return false;
            }
        }
        used += recordSize;
    }
    if (used != size) {
        Fail("written records do not match the reported size");
        return false;
    }
    for (std::size_t byte = used; byte < buffer.size(); ++byte) {
        if (buffer[byte] != Guard) {
            Fail("guard bytes after the records were overwritten");
            return false;
        }
    }
    return true;
}

bool CheckTruncated(std::size_t firstRecord) {
    if (firstRecord < sizeof(RecordHeader)) {
        Fail("reported size is smaller than one record");
        return false;
    }
    std::vector<unsigned char> exact(firstRecord, Guard);
    int count = -1;
    if (sceLibcBacktraceSelf_nid_postfix(-1, exact.data(), firstRecord, &count) != 0) {
        Fail("exact-capacity self did not return 0");
        return false;
    }
    if (count != 1) {
        Fail("exact-capacity self wrote an unexpected number of records");
        return false;
    }
    std::vector<unsigned char> empty(sizeof(RecordHeader), Guard);
    int skipped = -1;
    if (sceLibcBacktraceSelf_nid_postfix(-1, empty.data(), 0, &skipped) != 0) {
        Fail("zero-capacity self did not return 0");
        return false;
    }
    if (skipped != 0) {
        Fail("zero-capacity self wrote a record");
        return false;
    }
    for (std::size_t byte = 0; byte < empty.size(); ++byte) {
        if (empty[byte] != Guard) {
            Fail("zero-capacity self touched the buffer");
            return false;
        }
    }
    return true;
}

bool CheckRejected() {
    int count = 0;
    std::size_t size = 0;
    std::vector<unsigned char> buffer(64, Guard);
    if (sceLibcBacktraceGetBufferSize_nid_postfix(-1, nullptr, &size) != 1) {
        Fail("null count was not rejected");
        return false;
    }
    if (sceLibcBacktraceGetBufferSize_nid_postfix(-1, &count, nullptr) != 1) {
        Fail("null size was not rejected");
        return false;
    }
    if (sceLibcBacktraceSelf_nid_postfix(-1, nullptr, buffer.size(), &count) != 1) {
        Fail("null buffer was not rejected");
        return false;
    }
    if (sceLibcBacktraceSelf_nid_postfix(-1, buffer.data(), buffer.size(), nullptr) != 1) {
        Fail("null count on self was not rejected");
        return false;
    }
    return true;
}

bool CheckOnce() {
    int full = 0;
    std::size_t fullSize = 0;
    std::size_t firstRecord = 0;
    if (!CheckChain(-1, full, fullSize, firstRecord)) return false;
    if (full < 1) {
        Fail("no frame was recorded");
        return false;
    }
    if (firstRecord > fullSize) {
        Fail("first record is larger than the reported size");
        return false;
    }
    for (int limit = 1; limit <= 3; ++limit) {
        int counted = 0;
        std::size_t limitedSize = 0;
        std::size_t limitedFirst = 0;
        if (!CheckChain(limit, counted, limitedSize, limitedFirst)) return false;
        const int expected = limit < full ? limit : full;
        if (counted != expected) {
            Fail("limit did not bound the frame count");
            return false;
        }
        if (limitedFirst != firstRecord) {
            Fail("first record differs between limits");
            return false;
        }
        if (counted == full && limitedSize != fullSize) {
            Fail("a non-binding limit changed the reported size");
            return false;
        }
    }
    if (!CheckTruncated(firstRecord)) return false;
    return CheckRejected();
}

[[gnu::noinline]] bool CheckNested() {
    return CheckOnce();
}

}  // namespace

int main() {
    if (!CheckNested()) return 1;
    if (failures != 0) return 1;
    std::printf("PASS: backtrace records chain, respect the limit and reject null outputs\n");
    return 0;
}
