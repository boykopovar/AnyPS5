#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceAcm/include/InventoryExports.hpp"
#include "prx/libSceAcm/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <limits>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <complex>
#include <memory>
#include <mutex>
#include <numbers>
#include <numeric>
#include <unordered_map>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace {

constexpr int SCE_ACM_ERROR_BAD_CONTEXT = static_cast<int>(0x81940002);
constexpr int SCE_ACM_ERROR_BAD_POINTER = static_cast<int>(0x81940006);
constexpr int SCE_ACM_ERROR_BATCH_FULL = static_cast<int>(0x81940009);
constexpr int SCE_ACM_ERROR_ALIGNMENT = static_cast<int>(0x8194000A);
constexpr std::size_t ReverbDescriptorSize = 0x280;
constexpr AcmBatchId NoBatch = 0xFFFFFFFFu;

struct AcmContext {
    std::mutex mutex;
    std::uint64_t completed = 0;
    bool destroyed = false;
};

std::mutex g_mutex;
std::unordered_map<AcmContextId, std::shared_ptr<AcmContext>> g_contexts;
std::atomic<AcmContextId> g_nextContext{1};
std::atomic<void (*)()> g_destroyWaitHook{nullptr};

std::shared_ptr<AcmContext> FindContext(AcmContextId id) {
    std::lock_guard lock(g_mutex);
    const auto found = g_contexts.find(id);
    return found == g_contexts.end() ? nullptr : found->second;
}

struct ReverbEntry {
    const void* samples;
    std::uint32_t length;
    std::uint32_t startOffset;
    std::uint32_t total;
    const void* metadata;
    const void* filterMetadata;
    void* workspace;
    void* output;
    float gain;
    bool wideSamples;
};

std::uint64_t Address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

template <typename T>
bool loadGuest(T& value, const void* address) {
    return GuestCopyIn_nid_no_patch(const_cast<void*>(static_cast<const void*>(&value)), address, sizeof(T));
}

template <typename T>
bool storeGuest(void* address, const T& value) {
    return GuestCopyOut_nid_no_patch(address, &value, sizeof(T));
}

template <typename T>
bool loadGuestAt(T& value, const void* base, std::size_t offset) {
    if (offset > std::numeric_limits<std::size_t>::max() - sizeof(T)) return false;
    const auto address = Address(base);
    const std::uint64_t endOffset = static_cast<std::uint64_t>(offset) + sizeof(T);
    if (address > std::numeric_limits<std::uint64_t>::max() - endOffset) return false;
    return loadGuest(value, reinterpret_cast<const void*>(address + offset));
}

template <typename T>
void loadGuestOrFault(T& value, const void* address, const char* function) {
    const int savedErrno = errno;
    if (loadGuest(value, address)) return;
    errno = savedErrno;
    GuestFault_nid_no_patch(function);
}

template <typename T>
void storeGuestOrFault(void* address, const T& value, const char* function) {
    const int savedErrno = errno;
    if (storeGuest(address, value)) return;
    errno = savedErrno;
    GuestFault_nid_no_patch(function);
}

void copyInOrFault(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    if (GuestCopyIn_nid_no_patch(destination, source, bytes)) return;
    errno = savedErrno;
    GuestFault_nid_no_patch(function);
}

