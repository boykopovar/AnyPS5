#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/DispatchCache.hpp"
#include <algorithm>
#include <cassert>

namespace AgcDriver::DriverDetail {

namespace {

constexpr std::uint64_t ChunkPageBytes = 4096;

std::uint64_t hashChunk(const CapturedChunk& chunk) {
    std::uint64_t hash = 0xcbf29ce484222325ull ^ chunk.runs.size();
    const auto mix = [&](std::uint64_t value) {
        hash = (hash ^ value) * 0x100000001b3ull;
        hash ^= hash >> 29u;
    };
    for (const auto& [begin, end] : chunk.runs) {
        mix(begin);
        mix(end);
    }
    for (const auto word : chunk.words) mix(word);
    return hash;
}

}

std::uint64_t CapturedChunkBytes(const CapturedChunk& chunk) {
    return sizeof(CapturedChunk) + static_cast<std::uint64_t>(chunk.runs.capacity()) * sizeof(chunk.runs[0]) + static_cast<std::uint64_t>(chunk.words.capacity()) * sizeof(chunk.words[0]);
}

bool SameCapturedChunk(const CapturedChunk& left, const CapturedChunk& right) {
    return left.hash == right.hash && left.runs == right.runs && left.words == right.words;
}

std::vector<std::shared_ptr<const CapturedChunk>> ChunkCapturedRuns(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, std::span<const std::uint32_t> words) {
    std::vector<std::shared_ptr<const CapturedChunk>> chunks;
    std::size_t offset = 0;
    for (std::size_t first = 0; first < runs.size();) {
        const auto page = runs[first].first / ChunkPageBytes;
        auto last = first + 1;
        while (last < runs.size() && runs[last].first / ChunkPageBytes == page) ++last;
        std::size_t count = 0;
        for (auto run = first; run < last; ++run) count += static_cast<std::size_t>((runs[run].second - runs[run].first) / sizeof(std::uint32_t));
        if (offset + count > words.size()) return {};
        auto chunk = std::make_shared<CapturedChunk>();
        chunk->runs.assign(runs.begin() + static_cast<std::ptrdiff_t>(first), runs.begin() + static_cast<std::ptrdiff_t>(last));
        chunk->words.assign(words.begin() + static_cast<std::ptrdiff_t>(offset), words.begin() + static_cast<std::ptrdiff_t>(offset + count));
        chunk->hash = hashChunk(*chunk);
        chunks.push_back(std::move(chunk));
        offset += count;
        first = last;
    }
    if (offset != words.size()) return {};
    return chunks;
}

std::size_t CapturedWordCount(const DispatchVariant& variant) {
    if (variant.chunks.empty()) return variant.words.size();
    std::size_t count = 0;
    for (const auto& chunk : variant.chunks) count += chunk->words.size();
    return count;
}

std::vector<std::uint32_t> CapturedWords(const DispatchVariant& variant) {
    if (variant.chunks.empty()) return variant.words;
    std::vector<std::uint32_t> words;
    words.reserve(CapturedWordCount(variant));
    for (const auto& chunk : variant.chunks) words.insert(words.end(), chunk->words.begin(), chunk->words.end());
    return words;
}

void ShareCapturedWords(DispatchVariant& variant) {
    if (!variant.chunks.empty() || variant.runs.empty()) return;
    auto chunks = ChunkCapturedRuns(variant.runs, variant.words);
    if (chunks.empty()) return;
    variant.chunks = std::move(chunks);
    variant.chunksUnpublished = true;
    std::vector<std::uint32_t>().swap(variant.words);
}

bool SameVariantWords(const DispatchVariant& left, const DispatchVariant& right) {
    if (!left.chunks.empty() && !right.chunks.empty()) {
        if (left.chunks.size() != right.chunks.size()) return false;
        for (std::size_t index = 0; index < left.chunks.size(); ++index) {
            if (left.chunks[index] != right.chunks[index] && !SameCapturedChunk(*left.chunks[index], *right.chunks[index])) return false;
        }
        return true;
    }
    if (left.chunks.empty() && right.chunks.empty()) return SameCapturedWords(left.words, left.shared, right.words, right.shared);
    return SameCapturedWords(CapturedWords(left), left.shared, CapturedWords(right), right.shared);
}

std::uint64_t CapturedChunkTable::Intern(DispatchVariant& variant) const {
    const bool unpublished = variant.chunksUnpublished;
    if (unpublished) variant.chunksUnpublished = false;
    std::uint64_t unheld = 0;
    for (auto& chunk : variant.chunks) {
        const auto bucket = held.find(chunk->hash);
        const Reference* same = nullptr;
        if (bucket != held.end()) {
            for (const auto& reference : bucket->second) {
                if (reference.chunk == chunk || SameCapturedChunk(*reference.chunk, *chunk)) {
                    same = &reference;
                    break;
                }
            }
        }
        if (same == nullptr) {
            unheld += CapturedChunkBytes(*chunk);
            continue;
        }
        if (unpublished && same->chunk != chunk) chunk = same->chunk;
    }
    return unheld;
}

std::uint64_t CapturedChunkTable::Account(const DispatchVariant& variant, bool added) {
    std::uint64_t bytes = 0;
    for (const auto& chunk : variant.chunks) {
        auto& bucket = held[chunk->hash];
        auto reference = std::find_if(bucket.begin(), bucket.end(), [&](const Reference& kept) { return kept.chunk == chunk; });
        const auto chunkBytes = CapturedChunkBytes(*chunk);
        if (added) {
            if (reference == bucket.end()) {
                bucket.push_back({chunk, 0});
                reference = bucket.end() - 1;
            }
            if (reference->references++ == 0) {
                bytes += chunkBytes;
                ++footprint.chunks;
                footprint.bytes += chunkBytes;
            }
            ++footprint.references;
            footprint.referencedBytes += chunkBytes;
            continue;
        }
        assert(reference != bucket.end() && reference->references != 0);
        if (reference == bucket.end() || reference->references == 0) {
            if (bucket.empty()) held.erase(chunk->hash);
            continue;
        }
        --footprint.references;
        footprint.referencedBytes -= chunkBytes;
        if (--reference->references != 0) continue;
        bytes += chunkBytes;
        --footprint.chunks;
        footprint.bytes -= chunkBytes;
        bucket.erase(reference);
        if (bucket.empty()) held.erase(chunk->hash);
    }
    return bytes;
}

void CapturedChunkTable::Clear() {
    held.clear();
    footprint = {};
}

}
