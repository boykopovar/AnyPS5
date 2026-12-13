#include "prx/libSceAjm.native/include/WVorbisSetup.hpp"

#include <algorithm>
#include <array>
#include <bit>

extern "C" const std::uint8_t* AjmWVorbisCodebook_nid_no_patch(std::uint32_t id, std::size_t* size);

namespace {

constexpr int OutputTooSmall = static_cast<int>(0x8A6E0003u);
constexpr int InvalidSetup = static_cast<int>(0x8A6E0004u);
constexpr int UnknownCodebook = static_cast<int>(0x8A6E0005u);
constexpr int CodebookFailure = static_cast<int>(0x8A6E0006u);
constexpr std::size_t PartLengthMax = 0xFFFF;
constexpr std::uint8_t SetupMagic[] {5, 'v', 'o', 'r', 'b', 'i', 's'};
constexpr std::uint32_t CodebookIdMax = 0x255;
constexpr std::uint32_t FloorPositionsMax = 63;
constexpr unsigned TableLevelBits = 2;
constexpr std::size_t TableCountMax = 700;
constexpr std::uint32_t TableLinkMax = 0x7FF;
constexpr std::size_t TableSymbolMax = 0x7FE;
constexpr std::uint16_t TableLeaf = 0x8000;
constexpr unsigned TableBitsShift = 11;
constexpr std::uint8_t PackedValueWords = 3;
constexpr std::int32_t FloatExponentOffset = 787;
constexpr std::int32_t FloatZeroExponent = -9999;

class BitReader {
public:
    BitReader(const std::uint8_t* data, std::size_t bytes) : data_(data), bits_(bytes * 8) {}

    std::uint32_t Read(unsigned count) {
        if (overrun_ || count > bits_ - position_) {
            overrun_ = true;
            return 0xFFFFFFFFu;
        }
        std::uint32_t value = 0;
        for (unsigned i = 0; i < count; ++i, ++position_) value |= static_cast<std::uint32_t>(data_[position_ >> 3] >> (position_ & 7) & 1u) << i;
        return value;
    }

    bool Overrun() const { return overrun_; }
    std::size_t Position() const { return position_; }

private:
    const std::uint8_t* data_;
    std::size_t bits_;
    std::size_t position_ = 0;
    bool overrun_ = false;
};

class BitWriter {
public:
    explicit BitWriter(std::vector<std::uint8_t>& out) : out_(out) {}

    void Write(std::uint32_t value, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            if (used_ == 0) out_.push_back(0);
            out_.back() = static_cast<std::uint8_t>(out_.back() | (value >> i & 1u) << used_);
            used_ = (used_ + 1) & 7;
        }
    }

    void Align() { used_ = 0; }

    void Bytes(std::uint32_t value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) out_.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    }

private:
    std::vector<std::uint8_t>& out_;
    unsigned used_ = 0;
};

void ReadFloor(BitReader& in, std::uint32_t books) {
    const std::uint32_t partitions = in.Read(5);
    std::array<std::uint32_t, 31> partitionClass {};
    std::array<std::uint32_t, 16> classDimensions {};
    std::uint32_t classes = 0;
    for (std::uint32_t i = 0; i < partitions && !in.Overrun(); ++i) {
        partitionClass[i] = in.Read(4) & 15u;
        classes = std::max(classes, partitionClass[i] + 1);
    }
    for (std::uint32_t i = 0; i < classes; ++i) {
        classDimensions[i] = in.Read(3) + 1;
        const std::uint32_t subclassBits = in.Read(2);
        if (in.Overrun()) return;
        if (subclassBits != 0 && in.Read(8) >= books) return;
        for (std::uint32_t k = 0; k < (1u << subclassBits); ++k) {
            const auto book = static_cast<std::uint8_t>(in.Read(8) - 1);
            if (in.Overrun() || (book >= books && book != 0xFF)) return;
        }
    }
    in.Read(2);
    const std::uint32_t rangeBits = in.Read(4);
    std::uint32_t positions = 0;
    std::uint32_t read = 0;
    for (std::uint32_t i = 0; i < partitions && !in.Overrun(); ++i) {
        positions += classDimensions[partitionClass[i]];
        if (positions > FloorPositionsMax) return;
        for (; read < positions; ++read) in.Read(rangeBits);
    }
}