template <std::size_t Size>
bool probeGuestWritable(void* address) {
    std::array<std::byte, Size> snapshot{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(snapshot.data(), address, snapshot.size()) &&
        GuestCopyOut_nid_no_patch(address, snapshot.data(), snapshot.size());
    errno = savedErrno;
    return ok;
}

template <typename T, std::size_t InlineCount>
class SmallStorage {
public:
    explicit SmallStorage(std::size_t count) : data_(inline_.data()) {
        if (count > InlineCount) {
            heap_.resize(count);
            data_ = heap_.data();
        }
    }

    T& operator[](std::size_t index) { return data_[index]; }
    const T& operator[](std::size_t index) const { return data_[index]; }

private:
    std::array<T, InlineCount> inline_{};
    std::vector<T> heap_;
    T* data_;
};

bool hasBatchRoom(const AcmBatchInfo& batch, std::size_t bytes) {
    return batch.offset <= batch.buffer_size && batch.buffer_size - batch.offset >= bytes;
}

bool ReadableBatch(const AcmBatchInfo& info) {
    return info.offset <= info.buffer_size && GuestReadable_nid_no_patch(info.buffer, info.offset);
}

int PublishBatchId(std::uint64_t& completed, AcmBatchId* result) {
    auto next = completed + 1;
    if (static_cast<AcmBatchId>(next) == 0) ++next;
    const auto id = static_cast<AcmBatchId>(next);
    if (!storeGuest(result, id)) return SCE_ACM_ERROR_BAD_POINTER;
    completed = next;
    return 0;
}

std::uint64_t TransformHeader(bool inverse, std::uint32_t pairing, bool real, std::uint32_t inputFormat, std::uint32_t outputFormat, std::uint32_t sizeIndex, std::uint64_t count) {
    return (inverse ? 0 : std::uint64_t{1} << 16) | (static_cast<std::uint64_t>(pairing) << 20) | (real ? std::uint64_t{1} << (inverse ? 23 : 24) : 0) | (std::uint64_t{1} << (inputFormat == 1 ? 25 : 27)) | (std::uint64_t{1} << (outputFormat == 1 ? 26 : 28)) | (std::uint64_t{1} << (17 + sizeIndex)) | (std::min<std::uint64_t>(count, 64000) << 29);
}

enum class BatchResult { Done, BadPointer, Unsupported };

struct Span {
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
};

struct TransformJob {
    std::uint32_t sizeIndex = 0;
    std::uint32_t points = 0;
    bool inverse = false;
    bool halfInput = false;
    bool pairedInput = false;
    bool splitOutput = false;
    std::uint32_t inputFormat = 0;
    std::uint32_t outputFormat = 0;
    std::vector<std::array<Span, 4>> transforms;
};

struct ParsedBatch {
    std::vector<TransformJob> transforms;
};

struct CommandReader {
    std::uintptr_t base;
    std::uint64_t bytes;
    std::uint64_t position = 0;
    BatchResult status = BatchResult::Done;

    bool More() const { return position < bytes; }
    bool Read(std::uint64_t& word, bool advance) {
        if (position >= bytes) {
            status = BatchResult::Unsupported;
            return false;
        }
        if (!loadGuest(word, reinterpret_cast<const void*>(base + position))) {
            status = BatchResult::BadPointer;
            return false;
        }
        if (advance) position += sizeof(word);
        return true;
    }
    bool Next(std::uint64_t& word) { return Read(word, true); }
    bool Peek(std::uint64_t& word) { return Read(word, false); }
};

bool OpWord(std::uint64_t word, std::uint32_t& op) {
    op = static_cast<std::uint32_t>((word >> 8) & 0xFF);
    return (word & 0xFF) == 0x0A && (word >> 16) == 0;
}

bool RecordWord(std::uint64_t word, std::uint32_t first, std::uint32_t last) {
    const auto type = static_cast<std::uint32_t>(word & 0xFF);
    return type >= first && type <= last && ((word >> 8) & 0xFFFFFF) == 0;
}

std::uint64_t ScalarBytes(std::uint32_t format) {
    return format == 1 ? 2 : 4;
}

bool DecodeTransformShape(TransformJob& job, const std::array<std::uint64_t, 5>& words) {
    std::uint32_t input = 0;
    std::uint32_t transform = 0;
    std::uint32_t output = 0;
    if (!OpWord(words[1], input) || !OpWord(words[2], transform) || !OpWord(words[3], output)) return false;
    if (job.sizeIndex == 3) {
        if (transform != 6 && transform != 7) return false;
        job.inverse = transform == 7;
        if (input > 3 || (input & 1) != (job.inverse ? 1u : 0u) || (output & ~1u) != 4) return false;
        job.inputFormat = input >> 1;
        job.halfInput = !job.inverse;
    } else if (transform == 0xA || transform == 0xB) {
        job.halfInput = transform == 0xA;
        if ((input & ~1u) != (job.halfInput ? 0u : 2u) || (output & ~1u) != 8) return false;
        job.inputFormat = input & 1;
    } else if (transform == 0xC) {
        job.inverse = true;
        if ((input & ~1u) != 4 || (output & ~1u) != 6) return false;
        job.inputFormat = input & 1;
    } else {
        return false;
    }
    job.outputFormat = output & 1;
    job.pairedInput = (words[0] & 0xFF) == 7;
    job.splitOutput = (words[4] & 0xFF) == 9;
    if (job.pairedInput && job.halfInput) return false;
    const std::uint64_t inputBytes = job.points * ScalarBytes(job.inputFormat);
    const std::uint64_t outputBytes = job.points * ScalarBytes(job.outputFormat);
    const std::uint64_t readBytes = job.halfInput ? inputBytes / 2 : inputBytes;
    return (words[0] >> 32) == ((readBytes >> 8) | (job.pairedInput ? (inputBytes / 2) << 16 : 0)) && (words[4] >> 32) == ((outputBytes >> 8) | (job.splitOutput ? (outputBytes / 2) << 16 : 0));
}

BatchResult ParseTransformJob(CommandReader& reader, std::uint64_t header, ParsedBatch& batch) {
    TransformJob job;
    job.sizeIndex = static_cast<std::uint32_t>((header >> 8) & 0xFF) - 7;
    job.points = 256u << job.sizeIndex;
    std::uint64_t setup = 0;
    if (!reader.Next(setup)) return reader.status;
    if (setup != (0x0Au | ((job.sizeIndex == 3 ? 8u : 0xDu) << 8))) return BatchResult::Unsupported;
    std::array<std::uint64_t, 5> shape{};
    std::uint64_t next = 0;
    while (reader.More()) {
        if (!reader.Peek(next)) return reader.status;
        if (!RecordWord(next, 6, 7)) break;
        std::array<std::uint64_t, 5> words{};
        std::array<std::uint64_t, 4> addresses{};
        words[0] = next;
        reader.position += sizeof(next);
        const bool pairedInput = (words[0] & 0xFF) == 7;
        if (!reader.Next(addresses[0]) || (pairedInput && !reader.Next(addresses[1])) || !reader.Next(words[1]) || !reader.Next(words[2]) || !reader.Next(words[3]) || !reader.Next(words[4])) return reader.status;
        if (!RecordWord(words[4], 8, 9)) return BatchResult::Unsupported;
        const bool splitOutput = (words[4] & 0xFF) == 9;
        if (!reader.Next(addresses[2]) || (splitOutput && !reader.Next(addresses[3]))) return reader.status;
        if (job.transforms.empty()) {
            shape = words;
            if (!DecodeTransformShape(job, words)) return BatchResult::Unsupported;
        } else if (words != shape) {
            return BatchResult::Unsupported;
        }
        if (((addresses[0] | addresses[1] | addresses[2] | addresses[3]) & 127) || (!pairedInput && addresses[0] == 0)) return BatchResult::Unsupported;
        const std::uint64_t inputBytes = job.points * ScalarBytes(job.inputFormat);
        const std::uint64_t outputBytes = job.points * ScalarBytes(job.outputFormat);
        std::array<Span, 4> spans{};
        spans[0] = {addresses[0], pairedInput ? inputBytes / 2 : job.halfInput ? inputBytes / 2 : inputBytes};
        if (pairedInput) spans[1] = {addresses[1], inputBytes / 2};
        spans[2] = {addresses[2], splitOutput ? outputBytes / 2 : outputBytes};
        if (splitOutput) spans[3] = {addresses[3], outputBytes / 2};
        job.transforms.push_back(spans);
    }
    if (job.transforms.empty() || (!job.inverse && !job.halfInput)) return BatchResult::Unsupported;
    if (header >> 16) {
        bool real = job.halfInput;
        bool pairedOutput = job.splitOutput;
        if (job.inverse) {
            real = (header >> 23) & 1;
            pairedOutput = (header >> 22) & 1;
            if (job.splitOutput != (real || pairedOutput) || (real && pairedOutput)) return BatchResult::Unsupported;
            for (const auto& spans : job.transforms) {
                if (real && spans[2].address != 0) return BatchResult::Unsupported;
            }
        }
        const std::uint32_t pairing = (job.pairedInput ? 2u : 0u) | (pairedOutput ? 4u : 0u);
        if (header != (TransformHeader(job.inverse, pairing, real, job.inputFormat, job.outputFormat, job.sizeIndex, job.transforms.size()) | (std::uint64_t{7 + job.sizeIndex} << 8))) return BatchResult::Unsupported;
    }
    batch.transforms.push_back(std::move(job));
    return BatchResult::Done;
}

BatchResult ParseCommands(const AcmBatchInfo& info, ParsedBatch& batch) {
    constexpr std::size_t MaxCommandBytes = 64u << 20;
    if (!ReadableBatch(info)) return BatchResult::BadPointer;
    if (info.offset % sizeof(std::uint64_t) != 0 || info.offset > MaxCommandBytes) return BatchResult::Unsupported;
    CommandReader reader{static_cast<std::uintptr_t>(Address(info.buffer)), info.offset};
    while (reader.More()) {
        std::uint64_t word = 0;
        if (!reader.Next(word)) return reader.status;
        const auto kind = (word >> 8) & 0xFF;
        if ((word & 0xFF) == 0x10 && (word >> 8) < 4) continue;
        if ((word & 0xFF) != 0 || kind < 7 || kind > 10) return BatchResult::Unsupported;
        const auto result = ParseTransformJob(reader, word, batch);
        if (result != BatchResult::Done) return result;
    }
    return BatchResult::Done;
}

float HalfToFloat(std::uint16_t value) {
    const auto exponent = (value >> 10) & 0x1F;
    const auto mantissa = value & 0x3FF;
    float magnitude = 0.0f;
    if (exponent == 0) {
        magnitude = std::ldexp(static_cast<float>(mantissa), -24);
    } else if (exponent == 0x1F) {
        magnitude = mantissa ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    } else {
        magnitude = std::ldexp(static_cast<float>(mantissa | 0x400), exponent - 25);
    }
    return value & 0x8000 ? -magnitude : magnitude;
}

std::uint16_t FloatToHalf(float value) {
    std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    const auto sign = static_cast<std::uint16_t>((bits >> 16) & 0x8000);
    bits &= 0x7FFFFFFF;
    if (bits > 0x7F800000) return sign | 0x7E00;
    if (bits >= 0x477FF000) return sign | 0x7C00;
    if (bits < 0x33000000) return sign;
    if (bits < 0x38800000) {
        const auto shift = 126u - (bits >> 23);
        const auto significand = (bits & 0x7FFFFF) | 0x800000;
        const auto halfway = 1u << (shift - 1);
        const auto rest = significand & ((1u << shift) - 1);
        auto half = significand >> shift;
        if (rest > halfway || (rest == halfway && (half & 1))) ++half;
        return sign | static_cast<std::uint16_t>(half);
    }
    std::uint32_t half = ((((bits >> 23) - 112) << 10) | ((bits & 0x7FFFFF) >> 13));
    const std::uint32_t rest = bits & 0x1FFF;
    if (rest > 0x1000 || (rest == 0x1000 && (half & 1))) ++half;
    return sign | static_cast<std::uint16_t>(half);
}

double LoadScalar(const std::byte* at, std::uint32_t format) {
    if (format == 1) {
        std::uint16_t value = 0;
        std::memcpy(&value, at, sizeof(value));
        return HalfToFloat(value);
    }
    float value = 0.0f;
    std::memcpy(&value, at, sizeof(value));
    return value;
}

void StoreScalar(std::byte* at, std::uint32_t format, double value) {
    constexpr float infinity = std::numeric_limits<float>::infinity();
    const float single = std::fabs(value) > std::numeric_limits<float>::max() ? (value > 0 ? infinity : -infinity) : static_cast<float>(value);
    if (format == 1) {
        const auto half = FloatToHalf(single);
        std::memcpy(at, &half, sizeof(half));
    } else {
        std::memcpy(at, &single, sizeof(single));
    }
}

constexpr std::size_t MaxPoints = 2048;

const std::array<std::complex<double>, MaxPoints / 2>& Twiddles() {
    static const auto table = [] {
        std::array<std::complex<double>, MaxPoints / 2> values{};
        for (std::size_t index = 0; index < values.size(); ++index) values[index] = std::polar(1.0, -2.0 * std::numbers::pi * static_cast<double>(index) / static_cast<double>(MaxPoints));
        return values;
    }();
    return table;
}

void Fft(std::vector<std::complex<double>>& data, bool inverse) {
    const std::size_t count = data.size();
    const auto& twiddles = Twiddles();
    for (std::size_t index = 1, swapped = 0; index < count; ++index) {
        std::size_t bit = count >> 1;
        for (; swapped & bit; bit >>= 1) swapped ^= bit;
        swapped ^= bit;
        if (index < swapped) std::swap(data[index], data[swapped]);
    }
    for (std::size_t length = 2; length <= count; length <<= 1) {
        const std::size_t stride = MaxPoints / length;
        for (std::size_t step = 0; step < length / 2; ++step) {
            const auto twiddle = inverse ? std::conj(twiddles[step * stride]) : twiddles[step * stride];
            for (std::size_t start = 0; start < count; start += length) {
                const auto even = data[start + step];
                const auto odd = data[start + step + length / 2] * twiddle;
                data[start + step] = even + odd;
                data[start + step + length / 2] = even - odd;
            }
        }
    }
}

BatchResult ExecuteTransformJob(const TransformJob& job) {
    const std::uint32_t points = job.points;
    const auto inputSize = ScalarBytes(job.inputFormat);
    const auto outputSize = ScalarBytes(job.outputFormat);
    std::vector<std::byte> raw(points * 4);
    std::vector<double> values(points);
    std::vector<std::complex<double>> data(points);
    for (const auto& spans : job.transforms) {
        std::fill(raw.begin(), raw.end(), std::byte{0});
        std::uint64_t filled = 0;
        for (std::size_t slot = 0; slot < 2; ++slot) {
            const auto& span = spans[slot];
            if (span.address != 0) {
                if (!GuestCopyIn_nid_no_patch(raw.data() + filled, reinterpret_cast<const void*>(span.address), span.bytes)) return BatchResult::BadPointer;
            }
            filled += span.bytes;
        }
        std::fill(values.begin(), values.end(), 0.0);
        for (std::uint64_t index = 0; index < filled / inputSize; ++index) {
            values[index] = LoadScalar(raw.data() + index * inputSize, job.inputFormat);
        }
        if (job.inverse) {
            data[0] = values[0];
            data[points / 2] = values[1];
            for (std::uint32_t bin = 1; bin < points / 2; ++bin) {
                data[bin] = {values[2 * bin], values[2 * bin + 1]};
                data[points - bin] = std::conj(data[bin]);
            }
            Fft(data, true);
            for (std::uint32_t index = 0; index < points; ++index) values[index] = data[index].real() / points;
        } else {
            for (std::uint32_t index = 0; index < points; ++index) data[index] = values[index];
            Fft(data, false);
            values[0] = data[0].real();
            values[1] = data[points / 2].real();
            for (std::uint32_t bin = 1; bin < points / 2; ++bin) {
                values[2 * bin] = data[bin].real();
                values[2 * bin + 1] = data[bin].imag();
            }
        }
        for (std::uint32_t index = 0; index < points; ++index) StoreScalar(raw.data() + index * outputSize, job.outputFormat, values[index]);
        std::uint64_t written = 0;
        for (std::size_t slot = 2; slot < 4; ++slot) {
            const auto& span = spans[slot];
            if (span.address != 0) {
                if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(span.address), raw.data() + written, span.bytes)) return BatchResult::BadPointer;
            }
            written += span.bytes;
        }
    }
    return BatchResult::Done;
}

bool GuestAccessible(std::uint64_t address, std::uint64_t bytes, bool write, std::vector<std::byte>& scratch) {
    auto* pointer = reinterpret_cast<void*>(address);
    if (write) {
        const GuestArena::HostWrite guard(pointer, bytes);
        return guard.Open() && GuestWritable_nid_no_patch(pointer, bytes);
    }
    scratch.resize(bytes);
    return GuestCopyIn_nid_no_patch(scratch.data(), pointer, bytes);
}

bool JobAccessible(const TransformJob& job, std::vector<std::byte>& scratch) {
    for (const auto& spans : job.transforms) {
        if (job.splitOutput && spans[2].address == 0 && spans[3].address == 0) return false;
        for (std::size_t slot = 0; slot < spans.size(); ++slot) {
            const auto& span = spans[slot];
            const bool output = slot >= 2;
            if (span.bytes == 0 || (span.address == 0 && (output ? job.splitOutput : job.pairedInput))) continue;
            if (!GuestAccessible(span.address, span.bytes, output, scratch)) return false;
        }
    }
    return true;
}

int SubmitParsedBatch(const ParsedBatch& batch, bool supported, std::uint64_t& completed, AcmBatchId* result) {
    std::vector<std::byte> scratch;
    if (!GuestAccessible(Address(result), sizeof(*result), true, scratch)) return SCE_ACM_ERROR_BAD_POINTER;
    if (supported) {
        for (const auto& job : batch.transforms) {
            if (!JobAccessible(job, scratch)) return SCE_ACM_ERROR_BAD_POINTER;
        }
        for (const auto& job : batch.transforms) {
            if (ExecuteTransformJob(job) != BatchResult::Done) return SCE_ACM_ERROR_BAD_POINTER;
        }
    }
    return PublishBatchId(completed, result);
}

int SubmitBatch(const AcmBatchInfo& info, std::uint64_t& completed, AcmBatchId* result) {
    ParsedBatch batch;
    const auto status = ParseCommands(info, batch);
    if (status == BatchResult::BadPointer) return SCE_ACM_ERROR_BAD_POINTER;
    return SubmitParsedBatch(batch, status == BatchResult::Done, completed, result);
}

int SubmitBatchList(const AcmBatchInfo* const infos[], std::uint32_t count, std::uint64_t& completed, AcmBatchId* result) {
    const auto arrayBytes = static_cast<std::size_t>(count) * sizeof(*infos);
    if (!GuestReadable_nid_no_patch(infos, arrayBytes)) return SCE_ACM_ERROR_BAD_POINTER;
    ParsedBatch batch;
    bool supported = true;
    for (std::uint32_t index = 0; index < count; ++index) {
        const AcmBatchInfo* address = nullptr;
        AcmBatchInfo descriptor{};
        if (!loadGuest(address, infos + index) || !loadGuest(descriptor, address)) return SCE_ACM_ERROR_BAD_POINTER;
        if (!supported) {
            if (!ReadableBatch(descriptor)) return SCE_ACM_ERROR_BAD_POINTER;
            continue;
        }
        const auto status = ParseCommands(descriptor, batch);
        if (status == BatchResult::BadPointer) return SCE_ACM_ERROR_BAD_POINTER;
        supported = status == BatchResult::Done;
    }
    return SubmitParsedBatch(batch, supported, completed, result);
}

void* BatchOffsetField(AcmBatchInfo* batch) {
    return reinterpret_cast<std::uint8_t*>(batch) + offsetof(AcmBatchInfo, offset);
}

template <std::size_t N>
int CommitBatchWords(AcmBatchInfo* batch, const AcmBatchInfo& localBatch, const std::array<std::uint64_t, N>& words) {
    constexpr std::size_t bytes = sizeof(words);
    if (!hasBatchRoom(localBatch, bytes)) return SCE_ACM_ERROR_BATCH_FULL;
    if (!localBatch.buffer) return SCE_ACM_ERROR_BAD_POINTER;
    const auto baseAddress = Address(localBatch.buffer);
    const std::size_t nextOffset = localBatch.offset + bytes;
    if (baseAddress > std::numeric_limits<std::uint64_t>::max() - nextOffset) return SCE_ACM_ERROR_BAD_POINTER;
    if (!storeGuest(BatchOffsetField(batch), localBatch.offset)) return SCE_ACM_ERROR_BAD_POINTER;
    if (!storeGuest(reinterpret_cast<void*>(baseAddress + localBatch.offset), words)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    if (!storeGuest(BatchOffsetField(batch), nextOffset)) return SCE_ACM_ERROR_BAD_POINTER;
    return 0;
}

int EncodeAudio3dChainCommand2(AcmBatchInfo* batch, std::uint32_t mode, const void* chain, std::size_t chainOffset, bool clearOp) {
    if (mode > 1 || !batch || !chain) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo localBatch{};
    if (!loadGuest(localBatch, batch)) return SCE_ACM_ERROR_BAD_POINTER;
    if (!hasBatchRoom(localBatch, 8)) return SCE_ACM_ERROR_BATCH_FULL;
    std::uint8_t channelByte = 0;
    if (!loadGuestAt(channelByte, chain, chainOffset + (mode == 1 ? 1u : 0u))) return SCE_ACM_ERROR_BAD_POINTER;
    const std::uint64_t shifted = static_cast<std::uint64_t>(channelByte) << 8;
    const std::array<std::uint64_t, 2> words = clearOp
        ? std::array<std::uint64_t, 2>{0x0AULL | shifted, 0x0100000AULL | shifted}
        : std::array<std::uint64_t, 2>{0x300ULL, 0x0FULL | shifted};
    return CommitBatchWords(batch, localBatch, words);
}

int EncodeAudio3dPO1Object(
    AcmBatchInfo* batch,
    const void* input,
    void* state,
    float gain,
    std::uint32_t flags,
    std::uint32_t stateFirstWord,
    bool writeChain30,
    std::uint64_t chain30,
    std::uint32_t word68,
    std::uint8_t tailByte) {
    AcmBatchInfo localBatch{};
    if (!loadGuest(localBatch, batch)) return SCE_ACM_ERROR_BAD_POINTER;
    if (!hasBatchRoom(localBatch, 24)) return SCE_ACM_ERROR_BATCH_FULL;
    if (!localBatch.buffer) return SCE_ACM_ERROR_BAD_POINTER;
    const auto bufferAddress = Address(localBatch.buffer);
    if (bufferAddress > std::numeric_limits<std::uint64_t>::max() - (localBatch.offset + 24)) return SCE_ACM_ERROR_BAD_POINTER;
    auto* const writePos = reinterpret_cast<void*>(bufferAddress + localBatch.offset);
    if (!storeGuest(BatchOffsetField(batch), localBatch.offset) || !probeGuestWritable<24>(writePos)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    std::array<std::byte, 0x6c> stateBuf{};
    if (!loadGuest(stateBuf, state)) return SCE_ACM_ERROR_BAD_POINTER;
    float prevGain = 0.0f;
    if ((flags & 1u) == 0) std::memcpy(&prevGain, stateBuf.data() + 0x28, sizeof(prevGain));
    const float deltaGain = (flags & 1u) == 0 ? (gain - prevGain) * 0.00390625f : 0.0f;
    const std::uint64_t inputAddress = Address(input);
    const auto putState = [&stateBuf](std::size_t offset, auto value) {
        std::memcpy(stateBuf.data() + offset, &value, sizeof(value));
    };
    putState(0x00, stateFirstWord);
    putState(0x24, deltaGain);
    putState(0x28, gain);
    putState(0x50, inputAddress);
    if (writeChain30) putState(0x60, chain30);
    putState(0x68, word68);
    if (!storeGuest(state, stateBuf)) return SCE_ACM_ERROR_BAD_POINTER;
    const std::array<std::uint64_t, 3> words{
        0x0000000100000006ULL,
        Address(state),
        0x0AULL | (static_cast<std::uint64_t>(tailByte) << 8),
    };
    return CommitBatchWords(batch, localBatch, words);
}

int AppendReverbJob(AcmBatchInfo& batch, std::uint32_t blockSize, const ReverbEntry& input, const ReverbEntry* entries, std::uint32_t count, const char* function) {
    const auto offset = batch.offset;
    const auto capacity = batch.buffer_size;
    if (capacity < ReverbDescriptorSize || offset > capacity - ReverbDescriptorSize || capacity - ReverbDescriptorSize - offset < 40) return SCE_ACM_ERROR_BATCH_FULL;
    std::array<std::uint32_t, 8> order{};
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t j = i;
        const std::uint32_t length = entries[i].length;
        while (j > 0 && entries[order[j - 1]].length < length) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = i;
    }
    std::array<std::byte, ReverbDescriptorSize> descriptor{};
    const auto put = [&descriptor](std::size_t position, auto value) { std::memcpy(descriptor.data() + position, &value, sizeof(value)); };
    const auto putEntry = [&put](std::uint32_t slot, const ReverbEntry& entry, std::uint32_t length) {
        put(8 * slot, Address(entry.samples));
        put(0x48 + 4 * slot, length);
        put(0x80 + 8 * slot, Address(entry.metadata));
        put(0xC8 + 4 * slot, entry.startOffset);
        put(0x100 + 8 * slot, Address(entry.filterMetadata));
        put(0x148 + 4 * slot, entry.total);
    };
    std::uint32_t longest = 0;
    std::uint32_t wideMask = input.wideSamples ? 1u : 0u;
    bool hasMetadata = input.metadata || input.filterMetadata;
    for (std::uint32_t position = 0; position < count; ++position) {
        const auto& entry = entries[order[position]];
        longest = std::max(longest, entry.length);
        putEntry(position + 1, entry, entry.length);
        descriptor[0x16C + order[position]] = static_cast<std::byte>(position);
        wideMask |= (entry.wideSamples ? 1u : 0u) << (position + 1);
        hasMetadata = hasMetadata || entry.metadata || entry.filterMetadata;
        put(0x180 + 8 * position, Address(entry.workspace));
        put(0x1C0 + 4 * position, entry.gain);
        put(0x200 + 8 * position, Address(entry.output));
    }
    putEntry(0, input, longest);
    put(0x174, 2 * blockSize);
    put(0x178, wideMask);
    put(0x17C, count + 1);
    auto* buffer = static_cast<std::byte*>(batch.buffer);
    const auto descriptorOffset = capacity - ReverbDescriptorSize;
    const std::array<std::uint64_t, 5> words{0x028000000000000D, Address(buffer + descriptorOffset), blockSize == 1024 || hasMetadata ? 0x1000Au : 0x1030Au, 0x10A, 0x20A};
    storeGuestOrFault(buffer + descriptorOffset, descriptor, function);
    storeGuestOrFault(buffer + offset, words, function);
    batch.offset = offset + sizeof(words);
    batch.buffer_size = descriptorOffset;
    return 0;
}

int EncodeTransforms(const char* function, AcmBatchInfo* batch, bool inverse, std::int32_t transformSize, std::uint32_t transformCount, std::int32_t inputFormat, const void* const* inputs, std::int32_t outputFormat, void* const* outputs, std::int32_t flags) {
    const std::int32_t conflictingFlags = inverse ? 5 : 3;
    if (!batch || transformCount == 0 || transformCount > 0x7FFFFFFF || !inputs || !outputs || (flags & conflictingFlags) == conflictingFlags || inputFormat < 0 || inputFormat > 1 || outputFormat < 0 || outputFormat > 1) return SCE_ACM_ERROR_BAD_POINTER;
    if (transformSize != 256 && transformSize != 512 && transformSize != 1024 && transformSize != 2048) return SCE_ACM_ERROR_BAD_POINTER;
    const bool real = (flags & 1) != 0;
    const bool wide = transformSize == 2048;
    if (wide && !inverse && !real) return SCE_ACM_ERROR_BAD_POINTER;
    const std::uint32_t sizeIndex = transformSize == 256 ? 0 : transformSize == 512 ? 1 : transformSize == 1024 ? 2 : 3;
    const std::uint32_t inputBytes = transformSize * (inputFormat == 1 ? 2 : 4);
    const std::uint32_t outputBytes = transformSize * (outputFormat == 1 ? 2 : 4);
    const std::uint64_t inputBlocks = (inputBytes >> 8) >> (!inverse && real ? 1 : 0);
    const std::uint64_t outputBlocks = outputBytes >> 8;
    std::uint32_t inputCommand;
    std::uint32_t transformCommand;
    std::uint32_t outputCommand;
    if (wide) {
        inputCommand = 2 * inputFormat + (inverse ? 1 : 0);
        transformCommand = inverse ? 7 : 6;
        outputCommand = 4 | outputFormat;
    } else if (inverse) {
        inputCommand = 4 | inputFormat;
        transformCommand = 0xC;
        outputCommand = 6 | outputFormat;
    } else {
        inputCommand = (real ? 0 : 2) | inputFormat;
        transformCommand = real ? 0xA : 0xB;
        outputCommand = 8 | outputFormat;
    }
    std::uint64_t header = 0;
    if (!(flags & 8)) {
        const auto encodedCount = transformCount < 64000 ? transformCount : 64000;
        header = (inverse ? 0 : std::uint64_t{1} << 16) | (static_cast<std::uint64_t>(flags & 6) << 20) | (real ? std::uint64_t{1} << (inverse ? 23 : 24) : 0) | (std::uint64_t{1} << (inputFormat == 1 ? 25 : 27)) | (std::uint64_t{1} << (outputFormat == 1 ? 26 : 28)) | (std::uint64_t{1} << (17 + sizeIndex)) | (static_cast<std::uint64_t>(encodedCount) << 29);
    }
    header |= static_cast<std::uint64_t>(7 + sizeIndex) << 8;
    AcmBatchInfo localBatch{};
    loadGuestOrFault(localBatch, batch, function);
    auto* buffer = static_cast<std::byte*>(localBatch.buffer);
    auto offset = localBatch.offset;
    const auto capacity = localBatch.buffer_size;
    const auto hasRoom = [&](std::uint64_t bytes) { return offset <= capacity && capacity - offset >= bytes; };
    const auto appendWord = [&](std::uint64_t value) {
        storeGuestOrFault(buffer + offset, value, function);
        offset += sizeof(value);
    };
    const auto loadEntry = [&](const void* const* slot, std::uintptr_t& value) {
        const void* pointer = nullptr;
        loadGuestOrFault(pointer, slot, function);
        value = reinterpret_cast<std::uintptr_t>(pointer);
    };
    constexpr int noSpace = static_cast<int>(0x81940009);
    constexpr int badAlignment = static_cast<int>(0x8194000A);
    if (!hasRoom(16)) return noSpace;
    appendWord(header);
    appendWord(10 | ((wide ? 8u : 0xDu) << 8));
    const bool pairedInputs = (flags & 2) != 0;
    const bool pairedOutputs = (flags & 4) != 0;
    const bool realOutput = inverse && real;
    for (std::uint32_t index = 0; index < transformCount; ++index) {
        const auto inputIndex = static_cast<std::size_t>(index) * (pairedInputs ? 2 : 1);
        std::uintptr_t input = 0;
        std::uintptr_t secondInput = 0;
        loadEntry(inputs + inputIndex, input);
        if (pairedInputs) loadEntry(inputs + inputIndex + 1, secondInput);
        if (!pairedInputs && !input) return SCE_ACM_ERROR_BAD_POINTER;
        if ((input | secondInput) & 127) return badAlignment;
        if (!hasRoom((pairedInputs ? 24 : 16) + 24)) return noSpace;
        appendWord((pairedInputs ? 7 : 6) | (inputBlocks << 32) | (pairedInputs ? static_cast<std::uint64_t>(inputBytes / 2) << 48 : 0));
        appendWord(input);
        if (pairedInputs) appendWord(secondInput);
        appendWord(10 | (inputCommand << 8));
        appendWord(10 | (transformCommand << 8));
        appendWord(10 | (outputCommand << 8));
        const auto outputIndex = static_cast<std::size_t>(index) * (pairedOutputs ? 2 : 1);
        std::uintptr_t output = 0;
        std::uintptr_t secondOutput = 0;
        loadEntry(outputs + outputIndex, output);
        if (pairedOutputs) loadEntry(outputs + outputIndex + 1, secondOutput);
        if ((output | secondOutput) & 127) return badAlignment;
        const bool longRecord = pairedOutputs || realOutput;
        if (!hasRoom(longRecord ? 24 : 16)) return noSpace;
        appendWord((longRecord ? 9 : 8) | (outputBlocks << 32) | (longRecord ? static_cast<std::uint64_t>(outputBytes / 2) << 48 : 0));
        if (realOutput) appendWord(0);
        appendWord(output);
        if (pairedOutputs) appendWord(secondOutput);
    }
    storeGuestOrFault(BatchOffsetField(batch), offset, function);
    return 0;
}

}