void ReadResidue(BitReader& in) {
    in.Read(2);
    in.Read(24);
    in.Read(24);
    in.Read(24);
    const std::uint32_t classifications = in.Read(6) + 1;
    in.Read(8);
    if (in.Overrun()) return;
    std::array<std::uint32_t, 64> cascade {};
    for (std::uint32_t i = 0; i < classifications; ++i) {
        cascade[i] = in.Read(3);
        if (in.Read(1) != 0) cascade[i] |= in.Read(5) << 3;
        if (in.Overrun()) return;
    }
    for (std::uint32_t i = 0; i < classifications; ++i) {
        for (int k = std::popcount(cascade[i]); k > 0; --k) in.Read(8);
    }
}

void ReadMapping(BitReader& in, std::int32_t channels, std::uint32_t floors, std::uint32_t residues) {
    if (channels <= 0) return;
    const auto channelCount = static_cast<std::uint32_t>(channels);
    const std::uint32_t submaps = in.Read(1) != 0 ? in.Read(4) + 1 : 1;
    if (in.Read(1) != 0) {
        const unsigned channelBits = static_cast<unsigned>(std::bit_width(channelCount - 1));
        for (std::uint32_t steps = in.Read(8) + 1; steps > 0; --steps) {
            const std::uint32_t magnitude = in.Read(channelBits);
            const std::uint32_t angle = in.Read(channelBits);
            if (magnitude == angle || magnitude >= channelCount || angle >= channelCount) return;
        }
    }
    if (in.Read(2) != 0) return;
    if (submaps > 1) {
        for (std::uint32_t i = 0; i < channelCount; ++i) {
            if (in.Read(4) >= submaps) return;
        }
    }
    for (std::uint32_t i = 0; i < submaps; ++i) {
        in.Read(8);
        if (in.Read(8) >= floors) return;
        if (in.Read(8) >= residues) return;
    }
}

struct PackedFloat {
    std::int32_t mantissa;
    std::int32_t exponent;
};

PackedFloat UnpackFloat(std::uint32_t packed) {
    const std::uint32_t mantissa = packed & 0x1FFFFFu;
    if (mantissa == 0) return {0, FloatZeroExponent};
    const int leading = std::countl_zero(mantissa);
    const auto value = static_cast<std::int32_t>(mantissa << (leading - 1));
    const std::int32_t exponent = static_cast<std::int32_t>(packed >> 21 & 0x3FFu) - leading - FloatExponentOffset;
    return {(packed & 0x80000000u) != 0 ? -value : value, exponent};
}

std::uint32_t LatticeValues(std::uint32_t entries, std::uint32_t dimensions) {
    const auto fits = [&](std::uint64_t base) {
        std::uint64_t product = 1;
        for (std::uint32_t i = 0; i < dimensions && product <= entries; ++i) product *= base;
        return product <= entries;
    };
    std::uint32_t values = 1;
    while (fits(std::uint64_t {values} + 1)) ++values;
    return values;
}

struct Codeword {
    std::uint32_t aligned;
    std::uint16_t entry;
    std::uint8_t length;
};

struct Codebook {
    std::uint32_t dimensions = 0;
    std::uint32_t entries = 0;
    std::uint32_t lookup = 0;
    std::uint32_t minimum = 0;
    std::uint32_t delta = 0;
    std::uint32_t valueBits = 0;
    std::uint32_t sequence = 0;
    std::uint32_t longest = 0;
    std::vector<std::uint32_t> multiplicands;
    std::vector<Codeword> words;
};

struct FreeNode {
    std::uint32_t aligned;
    unsigned depth;
};

bool AssignCodewords(const std::vector<std::uint8_t>& lengths, Codebook& book) {
    std::vector<FreeNode> free {{0, 0}};
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        const unsigned length = lengths[i];
        if (length == 0) continue;
        auto node = free.end();
        for (auto it = free.begin(); it != free.end(); ++it) {
            if (it->depth <= length && (node == free.end() || it->aligned < node->aligned)) node = it;
        }
        if (node == free.end()) return false;
        const FreeNode taken = *node;
        free.erase(node);
        for (unsigned depth = taken.depth; depth < length; ++depth) free.push_back({taken.aligned | 1u << (31 - depth), depth + 1});
        book.words.push_back({taken.aligned, static_cast<std::uint16_t>(i), static_cast<std::uint8_t>(length)});
        book.longest = std::max<std::uint32_t>(book.longest, length);
    }
    std::sort(book.words.begin(), book.words.end(), [](const Codeword& a, const Codeword& b) { return a.aligned < b.aligned; });
    return !book.words.empty();
}