extern "C" {

int APS5_VABI sceAcmChain_Audio3dPO1_Clear(AcmBatchInfo* batch, std::uint32_t mode, const void* chain) {
    return EncodeAudio3dChainCommand2(batch, mode, chain, 0x41, true);
}

int APS5_VABI sceAcmChain_Audio3dPO1_RenderObject() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAcmChain_Audio3dPO1_Activate(AcmBatchInfo* batch, std::uint32_t mode, const void* chain) {
    if (mode > 1 || !batch || !chain) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo localBatch{};
    if (!loadGuest(localBatch, batch)) return SCE_ACM_ERROR_BAD_POINTER;
    std::uint16_t size16 = 0;
    if (mode != 1 && !loadGuestAt(size16, chain, 0x50)) return SCE_ACM_ERROR_BAD_POINTER;
    std::uint8_t field4c = 0;
    std::uint8_t field48 = 0;
    std::uint64_t ptr = 0;
    if (!loadGuestAt(field4c, chain, 0x4c) ||
        !loadGuestAt(field48, chain, 0x48 + (mode == 1 ? 1u : 0u)) ||
        !loadGuestAt(ptr, chain, 0x20)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    const std::uint64_t word0 = 0x200ULL;
    const std::uint64_t word1 = 0x0FULL | (static_cast<std::uint64_t>(field48) << 8);
    if (size16 == 0) {
        if (!hasBatchRoom(localBatch, 24)) return SCE_ACM_ERROR_BATCH_FULL;
        const std::array<std::uint64_t, 3> words{word0, word1, 0x80AULL};
        return CommitBatchWords(batch, localBatch, words);
    }
    if (ptr == 0) return SCE_ACM_ERROR_BAD_POINTER;
    if (ptr & 0x7f) return SCE_ACM_ERROR_ALIGNMENT;
    if (ptr > std::numeric_limits<std::uint64_t>::max() - size16) return SCE_ACM_ERROR_BAD_POINTER;
    const std::uint64_t ptr2 = ptr + size16;
    if (size16 & 0x7f) return SCE_ACM_ERROR_ALIGNMENT;
    if (!hasBatchRoom(localBatch, 56)) return SCE_ACM_ERROR_BATCH_FULL;
    const std::array<std::uint64_t, 7> words{
        word0,
        word1,
        0x10002ULL | (static_cast<std::uint64_t>(field4c) << 32),
        ptr,
        0x1010002ULL | (static_cast<std::uint64_t>(field4c) << 32),
        ptr2,
        0x80AULL,
    };
    return CommitBatchWords(batch, localBatch, words);
}

int APS5_VABI sceAcmChain_Audio3dPO1_Output(AcmBatchInfo* batch, void* outputBuffer, std::uint32_t mode, const void* chain) {
    if (mode > 1 || !batch || !outputBuffer || !chain) return SCE_ACM_ERROR_BAD_POINTER;
    const auto outputAddress = Address(outputBuffer);
    if (outputAddress & 0x7f) return SCE_ACM_ERROR_ALIGNMENT;
    if (outputAddress > std::numeric_limits<std::uint64_t>::max() - 0x1000) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo localBatch{};
    if (!loadGuest(localBatch, batch)) return SCE_ACM_ERROR_BAD_POINTER;
    if (!hasBatchRoom(localBatch, 16)) return SCE_ACM_ERROR_BATCH_FULL;
    std::uint8_t channelByte = 0;
    if (!loadGuestAt(channelByte, chain, 0x4a + (mode == 1 ? 1u : 0u))) return SCE_ACM_ERROR_BAD_POINTER;
    const std::uint64_t shifted = static_cast<std::uint64_t>(channelByte) << 32;
    const std::array<std::uint64_t, 4> words{
        0x4ULL | shifted,
        outputAddress,
        0x1000004ULL | shifted,
        outputAddress + 0x1000,
    };
    return CommitBatchWords(batch, localBatch, words);
}

int APS5_VABI sceAcm_ConvReverb_SharedIr_2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAcmChain_Audio3dPO1_RenderAmbisonicsChannel(
    AcmBatchInfo* batch,
    std::uint32_t sourceMode,
    std::uint32_t outputMode,
    std::int32_t channelIndex,
    const void* input,
    void* state,
    float gain,
    std::uint32_t flags,
    const void* chain) {
    if (channelIndex < 0 || !batch || !input || !state || !chain) return SCE_ACM_ERROR_BAD_POINTER;
    std::int32_t maxChannels = 0;
    if (!loadGuestAt(maxChannels, chain, 0x8) || channelIndex >= maxChannels) return SCE_ACM_ERROR_BAD_POINTER;
    if ((Address(input) | Address(state)) & 0x7f) return SCE_ACM_ERROR_ALIGNMENT;
    if (sourceMode >= 2 || outputMode >= 3 || (sourceMode == 1 && outputMode == 0) || flags >= 0x40) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    std::uint16_t stride = 0;
    std::uint64_t chain30 = 0;
    std::uint32_t chain0c = 0;
    std::uint8_t chain45 = 0;
    if (!loadGuestAt(stride, chain, 0x58) ||
        !loadGuestAt(chain30, chain, 0x30) ||
        !loadGuestAt(chain0c, chain, 0x0c) ||
        !loadGuestAt(chain45, chain, 0x45)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    const auto stateWord0 = static_cast<std::uint32_t>(channelIndex) * static_cast<std::uint32_t>(stride) * 2u;
    const std::uint32_t word68 = (flags << 16) | chain0c;
    return EncodeAudio3dPO1Object(batch, input, state, gain, flags, stateWord0, true, chain30, word68, chain45);
}

int APS5_VABI sceAcmChain_Audio3dPO2_Activate(AcmBatchInfo* batch, std::uint32_t mode, const void* chain) {
    return EncodeAudio3dChainCommand2(batch, mode, chain, 0x46, false);
}

int APS5_VABI sceAcmChain_Audio3dPO1_RenderPassthroughObject(
    AcmBatchInfo* batch,
    std::uint32_t sourceMode,
    std::uint32_t outputMode,
    std::uint32_t passthroughIndex,
    const void* input,
    void* state,
    float gain,
    std::uint32_t flags,
    const void* chain) {
    if (passthroughIndex > 1 || !batch || !input || !state || !chain) return SCE_ACM_ERROR_BAD_POINTER;
    if ((Address(input) | Address(state)) & 0x7f) return SCE_ACM_ERROR_ALIGNMENT;
    if (sourceMode >= 2 || outputMode >= 3 || (sourceMode == 1 && outputMode == 0)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    if (flags > 0x3f) return SCE_ACM_ERROR_BAD_POINTER;
    std::uint8_t enabled = 0;
    if (!loadGuestAt(enabled, chain, 0x40) || enabled == 0) return SCE_ACM_ERROR_BAD_POINTER;
    std::uint32_t chain5c = 0;
    std::uint32_t chain0c = 0;
    std::uint8_t chain44 = 0;
    if (!loadGuestAt(chain5c, chain, 0x5c) ||
        !loadGuestAt(chain0c, chain, 0x0c) ||
        !loadGuestAt(chain44, chain, 0x44)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    const std::uint32_t word68 = (sourceMode == 1 ? (1u << 31) : 0u) | (flags << 16) | (chain5c ^ chain0c);
    return EncodeAudio3dPO1Object(batch, input, state, gain, flags, passthroughIndex, false, 0, word68, chain44);
}

int APS5_VABI sceAcmChain_Audio3dPO2_RenderDelay(
    AcmBatchInfo* batch,
    std::uint32_t sourceMode,
    std::uint32_t outputMode,
    const void* input,
    void* output,
    const void* const* delayBuffers,
    std::uint32_t delayMode,
    std::uint32_t flags,
    const void* chain) {
    if (!batch || !input || !output || !delayBuffers || !chain) return SCE_ACM_ERROR_BAD_POINTER;
    const void* delayBuf0 = nullptr;
    const void* delayBuf1 = nullptr;
    if (!loadGuestAt(delayBuf0, delayBuffers, 0) || !loadGuestAt(delayBuf1, delayBuffers, 8) || !delayBuf0 || !delayBuf1) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    if ((Address(input) | Address(output) | Address(delayBuf0) | Address(delayBuf1)) & 0x7f) {
        return SCE_ACM_ERROR_ALIGNMENT;
    }
    const auto inputAddress = Address(input);
    if (inputAddress > std::numeric_limits<std::uint64_t>::max() - 0x1800) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    if (sourceMode >= 2 || outputMode >= 3 || (sourceMode == 1 && outputMode == 0) || delayMode >= 2 || flags > 0x7f) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    AcmBatchInfo localBatch{};
    if (!loadGuest(localBatch, batch)) return SCE_ACM_ERROR_BAD_POINTER;
    if (localBatch.buffer_size < 0x80) return SCE_ACM_ERROR_BATCH_FULL;
    const std::size_t descriptorOffset = localBatch.buffer_size - 0x80;
    if (localBatch.offset > descriptorOffset || descriptorOffset - localBatch.offset < 0x18) {
        return SCE_ACM_ERROR_BATCH_FULL;
    }
    std::uint32_t chain5c = 0;
    std::uint32_t chain0c = 0;
    if (!loadGuestAt(chain5c, chain, 0x5c + static_cast<std::size_t>(delayMode) * 4u) ||
        !loadGuestAt(chain0c, chain, 0x0c)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    if (!localBatch.buffer) return SCE_ACM_ERROR_BAD_POINTER;
    const auto bufferAddress = Address(localBatch.buffer);
    if (bufferAddress > std::numeric_limits<std::uint64_t>::max() - localBatch.buffer_size) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    auto* const cmdPos = reinterpret_cast<void*>(bufferAddress + localBatch.offset);
    const auto descAddress = bufferAddress + descriptorOffset;
    auto* const descPos = reinterpret_cast<void*>(descAddress);
    if (!probeGuestWritable<sizeof(AcmBatchInfo)>(batch) ||
        !probeGuestWritable<24>(cmdPos) ||
        !probeGuestWritable<0x80>(descPos)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    std::array<std::byte, 0x80> descriptor{};
    const auto putDesc = [&descriptor](std::size_t position, auto value) {
        std::memcpy(descriptor.data() + position, &value, sizeof(value));
    };
    const std::uint32_t descMode = delayMode == 0 ? (sourceMode == 1 ? 0x60u : 0u) : (outputMode == 0 ? 0x80u : 0u);
    const std::uint32_t descWord2c = (flags << 16) | (chain5c ^ chain0c);
    putDesc(0x00, Address(output));
    putDesc(0x08, inputAddress);
    putDesc(0x10, Address(delayBuf0));
    putDesc(0x18, Address(delayBuf1));
    putDesc(0x20, inputAddress + 0x1800);
    putDesc(0x28, descMode);
    putDesc(0x2c, descWord2c);
    const std::array<std::uint64_t, 3> command{
        0x008000000000000DULL,
        descAddress,
        0x0AULL,
    };
    if (!storeGuest(descPos, descriptor) ||
        !storeGuest(cmdPos, command)) {
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    localBatch.offset += sizeof(command);
    localBatch.buffer_size = descriptorOffset;
    if (!storeGuest(batch, localBatch)) return SCE_ACM_ERROR_BAD_POINTER;
    return 0;
}

int APS5_VABI sceAcmGetTelemetry() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAcm_ConvReverb_SharedInput_2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAcmBatchInitialize(void* buffer, size_t buffer_size, AcmBatchInfo* info) {
    if (!buffer || !info) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo local{};
    local.buffer = buffer;
    local.offset = 0;
    local.buffer_size = buffer_size;
    if (!storeGuest(info, local)) return SCE_ACM_ERROR_BAD_POINTER;
    return 0;
}

int APS5_VABI sceAcmBatchInitializeLite(void* buffer, size_t buffer_size, AcmBatchInfo* info) {
    if (!buffer || !info) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo local{};
    local.buffer = buffer;
    local.offset = 0;
    local.buffer_size = buffer_size;
    if (!storeGuest(info, local)) return SCE_ACM_ERROR_BAD_POINTER;
    return 0;
}

int APS5_VABI sceAcmBatchProcess(AcmContextId context, const AcmBatchInfo* info, AcmBatchError* batch_error) {
    if (!info || batch_error) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo local{};
    if (!loadGuest(local, info)) return SCE_ACM_ERROR_BAD_POINTER;
    const auto state = FindContext(context);
    if (state == nullptr) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::lock_guard lock(state->mutex);
    if (state->destroyed) return SCE_ACM_ERROR_BAD_CONTEXT;
    AcmBatchId unused{};
    return SubmitBatch(local, state->completed, &unused);
}

int APS5_VABI sceAcmBatchStart(AcmContextId context, const AcmBatchInfo* info, AcmBatchError* batch_error, AcmBatchId* batch) {
    if (!info || !batch || batch_error) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo local{};
    if (!loadGuest(local, info)) return SCE_ACM_ERROR_BAD_POINTER;
    const auto state = FindContext(context);
    if (state == nullptr) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::lock_guard lock(state->mutex);
    if (state->destroyed) return SCE_ACM_ERROR_BAD_CONTEXT;
    return SubmitBatch(local, state->completed, batch);
}

int APS5_VABI sceAcmBatchStartBuffer(AcmContextId context, const void* batch_commands, size_t batch_size, AcmBatchError* batch_error, AcmBatchId* batch) {
    if (!batch || batch_error) return SCE_ACM_ERROR_BAD_POINTER;
    const auto state = FindContext(context);
    if (state == nullptr) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::lock_guard lock(state->mutex);
    if (state->destroyed) return SCE_ACM_ERROR_BAD_CONTEXT;
    if (!GuestWritable_nid_no_patch(batch, sizeof(*batch))) GuestFault_nid_no_patch(__func__);
    return SubmitBatch({const_cast<void*>(batch_commands), batch_size, batch_size}, state->completed, batch);
}

int APS5_VABI sceAcmBatchStartBuffers(AcmContextId context, uint32_t mode, const AcmBatchInfo* const batch_info[], AcmBatchError* batch_error, AcmBatchId* batch) {
    if (!batch_info || !batch || batch_error) return SCE_ACM_ERROR_BAD_POINTER;
    const auto state = FindContext(context);
    if (state == nullptr) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::lock_guard lock(state->mutex);
    if (state->destroyed) return SCE_ACM_ERROR_BAD_CONTEXT;
    if (!GuestWritable_nid_no_patch(batch, sizeof(*batch))) GuestFault_nid_no_patch(__func__);
    if (mode == 0) {
        const AcmBatchInfo* address = nullptr;
        AcmBatchInfo descriptor{};
        if (!loadGuest(address, batch_info) || (address && !loadGuest(descriptor, address))) return SCE_ACM_ERROR_BAD_POINTER;
        return SubmitBatch(descriptor, state->completed, batch);
    }
    return SubmitBatchList(batch_info, mode, state->completed, batch);
}

int APS5_VABI sceAcmBatchStartMultiple(AcmContextId context, uint32_t count, const AcmBatchInfo* const infos[], AcmBatchError* batch_error, AcmBatchId* batch) {
    if (!infos || !batch || batch_error) return SCE_ACM_ERROR_BAD_POINTER;
    const auto state = FindContext(context);
    if (state == nullptr) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::lock_guard lock(state->mutex);
    if (state->destroyed) return SCE_ACM_ERROR_BAD_CONTEXT;
    if (count == 0) return PublishBatchId(state->completed, batch);
    return SubmitBatchList(infos, count, state->completed, batch);
}

int APS5_VABI sceAcmBatchWait(AcmContextId context, AcmBatchId batch, uint32_t timeout) {
    (void)timeout;
    const auto state = FindContext(context);
    if (state == nullptr) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::lock_guard lock(state->mutex);
    if (state->destroyed) return SCE_ACM_ERROR_BAD_CONTEXT;
    if (batch == NoBatch) return 0;
    if (batch == 0 || batch > state->completed) NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAcmContextCreate(AcmContextId* context) {
    if (!context || !GuestWritable_nid_no_patch(context, sizeof(*context))) return SCE_ACM_ERROR_BAD_POINTER;
    AcmContextId id = g_nextContext.fetch_add(1, std::memory_order_relaxed);
    while (id == 0) id = g_nextContext.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_contexts.emplace(id, std::make_shared<AcmContext>());
    }
    const bool copied = GuestCopyOut_nid_no_patch(context, &id, sizeof(id));
    if (!copied) {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_contexts.erase(id);
        return SCE_ACM_ERROR_BAD_POINTER;
    }
    return 0;
}

void AcmSetDestroyWaitHook_nid_no_patch(void (*hook)()) {
    g_destroyWaitHook.store(hook, std::memory_order_release);
}

int APS5_VABI sceAcmContextDestroy(AcmContextId context) {
    if (context == 0) return SCE_ACM_ERROR_BAD_CONTEXT;
    const auto state = FindContext(context);
    if (state == nullptr) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::unique_lock contextLock(state->mutex, std::defer_lock);
    if (const auto hook = g_destroyWaitHook.load(std::memory_order_acquire); hook && !contextLock.try_lock()) hook();
    if (!contextLock.owns_lock()) contextLock.lock();
    if (state->destroyed) return SCE_ACM_ERROR_BAD_CONTEXT;
    std::lock_guard registryLock(g_mutex);
    state->destroyed = true;
    g_contexts.erase(context);
    return 0;
}

int APS5_VABI sceAcm_ConvReverb_SharedInput(AcmBatchInfo* batch, std::uint32_t mode, AcmReverbInput* input, std::uint32_t outputCount, const AcmReverbFilter* const* filters, const float* gains, const AcmReverbOutput* const* outputs) {
    const char* const function = __func__;
    if (!batch || mode != 1 || !input || !filters) return SCE_ACM_ERROR_BAD_POINTER;
    AcmReverbInput source{};
    loadGuestOrFault(source, input, function);
    const auto blockSize = source.blockSize;
    if (blockSize != 128 && blockSize != 256 && blockSize != 512 && blockSize != 1024) return SCE_ACM_ERROR_BAD_POINTER;
    constexpr std::size_t SmallOutputs = 16;
    constexpr std::uint32_t MaxCachedOutputs = 256;
    const bool cacheReverb = outputCount <= MaxCachedOutputs;
    SmallStorage<AcmReverbFilter, SmallOutputs> cachedFilters(cacheReverb ? outputCount : 0);
    for (std::uint32_t base = 0; base < outputCount; base += 16) {
        const std::uint32_t chunkCount = std::min<std::uint32_t>(16u, outputCount - base);
        std::array<const AcmReverbFilter*, 16> filterPtrs;
        copyInOrFault(filterPtrs.data(), filters + base, chunkCount * sizeof(filterPtrs[0]), function);
        for (std::uint32_t i = 0; i < chunkCount; ++i) {
            AcmReverbFilter loaded{};
            if (!filterPtrs[i]) return SCE_ACM_ERROR_BAD_POINTER;
            loadGuestOrFault(loaded, filterPtrs[i], function);
            if (loaded.blockCount == 0) return SCE_ACM_ERROR_BAD_POINTER;
            if (cacheReverb) cachedFilters[base + i] = loaded;
        }
    }
    const auto blockCount = source.blockCount;
    if (!source.history || blockCount == 0) return SCE_ACM_ERROR_BAD_POINTER;
    if (source.availableBlocks != 0 && source.currentBlock != 0 && source.currentBlock > blockCount) return SCE_ACM_ERROR_BAD_POINTER;
    if (std::uint64_t{blockCount} * blockSize * (source.sampleFormat == 0 ? 8 : 4) > 0xFFFFFFFFu) return SCE_ACM_ERROR_BAD_POINTER;
    const std::uint32_t nextCurrentBlock = (source.availableBlocks == 0 || source.currentBlock == 0 ? blockCount : source.currentBlock) - 1;
    const std::uint32_t nextAvailableBlocks = std::min(source.availableBlocks + 1, blockCount);
    source.currentBlock = nextCurrentBlock;
    source.availableBlocks = nextAvailableBlocks;
    storeGuestOrFault(input, source, function);
    const auto channelCount = source.channelCount;
    if (channelCount == 0 || channelCount > 256 || !source.inputChannels || source.sampleFormat > 1) return SCE_ACM_ERROR_BAD_POINTER;
    const bool wideSamples = source.sampleFormat == 0;
    const std::uint32_t slotBytes = blockSize * (wideSamples ? 8 : 4);
    const std::uint32_t current = nextCurrentBlock;
    std::array<const void*, 256> sources;
    std::array<void*, 256> destinations;
    std::array<const AcmReverbBuffer*, 256> historyPtrs;
    std::array<const void*, 256> inputChannelPtrs;
    std::array<void*, 256> historySamples;
    copyInOrFault(historyPtrs.data(), source.history, channelCount * sizeof(historyPtrs[0]), function);
    copyInOrFault(inputChannelPtrs.data(), source.inputChannels, channelCount * sizeof(inputChannelPtrs[0]), function);
    for (std::uint32_t channel = 0; channel < channelCount; ++channel) {
        const AcmReverbBuffer* historyPointer = historyPtrs[channel];
        AcmReverbBuffer history{};
        const void* inputChannel = inputChannelPtrs[channel];
        if (!historyPointer) return SCE_ACM_ERROR_BAD_POINTER;
        loadGuestOrFault(history, historyPointer, function);
        if (history.blockMetadata || !history.samples || !inputChannel) return SCE_ACM_ERROR_BAD_POINTER;
        historySamples[channel] = history.samples;
        const auto position = wideSamples ? channel : channelCount - 1 - channel;
        sources[position] = inputChannel;
        destinations[position] = static_cast<std::byte*>(history.samples) + current * slotBytes;
    }
    AcmBatchInfo work{};
    loadGuestOrFault(work, batch, function);
    if (const auto result = EncodeTransforms(function, &work, false, static_cast<std::int32_t>(2 * blockSize), channelCount, 0, sources.data(), wideSamples ? 0 : 1, destinations.data(), 9)) return result;
    if (outputCount == 0 || !outputs) return SCE_ACM_ERROR_BAD_POINTER;
    const auto headerOffset = work.offset;
    if (headerOffset > work.buffer_size || work.buffer_size - headerOffset < 8) return SCE_ACM_ERROR_BATCH_FULL;
    work.offset += 8;
    const auto available = nextAvailableBlocks;
    const auto start = current >= blockCount ? current - blockCount : current;
    SmallStorage<AcmReverbOutput, SmallOutputs> cachedOutputs(cacheReverb ? outputCount : 0);
    SmallStorage<float, SmallOutputs> cachedGains(cacheReverb ? outputCount : 0);
    std::uint64_t flags = 0;
    std::uint32_t smallestBlockCount = blockCount;
    for (std::uint32_t channel = 0; channel < channelCount; ++channel) {
        const ReverbEntry inputEntry{historySamples[channel], available, start * slotBytes, blockCount * slotBytes, nullptr, nullptr, nullptr, nullptr, 0.0f, wideSamples};
        flags |= std::uint64_t{1} << (wideSamples ? 21 : 20);
        std::array<ReverbEntry, 8> entries{};
        std::uint32_t entryCount = 0;
        for (std::uint32_t outputIndex = 0; outputIndex < outputCount; ++outputIndex) {
            AcmReverbFilter uncachedFilter{};
            if (!cacheReverb) {
                const AcmReverbFilter* filterPointer = nullptr;
                loadGuestOrFault(filterPointer, filters + outputIndex, function);
                if (!filterPointer) return SCE_ACM_ERROR_BAD_POINTER;
                loadGuestOrFault(uncachedFilter, filterPointer, function);
            }
            const AcmReverbFilter& filter = cacheReverb ? cachedFilters[outputIndex] : uncachedFilter;
            AcmReverbOutput uncachedOutput{};
            float uncachedGain = 1.0f;
            if (!cacheReverb || channel == 0) {
                const AcmReverbOutput* outputPointer = nullptr;
                AcmReverbOutput& dstOutput = cacheReverb ? cachedOutputs[outputIndex] : uncachedOutput;
                float& dstGain = cacheReverb ? cachedGains[outputIndex] : uncachedGain;
                dstGain = 1.0f;
                loadGuestOrFault(outputPointer, outputs + outputIndex, function);
                if (!outputPointer) return SCE_ACM_ERROR_BAD_POINTER;
                loadGuestOrFault(dstOutput, outputPointer, function);
                if (gains) loadGuestOrFault(dstGain, gains + outputIndex, function);
            }
            const AcmReverbOutput& output = cacheReverb ? cachedOutputs[outputIndex] : uncachedOutput;
            const float gain = cacheReverb ? cachedGains[outputIndex] : uncachedGain;
            const auto filterChannels = filter.channelCount;
            if (!filter.channels || !output.workspace || !output.samples || filter.blockSize != blockSize || output.blockSize != blockSize || filterChannels == 0 || output.channelCount != std::max(channelCount, filterChannels)) return SCE_ACM_ERROR_BAD_POINTER;
            if (filterChannels != channelCount && channelCount != 1 && filterChannels != 1) return SCE_ACM_ERROR_BAD_POINTER;
            if (Address(filter.blockMetadata) & 3) return SCE_ACM_ERROR_ALIGNMENT;
            if (filter.sampleFormat > 1) return SCE_ACM_ERROR_BAD_POINTER;
            const bool wideFilter = filter.sampleFormat == 0;
            flags |= (filterChannels != 1 && channelCount == 1 ? std::uint64_t{1} << 17 : 0) | (filterChannels == 1 && channelCount != 1 ? std::uint64_t{1} << 18 : 0) | (filterChannels == channelCount ? std::uint64_t{1} << 19 : 0) | (std::uint64_t{1} << (wideFilter ? 23 : 22)) | (filter.blockMetadata ? std::uint64_t{1} << 27 : 0) | (std::uint64_t{1} << (filterChannels == 1 ? 39 : (0x47 - std::countl_zero(filterChannels - 1)) & 63));
            smallestBlockCount = std::min(smallestBlockCount, filter.blockCount);
            const auto first = filterChannels == channelCount ? channel : 0;
            const auto last = filterChannels == channelCount ? channel + 1 : channelCount == 1 ? filterChannels : 1;
            const auto length = std::min(available, filter.blockCount);
            const auto processBlock = [&](const AcmReverbBuffer* blockPointer, void* workspaceChannel, void* samplesChannel) -> int {
                AcmReverbBuffer block{};
                if (!blockPointer) return SCE_ACM_ERROR_BAD_POINTER;
                loadGuestOrFault(block, blockPointer, function);
                if (!block.samples || !workspaceChannel || !samplesChannel) return SCE_ACM_ERROR_BAD_POINTER;
                if ((Address(block.blockMetadata) & 3) || ((Address(block.samples) | Address(workspaceChannel) | Address(samplesChannel)) & 127)) return SCE_ACM_ERROR_ALIGNMENT;
                if (block.blockMetadata) flags |= std::uint64_t{1} << 26;
                entries[entryCount++] = {block.samples, length, 0, 0xFFFFFFFF, block.blockMetadata, filter.blockMetadata, workspaceChannel, samplesChannel, gain, wideFilter};
                if (entryCount == entries.size()) {
                    if (const auto result = AppendReverbJob(work, blockSize, inputEntry, entries.data(), entryCount, function)) return result;
                    entryCount = 0;
                }
                return 0;
            };
            if (last - first == 1) {
                const auto outputChannel = channel;
                const AcmReverbBuffer* blockPointer = nullptr;
                void* workspaceChannel = nullptr;
                void* samplesChannel = nullptr;
                loadGuestOrFault(blockPointer, filter.channels + first, function);
                loadGuestOrFault(workspaceChannel, output.workspace + outputChannel, function);
                loadGuestOrFault(samplesChannel, output.samples + outputChannel, function);
                if (const int result = processBlock(blockPointer, workspaceChannel, samplesChannel)) return result;
            } else {
                constexpr std::uint32_t BlockChunk = 64;
                for (auto filterBase = first; filterBase < last; filterBase += BlockChunk) {
                    const auto chunkCount = std::min<std::uint32_t>(BlockChunk, last - filterBase);
                    std::array<const AcmReverbBuffer*, BlockChunk> blockPtrs;
                    std::array<void*, BlockChunk> workspacePtrs;
                    std::array<void*, BlockChunk> samplePtrs;
                    const bool chunkRead =
                        GuestCopyIn_nid_no_patch(blockPtrs.data(), filter.channels + filterBase, chunkCount * sizeof(blockPtrs[0])) &&
                        GuestCopyIn_nid_no_patch(workspacePtrs.data(), output.workspace + (channel - first + filterBase), chunkCount * sizeof(workspacePtrs[0])) &&
                        GuestCopyIn_nid_no_patch(samplePtrs.data(), output.samples + (channel - first + filterBase), chunkCount * sizeof(samplePtrs[0]));
                    for (std::uint32_t item = 0; item < chunkCount; ++item) {
                        const auto filterChannel = filterBase + item;
                        const auto outputChannel = channel - first + filterChannel;
                        const AcmReverbBuffer* blockPointer = chunkRead ? blockPtrs[item] : nullptr;
                        void* workspaceChannel = chunkRead ? workspacePtrs[item] : nullptr;
                        void* samplesChannel = chunkRead ? samplePtrs[item] : nullptr;
                        if (!chunkRead) {
                            loadGuestOrFault(blockPointer, filter.channels + filterChannel, function);
                            loadGuestOrFault(workspaceChannel, output.workspace + outputChannel, function);
                            loadGuestOrFault(samplesChannel, output.samples + outputChannel, function);
                        }
                        if (const int result = processBlock(blockPointer, workspaceChannel, samplesChannel)) return result;
                    }
                }
            }
        }
        if (entryCount) {
            if (const auto result = AppendReverbJob(work, blockSize, inputEntry, entries.data(), entryCount, function)) return result;
        }
    }
    flags |= (std::uint64_t{std::min(outputCount - 1, 15u)} << 29) | (std::uint64_t{1} << ((64 - std::countl_zero(channelCount)) & 63)) | (std::uint64_t{std::min(smallestBlockCount, 7u)} << 45);
    const std::uint64_t header = ((flags & 0xFFFF) ? std::uint64_t{1} << 63 : flags) | ((0x0B + static_cast<std::uint64_t>(std::countr_zero(blockSize >> 7))) << 8);
    storeGuestOrFault(static_cast<std::byte*>(work.buffer) + headerOffset, header, function);
    storeGuestOrFault(batch, work, function);
    return 0;
}

int APS5_VABI sceAcm_FFT(AcmBatchInfo* batch, std::int32_t transformSize, std::uint32_t transformCount, std::int32_t inputFormat, const void* const* inputs, std::int32_t outputFormat, void* const* outputs, std::int32_t flags) {
    return EncodeTransforms(__func__, batch, false, transformSize, transformCount, inputFormat, inputs, outputFormat, outputs, flags);
}

int APS5_VABI sceAcm_Panner(AcmBatchInfo* batch, std::uint32_t sourceCount, const void* const* sources, std::uint32_t sourceMode, std::uint32_t outputMode, std::uint32_t channelCount, const void* const* sourceParameters, const void* const* sourceMatrices, const void* const* inputChannels, void* const* outputChannels) {
    if (!batch || sourceCount == 0 || sourceCount > 65535 || sourceMode > 2 || outputMode > 1 || channelCount == 0 || channelCount > 36 || !sources || !sourceParameters || !sourceMatrices || !outputChannels) return SCE_ACM_ERROR_BAD_POINTER;
    std::uintptr_t alignment = reinterpret_cast<std::uintptr_t>(sources) | reinterpret_cast<std::uintptr_t>(sourceParameters) | reinterpret_cast<std::uintptr_t>(sourceMatrices) | reinterpret_cast<std::uintptr_t>(inputChannels) | reinterpret_cast<std::uintptr_t>(outputChannels);
    constexpr std::uint32_t SourceChunk = 64;
    for (std::uint32_t base = 0; base < sourceCount; base += SourceChunk) {
        const std::uint32_t chunkCount = std::min<std::uint32_t>(SourceChunk, sourceCount - base);
        std::array<const void*, SourceChunk> sourcePtrs;
        std::array<const void*, SourceChunk> paramPtrs;
        std::array<const void*, SourceChunk> matrixPtrs;
        copyInOrFault(sourcePtrs.data(), sources + base, chunkCount * sizeof(sourcePtrs[0]), __func__);
        copyInOrFault(paramPtrs.data(), sourceParameters + base, chunkCount * sizeof(paramPtrs[0]), __func__);
        copyInOrFault(matrixPtrs.data(), sourceMatrices + base, chunkCount * sizeof(matrixPtrs[0]), __func__);
        for (std::uint32_t i = 0; i < chunkCount; ++i) {
            const void* source = sourcePtrs[i];
            const void* parameters = paramPtrs[i];
            const void* matrix = matrixPtrs[i];
            std::uint32_t parameterMode = 0;
            if (!source || !parameters || !matrix) return SCE_ACM_ERROR_BAD_POINTER;
            loadGuestOrFault(parameterMode, parameters, __func__);
            if (parameterMode > 1) return SCE_ACM_ERROR_BAD_POINTER;
            alignment |= reinterpret_cast<std::uintptr_t>(source) | reinterpret_cast<std::uintptr_t>(parameters) | reinterpret_cast<std::uintptr_t>(matrix);
        }
    }
    std::array<void*, 36> outputChannelPtrs;
    std::array<const void*, 36> inputChannelPtrs;
    copyInOrFault(outputChannelPtrs.data(), outputChannels, channelCount * sizeof(outputChannelPtrs[0]), __func__);
    if (inputChannels) copyInOrFault(inputChannelPtrs.data(), inputChannels, channelCount * sizeof(inputChannelPtrs[0]), __func__);
    for (std::uint32_t index = 0; index < channelCount; ++index) {
        void* outputChannel = outputChannelPtrs[index];
        if (!outputChannel) return SCE_ACM_ERROR_BAD_POINTER;
        alignment |= reinterpret_cast<std::uintptr_t>(outputChannel);
        if (inputChannels) alignment |= reinterpret_cast<std::uintptr_t>(inputChannelPtrs[index]);
    }
    if (alignment & 127) return static_cast<int>(0x8194000A);
    AcmBatchInfo work{};
    loadGuestOrFault(work, batch, __func__);
    const auto offset = work.offset;
    const auto capacity = work.buffer_size;
    if (offset > capacity || capacity - offset < 160) return static_cast<int>(0x81940009);
    auto* buffer = static_cast<std::byte*>(work.buffer);
    const auto encodedCount = sourceCount < 255 ? sourceCount : 255;
    const std::size_t descriptorOffset = capacity - 128;
    const std::array<std::uint64_t, 4> command{(static_cast<std::uint64_t>(channelCount) << 24) | (static_cast<std::uint64_t>(encodedCount) << 16) | (std::uint64_t{1} << (sourceMode + 32)) | (std::uint64_t{1} << (outputMode + 35)) | 0x300, 0x8000000000000D, reinterpret_cast<std::uintptr_t>(buffer + descriptorOffset), 10};
    std::array<std::uint64_t, 16> descriptor{};
    descriptor[0] = sourceCount;
    descriptor[1] = reinterpret_cast<std::uintptr_t>(inputChannels);
    descriptor[2] = reinterpret_cast<std::uintptr_t>(outputChannels);
    descriptor[3] = reinterpret_cast<std::uintptr_t>(sources);
    descriptor[4] = sourceMode | (static_cast<std::uint64_t>(outputMode) << 32);
    descriptor[5] = channelCount;
    descriptor[6] = reinterpret_cast<std::uintptr_t>(sourceParameters);
    descriptor[7] = reinterpret_cast<std::uintptr_t>(sourceMatrices);
    storeGuestOrFault(buffer + offset, command, __func__);
    storeGuestOrFault(buffer + descriptorOffset, descriptor, __func__);
    work.offset = offset + 32;
    work.buffer_size = descriptorOffset;
    storeGuestOrFault(batch, work, __func__);
    return 0;
}

int APS5_VABI sceAcmBatchJobPriority(AcmBatchInfo* batch, std::uint32_t priority) {
    if (!batch || priority >= 4) return SCE_ACM_ERROR_BAD_POINTER;
    AcmBatchInfo localBatch{};
    const bool copiedIn = GuestCopyIn_nid_no_patch(&localBatch, batch, sizeof(localBatch));
    if (!copiedIn) return SCE_ACM_ERROR_BAD_POINTER;
    const auto offset = localBatch.offset;
    if (offset > localBatch.buffer_size || localBatch.buffer_size - offset < 8) return static_cast<int>(0x81940009);
    const bool batchWritable = GuestCopyOut_nid_no_patch(&batch->offset, &localBatch.offset, sizeof(localBatch.offset));
    if (!batchWritable) return SCE_ACM_ERROR_BAD_POINTER;
    const std::uint64_t job = 0x10 | (static_cast<std::uint64_t>(priority) << 8);
    const bool copiedBuf = GuestCopyOut_nid_no_patch(static_cast<std::byte*>(localBatch.buffer) + offset, &job, sizeof(job));
    if (!copiedBuf) return SCE_ACM_ERROR_BAD_POINTER;
    const auto newOffset = offset + sizeof(job);
    const bool copiedBack = GuestCopyOut_nid_no_patch(&batch->offset, &newOffset, sizeof(newOffset));
    if (!copiedBack) return SCE_ACM_ERROR_BAD_POINTER;
    return 0;
}

int APS5_VABI sceAcm_ConvReverb_SharedIr() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceAcm_IFFT(AcmBatchInfo* batch, std::int32_t transformSize, std::uint32_t transformCount, std::int32_t inputFormat, const void* const* inputs, std::int32_t outputFormat, void* const* outputs, std::int32_t flags) {
    return EncodeTransforms(__func__, batch, true, transformSize, transformCount, inputFormat, inputs, outputFormat, outputs, flags);
}

int APS5_VABI sceAcmBatchJobNotification(AcmBatchInfo* batch, std::uint32_t value, void* notification) {
    if (value == 0 || !batch || !notification) return SCE_ACM_ERROR_BAD_POINTER;
    if (reinterpret_cast<std::uintptr_t>(notification) & 0x7f) return SCE_ACM_ERROR_ALIGNMENT;
    AcmBatchInfo localBatch{};
    if (!GuestCopyIn_nid_no_patch(&localBatch, batch, sizeof(localBatch))) GuestFault_nid_no_patch(__func__);
    const std::uint64_t offset = localBatch.offset;
    if (offset > localBatch.buffer_size || localBatch.buffer_size - offset < 0x10) return SCE_ACM_ERROR_BATCH_FULL;
    if (!GuestCopyOut_nid_no_patch(&batch->offset, &localBatch.offset, sizeof(localBatch.offset))) GuestFault_nid_no_patch(__func__);
    std::byte existingWords[0x10]{};
    if (!GuestCopyIn_nid_no_patch(existingWords, static_cast<const std::byte*>(localBatch.buffer) + offset, sizeof(existingWords)) ||
        !GuestCopyOut_nid_no_patch(static_cast<std::byte*>(localBatch.buffer) + offset, existingWords, sizeof(existingWords))) {
        GuestFault_nid_no_patch(__func__);
    }
    const std::byte zeroNotification[0x80]{};
    if (!GuestCopyOut_nid_no_patch(notification, zeroNotification, sizeof(zeroNotification))) GuestFault_nid_no_patch(__func__);
    const std::uint64_t words[2] = {0xeu | (static_cast<std::uint64_t>(static_cast<std::uint8_t>(value)) << 24), reinterpret_cast<std::uintptr_t>(notification)};
    if (!GuestCopyOut_nid_no_patch(static_cast<std::byte*>(localBatch.buffer) + offset, words, sizeof(words))) GuestFault_nid_no_patch(__func__);
    const std::uint64_t end = offset + sizeof(words);
    if (!GuestCopyOut_nid_no_patch(&batch->offset, &end, sizeof(end))) GuestFault_nid_no_patch(__func__);
    return 0;
}

}

extern "C" {

void* APS5_VABI libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch(void* ring) {
    if (!ring) return nullptr;
    constexpr std::size_t ringBytes = 0x14;
    const auto address = reinterpret_cast<std::uintptr_t>(ring);
    if (address > std::numeric_limits<std::uintptr_t>::max() - ringBytes) GuestFault_nid_no_patch(__func__);
    std::array<std::byte, ringBytes> fields{};
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(fields.data(), ring, fields.size());
    errno = savedErrno;
    if (!readable) GuestFault_nid_no_patch(__func__);
    std::uint64_t base = 0;
    std::uint32_t capacity = 0;
    std::uint32_t count = 0;
    std::uint32_t index = 0;
    std::memcpy(&base, fields.data(), sizeof(base));
    std::memcpy(&capacity, fields.data() + 0x8, sizeof(capacity));
    std::memcpy(&count, fields.data() + 0xc, sizeof(count));
    const std::uint32_t nextCount = std::min(count + 1u, capacity);
    std::uint32_t next = capacity;
    if (count != 0) {
        std::memcpy(&index, fields.data() + 0x10, sizeof(index));
        next = index + 1u;
    }
    if (next == capacity) next = 0;
    const std::array<std::uint32_t, 2> updated{nextCount, next};
    const bool writable = GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(address + 0xc), updated.data(), sizeof(updated));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(__func__);
    return reinterpret_cast<void*>(base + (static_cast<std::uint64_t>(next << 8) << 2));
}
APS5_EXPORT("9+f3tPdeyP0", libSceAcmUnknown_9_plus_f3tPdeyP0_nid_no_patch);

int APS5_VABI libSceAcmUnknown_DvsnlQr4yyk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("DvsnlQr4yyk", libSceAcmUnknown_DvsnlQr4yyk_nid_no_patch);

int APS5_VABI libSceAcmUnknown_PLNywpi1zR4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("PLNywpi1zR4", libSceAcmUnknown_PLNywpi1zR4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_YpYvibqaqz0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("YpYvibqaqz0", libSceAcmUnknown_YpYvibqaqz0_nid_no_patch);

int APS5_VABI libSceAcmUnknown_ngDRON91_plus__minus_Y_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ngDRON91+-Y", libSceAcmUnknown_ngDRON91_plus__minus_Y_nid_no_patch);

int APS5_VABI libSceAcmUnknown__plus_GEfQURRfNQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("+GEfQURRfNQ", libSceAcmUnknown__plus_GEfQURRfNQ_nid_no_patch);

int APS5_VABI libSceAcmUnknown__plus_v8StWu8ce0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("+v8StWu8ce0", libSceAcmUnknown__plus_v8StWu8ce0_nid_no_patch);

int APS5_VABI libSceAcmUnknown_05vZ_minus_d35iOU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("05vZ-d35iOU", libSceAcmUnknown_05vZ_minus_d35iOU_nid_no_patch);

int APS5_VABI libSceAcmUnknown_29f5DNJTpME_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("29f5DNJTpME", libSceAcmUnknown_29f5DNJTpME_nid_no_patch);

int APS5_VABI libSceAcmUnknown_2IuXRVnP_plus_E4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("2IuXRVnP+E4", libSceAcmUnknown_2IuXRVnP_plus_E4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_3odf3m8_minus_sTA_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("3odf3m8-sTA", libSceAcmUnknown_3odf3m8_minus_sTA_nid_no_patch);

int APS5_VABI libSceAcmUnknown_3ukt3_minus_zPLo4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("3ukt3-zPLo4", libSceAcmUnknown_3ukt3_minus_zPLo4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_3v8OJlWuVoI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("3v8OJlWuVoI", libSceAcmUnknown_3v8OJlWuVoI_nid_no_patch);

int APS5_VABI libSceAcmUnknown_7aoLbYKdti0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("7aoLbYKdti0", libSceAcmUnknown_7aoLbYKdti0_nid_no_patch);

int APS5_VABI libSceAcmUnknown_ADVHzAQRzvI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ADVHzAQRzvI", libSceAcmUnknown_ADVHzAQRzvI_nid_no_patch);

int APS5_VABI libSceAcmUnknown_BKv16PL_plus_en4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("BKv16PL+en4", libSceAcmUnknown_BKv16PL_plus_en4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_FcV33YZNrZY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("FcV33YZNrZY", libSceAcmUnknown_FcV33YZNrZY_nid_no_patch);

int APS5_VABI libSceAcmUnknown_HRzaZ03MB4c_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("HRzaZ03MB4c", libSceAcmUnknown_HRzaZ03MB4c_nid_no_patch);

int APS5_VABI libSceAcmUnknown_Jd95if4IDsc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Jd95if4IDsc", libSceAcmUnknown_Jd95if4IDsc_nid_no_patch);

int APS5_VABI libSceAcmUnknown_KUQB9006te4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("KUQB9006te4", libSceAcmUnknown_KUQB9006te4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_KeUzwnv2znk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("KeUzwnv2znk", libSceAcmUnknown_KeUzwnv2znk_nid_no_patch);

int APS5_VABI libSceAcmUnknown_LOAWrRdCsuI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("LOAWrRdCsuI", libSceAcmUnknown_LOAWrRdCsuI_nid_no_patch);

int APS5_VABI libSceAcmUnknown_NLMqc049bmY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("NLMqc049bmY", libSceAcmUnknown_NLMqc049bmY_nid_no_patch);

int APS5_VABI libSceAcmUnknown_Nir1S45p_plus_k0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Nir1S45p+k0", libSceAcmUnknown_Nir1S45p_plus_k0_nid_no_patch);

int APS5_VABI libSceAcmUnknown_OXsTjBOwUcs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("OXsTjBOwUcs", libSceAcmUnknown_OXsTjBOwUcs_nid_no_patch);

int APS5_VABI libSceAcmUnknown_QGrI0Du9IYs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("QGrI0Du9IYs", libSceAcmUnknown_QGrI0Du9IYs_nid_no_patch);

int APS5_VABI libSceAcmUnknown_RJGnXst7vUQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("RJGnXst7vUQ", libSceAcmUnknown_RJGnXst7vUQ_nid_no_patch);

int APS5_VABI libSceAcmUnknown_RbJwbKtBy48_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("RbJwbKtBy48", libSceAcmUnknown_RbJwbKtBy48_nid_no_patch);

int APS5_VABI libSceAcmUnknown_S_plus_W03U2x0VU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("S+W03U2x0VU", libSceAcmUnknown_S_plus_W03U2x0VU_nid_no_patch);

int APS5_VABI libSceAcmUnknown_UK03t9UoOWU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("UK03t9UoOWU", libSceAcmUnknown_UK03t9UoOWU_nid_no_patch);

int APS5_VABI libSceAcmUnknown_UnPujhtY1e4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("UnPujhtY1e4", libSceAcmUnknown_UnPujhtY1e4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_VG31URxchBE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("VG31URxchBE", libSceAcmUnknown_VG31URxchBE_nid_no_patch);

int APS5_VABI libSceAcmUnknown_Zea6TpIIcuw_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Zea6TpIIcuw", libSceAcmUnknown_Zea6TpIIcuw_nid_no_patch);

int APS5_VABI libSceAcmUnknown_cMDARlsd0IU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("cMDARlsd0IU", libSceAcmUnknown_cMDARlsd0IU_nid_no_patch);

int APS5_VABI libSceAcmUnknown_cQlAR2dYW1U_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("cQlAR2dYW1U", libSceAcmUnknown_cQlAR2dYW1U_nid_no_patch);

int APS5_VABI libSceAcmUnknown_dLDAIKe6QPI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("dLDAIKe6QPI", libSceAcmUnknown_dLDAIKe6QPI_nid_no_patch);

int APS5_VABI libSceAcmUnknown_l2XvCIV50_minus_Q_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("l2XvCIV50-Q", libSceAcmUnknown_l2XvCIV50_minus_Q_nid_no_patch);

int APS5_VABI libSceAcmUnknown_lbezsUkPojs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("lbezsUkPojs", libSceAcmUnknown_lbezsUkPojs_nid_no_patch);

int APS5_VABI libSceAcmUnknown_mXntN6cqsj4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("mXntN6cqsj4", libSceAcmUnknown_mXntN6cqsj4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_n4spvEiudjI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("n4spvEiudjI", libSceAcmUnknown_n4spvEiudjI_nid_no_patch);

int APS5_VABI libSceAcmUnknown_ozmQIEUnkNE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ozmQIEUnkNE", libSceAcmUnknown_ozmQIEUnkNE_nid_no_patch);

int APS5_VABI libSceAcmUnknown_p8H6QiaoXnY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("p8H6QiaoXnY", libSceAcmUnknown_p8H6QiaoXnY_nid_no_patch);

int APS5_VABI libSceAcmUnknown_reqnnLJj9lo_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("reqnnLJj9lo", libSceAcmUnknown_reqnnLJj9lo_nid_no_patch);

int APS5_VABI libSceAcmUnknown_sAxJPDwmsBg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("sAxJPDwmsBg", libSceAcmUnknown_sAxJPDwmsBg_nid_no_patch);

int APS5_VABI libSceAcmUnknown_sSI1ZHQh9as_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("sSI1ZHQh9as", libSceAcmUnknown_sSI1ZHQh9as_nid_no_patch);

int APS5_VABI libSceAcmUnknown_sYPAONMjsz4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("sYPAONMjsz4", libSceAcmUnknown_sYPAONMjsz4_nid_no_patch);

int APS5_VABI libSceAcmUnknown_sn178_plus_KL4FI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("sn178+KL4FI", libSceAcmUnknown_sn178_plus_KL4FI_nid_no_patch);

int APS5_VABI libSceAcmUnknown_vsxwtmT9mbY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("vsxwtmT9mbY", libSceAcmUnknown_vsxwtmT9mbY_nid_no_patch);

int APS5_VABI libSceAcmUnknown_zzN06JMvPFc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("zzN06JMvPFc", libSceAcmUnknown_zzN06JMvPFc_nid_no_patch);

}