bool UnpackCodebook(const std::uint8_t* data, std::size_t size, Codebook& book) {
    BitReader in(data, size);
    book.dimensions = in.Read(4);
    book.entries = in.Read(14);
    if (in.Overrun()) return false;
    std::vector<std::uint8_t> lengths(book.entries);
    if (in.Read(1) != 0) {
        std::uint32_t length = in.Read(5) + 1;
        for (std::uint32_t done = 0; done < book.entries; ++length) {
            const std::uint32_t count = in.Read(static_cast<unsigned>(std::bit_width(book.entries - done)));
            if (in.Overrun() || count > book.entries - done || length > 32) return false;
            std::fill_n(lengths.begin() + done, count, static_cast<std::uint8_t>(length));
            done += count;
        }
    } else {
        const unsigned lengthBits = in.Read(3);
        const bool sparse = in.Read(1) != 0;
        for (std::uint32_t i = 0; i < book.entries; ++i) {
            if (!sparse || in.Read(1) != 0) lengths[i] = static_cast<std::uint8_t>(in.Read(lengthBits) + 1);
        }
    }
    book.lookup = in.Read(1);
    if (book.lookup != 0) {
        book.minimum = in.Read(32);
        book.delta = in.Read(32);
        book.valueBits = in.Read(4) + 1;
        book.sequence = in.Read(1);
        if (in.Overrun() || book.dimensions == 0 || book.entries == 0) return false;
        book.multiplicands.resize(LatticeValues(book.entries, book.dimensions));
        for (auto& value : book.multiplicands) value = in.Read(book.valueBits);
    }
    return !in.Overrun() && AssignCodewords(lengths, book);
}

struct Table {
    std::size_t first;
    std::size_t last;
    std::size_t offset;
    unsigned depth;
    unsigned width;
};

unsigned Reversed(std::uint32_t value, unsigned bits) {
    unsigned result = 0;
    for (unsigned i = 0; i < bits; ++i) result |= (value >> (bits - 1 - i) & 1u) << i;
    return result;
}

bool BuildTable(const Codebook& book, std::vector<std::uint16_t>& table) {
    if (book.words.size() > TableSymbolMax + 1) return false;
    std::vector<Table> tables {{0, book.words.size(), 0, 0, std::min(TableLevelBits, book.longest)}};
    table.assign(std::size_t {1} << tables[0].width, 0);
    for (std::size_t t = 0; t < tables.size(); ++t) {
        const Table current = tables[t];
        for (std::size_t i = current.first; i < current.last;) {
            const Codeword& word = book.words[i];
            const unsigned remaining = word.length - current.depth;
            const std::uint32_t tail = word.aligned << current.depth;
            if (remaining <= current.width) {
                const std::uint32_t symbol = book.lookup != 0 ? static_cast<std::uint32_t>(i) : word.entry;
                const unsigned low = Reversed(tail >> (32 - remaining), remaining);
                for (unsigned index = low; index < (1u << current.width); index += 1u << remaining) {
                    table[current.offset + index] = static_cast<std::uint16_t>(TableLeaf | remaining << TableBitsShift | symbol);
                }
                ++i;
                continue;
            }
            const std::uint32_t prefix = tail >> (32 - current.width);
            std::size_t end = i + 1;
            while (end < current.last && (book.words[end].aligned << current.depth) >> (32 - current.width) == prefix) ++end;
            const unsigned depth = current.depth + current.width;
            const unsigned width = std::min(TableLevelBits, book.longest - depth);
            const std::size_t offset = table.size();
            if (offset - current.offset > TableLinkMax || tables.size() >= TableCountMax) return false;
            table[current.offset + Reversed(prefix, current.width)] = static_cast<std::uint16_t>((width - 1) << TableBitsShift | (offset - current.offset));
            tables.push_back({i, end, offset, depth, width});
            table.resize(offset + (std::size_t {1} << width), 0);
            i = end;
        }
    }
    return table.size() <= 0xFFFF;
}

bool WriteRecord(const Codebook& book, std::vector<std::uint8_t>& packet) {
    std::vector<std::uint16_t> table;
    if (!BuildTable(book, table)) return false;
    BitWriter out(packet);
    out.Bytes(book.dimensions, 1);
    out.Bytes(book.entries, 2);
    out.Bytes(static_cast<std::uint32_t>(book.words.size()), 2);
    out.Bytes(book.lookup, 1);
    out.Bytes(PackedValueWords, 1);
    if (book.lookup != 0) {
        const auto values = static_cast<std::uint32_t>(book.multiplicands.size());
        for (std::size_t i = 0; i < book.words.size(); ++i) {
            std::uint32_t packed = 0;
            std::uint32_t lattice = book.words[i].entry;
            for (std::uint32_t k = 0; k < book.dimensions; ++k, lattice /= values) packed |= book.multiplicands[lattice % values] << (book.valueBits * k & 31u);
            out.Bytes(packed, 4);
        }
    }
    out.Bytes(0, 1);
    out.Bytes(static_cast<std::uint32_t>(table.size()), 2);
    for (const std::uint16_t entry : table) out.Bytes(entry, 2);
    out.Bytes(book.longest, 1);
    PackedFloat minimum {};
    PackedFloat delta {};
    if (book.lookup != 0) {
        minimum = UnpackFloat(book.minimum);
        delta = UnpackFloat(book.delta);
    }
    out.Bytes(static_cast<std::uint32_t>(minimum.mantissa), 4);
    out.Bytes(book.lookup != 0 ? static_cast<std::uint32_t>(delta.mantissa >> book.valueBits) : 0, 4);
    out.Bytes(book.lookup != 0 ? static_cast<std::uint32_t>(minimum.exponent) : 0, 2);
    out.Bytes(book.lookup != 0 ? static_cast<std::uint32_t>(delta.exponent) + book.valueBits : 0, 2);
    out.Bytes(book.valueBits, 4);
    out.Bytes(book.sequence, 4);
    out.Bytes(std::min(TableLevelBits, book.longest) - 1, 4);
    out.Bytes(static_cast<std::uint32_t>(delta.mantissa), 4);
    out.Bytes(book.lookup != 0 ? static_cast<std::uint32_t>(delta.exponent) : 0, 4);
    return true;
}

}

int AjmWVorbisBuildSetupPacket_nid_no_patch(std::int32_t channels, const std::uint8_t* input, std::size_t inputSize, std::size_t outputCapacity,
                                            std::vector<std::uint8_t>& packet) {
    packet.clear();
    if (outputCapacity < sizeof(SetupMagic)) return OutputTooSmall;
    BitReader in(input, inputSize);
    const std::uint32_t books = in.Read(8) + 1;
    for (std::uint32_t i = 0; i < books; ++i) in.Read(10);
    const std::size_t copyStart = in.Position();
    const std::uint32_t floors = in.Read(6) + 1;
    for (std::uint32_t i = 0; i < floors && !in.Overrun(); ++i) ReadFloor(in, books);
    const std::uint32_t residues = in.Read(6) + 1;
    for (std::uint32_t i = 0; i < residues && !in.Overrun(); ++i) ReadResidue(in);
    const std::uint32_t mappings = in.Read(6) + 1;
    for (std::uint32_t i = 0; i < mappings && !in.Overrun(); ++i) ReadMapping(in, channels, floors, residues);
    const std::uint32_t modes = in.Read(6) + 1;
    for (std::uint32_t i = 0; i < modes && !in.Overrun(); ++i) {
        in.Read(1);
        in.Read(8);
    }
    if (in.Overrun()) return InvalidSetup;
    const std::size_t copyEnd = in.Position();

    packet.assign(std::begin(SetupMagic), std::end(SetupMagic));
    BitWriter out(packet);
    out.Bytes(0, 2);
    out.Write(books - 1, 8);
    BitReader copy(input, inputSize);
    for (std::size_t skipped = 0; skipped < copyStart; ++skipped) copy.Read(1);
    for (std::size_t bit = copyStart; bit < copyEnd; ++bit) out.Write(copy.Read(1), 1);
    out.Write(1, 1);
    out.Align();
    if (packet.size() > PartLengthMax) return InvalidSetup;
    packet[sizeof(SetupMagic)] = static_cast<std::uint8_t>(packet.size());
    packet[sizeof(SetupMagic) + 1] = static_cast<std::uint8_t>(packet.size() >> 8);

    BitReader ids(input, inputSize);
    ids.Read(8);
    for (std::uint32_t i = 0; i < books; ++i) {
        const std::uint32_t id = ids.Read(10);
        if (id > CodebookIdMax) return UnknownCodebook;
        std::size_t size = 0;
        const std::uint8_t* data = AjmWVorbisCodebook_nid_no_patch(id, &size);
        Codebook book;
        if (data == nullptr || !UnpackCodebook(data, size, book) || !WriteRecord(book, packet)) return CodebookFailure;
    }
    packet.push_back(1);
    return packet.size() > outputCapacity ? OutputTooSmall : 0;
}
