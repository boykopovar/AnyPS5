#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestMirror.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "BindlessImageAbi.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

namespace Abi = ShaderRecompiler::DeviceImageTableAbi;
namespace Heap = ShaderRecompiler::BindlessImageAbi;

std::atomic<std::uint64_t> oldPathNanoseconds{0};

std::atomic<std::uint64_t> reprovedTotal{0};

bool LateBindingRequested() {
    static const bool requested = std::getenv("APS5_NO_HEAP_LATE_BINDING") == nullptr;
    return requested;
}

std::uint64_t Elapsed(std::chrono::steady_clock::time_point started) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
}

std::uint64_t EnvironmentNumber(const char* name, std::uint64_t fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') return fallback;
    Require(std::isdigit(static_cast<unsigned char>(*value)) != 0 || (*value == '+' && std::isdigit(static_cast<unsigned char>(value[1])) != 0), std::string(name) + " is not an unsigned decimal number: " + value);
    errno = 0;
    char* end = nullptr;
    const auto parsed = std::strtoull(value, &end, 10);
    Require(errno == 0 && end != value && end != nullptr && *end == '\0', std::string(name) + " is not an unsigned decimal number: " + value);
    return parsed;
}

double Milliseconds(std::uint64_t nanoseconds) {
    return static_cast<double>(nanoseconds) / 1.0e6;
}

constexpr std::array<const char*, static_cast<std::size_t>(PushNotice::Count)> NoticeKindNames{"store", "cpu", "driver", "device", "release", "mapping"};

constexpr std::array<const char*, static_cast<std::size_t>(BindlessRefusalKind::Count)> RefusalKindNames{"storage", "msaa", "compare", "unmapped", "no-mode", "sampler", "interface", "border-table", "other"};

static_assert(TextureService::MaxRejectionDetails + TextureService::MaxRefusalReasons + RefusalKindNames.size() < Abi::FaultFlag, "a fault record must be able to name every retained rejection");

std::string RejectionDetail(const DeviceImageKeys::Key& key, const std::string& reason) {
    const auto words = [&](std::uint32_t first, std::uint32_t count) {
        std::string message;
        for (std::uint32_t word = first; word < first + count; ++word) {
            char text[12];
            std::snprintf(text, sizeof(text), " %08x", key[word]);
            message += text;
        }
        return message;
    };
    const auto samplerClass = key[Abi::SamplerClassWord];
    char text[40];
    if (samplerClass == Heap::TableSamplerKeyClass) {
        std::snprintf(text, sizeof(text), "(sampler variant 0x%08x, S#", key[Heap::SamplerVariantWord]);
        return text + words(Abi::SamplerWord, Abi::SamplerWords) + "): rejected by the driver: " + reason;
    }
    auto message = "(words" + words(0u, Abi::DescriptorWords);
    if (samplerClass != Heap::NoSamplerClass) {
        std::snprintf(text, sizeof(text), ", sampler class 0x%08x", samplerClass);
        message += text;
        if (samplerClass != Heap::TableImageKeyClass) message += ", S#" + words(Abi::SamplerWord, Abi::SamplerWords);
    }
    return message + "): rejected by the driver: " + reason;
}

std::string NormalizedReason(std::string_view reason) {
    if (const auto words = reason.rfind("; T# "); words != std::string_view::npos) return std::string(reason.substr(0u, words));
    constexpr std::array<std::string_view, 14> keptNumbers{"format ", "type ", "class ", "dim ", "dimension ", "shape ", "mode ", "conversion ", "packed ", "cube ", "depthBits ", "unorm16 ", "srgb ", "result -"};
    constexpr std::size_t DescriptorWordDigits = 8u;
    const auto wordEdge = [&](std::size_t index) { return index >= reason.size() || std::isalnum(static_cast<unsigned char>(reason[index])) == 0; };
    const auto labelled = [&](std::size_t begin) { return std::ranges::any_of(keptNumbers, [&](std::string_view label) { return reason.substr(0u, begin).ends_with(label); }); };
    std::string normalized;
    for (std::size_t index = 0; index < reason.size();) {
        const auto word = reason.substr(index, DescriptorWordDigits);
        if (word.size() == DescriptorWordDigits && (index == 0u || wordEdge(index - 1u)) && wordEdge(index + DescriptorWordDigits) && std::ranges::all_of(word, [](unsigned char digit) { return std::isxdigit(digit) != 0; })) {
            index += DescriptorWordDigits;
            normalized += '#';
            continue;
        }
        if (reason.substr(index, 2) == "0x") {
            const auto begin = index;
            index += 2u;
            while (index < reason.size() && std::isxdigit(static_cast<unsigned char>(reason[index])) != 0) ++index;
            if (labelled(begin)) normalized += reason.substr(begin, index - begin);
            else normalized += '#';
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(reason[index])) != 0) {
            const auto begin = index;
            while (index < reason.size() && std::isdigit(static_cast<unsigned char>(reason[index])) != 0) ++index;
            if (labelled(begin)) normalized += reason.substr(begin, index - begin);
            else normalized += '#';
            continue;
        }
        normalized += reason[index++];
    }
    return normalized;
}

std::uint64_t InterfaceOf(const DeviceImageKeys::Key& key) {
    return static_cast<std::uint64_t>(key[Abi::InterfaceWord]) | (static_cast<std::uint64_t>(key[Abi::InterfaceWord + 1u]) << 32u);
}

bool KeyMatchesUse(const DeviceImageKeys::Key& key, const BindlessUse& use) {
    if (InterfaceOf(key) != use.interfaceId) return false;
    if (use.samplerClass == Heap::TableSamplerClass) return key[Abi::SamplerClassWord] == Heap::TableImageKeyClass;
    return key[Abi::SamplerClassWord] == use.samplerClass && std::equal(use.sampler.begin(), use.sampler.end(), key.begin() + Abi::SamplerWord);
}

std::vector<BindlessUse> KeyUses(const BindlessTableRegistration& registration) {
    std::vector<BindlessUse> uses;
    std::set<BindlessUse> seen;
    for (auto use : registration.uses) {
        if (use.samplerClass == Heap::TableSamplerClass) use.sampler = {};
        if (seen.insert(use).second) uses.push_back(use);
    }
    return uses;
}

bool OverlapsSorted(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::uint64_t begin, std::uint64_t end) {
    const auto after = std::partition_point(ranges.begin(), ranges.end(), [&](const auto& range) { return range.first < end; });
    return after != ranges.begin() && begin < std::prev(after)->second;
}

}

BindlessRefusalKind ClassifyBindlessRefusal(std::string_view reason) {
    const auto has = [&](std::string_view text) { return reason.find(text) != std::string_view::npos; };
    if (has("storage image read or written through the bindless heap")) return BindlessRefusalKind::Storage;
    if (has("multisampled image read through the bindless heap")) return BindlessRefusalKind::Multisample;
    if (has("comparison sampling of a color texture")) return BindlessRefusalKind::ColorCompare;
    if (has("is not mapped")) return BindlessRefusalKind::Unmapped;
    if (has("matches no runtime mode")) return BindlessRefusalKind::NoMode;
    if (has("which no compiled program registered")) return BindlessRefusalKind::Interface;
    if (has("reads border color table entry")) return BindlessRefusalKind::BorderTable;
    if (has("sampler") || has("ANISO_OVERRIDE")) return BindlessRefusalKind::Sampler;
    return BindlessRefusalKind::Other;
}

std::size_t TextureService::KeyHash::operator()(const DeviceImageKeys::Key& key) const noexcept {
    return Abi::Hash(key);
}

std::uint64_t BindlessOldPathNanoseconds() {
    return oldPathNanoseconds.load(std::memory_order_relaxed);
}

void AddBindlessOldPathNanoseconds(std::uint64_t nanoseconds) {
    oldPathNanoseconds.fetch_add(nanoseconds, std::memory_order_relaxed);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> BindlessReadableRanges(const ShaderRecompiler::RecompileResult& program) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    if (!program.bindlessHeap) return ranges;
    for (const auto& [base, bytes] : program.imageTableRanges) {
        if (base != 0u && bytes != 0u) ranges.emplace_back(base, bytes);
    }
    for (const auto& table : program.bindlessTables) {
        if (table.records != 0u) ranges.emplace_back(table.base, static_cast<std::uint64_t>(table.records - 1u) * table.stride + table.dwords * 4u);
    }
    return ranges;
}

void PrimeBindlessTables(const Context& context, std::span<const BindlessTableRegistration> tables) {
    if (context.textureService == nullptr) return;
    for (const auto& registration : tables) static_cast<void>(context.textureService->Register(registration));
}

void ServeBindlessTables(const Context& context, Recorder& recorder, std::span<const BindlessTableRegistration> tables) {
    if (context.textureService == nullptr) return;
    std::vector<std::uint64_t> served;
    served.reserve(tables.size());
    for (const auto& registration : tables) served.push_back(context.textureService->Register(registration));
    context.textureService->Serve(served, recorder);
    GuestMirror::RunBeforeRecordForTests();
}

bool BindlessStatsRequested() {
    static const bool requested = [] {
        const auto enabled = [](const char* value) {
            return value != nullptr && value[0] != '\0' && std::string_view(value) != "0";
        };
        return enabled(std::getenv("APS5_BINDLESS_STATS")) || enabled(std::getenv("APS5_PROFILE_DRAW"));
    }();
    return requested;
}

TextureService::Options TextureService::OptionsFromEnvironment(std::uint64_t defaultBudgetBytes) {
    Options options;
    const char* lazy = std::getenv("APS5_BINDLESS_LAZY");
    options.lazy = lazy != nullptr && std::string_view(lazy) == "1";
    options.commitChunk = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(EnvironmentNumber("APS5_BINDLESS_COMMIT_CHUNK", options.commitChunk), 1u, std::numeric_limits<std::uint32_t>::max()));
    const auto budgetMib = EnvironmentNumber("APS5_BINDLESS_BUDGET_MIB", defaultBudgetBytes >> 20u);
    options.budgetBytes = budgetMib > (std::numeric_limits<std::uint64_t>::max() >> 20u) ? std::numeric_limits<std::uint64_t>::max() : (budgetMib << 20u);
    options.idleSubmits = EnvironmentNumber("APS5_BINDLESS_IDLE_SUBMITS", options.idleSubmits);
    options.lateBinding = LateBindingRequested();
    options.lateLines = BindlessStatsRequested();
    options.keepPresents = std::max<std::uint64_t>(1u, EnvironmentNumber("APS5_BINDLESS_KEEP_PRESENTS", options.keepPresents));
    return options;
}

std::uint64_t TextureService::ReprovedTotal() {
    return reprovedTotal.load(std::memory_order_relaxed);
}

TextureService::TextureService(BindlessTable& table, std::shared_ptr<BindlessResolver> resolver, std::shared_ptr<BindlessMemory> memory, Options options) : table(table), resolver(std::move(resolver)), memory(std::move(memory)), options(options) {
    Require(this->resolver != nullptr && this->memory != nullptr, "the texture service needs a resolver and a guest memory view");
    mappingSerial = this->memory->MappingSerial();
    refusalMappingSerial = mappingSerial;
    budgetBytes = this->options.budgetBytes;
    fallbackBytes = this->options.budgetBytes;
    if (this->options.lateBinding) {
        notices = std::make_unique<PushSubscription>();
        lateLineAt = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    }
    if (!options.worker) return;
    try {
        worker = std::thread([this] { workerLoop(); });
    } catch (...) {
        ReleaseNotices();
        throw;
    }
}

TextureService::~TextureService() {
    ReleaseNotices();
    StopAndJoinWorker();
}

void TextureService::StopAndJoinWorker() {
    StopWorker();
    if (worker.joinable()) worker.join();
}

void TextureService::StopWorker() {
    {
        std::lock_guard lock(mutex);
        stopping = true;
    }
    changed.notify_all();
}

bool TextureService::WorkerRunning() const {
    std::lock_guard lock(mutex);
    return worker.joinable() && !stopping;
}

std::uint64_t TextureService::Register(const BindlessTableRegistration& registration) {
    Require(registration.records != 0 && registration.dwords != 0u && registration.dwords <= Abi::DescriptorWords && registration.stride >= registration.dwords * 4u && registration.stride % 4u == 0u && !registration.uses.empty(), "a bindless table registration needs records, 1-8 T# dwords, a stride of at least those dwords in whole dwords and at least one use");
    std::lock_guard lock(mutex);
    if (const auto found = ids.find(registration); found != ids.end()) return found->second;
    const auto id = nextId++;
    auto keyUses = KeyUses(registration);
    auto& tracked = tables[id];
    tracked.id = id;
    tracked.registration = registration;
    tracked.keyUses = std::move(keyUses);
    tracked.span = static_cast<std::uint64_t>(registration.records - 1u) * registration.stride + registration.dwords * 4u;
    tracked.firstPage = registration.base & ~(PageBytes - 1u);
    tracked.registeredAt = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    tracked.evictionEpoch = evictionEpoch;
    ids.emplace(registration, id);
    ++victimEpoch;
    ++totals.registered;
    if (options.lazy) {
        tracked.state = TableState::Done;
        tracked.primedSerial = std::max<std::uint64_t>(seenSerial, 1u);
        return id;
    }
    queue.push_back(id);
    changed.notify_all();
    return id;
}

std::vector<BindlessTableRegistration> TextureService::Registrations() const {
    std::lock_guard lock(mutex);
    std::vector<BindlessTableRegistration> result;
    result.reserve(tables.size());
    for (const auto& [id, tracked] : tables) result.push_back(tracked.registration);
    return result;
}

bool TextureService::Primed(std::uint64_t id) const {
    std::lock_guard lock(mutex);
    const auto found = tables.find(id);
    return found != tables.end() && found->second.state == TableState::Done;
}

bool TextureService::WaitPrimed(std::uint64_t id, std::uint32_t milliseconds) {
    Lock lock(mutex);
    return changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] {
        const auto found = tables.find(id);
        return found == tables.end() || found->second.state == TableState::Done;
    });
}

std::vector<DeviceImageKeys::Key> TextureService::recordKeys(const Tracked& tracked, std::uint32_t record) const {
    if (tracked.words.size() < (static_cast<std::size_t>(record) + 1u) * Abi::DescriptorWords) return {};
    const auto words = std::span<const std::uint32_t>(tracked.words).subspan(static_cast<std::size_t>(record) * Abi::DescriptorWords, Abi::DescriptorWords);
    if (std::ranges::all_of(words, [](std::uint32_t word) { return word == 0xffffffffu; })) return {};
    std::vector<DeviceImageKeys::Key> keys;
    keys.reserve(tracked.keyUses.size());
    const auto descriptor = std::span<const std::uint32_t, Abi::DescriptorWords>(words.data(), Abi::DescriptorWords);
    for (const auto& use : tracked.keyUses) keys.push_back(Heap::MakeImageKey(descriptor, use, ShaderRecompiler::GcnGuestShaders()));
    return keys;
}

BindlessPrepared TextureService::prepare(const DeviceImageKeys::Key& key) {
    const auto serial = memory->MappingSerial();
    const auto samplerClass = key[Abi::SamplerClassWord];
    if (samplerClass != Heap::TableSamplerKeyClass && Abi::NullDescriptor(key[0], key[1])) {
        BindlessPrepared null;
        null.key = key;
        null.settled = DeviceImageValue{0u, 0u, 0u, samplerClass == Heap::TableImageKeyClass ? Heap::SamplerVariant::NoSampler : 0u};
        null.mappingSerial = serial;
        return null;
    }
    try {
        auto prepared = resolver->Prepare(key);
        prepared.key = key;
        prepared.mappingSerial = serial;
        return prepared;
    } catch (const BindlessKeyRefusal& error) {
        BindlessPrepared refused;
        refused.key = key;
        refused.refusal = error.what();
        refused.permanent = true;
        return refused;
    } catch (const std::runtime_error& error) {
        BindlessPrepared refused;
        refused.key = key;
        refused.refusal = error.what();
        refused.mappingSerial = serial;
        return refused;
    }
}

TextureService::TableReadJob TextureService::beginRead(Tracked& tracked) {
    TableReadJob job{tracked.id, tracked.readTicket + 1u, tracked.span, tracked.firstPage, tracked.registration, tracked.onDemand};
    tracked.readTicket = job.ticket;
    tracked.state = TableState::Reading;
    return job;
}

bool TextureService::failRead(const TableReadJob& job) {
    const auto found = tables.find(job.id);
    if (found == tables.end() || found->second.state != TableState::Reading || found->second.readTicket != job.ticket) return false;
    found->second.state = TableState::Queued;
    changed.notify_all();
    return true;
}

bool TextureService::readTable(TableReadJob& job) {
    const auto started = std::chrono::steady_clock::now();
    const auto mapping = memory->MappingSerial();
    Tracked shape;
    shape.registration = std::move(job.registration);
    shape.keyUses = KeyUses(shape.registration);
    const auto& registration = shape.registration;
    const auto pages = static_cast<std::size_t>((registration.base + job.span - job.firstPage + PageBytes - 1u) / PageBytes);
    std::vector<std::uint32_t> words(static_cast<std::size_t>(registration.records) * Abi::DescriptorWords, 0u);
    const auto generation = memory->Collect(registration.base, static_cast<std::size_t>(job.span));
    bool mapped = registration.dwords == Abi::DescriptorWords && registration.stride == Abi::DescriptorWords * 4u && memory->Read(registration.base, words);
    if (!mapped) {
        std::fill(words.begin(), words.end(), 0u);
        for (std::uint32_t record = 0; record < registration.records; ++record) {
            const auto slot = std::span<std::uint32_t>(words).subspan(static_cast<std::size_t>(record) * Abi::DescriptorWords, registration.dwords);
            if (memory->Read(registration.base + static_cast<std::uint64_t>(record) * registration.stride, slot)) mapped = true;
            else std::fill(slot.begin(), slot.end(), 0u);
        }
    }
    shape.words = std::move(words);
    std::vector<DeviceImageKeys::Key> wanted;
    if (!job.onDemand) {
        std::set<DeviceImageKeys::Key> seen;
        for (std::uint32_t record = 0; record < registration.records; ++record) {
            for (const auto& key : recordKeys(shape, record)) {
                if (seen.insert(key).second) wanted.push_back(key);
            }
        }
    }
    {
        std::lock_guard lock(mutex);
        std::erase_if(wanted, [&](const DeviceImageKeys::Key& key) { return entries.contains(key); });
    }
    std::vector<BindlessPrepared> prepared;
    prepared.reserve(wanted.size());
    for (const auto& key : wanted) prepared.push_back(prepare(key));
    std::lock_guard lock(mutex);
    const auto found = tables.find(job.id);
    if (found == tables.end() || found->second.state != TableState::Reading || found->second.readTicket != job.ticket) return false;
    auto& tracked = found->second;
    tracked.words = std::move(shape.words);
    ++victimEpoch;
    ++idleEpoch;
    tracked.samplerEpoch = ~std::uint64_t{0};
    tracked.variantEpoch = ~std::uint64_t{0};
    tracked.surfaceEpoch = ~std::uint64_t{0};
    tracked.pageGenerations.assign(pages, generation);
    tracked.oldest = generation;
    tracked.readMapping = mapping;
    tracked.pending = std::move(prepared);
    tracked.unmapped = !mapped;
    tracked.perUseEpoch = ~std::uint64_t{0};
    if (tracked.state != TableState::Prepared) ++preparedTables;
    tracked.state = TableState::Prepared;
    tracked.primerNanoseconds += Elapsed(started);
    totals.primedRecords += registration.records;
    totals.primedKeys += tracked.pending.size();
    changed.notify_all();
    return true;
}

void TextureService::workerLoop() {
    std::uint64_t lastAttempted = 0;
    while (true) {
        Lock lock(mutex);
        changed.wait_for(lock, std::chrono::milliseconds(4), [&] { return stopping || !queue.empty(); });
        if (stopping) return;
        if (!queue.empty()) {
            const auto id = queue.front();
            queue.pop_front();
            for (std::uint32_t attempt = 0; attempt < 2u; ++attempt) {
                auto found = tables.find(id);
                if (found == tables.end() || found->second.state != TableState::Queued) break;
                std::optional<TableReadJob> job;
                try {
                    job.emplace(beginRead(found->second));
                    lock.unlock();
                    const bool published = readTable(*job);
                    lock.lock();
                    if (published) ++totals.workerPrepared;
                    break;
                } catch (const std::exception&) {
                    if (!lock.owns_lock()) lock.lock();
                    if (job.has_value() && failRead(*job) && attempt == 1u) queue.push_back(id);
                    if (changed.wait_for(lock, std::chrono::milliseconds(4), [&] { return stopping; })) return;
                }
            }
            continue;
        }
        try {
            stageMisses(lock);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[bindless] texture service miss preparation: %s\n", error.what());
            continue;
        }
        const bool work = !missBatches.empty() || !missedSamplers.empty() || preparedTables != 0;
        lock.unlock();
        if (!work) continue;
        auto& gpu = GuestMemory::GpuMutex();
        if (!gpu.try_lock()) continue;
        try {
            lock.lock();
            const bool stopped = stopping;
            lock.unlock();
            if (stopped) {
                gpu.unlock();
                return;
            }
            if (auto* recorder = Recorder::Active(); recorder != nullptr) {
                lock.lock();
                retireNow(*recorder);
                const auto prepared = [](const auto& item) { return item.second.state == TableState::Prepared; };
                const auto split = tables.upper_bound(lastAttempted);
                auto candidate = std::find_if(split, tables.end(), prepared);
                if (candidate == tables.end()) {
                    candidate = std::find_if(tables.begin(), split, prepared);
                    if (candidate == split) candidate = tables.end();
                }
                if (candidate != tables.end()) {
                    lastAttempted = candidate->first;
                    auto& tracked = candidate->second;
                    const auto before = tracked.pending.size() + totals.postponedKeys;
                    commitTable(tracked, *recorder, lock, options.commitChunk);
                    totals.workerCommitted += before - tracked.pending.size() - totals.postponedKeys;
                } else {
                    commitMisses(*recorder, lock, true);
                }
                lock.unlock();
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[bindless] texture service worker: %s\n", error.what());
        }
        gpu.unlock();
    }
}

BindlessResolution TextureService::settle(const BindlessPrepared& prepared) {
    if (!prepared.refusal.empty()) {
        BindlessResolution refused;
        refused.value.fault = 1u;
        return refused;
    }
    if (prepared.settled.has_value()) {
        BindlessResolution settled;
        settled.value = *prepared.settled;
        return settled;
    }
    auto resolution = resolver->Commit(prepared);
    resolution.armingHeld = prepared.armingHeld;
    return resolution;
}

std::uint32_t TextureService::refuse(const DeviceImageKeys::Key& key, const std::string& reason, bool permanent) {
    const auto kind = static_cast<std::size_t>(ClassifyBindlessRefusal(reason));
    ++totals.refusals[kind];
    if (permanent) {
        permanentRefusals.insert(key);
    } else {
        permanentRefusals.erase(key);
    }
    auto normalized = NormalizedReason(reason);
    const bool told = refusalReasons.size() < MaxRefusalReasons || refusalReasons.contains(normalized);
    const auto [known, first] = refusalReasons.try_emplace(told ? std::move(normalized) : std::string(RefusalKindNames[kind]), 0u);
    if (first && BindlessStatsRequested()) std::fprintf(stderr, "[bindless] refusal reason (first of its kind, %s, %s): %s\n", RefusalKindNames[kind], permanent ? "kept" : "retried on mapping changes", reason.c_str());
    if (const auto found = rejectionIndex.find(key); found != rejectionIndex.end()) {
        rejections[found->second] = RejectionDetail(key, reason);
        return found->second + 1u;
    }
    ++totals.refused;
    if (rejectionIndex.size() < MaxRejectionDetails) {
        rejections.push_back(RejectionDetail(key, reason));
        const auto fault = static_cast<std::uint32_t>(rejections.size());
        rejectionIndex.emplace(key, fault - 1u);
        return fault;
    }
    if (known->second == 0u) {
        rejections.push_back(told ? "(one of several descriptors refused for this reason, whose text is from the first of them): rejected by the driver: " + reason : "(one of several descriptors refused after the limit of separately kept reasons): rejected by the driver, reason class " + known->first);
        known->second = static_cast<std::uint32_t>(rejections.size());
    }
    return known->second;
}

std::uint64_t TextureService::idleSerial(const Recorder& recorder) const {
    const auto open = recorder.OpenSerial();
    return serveSerial != 0u ? std::min(serveSerial, open) : open;
}

void TextureService::reclaimSlots(DescriptorHeap::Array array, Recorder& recorder, Lock& lock) {
    auto& heap = table.Heap();
    heap.Collect(recorder.CompletedThrough());
    if (!heap.HasFreeSlot(array)) {
        static_cast<void>(evictSlots(array, recorder, lock));
    } else if (array == DescriptorHeap::Array::Samplers && samplerSlots.size() >= heap.SamplerShare()) {
        static_cast<void>(evictIdle(recorder, 0u, idleSerial(recorder), 0u, false, array, true));
    }
}

bool TextureService::evictSlots(DescriptorHeap::Array array, Recorder& recorder, Lock& lock) {
    auto& heap = table.Heap();
    if (!evictIdle(recorder, 0u, idleSerial(recorder), 0u, false, array) && heap.PendingReleases() == 0u) return false;
    lock.unlock();
    try {
        static_cast<void>(recorder.Commands());
        recorder.Sync();
        if (array == DescriptorHeap::Array::Samplers) Recorder::ReleaseFinishedKeeps();
    } catch (...) {
        lock.lock();
        throw;
    }
    lock.lock();
    heap.Collect(recorder.CompletedThrough());
    return true;
}

std::uint32_t TextureService::acquireImage(VkImageView view, VkImageLayout layout, Recorder& recorder, Lock& lock) {
    if (view == VK_NULL_HANDLE) return 0u;
    if (!imageSlots.contains(view)) reclaimSlots(DescriptorHeap::Array::SampledImages, recorder, lock);
    auto& ref = imageSlots[view];
    if (ref.references++ == 0u) {
        try {
            ref.slot = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, view, layout);
        } catch (...) {
            imageSlots.erase(view);
            throw;
        }
    }
    return ref.slot;
}

std::uint32_t TextureService::acquireSampler(VkSampler sampler, Recorder& recorder, Lock& lock) {
    if (sampler == VK_NULL_HANDLE) return 0u;
    if (!samplerSlots.contains(sampler)) reclaimSlots(DescriptorHeap::Array::Samplers, recorder, lock);
    auto& ref = samplerSlots[sampler];
    if (ref.references++ == 0u) {
        try {
            ref.slot = table.Heap().AllocateSampler(sampler);
        } catch (...) {
            samplerSlots.erase(sampler);
            throw;
        }
    }
    return ref.slot;
}

bool TextureService::freshImageSlot(VkImageView view) const {
    const auto found = imageSlots.find(view);
    return found != imageSlots.end() && found->second.references == 1u;
}

bool TextureService::freshSamplerSlot(VkSampler sampler) const {
    const auto found = samplerSlots.find(sampler);
    return found != samplerSlots.end() && found->second.references == 1u;
}

void TextureService::discard(const BindlessResolution& resolution, Recorder& recorder) {
    if (resolution.owner != nullptr) recorder.Keep(resolution.owner);
    if (resolution.samplerOwner != nullptr) recorder.Keep(resolution.samplerOwner);
}

void TextureService::releaseResolution(const BindlessResolution& resolution, Recorder& recorder, bool imageFresh, bool samplerFresh) {
    const auto serial = recorder.OpenSerial();
    const auto free = [&](DescriptorHeap::Array array, std::uint32_t slot, bool fresh) {
        if (fresh) table.Heap().Rollback(array, slot);
        else table.Heap().Release(array, slot, serial);
    };
    if (resolution.view != VK_NULL_HANDLE) {
        auto found = imageSlots.find(resolution.view);
        Require(found != imageSlots.end() && found->second.references != 0u, "a bindless entry released an image slot it did not hold");
        if (--found->second.references == 0u) {
            free(DescriptorHeap::Array::SampledImages, found->second.slot, imageFresh);
            imageSlots.erase(found);
        }
    }
    if (resolution.sampler != VK_NULL_HANDLE) {
        auto found = samplerSlots.find(resolution.sampler);
        Require(found != samplerSlots.end() && found->second.references != 0u, "a bindless entry released a sampler slot it did not hold");
        if (--found->second.references == 0u) {
            free(DescriptorHeap::Array::Samplers, found->second.slot, samplerFresh);
            samplerSlots.erase(found);
        }
    }
    if (resolution.owner != nullptr) {
        auto found = owners.find(resolution.owner.get());
        if (found != owners.end() && --found->second.references == 0u) {
            pinnedBytes -= std::min(pinnedBytes, found->second.bytes);
            owners.erase(found);
            if (resolution.externalImage) --externalImages;
            if (const auto image = storageImages.find(resolution.storageImage); image != storageImages.end() && --image->second == 0u) storageImages.erase(image);
        }
        recorder.Keep(resolution.owner);
    }
    if (resolution.samplerOwner != nullptr) recorder.Keep(resolution.samplerOwner);
}

void TextureService::pinOwner(const BindlessResolution& resolution, decltype(owners)& stagedOwners, decltype(storageImages)& stagedStorage) {
    if (resolution.owner == nullptr) return;
    auto& owner = owners.insert(stagedOwners.extract(resolution.owner.get())).position->second;
    if (owner.references++ != 0u) return;
    owner.bytes = resolution.bytes;
    pinnedBytes += resolution.bytes;
    if (resolution.storageImage != VK_NULL_HANDLE) ++storageImages.insert(stagedStorage.extract(resolution.storageImage)).position->second;
    if (resolution.externalImage) ++externalImages;
}

namespace {

class BindlessKeyTableFull : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

std::optional<std::uint32_t> SamplerVariantOf(const DeviceImageKeys::Key& key, const DeviceImageValue& value) {
    if (key[Abi::SamplerClassWord] != Heap::TableImageKeyClass || value.fault != 0u || (value.samplerSlot & Heap::SamplerVariant::NoSampler) != 0u) return std::nullopt;
    return value.samplerSlot;
}

}

void TextureService::insertValue(const DeviceImageKeys::Key& key, const DeviceImageValue& value, Recorder& recorder) {
    if (table.Insert(key, value) != DeviceImageKeys::Insertion::Full) return;
    ++totals.fullEvictions;
    const auto stamp = [&] { return std::array<std::uint64_t, 4>{victimEpoch, surfaceEpoch, evictionEpoch, recorder.OpenSerial()}; };
    const auto atLoadLimit = [](const BindlessTable::Counts& counts) { return (counts.entries + 1u) * 2u > counts.buckets; };
    if (noVictim != stamp()) {
        const auto wanted = std::max<std::size_t>(1u, entries.size() / 4u);
        while (evictIdle(recorder, wanted, idleSerial(recorder), 0u, false)) {
            if (table.Insert(key, value) != DeviceImageKeys::Insertion::Full) return;
        }
        const bool completing = phase == InstallPhase::Samplers;
        for (auto unserved = completing ? keysToInstall() : wanted; !serving.empty() && evictUnserved(recorder, unserved); unserved *= completing ? 2u : 1u) {
            ++totals.servingEvictions;
            if (table.Insert(key, value) != DeviceImageKeys::Insertion::Full) return;
        }
        for (auto samplers = atLoadLimit(table.Totals()) ? keysToInstall() : 1u; evictSamplers(recorder, samplers); samplers *= 2u) {
            if (table.Insert(key, value) != DeviceImageKeys::Insertion::Full) return;
        }
        noVictim = stamp();
    }
    const auto counts = table.Totals();
    const auto size = std::to_string(counts.entries) + " entries in " + std::to_string(counts.buckets) + " buckets";
    const auto failed = atLoadLimit(counts) ? "the bindless key table is full (" + size + ", the load limit is half the buckets) and cannot grow"
                                                                    : "the bindless key table has no bucket for a key (" + size + ", under the load limit): the " + std::to_string(Abi::ProbeSteps) + " buckets from its home bucket hold keys that cannot move out of their own probe windows, and the table cannot grow";
    throw BindlessKeyTableFull("AGC graphics: " + failed + ", and " + (serving.empty() ? std::string("every entry is used by the batch being recorded") : std::string("every other entry is read by the tables being served or was missed by a shader")));
}

std::size_t TextureService::keysToInstall() const {
    const auto absent = std::ranges::count_if(installing, [&](const BindlessPrepared& item) { return !entries.contains(item.key); });
    return std::max<std::size_t>(1u, static_cast<std::size_t>(absent));
}

void TextureService::enterPhase(InstallPhase next) {
    phase = next;
    ++victimEpoch;
}

bool TextureService::addVariant(SamplerVariants& variants, const DeviceImageKeys::Key& key) const {
    const auto found = entries.find(key);
    if (found == entries.end()) {
        variants.imagesResident = false;
        return false;
    }
    if (const auto variant = SamplerVariantOf(key, found->second.value); variant.has_value()) variants.values.insert({InterfaceOf(key), *variant});
    return true;
}

TextureService::SamplerVariants TextureService::scanVariants(const Tracked& tracked) const {
    SamplerVariants variants;
    for (std::uint32_t record = 0; record < tracked.registration.records; ++record) {
        for (const auto& key : recordKeys(tracked, record)) addVariant(variants, key);
    }
    return variants;
}

std::set<DeviceImageKeys::Key> TextureService::samplerKeys(const Tracked& tracked, const SamplerVariants& variants) {
    std::set<DeviceImageKeys::Key> keys;
    for (const auto& use : tracked.registration.uses) {
        if (use.samplerClass != Heap::TableSamplerClass) continue;
        for (auto variant = variants.values.lower_bound({use.interfaceId, 0u}); variant != variants.values.end() && variant->first == use.interfaceId; ++variant) keys.insert(Heap::MakeSamplerKey(variant->second, use.sampler));
    }
    return keys;
}

void TextureService::completeSamplers(Tracked& tracked, Recorder& recorder, Lock& lock, bool afterMisses) {
    const auto targetEpoch = samplerEpoch;
    if (tracked.onDemand || tracked.samplerEpoch == targetEpoch) return;
    if (tracked.variantEpoch != targetEpoch || !tracked.variants.imagesResident) {
        tracked.variants = scanVariants(tracked);
        tracked.variantEpoch = targetEpoch;
    }
    auto wanted = samplerKeys(tracked, tracked.variants);
    std::erase_if(wanted, [&](const DeviceImageKeys::Key& key) { return entries.contains(key); });
    bool whole = tracked.variants.imagesResident;
    if (!wanted.empty()) {
        std::vector<BindlessPrepared> prepared;
        prepared.reserve(wanted.size());
        lock.unlock();
        for (const auto& key : wanted) prepared.push_back(prepare(key));
        lock.lock();
        const bool required = !afterMisses && !serving.empty();
        enterPhase(InstallPhase::Samplers);
        try {
            commitPrepared(prepared, recorder, lock, false, required ? &tracked : nullptr);
        } catch (const BindlessKeyTableFull&) {
            whole = false;
        } catch (const DescriptorHeapExhausted&) {
            whole = false;
            if (required) {
                enterPhase(InstallPhase::Tables);
                throw;
            }
        } catch (...) {
            enterPhase(InstallPhase::Tables);
            throw;
        }
        enterPhase(InstallPhase::Tables);
    }
    if (whole) tracked.samplerEpoch = targetEpoch;
}

void TextureService::place(const DeviceImageKeys::Key& key, BindlessResolution resolution, Recorder& recorder, Lock& lock, std::uint64_t lastUsed) {
    auto entry = entries.extract(entries.try_emplace(key).first);
    decltype(owners) stagedOwners;
    if (resolution.owner != nullptr) stagedOwners.try_emplace(resolution.owner.get());
    decltype(storageImages) stagedStorage;
    if (resolution.storageImage != VK_NULL_HANDLE) stagedStorage.try_emplace(resolution.storageImage);
    decltype(perUseKeys) stagedPerUse;
    if (resolution.perUse) stagedPerUse.insert(key);
    auto value = resolution.value;
    value.slot = acquireImage(resolution.view, resolution.layout, recorder, lock);
    const bool imageFresh = freshImageSlot(resolution.view);
    try {
        if (resolution.sampler != VK_NULL_HANDLE) value.samplerSlot = acquireSampler(resolution.sampler, recorder, lock);
    } catch (...) {
        auto partial = resolution;
        partial.sampler = VK_NULL_HANDLE;
        partial.owner.reset();
        releaseResolution(partial, recorder, imageFresh);
        throw;
    }
    const bool samplerFresh = freshSamplerSlot(resolution.sampler);
    try {
        insertValue(key, value, recorder);
    } catch (...) {
        auto partial = resolution;
        partial.owner.reset();
        releaseResolution(partial, recorder, imageFresh, samplerFresh);
        throw;
    }
    pinOwner(resolution, stagedOwners, stagedStorage);
    const auto placed = entries.insert(std::move(entry)).position;
    const auto binding = classify(resolution);
    placed->second = Entry{value, std::move(resolution), lastUsed, frame, binding, false};
    retiring.erase(key);
    index(placed->first, placed->second);
    countBinding(placed->second, true);
    noteDeferredArm(placed->first, placed->second);
    if (binding != Binding::Old) unscannedKeys.push_back(placed->first);
    ++(binding == Binding::Old ? surfaceEpoch : victimEpoch);
    if (!stagedPerUse.empty() && binding == Binding::Old && perUseKeys.insert(stagedPerUse.extract(stagedPerUse.begin())).inserted) ++perUseEpoch;
}

BindlessResolution TextureService::take(const DeviceImageKeys::Key& key) {
    auto found = entries.find(key);
    Require(found != entries.end(), "the texture service dropped an entry it does not hold");
    unindex(found->first, found->second);
    countBinding(found->second, false);
    const bool old = found->second.binding == Binding::Old;
    auto resolution = std::move(found->second.resolution);
    entries.erase(found);
    permanentRefusals.erase(key);
    missedKeys.erase(key);
    deferredArms.erase(key);
    ++(old ? surfaceEpoch : victimEpoch);
    if (perUseKeys.erase(key) != 0u) ++perUseEpoch;
    return resolution;
}

void TextureService::install(const DeviceImageKeys::Key& key, BindlessResolution resolution, Recorder& recorder, Lock& lock) {
    if (entries.contains(key)) {
        discard(resolution, recorder);
        return;
    }
    place(key, std::move(resolution), recorder, lock, recorder.OpenSerial());
    ++totals.created;
}

void TextureService::replace(const DeviceImageKeys::Key& key, Recorder& recorder, Lock& lock, const BindlessPrepared* early, bool producerPending, bool retrySampler) {
    lock.unlock();
    const auto started = std::chrono::steady_clock::now();
    BindlessPrepared prepared;
    bool reused = false;
    if (early != nullptr) {
        prepared = *early;
        reused = resolver->RefreshGeneration(prepared);
    }
    if (!reused) prepared = prepare(key);
    const auto prepareNanoseconds = Elapsed(started);
    BindlessResolution fresh;
    std::string refusal = producerPending ? "a pending render producer has not published the sampled image" : prepared.refusal;
    const bool permanent = prepared.permanent;
    if (refusal.empty() && !prepared.settled.has_value()) {
        prepared.armingHeld = armFor(prepared);
    }
    if (refusal.empty()) {
        try {
            fresh = settle(prepared);
        } catch (const VulkanCallError& error) {
            if (error.AllocationFailed()) {
                lock.lock();
                if (retrySampler && dynamic_cast<const SamplerCreationError*>(&error) != nullptr && evictSlots(DescriptorHeap::Array::Samplers, recorder, lock)) {
                    replace(key, recorder, lock, early, producerPending, false);
                    return;
                }
                throw;
            }
            refusal = error.what();
        } catch (const std::runtime_error& error) {
            refusal = error.what();
            fresh = {};
        }
    }
    const auto commitNanoseconds = Elapsed(started) - prepareNanoseconds;
    lock.lock();
    totals.replacePrepareNanoseconds += prepareNanoseconds;
    totals.replaceCommitNanoseconds += commitNanoseconds;
    if (reused) ++totals.earlyUsed;
    if (!permanent && prepared.mappingSerial != memory->MappingSerial()) mappingSerial = prepared.mappingSerial;
    auto found = entries.find(key);
    if (found == entries.end()) {
        discard(fresh, recorder);
        return;
    }
    if (refusal.empty() && fresh.view == found->second.resolution.view && fresh.sampler == found->second.resolution.sampler && fresh.owner == found->second.resolution.owner && fresh.value == found->second.resolution.value) {
        auto& kept = found->second.resolution;
        kept.generation = fresh.generation;
        kept.perUse = fresh.perUse;
        kept.converted = fresh.converted;
        kept.dcc = fresh.dcc;
        kept.follows = fresh.follows;
        kept.keyAddress = fresh.keyAddress;
        kept.keyBytes = fresh.keyBytes;
        kept.keyGeneration = fresh.keyGeneration;
        kept.lookupSerial = fresh.lookupSerial;
        unindex(found->first, found->second);
        kept.inputAddress = fresh.inputAddress;
        kept.inputBytes = fresh.inputBytes;
        kept.inputGeneration = fresh.inputGeneration;
        kept.armingHeld = fresh.armingHeld;
        index(found->first, found->second);
        rebind(found->first, found->second);
        noteDeferredArm(found->first, found->second);
        const bool refreshed = kept.perUse && found->second.binding == Binding::Old;
        if (!refreshed && perUseKeys.erase(key) != 0u) ++perUseEpoch;
        else if (refreshed && perUseKeys.insert(key).second) ++perUseEpoch;
        return;
    }
    decltype(owners) stagedOwners;
    if (fresh.owner != nullptr) stagedOwners.try_emplace(fresh.owner.get());
    decltype(storageImages) stagedStorage;
    if (fresh.storageImage != VK_NULL_HANDLE) stagedStorage.try_emplace(fresh.storageImage);
    decltype(perUseKeys) stagedPerUse;
    if (fresh.perUse) stagedPerUse.insert(key);
    if (found->second.resolution.owner != nullptr)
        Require(recorder.KeepWithOutstanding(found->second.resolution.owner), "could not retain an outstanding bindless image");
    if (found->second.resolution.samplerOwner != nullptr)
        Require(recorder.KeepWithOutstanding(found->second.resolution.samplerOwner), "could not retain an outstanding bindless sampler");
    const auto lastUsed = found->second.lastUsed;
    found->second.lastUsed = recorder.OpenSerial();
    bool retryProducer = !refusal.empty() && producerPending;
    if (!refusal.empty() && !permanent && !retryProducer) {
        const auto& previous = found->second.resolution;
        if (previous.bytes != 0u) {
            const auto serial = resolver->ProducerSerial();
            BindlessProducerQuery query{&previous, previous.address, previous.address + previous.bytes};
            resolver->ScanProducers(std::span(&query, 1));
            retryProducer = query.pending || resolver->ProducerSerial() != serial;
        }
    }
    if (!refusal.empty()) {
        fresh = {};
        fresh.value.fault = refuse(key, refusal, permanent && !retryProducer);
        if (retryProducer) {
            fresh.address = found->second.resolution.address;
            fresh.bytes = found->second.resolution.bytes;
            fresh.state = prepared.state != nullptr ? prepared.state : found->second.resolution.state;
        }
    }
    auto value = fresh.value;
    const auto restoreUse = [&] {
        if (const auto kept = entries.find(key); kept != entries.end()) kept->second.lastUsed = lastUsed;
        ++victimEpoch;
        ++idleEpoch;
    };
    try {
        value.slot = acquireImage(fresh.view, fresh.layout, recorder, lock);
        found->second.lastUsed = recorder.OpenSerial();
    } catch (const DescriptorHeapExhausted&) {
        restoreUse();
        discard(fresh, recorder);
        deferReplacement(key, recorder);
        return;
    } catch (...) {
        restoreUse();
        discard(fresh, recorder);
        throw;
    }
    const bool imageFresh = freshImageSlot(fresh.view);
    const auto releasePartial = [&] {
        restoreUse();
        auto partial = fresh;
        partial.sampler = VK_NULL_HANDLE;
        partial.owner.reset();
        releaseResolution(partial, recorder, imageFresh);
    };
    try {
        if (fresh.sampler != VK_NULL_HANDLE) value.samplerSlot = acquireSampler(fresh.sampler, recorder, lock);
        found->second.lastUsed = recorder.OpenSerial();
    } catch (const DescriptorHeapExhausted&) {
        releasePartial();
        deferReplacement(key, recorder);
        return;
    } catch (...) {
        releasePartial();
        throw;
    }
    const bool samplerFresh = freshSamplerSlot(fresh.sampler);
    try {
        insertValue(key, value, recorder);
    } catch (...) {
        restoreUse();
        auto partial = fresh;
        partial.owner.reset();
        releaseResolution(partial, recorder, imageFresh, samplerFresh);
        throw;
    }
    found = entries.find(key);
    Require(found != entries.end(), "the texture service lost the entry being replaced");
    const bool hadSurface = found->second.HasSurface();
    pinOwner(fresh, stagedOwners, stagedStorage);
    if (refusal.empty()) permanentRefusals.erase(key);
    if (SamplerVariantOf(key, value) != SamplerVariantOf(key, found->second.value)) ++samplerEpoch;
    ++idleEpoch;
    const auto binding = classify(fresh);
    const bool sameBinding = (found->second.binding == Binding::Old) == (binding == Binding::Old);
    unindex(found->first, found->second);
    countBinding(found->second, false);
    auto old = std::move(found->second.resolution);
    found->second = Entry{value, std::move(fresh), lastUsed, found->second.createdFrame, binding, false, retryProducer};
    const bool wasRetiring = retiring.erase(key) != 0u;
    index(found->first, found->second);
    countBinding(found->second, true);
    noteDeferredArm(found->first, found->second);
    if (binding != Binding::Old) unscannedKeys.push_back(key);
    const auto& current = found->second;
    const bool sameSurface = sameBinding && hadSurface && current.HasSurface() && current.resolution.address == old.address && current.resolution.bytes == old.bytes;
    if (wasRetiring || !sameSurface) ++surfaceEpoch;
    if (!stagedPerUse.empty() && binding == Binding::Old) {
        if (perUseKeys.insert(stagedPerUse.extract(stagedPerUse.begin())).inserted) ++perUseEpoch;
    } else if (perUseKeys.erase(key) != 0u) {
        ++perUseEpoch;
    }
    releaseResolution(old, recorder);
}

bool TextureService::serveLargestOnDemand(const char* reason) {
    Tracked* largest = nullptr;
    std::size_t largestKeys = 0;
    for (const auto id : serving) {
        auto& tracked = tables.at(id);
        if (tracked.onDemand) continue;
        std::vector<DeviceImageKeys::Key> named;
        SamplerVariants variants;
        for (std::uint32_t record = 0; record < tracked.registration.records; ++record) {
            const auto keys = recordKeys(tracked, record);
            named.insert(named.end(), keys.begin(), keys.end());
            for (const auto& key : keys) addVariant(variants, key);
        }
        std::sort(named.begin(), named.end());
        const auto count = static_cast<std::size_t>(std::unique(named.begin(), named.end()) - named.begin()) + samplerKeys(tracked, variants).size();
        if (count <= largestKeys) continue;
        largest = &tracked;
        largestKeys = count;
    }
    if (largest == nullptr) return false;
    largest->onDemand = true;
    ++victimEpoch;
    ++totals.onDemandTables;
    std::fprintf(stderr, "[bindless] %s: the largest table of this serve (%u records with %zu uses, %zu keys) is no longer primed, its keys are installed when a shader misses them\n", reason, largest->registration.records, largest->registration.uses.size(), largestKeys);
    return true;
}

void TextureService::commitPrepared(std::vector<BindlessPrepared>& prepared, Recorder& recorder, Lock& lock, bool missed, const Tracked* primed) {
    std::size_t index = 0;
    std::size_t deferred = 0;
    std::optional<std::size_t> samplerRetry;
    std::list<std::vector<BindlessPrepared>> retried;
    const auto keepRetried = [&] {
        if (!retried.empty() && !retried.front().empty()) missBatches.splice(missBatches.end(), retried);
    };
    try {
        for (; index < prepared.size() && (primed == nullptr || !primed->onDemand); ++index) {
            auto& item = prepared[index];
            if (entries.contains(item.key)) {
                if (missed) missPendingKeys.erase(item.key);
                continue;
            }
            const auto keep = [&] {
                if (deferred != index) prepared[deferred] = std::move(item);
                ++deferred;
            };
            const auto samplerClass = item.key[Abi::SamplerClassWord];
            if (backgroundMisses && (samplerClass == Heap::TableSamplerKeyClass || samplerClass == Heap::DirectSamplerClass) && samplersBlocked == idleStamp(idleSerial(recorder))) {
                keep();
                continue;
            }
            lock.unlock();
            const auto serial = memory->MappingSerial();
            if (!item.permanent && item.mappingSerial != serial) {
                item = prepare(item.key);
            }
            BindlessResolution resolution;
            std::string refusal = item.refusal;
            bool again = false;
            bool samplersFull = false;
            if (refusal.empty() && !item.settled.has_value()) {
                item.armingHeld = armFor(item);
            }
            if (refusal.empty()) {
                try {
                    resolution = settle(item);
                } catch (const VulkanCallError& error) {
                    if (error.AllocationFailed()) again = true;
                    else refusal = error.what();
                    samplersFull = again && dynamic_cast<const SamplerCreationError*>(&error) != nullptr;
                } catch (const std::runtime_error& error) {
                    refusal = error.what();
                    resolution = {};
                }
            }
            lock.lock();
            if (samplersFull && samplerRetry != index && evictSlots(DescriptorHeap::Array::Samplers, recorder, lock)) {
                samplerRetry = index--;
                continue;
            }
            if (samplersFull) samplersBlocked = idleStamp(idleSerial(recorder));
            const auto idleFrom = idleSerial(recorder);
            if (again && !samplersFull && refusal.empty() && options.deviceRoomSource && fallbackBytes != 0u && pinnedBytes > fallbackBytes && (idleFrom != dropScanIdle || frame != dropScanFrame || pinnedBytes > dropScanBytes)) {
                const auto held = pinnedBytes;
                const auto before = totals.evicted;
                if (idleFrom > options.idleSubmits) evictIdle(recorder, 0u, idleFrom - options.idleSubmits, fallbackBytes, RuntimeSwitches::Set(RuntimeSwitch::BindlessKeepRecent), std::nullopt, false, fallbackBytes);
                dropScanIdle = idleFrom;
                dropScanFrame = frame;
                dropScanBytes = pinnedBytes;
                ++failedAllocationEvictions;
                if (failedAllocationEvictions <= 5u || (failedAllocationEvictions & (failedAllocationEvictions - 1u)) == 0u) {
                    const auto room = options.deviceRoomSource ? options.deviceRoomSource() : DeviceRoom{};
                    char free[64] = "no memory budget report";
                    if (room.budget != 0u) std::snprintf(free, sizeof(free), "%llu MiB of device memory free", static_cast<unsigned long long>(room.free >> 20u));
                    std::fprintf(stderr, "[bindless] a texture allocation failed with %s: the table dropped %llu idle entries (%.1f of %.1f MiB of textures held) before the texture is tried again (%llu times)\n", free, static_cast<unsigned long long>(totals.evicted - before), static_cast<double>(held - std::min(held, pinnedBytes)) / static_cast<double>(1u << 20u), static_cast<double>(held) / static_cast<double>(1u << 20u), static_cast<unsigned long long>(failedAllocationEvictions));
                }
            }
            bool retryProducer = false;
            if (!refusal.empty()) {
                resolution = {};
                const bool permanent = item.permanent && refusal == item.refusal;
                const auto refusalSerial = item.refusal.empty() ? serial : item.mappingSerial;
                again = !permanent && refusalSerial != memory->MappingSerial();
                if (!again) {
                    if (!permanent && item.address != 0u && item.bytes != 0u) {
                        resolution.state = item.state;
                        BindlessProducerQuery query{&resolution, item.address, item.address + item.bytes};
                        const auto scanned = resolver->ProducerSerial();
                        resolver->ScanProducers(std::span(&query, 1));
                        retryProducer = query.pending || resolver->ProducerSerial() != scanned;
                        if (retryProducer) {
                            resolution.address = item.address;
                            resolution.bytes = item.bytes;
                        } else {
                            resolution.state.reset();
                        }
                    }
                    resolution.value.fault = refuse(item.key, refusal, permanent);
                }
            }
            if (again) {
                ++totals.deferredKeys;
                if (missed) keep();
                else if (!missPendingKeys.contains(item.key)) {
                    if (retried.empty()) retried.emplace_back();
                    const auto indexed = missPendingKeys.insert(item.key).first;
                    try {
                        retried.back().push_back(std::move(item));
                    } catch (...) {
                        missPendingKeys.erase(indexed);
                        throw;
                    }
                }
                continue;
            }
            if (!item.permanent && item.mappingSerial != memory->MappingSerial()) mappingSerial = item.mappingSerial;
            if (missed) missedKeys.insert(item.key);
            bool unplaced = true;
            while (unplaced && (primed == nullptr || !primed->onDemand)) {
                unplaced = false;
                try {
                    installing = std::span<const BindlessPrepared>(prepared).subspan(index);
                    install(item.key, resolution, recorder, lock);
                    if (missed) missPendingKeys.erase(item.key);
                    if (retryProducer) {
                        auto& queued = entries.at(item.key);
                        queued.retryProducer = true;
                        queued.producerPending = true;
                    }
                } catch (const BindlessKeyTableFull& error) {
                    if (missed) keep();
                    else if (primed != nullptr && serveLargestOnDemand(error.what())) unplaced = true;
                    else throw;
                } catch (const DescriptorHeapExhausted&) {
                    if (!missed) throw;
                    keep();
                }
            }
        }
    } catch (...) {
        if (!lock.owns_lock()) lock.lock();
        installing = {};
        prepared.erase(prepared.begin() + static_cast<std::ptrdiff_t>(deferred), prepared.begin() + static_cast<std::ptrdiff_t>(index));
        keepRetried();
        throw;
    }
    installing = {};
    prepared.erase(prepared.begin() + static_cast<std::ptrdiff_t>(deferred), prepared.begin() + static_cast<std::ptrdiff_t>(index));
    keepRetried();
}

void TextureService::commitTable(Tracked& tracked, Recorder& recorder, Lock& lock, std::size_t limit) {
    const auto started = std::chrono::steady_clock::now();
    while (!tracked.pending.empty() && limit != 0) {
        const auto count = std::min(limit, tracked.pending.size());
        std::vector<BindlessPrepared> batch(std::make_move_iterator(tracked.pending.end() - static_cast<std::ptrdiff_t>(count)), std::make_move_iterator(tracked.pending.end()));
        tracked.pending.resize(tracked.pending.size() - count);
        limit -= count;
        const auto restore = [&] { tracked.pending.insert(tracked.pending.end(), std::make_move_iterator(batch.begin()), std::make_move_iterator(batch.end())); };
        bool postponed = false;
        try {
            commitPrepared(batch, recorder, lock, false, &tracked);
            postponed = tracked.onDemand;
        } catch (const BindlessKeyTableFull&) {
            postponed = true;
        } catch (...) {
            restore();
            tracked.primerNanoseconds += Elapsed(started);
            throw;
        }
        if (postponed) {
            restore();
            totals.postponedKeys += tracked.pending.size();
            tracked.pending.clear();
            tracked.evictionEpoch = ~std::uint64_t{0};
        }
    }
    tracked.primerNanoseconds += Elapsed(started);
    if (!tracked.pending.empty() || tracked.state != TableState::Prepared) return;
    completeSamplers(tracked, recorder, lock, false);
    --preparedTables;
    tracked.primedSerial = recorder.OpenSerial();
    tracked.state = TableState::Done;
    ++totals.primed;
    totals.primerNanoseconds += tracked.primerNanoseconds;
    changed.notify_all();
}

void TextureService::prepareServedTable(Tracked& tracked, Lock& lock) {
    if (tracked.state == TableState::Prepared) {
        const auto address = tracked.registration.base;
        const auto bytes = static_cast<std::size_t>(tracked.span);
        lock.unlock();
        try {
            memory->Collect(address, bytes);
            const bool unchanged = memory->Unchanged(address, bytes, tracked.oldest);
            lock.lock();
            if (!unchanged || tracked.readMapping != memory->MappingSerial()) {
                tracked.pending.clear();
                tracked.state = TableState::Queued;
                --preparedTables;
            }
        } catch (...) {
            if (!lock.owns_lock()) lock.lock();
            throw;
        }
    }
    if (tracked.state == TableState::Queued || tracked.state == TableState::Reading) {
        auto job = beginRead(tracked);
        std::erase(queue, tracked.id);
        lock.unlock();
        try {
            static_cast<void>(readTable(job));
        } catch (...) {
            lock.lock();
            if (failRead(job) && options.worker) {
                queue.push_back(job.id);
                changed.notify_all();
            }
            throw;
        }
        lock.lock();
    }
}

void TextureService::redecode(Tracked& tracked, Lock& lock) {
    const auto& registration = tracked.registration;
    if (tracked.unmapped || tracked.pageGenerations.empty()) return;
    lock.unlock();
    memory->Collect(registration.base, static_cast<std::size_t>(tracked.span));
    const bool unchanged = memory->Unchanged(registration.base, static_cast<std::size_t>(tracked.span), tracked.oldest);
    if (unchanged) {
        lock.lock();
        return;
    }
    const auto end = registration.base + tracked.span;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> rewritten;
    std::vector<std::uint64_t> generations = tracked.pageGenerations;
    std::vector<bool> changedPages(generations.size(), false);
    std::uint64_t pagesChanged = 0;
    std::uint64_t recordsRead = 0;
    for (std::size_t page = 0; page < generations.size(); ++page) {
        const auto first = std::max(registration.base, tracked.firstPage + page * PageBytes);
        const auto last = std::min(end, tracked.firstPage + (page + 1u) * PageBytes);
        if (first >= last || memory->Unchanged(first, static_cast<std::size_t>(last - first), generations[page])) continue;
        ++pagesChanged;
        generations[page] = memory->Collect(first, static_cast<std::size_t>(last - first));
        changedPages[page] = true;
    }
    const auto recordBytes = registration.dwords * 4u;
    std::uint32_t nextRecord = 0;
    for (std::size_t page = 0; page < generations.size(); ++page) {
        if (!changedPages[page]) continue;
        const auto first = std::max(registration.base, tracked.firstPage + page * PageBytes);
        const auto last = std::min(end, tracked.firstPage + (page + 1u) * PageBytes);
        const auto firstRecord = static_cast<std::uint32_t>(first - registration.base < recordBytes ? 0u : (first - registration.base - recordBytes) / registration.stride + 1u);
        for (auto record = std::max(nextRecord, firstRecord); record < registration.records; ++record) {
            const auto address = registration.base + static_cast<std::uint64_t>(record) * registration.stride;
            if (address >= last) break;
            nextRecord = record + 1u;
            if (address + recordBytes <= first) continue;
            std::vector<std::uint32_t> words(Abi::DescriptorWords, 0u);
            ++recordsRead;
            if (!memory->Read(address, std::span<std::uint32_t>(words).first(registration.dwords))) std::fill(words.begin(), words.end(), 0u);
            if (std::equal(words.begin(), words.end(), tracked.words.begin() + static_cast<std::ptrdiff_t>(record) * Abi::DescriptorWords)) continue;
            rewritten.emplace_back(record, std::move(words));
        }
    }
    lock.lock();
    tracked.pageGenerations = std::move(generations);
    tracked.oldest = *std::min_element(tracked.pageGenerations.begin(), tracked.pageGenerations.end());
    totals.pagesChanged += pagesChanged;
    totals.recordsRead += recordsRead;
    if (!rewritten.empty()) {
        tracked.perUseEpoch = ~std::uint64_t{0};
        tracked.surfaceEpoch = ~std::uint64_t{0};
        tracked.evictionEpoch = ~std::uint64_t{0};
        ++victimEpoch;
        ++idleEpoch;
    }
    for (const auto& [record, words] : rewritten) {
        std::copy(words.begin(), words.end(), tracked.words.begin() + static_cast<std::ptrdiff_t>(record) * Abi::DescriptorWords);
        ++totals.recordsChanged;
    }
}

void TextureService::reverify(Tracked& tracked, Recorder& recorder, Lock& lock) {
    const auto targetEpoch = evictionEpoch;
    tracked.samplerEpoch = ~std::uint64_t{0};
    if (tracked.onDemand) {
        tracked.evictionEpoch = targetEpoch;
        return;
    }
    const auto variantEpoch = samplerEpoch;
    SamplerVariants variants;
    bool leftToRetry = false;
    std::set<DeviceImageKeys::Key> wanted;
    for (std::uint32_t record = 0; record < tracked.registration.records; ++record) {
        for (const auto& key : recordKeys(tracked, record)) {
            if (addVariant(variants, key)) continue;
            if (missPendingKeys.contains(key)) leftToRetry = true;
            else wanted.insert(key);
        }
    }
    if (!wanted.empty()) {
        std::vector<BindlessPrepared> prepared;
        lock.unlock();
        for (const auto& key : wanted) prepared.push_back(prepare(key));
        lock.lock();
        commitPrepared(prepared, recorder, lock, false, &tracked);
        variants.imagesResident = !leftToRetry;
        for (const auto& key : wanted) addVariant(variants, key);
    }
    tracked.variants = std::move(variants);
    tracked.variantEpoch = variantEpoch;
    tracked.evictionEpoch = targetEpoch;
}

void TextureService::scanProducers(std::span<const DeviceImageKeys::Key> keys) {
    std::vector<BindlessProducerQuery> queries;
    std::vector<Entry*> selected;
    for (const auto& key : keys) {
        const auto found = entries.find(key);
        if (found == entries.end()) continue;
        auto& entry = found->second;
        const auto& resolution = entry.resolution;
        if (resolution.bytes == 0u) continue;
        queries.push_back({&resolution, resolution.address, resolution.address + resolution.bytes});
        selected.push_back(&entry);
    }
    if (queries.empty()) return;
    resolver->ScanProducers(queries);
    for (std::size_t index = 0; index < selected.size(); ++index) {
        selected[index]->producerPending = queries[index].pending;
        selected[index]->producerRefresh = queries[index].refresh;
    }
}

bool TextureService::pendingNow(const DeviceImageKeys::Key& key, bool pending) {
    if (!pending) return false;
    const std::array<DeviceImageKeys::Key, 1> rescanned{key};
    scanProducers(rescanned);
    const auto found = entries.find(key);
    return found != entries.end() && found->second.producerPending;
}

void TextureService::revalidateServed(Tracked& tracked, Recorder& recorder, Lock& lock) {
    if (tracked.surfaceEpoch != surfaceEpoch) {
        tracked.surfaceKeys.clear();
        tracked.surfaces.clear();
        std::set<DeviceImageKeys::Key> seen;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
        const auto addSurface = [&](const DeviceImageKeys::Key& key) {
            const auto found = entries.find(key);
            if (found == entries.end() || !found->second.HasSurface() || found->second.binding != Binding::Old) return;
            if (!seen.insert(key).second) return;
            tracked.surfaceKeys.push_back(key);
            ranges.emplace_back(found->second.resolution.address, found->second.resolution.address + found->second.resolution.bytes);
        };
        for (std::uint32_t record = 0; record < tracked.registration.records; ++record) {
            for (const auto& key : recordKeys(tracked, record)) addSurface(key);
        }
        for (const auto& key : missedKeys) {
            if (std::ranges::any_of(tracked.registration.uses, [&](const BindlessUse& use) { return KeyMatchesUse(key, use); })) addSurface(key);
        }
        std::sort(ranges.begin(), ranges.end());
        for (const auto& range : ranges) {
            if (!tracked.surfaces.empty() && range.first <= tracked.surfaces.back().second) tracked.surfaces.back().second = std::max(tracked.surfaces.back().second, range.second);
            else tracked.surfaces.push_back(range);
        }
        tracked.surfaceEpoch = surfaceEpoch;
        ++totals.surfaceRebuilds;
    }
    if (tracked.surfaceKeys.empty()) return;
    const auto surfaces = tracked.surfaces;
    const auto keys = tracked.surfaceKeys;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> uncollected;
    lock.unlock();
    for (const auto& [begin, end] : surfaces) {
        if (memory->Collect(begin, static_cast<std::size_t>(end - begin)) == 0u) uncollected.emplace_back(begin, end);
    }
    lock.lock();
    if (!uncollected.empty()) {
        std::set<std::pair<std::uint64_t, std::uint64_t>> exact;
        for (const auto& key : keys) {
            const auto found = entries.find(key);
            if (found == entries.end()) continue;
            const auto& resolution = found->second.resolution;
            const auto begin = resolution.address;
            const auto end = begin + resolution.bytes;
            if (begin == end) continue;
            if (std::ranges::any_of(uncollected, [&](const auto& range) { return begin < range.second && range.first < end; }))
                exact.emplace(begin, end);
        }
        uncollected.clear();
        lock.unlock();
        for (const auto& [begin, end] : exact) {
            if (memory->Collect(begin, static_cast<std::size_t>(end - begin)) == 0u) uncollected.emplace_back(begin, end);
        }
        lock.lock();
    }
    scanProducers(keys);
    std::vector<std::pair<DeviceImageKeys::Key, bool>> stale;
    for (const auto& key : keys) {
        const auto found = entries.find(key);
        if (found == entries.end() || found->second.binding != Binding::Old) continue;
        const auto& entry = found->second;
        const auto& resolution = entry.resolution;
        if (entry.retryProducer) {
            if (!entry.producerPending) stale.emplace_back(key, false);
            continue;
        }
        if (resolution.owner == nullptr || resolution.bytes == 0u) continue;
        ++totals.servedChecked;
        ++totals.oldChecked;
        const auto range = std::pair{resolution.address, resolution.address + resolution.bytes};
        const bool collected = !std::ranges::binary_search(uncollected, range);
        if (!entry.producerPending && !entry.producerRefresh && collected && memory->Unchanged(resolution.address, static_cast<std::size_t>(resolution.bytes), resolution.generation) && resolver->Current(resolution)) continue;
        stale.emplace_back(key, entry.producerPending);
    }
    for (const auto& [key, pending] : stale) {
        if (!entries.contains(key)) continue;
        ++totals.servedStale;
        replace(key, recorder, lock, nullptr, pendingNow(key, pending));
    }
}

std::vector<DeviceImageKeys::Key> TextureService::unresolved(std::span<const DeviceImageMiss> misses) {
    std::vector<DeviceImageKeys::Key> fresh;
    std::set<DeviceImageKeys::Key> seen;
    fresh.reserve(misses.size());
    for (const auto& miss : misses) {
        auto key = miss.key;
        if (key[Abi::SamplerClassWord] == Heap::TableImageKeyClass) {
            std::array<std::uint32_t, Abi::SamplerWords> sampler{};
            std::copy_n(key.begin() + Abi::SamplerWord, Abi::SamplerWords, sampler.begin());
            std::fill_n(key.begin() + Abi::SamplerWord, Abi::SamplerWords, 0u);
            missedSamplers.emplace(key, sampler);
        }
        if (!entries.contains(key) && !missPendingKeys.contains(key) && seen.insert(key).second) fresh.push_back(key);
    }
    return fresh;
}

void TextureService::stageMisses(Lock& lock) {
    changed.wait(lock, [&] { return !takingMisses; });
    takingMisses = true;
    try {
        if (unpreparedMisses.empty()) {
            lock.unlock();
            auto misses = table.TakeMisses();
            lock.lock();
            unpreparedMisses = std::move(misses);
        }
        const auto fresh = unresolved(unpreparedMisses);
        decltype(missPendingKeys) keys(fresh.begin(), fresh.end());
        lock.unlock();
        std::vector<BindlessPrepared> prepared;
        prepared.reserve(fresh.size());
        for (const auto& key : fresh) prepared.push_back(prepare(key));
        lock.lock();
        if (!prepared.empty()) missBatches.emplace_back(std::move(prepared));
        missPendingKeys.merge(keys);
        totals.misses += unpreparedMisses.size();
        unpreparedMisses.clear();
    } catch (...) {
        if (!lock.owns_lock()) lock.lock();
        takingMisses = false;
        changed.notify_all();
        throw;
    }
    takingMisses = false;
    changed.notify_all();
}

void TextureService::resolveMisses(Recorder& recorder, Lock& lock) {
    stageMisses(lock);
    commitMisses(recorder, lock, false);
}

void TextureService::commitMisses(Recorder& recorder, Lock& lock, bool background) {
    const bool serve = serveSerial != 0u;
    if (!serve) serveSerial = recorder.OpenSerial();
    enterPhase(InstallPhase::Misses);
    backgroundMisses = background;
    const auto finish = [&] {
        backgroundMisses = false;
        if (!serve) serveSerial = 0u;
        enterPhase(InstallPhase::Tables);
    };
    std::size_t kept = 0;
    const auto commit = [&](std::list<std::vector<BindlessPrepared>>::iterator batch) {
        const auto before = batch->size();
        const auto account = [&] {
            const auto done = before - batch->size();
            totals.missesResolved += done;
            if (background) totals.workerCommitted += done;
        };
        try {
            commitPrepared(*batch, recorder, lock, true);
        } catch (...) {
            account();
            throw;
        }
        account();
        if (batch->empty()) missBatches.erase(batch);
        else ++kept;
    };
    try {
        do {
            while (missBatches.size() > kept) commit(std::next(missBatches.begin(), static_cast<std::ptrdiff_t>(kept)));
        } while (stageMissedSamplers(lock) || missBatches.size() > kept);
    } catch (...) {
        if (!lock.owns_lock()) lock.lock();
        finish();
        throw;
    }
    finish();
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> TextureService::collectPerUse(const std::set<DeviceImageKeys::Key>& keys, Lock& lock) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    for (const auto& key : keys) {
        const auto found = entries.find(key);
        if (found == entries.end() || found->second.resolution.keyGeneration == 0u) continue;
        const auto& resolution = found->second.resolution;
        ranges.emplace_back(resolution.address, resolution.address + resolution.bytes);
        ranges.emplace_back(resolution.keyAddress, resolution.keyAddress + resolution.keyBytes);
    }
    if (ranges.empty()) return ranges;
    std::sort(ranges.begin(), ranges.end());
    const auto merge = [&] {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
        for (const auto& range : ranges) {
            if (!merged.empty() && range.first <= merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
            else merged.push_back(range);
        }
        return merged;
    };
    const auto collected = [&](const auto& range) { return memory->Collect(range.first, static_cast<std::size_t>(range.second - range.first)) != 0u; };
    auto untracked = merge();
    lock.unlock();
    std::erase_if(untracked, collected);
    if (!untracked.empty()) {
        ranges.erase(std::unique(ranges.begin(), ranges.end()), ranges.end());
        std::erase_if(ranges, [&](const auto& range) { return !OverlapsSorted(untracked, range.first, range.second) || collected(range); });
        untracked = merge();
    }
    lock.lock();
    return untracked;
}

bool TextureService::keepsPerUse(const BindlessResolution& resolution, std::span<const std::pair<std::uint64_t, std::uint64_t>> untracked) {
    if (resolution.keyGeneration == 0u || resolver->LookupSerial() != resolution.lookupSerial) return false;
    const auto unwritten = [&](std::uint64_t address, std::uint64_t bytes, std::uint64_t generation) {
        if (OverlapsSorted(untracked, address, address + bytes)) return false;
        return !memory->WritePending(address, static_cast<std::size_t>(bytes)) && memory->Unchanged(address, static_cast<std::size_t>(bytes), generation);
    };
    return unwritten(resolution.address, resolution.bytes, resolution.generation) && unwritten(resolution.keyAddress, resolution.keyBytes, resolution.keyGeneration) && resolver->Reuse(resolution);
}

bool TextureService::stageMissedSamplers(Lock& lock) {
    if (missedSamplers.empty()) return false;
    std::set<DeviceImageKeys::Key> wanted;
    decltype(missedSamplers) staged;
    std::erase_if(missedSamplers, [&](const auto& missed) {
        const auto found = entries.find(missed.first);
        if (found == entries.end()) return !takingMisses && !missPendingKeys.contains(missed.first);
        if (found->second.value.fault != 0u || (found->second.value.samplerSlot & Heap::SamplerVariant::NoSampler) != 0u) return true;
        const auto key = Heap::MakeSamplerKey(found->second.value.samplerSlot, missed.second);
        if (entries.contains(key) || missPendingKeys.contains(key)) return true;
        wanted.insert(key);
        staged.insert(missed);
        return false;
    });
    if (wanted.empty()) return false;
    std::vector<BindlessPrepared> prepared;
    prepared.reserve(wanted.size());
    lock.unlock();
    for (const auto& key : wanted) prepared.push_back(prepare(key));
    lock.lock();
    const auto known = [&](const DeviceImageKeys::Key& key) { return entries.contains(key) || missPendingKeys.contains(key); };
    std::erase_if(prepared, [&](const BindlessPrepared& item) { return known(item.key); });
    std::erase_if(wanted, known);
    if (!prepared.empty()) missBatches.emplace_back(std::move(prepared));
    const bool added = !wanted.empty();
    missPendingKeys.merge(wanted);
    for (const auto& missed : staged) missedSamplers.erase(missed);
    return added;
}

void TextureService::refreshPerUse(std::span<const std::uint64_t> served, Recorder& recorder, Lock& lock) {
    if (perUseKeys.empty()) return;
    std::set<DeviceImageKeys::Key> keys;
    if (served.empty()) {
        keys = perUseKeys;
    } else {
        for (const auto id : served) {
            auto found = tables.find(id);
            if (found == tables.end()) continue;
            auto& tracked = found->second;
            if (options.lazy || tracked.words.empty()) {
                for (const auto& key : perUseKeys) {
                    if (std::any_of(tracked.registration.uses.begin(), tracked.registration.uses.end(), [&](const BindlessUse& use) { return KeyMatchesUse(key, use); })) keys.insert(key);
                }
                continue;
            }
            if (tracked.perUseEpoch != perUseEpoch) {
                tracked.perUse.clear();
                std::set<DeviceImageKeys::Key> selected;
                for (std::uint32_t record = 0; record < tracked.registration.records; ++record) {
                    for (const auto& key : recordKeys(tracked, record)) {
                        if (perUseKeys.contains(key) && selected.insert(key).second) tracked.perUse.push_back(key);
                    }
                }
                tracked.perUseEpoch = perUseEpoch;
            }
            keys.insert(tracked.perUse.begin(), tracked.perUse.end());
        }
    }
    const bool keep = !RuntimeSwitches::Set(RuntimeSwitch::NoBindlessDccKeep);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> untracked;
    if (keep) untracked = collectPerUse(keys, lock);
    for (const auto& key : keys) {
        const auto found = entries.find(key);
        if (found == entries.end() || !found->second.resolution.perUse) continue;
        if (keep && !found->second.producerPending && keepsPerUse(found->second.resolution, untracked)) {
            ++totals.dccKept;
            continue;
        }
        ++totals.refreshed;
        if (found->second.resolution.dcc) ++totals.dccRefreshed;
        replace(key, recorder, lock);
    }
}

std::uint64_t TextureService::currentBudget() {
    if (options.budgetSource) {
        if (const auto live = options.budgetSource(); live != 0) fallbackBytes = live;
    }
    budgetBytes = fallbackBytes;
    if (!options.deviceRoomSource) return budgetBytes;
    const auto room = options.deviceRoomSource();
    if (room.budget == 0u) return budgetBytes;
    const auto low = std::min(std::max(LowFreeFloor, room.budget / 10u), room.budget / 4u);
    const auto high = std::min(std::max(HighFreeFloor, low + low / 2u), room.budget / 2u);
    if (roomShort != (room.free < (roomShort ? high : low))) {
        roomShort = !roomShort;
        if (roomShort) ++roomShortStarts;
        if (roomShortStarts <= 5u || (roomShortStarts & (roomShortStarts - 1u)) == 0u) {
            if (roomShort)
                std::fprintf(stderr, "[bindless] free device memory %llu MiB of a %llu MiB budget is below %llu MiB: the table keeps at most %.1f MiB of textures until more than %llu MiB is free (%.1f MiB held, %llu times)\n", static_cast<unsigned long long>(room.free >> 20u), static_cast<unsigned long long>(room.budget >> 20u), static_cast<unsigned long long>(low >> 20u), static_cast<double>(fallbackBytes) / static_cast<double>(1u << 20u), static_cast<unsigned long long>(high >> 20u), static_cast<double>(pinnedBytes) / static_cast<double>(1u << 20u), static_cast<unsigned long long>(roomShortStarts));
            else
                std::fprintf(stderr, "[bindless] free device memory %llu MiB is above %llu MiB: the table keeps idle entries past %.1f MiB of textures again (%.1f MiB held)\n", static_cast<unsigned long long>(room.free >> 20u), static_cast<unsigned long long>(high >> 20u), static_cast<double>(fallbackBytes) / static_cast<double>(1u << 20u), static_cast<double>(pinnedBytes) / static_cast<double>(1u << 20u));
        }
    }
    if (!roomShort) budgetBytes = std::max(fallbackBytes, pinnedBytes + room.free - std::min(room.free, low));
    return budgetBytes;
}

bool TextureService::evictIdle(Recorder& recorder, std::size_t wanted, std::uint64_t idleBefore, std::uint64_t targetBytes, bool keepRecent, std::optional<DescriptorHeap::Array> slots, bool plainlyIdle, std::uint64_t floorBytes) {
    const bool samplers = slots == DescriptorHeap::Array::Samplers;
    if (samplers) {
        if (noIdleSampler[plainlyIdle] == idleStamp(idleBefore)) return false;
        ++totals.idleSamplerScans;
    }
    std::set<DeviceImageKeys::Key> protectedKeys;
    std::set<BindlessUse> servedUses;
    std::set<std::uint32_t> servedVariants;
    std::set<BindlessUse> lazyUses;
    for (const auto& [id, tracked] : tables) {
        if (tracked.lastUsed < idleBefore) continue;
        if (!missedKeys.empty()) servedUses.insert(tracked.keyUses.begin(), tracked.keyUses.end());
        if (targetBytes != 0u && (options.lazy || tracked.words.empty())) lazyUses.insert(tracked.keyUses.begin(), tracked.keyUses.end());
        SamplerVariants variants;
        for (std::uint32_t record = 0; record < tracked.registration.records; ++record) {
            for (const auto& key : recordKeys(tracked, record)) {
                protectedKeys.insert(key);
                addVariant(variants, key);
            }
        }
        for (const auto& key : samplerKeys(tracked, variants)) {
            servedVariants.insert(key[Heap::SamplerVariantWord]);
            protectedKeys.insert(key);
        }
    }
    enum class Reach : std::uint8_t { None, MissedKey, SharedSampler, MissedSampler };
    struct Idle {
        Reach reach;
        std::uint64_t used;
        DeviceImageKeys::Key key;
        auto operator<=>(const Idle& other) const = default;
    };
    std::vector<Idle> idle;
    for (const auto& [key, entry] : entries) {
        if (entry.lastUsed >= idleBefore || protectedKeys.contains(key) || retiring.contains(key)) continue;
        if (std::ranges::any_of(lazyUses, [&](const BindlessUse& use) { return KeyMatchesUse(key, use); })) continue;
        if (keepRecent && frame - entry.createdFrame < options.keepPresents) {
            ++totals.keptRecent;
            continue;
        }
        const bool missed = missedKeys.contains(key);
        auto reach = Reach::None;
        if (key[Abi::SamplerClassWord] == Heap::TableSamplerKeyClass) {
            if (missed) reach = Reach::MissedSampler;
            else if (servedVariants.contains(key[Heap::SamplerVariantWord])) reach = Reach::SharedSampler;
        } else if (missed && std::ranges::any_of(servedUses, [&](const BindlessUse& use) { return KeyMatchesUse(key, use); })) {
            reach = Reach::MissedKey;
        }
        idle.push_back({reach, entry.lastUsed, key});
    }
    std::sort(idle.begin(), idle.end());
    if (slots.has_value()) {
        const bool images = *slots == DescriptorHeap::Array::SampledImages;
        const auto handleOf = [&](const BindlessResolution& resolution) { return images ? reinterpret_cast<std::uint64_t>(resolution.view) : reinterpret_cast<std::uint64_t>(resolution.sampler); };
        const auto wantedSlots = std::max<std::size_t>(1u, (images ? imageSlots.size() : samplerSlots.size()) / 4u);
        std::map<std::uint64_t, std::uint32_t> dropping;
        std::set<std::uint64_t> freed;
        for (const auto& item : idle) {
            if (freed.size() >= wantedSlots || (item.reach != Reach::None && (plainlyIdle || !freed.empty()))) break;
            const auto& resolution = entries.at(item.key).resolution;
            const auto handle = handleOf(resolution);
            if (handle == 0u) continue;
            const auto references = images ? imageSlots.at(resolution.view).references : samplerSlots.at(resolution.sampler).references;
            if (++dropping[handle] == references) freed.insert(handle);
        }
        if (freed.empty()) {
            if (samplers) noIdleSampler[plainlyIdle] = idleStamp(idleBefore);
            return false;
        }
        std::set<DeviceImageKeys::Key> staged;
        for (const auto& item : idle) {
            if (freed.contains(handleOf(entries.at(item.key).resolution))) staged.insert(item.key);
        }
        commitEviction(staged, recorder);
        return true;
    }
    std::set<const void*> releasable;
    if (targetBytes != 0u) {
        wanted = 0;
        std::uint64_t projected = pinnedBytes;
        std::map<const void*, std::uint32_t> dropping;
        for (const auto& [reach, used, key] : idle) {
            if (projected <= targetBytes || (floorBytes != 0u && reach != Reach::None && !releasable.empty())) break;
            const auto* owner = entries.at(key).resolution.owner.get();
            const auto found = owners.find(owner);
            if (found == owners.end() || found->second.bytes == 0u || ++dropping[owner] != found->second.references) continue;
            if (projected - std::min(projected, found->second.bytes) < floorBytes) continue;
            projected -= std::min(projected, found->second.bytes);
            releasable.insert(owner);
            wanted += found->second.references;
        }
    }
    std::set<DeviceImageKeys::Key> staged;
    for (const auto& [reach, used, key] : idle) {
        if (staged.size() >= wanted || reach >= Reach::SharedSampler) break;
        if (targetBytes != 0u && !releasable.contains(entries.at(key).resolution.owner.get())) continue;
        staged.insert(key);
    }
    if (staged.empty()) return false;
    commitEviction(staged, recorder);
    return true;
}

void TextureService::deferReplacement(const DeviceImageKeys::Key& key, Recorder& recorder) {
    ++totals.deferredKeys;
    retiring.insert(key);
    retireNow(recorder);
}

bool TextureService::evictUnserved(Recorder& recorder, std::size_t wanted) {
    const auto idleBefore = idleSerial(recorder);
    std::set<DeviceImageKeys::Key> kept;
    std::set<DeviceImageKeys::Key> demanded;
    std::set<DeviceImageKeys::Key> named;
    std::set<std::uint32_t> servedVariants;
    for (const auto& [id, tracked] : tables) {
        const bool served = std::find(serving.begin(), serving.end(), id) != serving.end();
        auto& into = !served ? named : tracked.onDemand ? demanded : kept;
        SamplerVariants variants;
        for (std::uint32_t record = 0; record < tracked.registration.records; ++record) {
            for (const auto& key : recordKeys(tracked, record)) {
                if (addVariant(variants, key)) into.insert(key);
            }
        }
        for (const auto& key : samplerKeys(tracked, variants)) {
            if (served) servedVariants.insert(key[Heap::SamplerVariantWord]);
            if (entries.contains(key)) into.insert(key);
        }
    }
    std::vector<std::tuple<std::uint32_t, std::uint64_t, DeviceImageKeys::Key>> order;
    for (const auto& [key, entry] : entries) {
        if (kept.contains(key) || retiring.contains(key)) continue;
        if (key[Abi::SamplerClassWord] == Heap::TableSamplerKeyClass && servedVariants.contains(key[Heap::SamplerVariantWord])) continue;
        const bool missed = missedKeys.contains(key);
        if (missed) {
            const bool recent = entry.lastUsed >= idleBefore;
            if (phase != InstallPhase::Samplers && (demanded.contains(key) ? recent : !named.contains(key) || (recent && phase == InstallPhase::Misses))) continue;
        }
        order.emplace_back(!missed ? 0u : named.contains(key) && !demanded.contains(key) ? 1u : 2u, entry.lastUsed, key);
    }
    if (order.empty()) return false;
    std::sort(order.begin(), order.end());
    if (order.size() > wanted) order.resize(wanted);
    std::set<DeviceImageKeys::Key> staged;
    for (const auto& [reach, used, key] : order) staged.insert(key);
    commitEviction(staged, recorder);
    return true;
}

bool TextureService::evictSamplers(Recorder& recorder, std::size_t wanted) {
    const auto idleBefore = idleSerial(recorder);
    std::set<DeviceImageKeys::Key> kept;
    std::set<DeviceImageKeys::Key> demanded;
    std::set<DeviceImageKeys::Key> named;
    for (const auto& [id, tracked] : tables) {
        const bool served = std::find(serving.begin(), serving.end(), id) != serving.end();
        const bool keeps = serving.empty() ? tracked.lastUsed >= idleBefore : served && !tracked.onDemand;
        (keeps ? kept : served ? demanded : named).merge(samplerKeys(tracked, scanVariants(tracked)));
    }
    std::vector<std::tuple<std::uint32_t, std::uint64_t, DeviceImageKeys::Key>> order;
    for (const auto& [key, entry] : entries) {
        if (key[Abi::SamplerClassWord] != Heap::TableSamplerKeyClass || kept.contains(key) || retiring.contains(key)) continue;
        const bool missed = missedKeys.contains(key);
        const bool unnamed = demanded.contains(key) || !named.contains(key);
        if (entry.lastUsed >= idleBefore && (serving.empty() || (missed && phase != InstallPhase::Samplers && (phase == InstallPhase::Misses || unnamed)))) continue;
        order.emplace_back(!missed ? 0u : !unnamed ? 1u : 2u, entry.lastUsed, key);
    }
    if (order.empty()) return false;
    std::sort(order.begin(), order.end());
    if (order.size() > wanted) order.resize(wanted);
    std::set<DeviceImageKeys::Key> staged;
    for (const auto& [reach, used, key] : order) staged.insert(key);
    commitEviction(staged, recorder);
    return true;
}

void TextureService::commitEviction(std::set<DeviceImageKeys::Key>& staged, Recorder& recorder) {
    const std::vector selected(staged.begin(), staged.end());
    retiring.merge(staged);
    try {
        retireNow(recorder);
    } catch (...) {
        for (const auto& key : selected) {
            if (table.Find(key).has_value()) retiring.erase(key);
        }
        ++victimEpoch;
        ++idleEpoch;
        throw;
    }
    totals.evicted += selected.size();
}

void TextureService::retireNow(Recorder& recorder) {
    if (retiring.empty()) return;
    for (const auto& key : retiring) {
        const auto found = entries.find(key);
        if (found == entries.end()) continue;
        const auto& resolution = found->second.resolution;
        if (resolution.owner != nullptr)
            Require(recorder.KeepWithOutstanding(resolution.owner), "could not retain an outstanding bindless image");
        if (resolution.samplerOwner != nullptr)
            Require(recorder.KeepWithOutstanding(resolution.samplerOwner), "could not retain an outstanding bindless sampler");
    }
    const auto dropped = table.Retire([&](const DeviceImageKeys::Key& key, const DeviceImageValue&) { return retiring.contains(key); });
    static_cast<void>(dropped);
    for (const auto& key : retiring) {
        if (!entries.contains(key)) continue;
        releaseResolution(take(key), recorder);
        ++totals.retired;
    }
    retiring.clear();
    ++evictionEpoch;
}

void TextureService::checkRefusalMapping(Recorder& recorder) {
    const auto serial = memory->MappingSerial();
    if (serial == refusalMappingSerial) return;
    decltype(retiring) invalidated;
    std::uint64_t keptRefusals = 0;
    for (const auto& [key, entry] : entries) {
        if (entry.value.fault == 0u) continue;
        if (entry.retryProducer && entry.resolution.bytes != 0u &&
            memory->Mapped(entry.resolution.address, static_cast<std::size_t>(entry.resolution.bytes))) continue;
        if (permanentRefusals.contains(key)) ++keptRefusals;
        else invalidated.insert(key);
    }
    retiring.merge(invalidated);
    retireNow(recorder);
    totals.keptRefusals += keptRefusals;
    refusalMappingSerial = serial;
}

void TextureService::checkMapping(Recorder& recorder) {
    checkRefusalMapping(recorder);
    const auto serial = memory->MappingSerial();
    if (serial == mappingSerial) return;
    bool woke = false;
    for (auto it = tables.begin(); it != tables.end();) {
        auto& tracked = it->second;
        if (tracked.state == TableState::Done) {
            const bool mapped = memory->Mapped(tracked.registration.base, static_cast<std::size_t>(tracked.span));
            if (!mapped) {
                ids.erase(tracked.registration);
                it = tables.erase(it);
                ++victimEpoch;
                ++idleEpoch;
                ++totals.unmapped;
                continue;
            }
            if (tracked.unmapped && !options.lazy) {
                queue.push_back(it->first);
                tracked.unmapped = false;
                tracked.state = TableState::Queued;
                woke = true;
            }
        }
        ++it;
    }
    if (woke) changed.notify_all();
    for (const auto& [key, entry] : entries) {
        if (entry.value.fault != 0u || entry.resolution.bytes == 0 || memory->Mapped(entry.resolution.address, 1u)) continue;
        retiring.insert(key);
        ++totals.unmapped;
    }
    retireNow(recorder);
    mappingSerial = serial;
}

void TextureService::Serve(std::span<const std::uint64_t> served, Recorder& recorder) {
    Require(GuestMemory::GpuMutex().HeldByThisThread(), "the texture service publishes only under the GPU lock");
    const auto started = std::chrono::steady_clock::now();
    {
        Lock lock(mutex);
        checkRefusalMapping(recorder);
        retireNow(recorder);
        const auto serial = recorder.OpenSerial();
        seenSerial = std::max(seenSerial, serial);
        for (const auto id : served) {
            auto found = tables.find(id);
            Require(found != tables.end(), "the texture service was asked to serve a table it does not hold (unregistered or unmapped)");
            found->second.lastUsed = serial;
        }
        serving.assign(served.begin(), served.end());
        serveSerial = serial;
        ++victimEpoch;
        try {
            for (const auto id : served) {
                auto& tracked = tables.at(id);
                if (tracked.state == TableState::Done && tracked.unmapped && !options.lazy && memory->Mapped(tracked.registration.base, static_cast<std::size_t>(tracked.span))) {
                    tracked.unmapped = false;
                    tracked.state = TableState::Queued;
                }
                if (tracked.state == TableState::Done) redecode(tracked, lock);
                else prepareServedTable(tracked, lock);
            }
            if (options.lateBinding) {
                drainNotices();
                reproveDirty(recorder, lock);
                withholdPending(recorder, lock);
            }
            for (const auto id : served) {
                auto& tracked = tables.at(id);
                if (tracked.state == TableState::Prepared) commitTable(tracked, recorder, lock, tracked.pending.size());
                if (tracked.state == TableState::Done && tracked.evictionEpoch != evictionEpoch) reverify(tracked, recorder, lock);
                withholdPending(recorder, lock);
                revalidateServed(tracked, recorder, lock);
                completeSamplers(tracked, recorder, lock, false);
            }
            resolveMisses(recorder, lock);
            withholdPending(recorder, lock);
            refreshPerUse(served, recorder, lock);
            for (const auto id : served) completeSamplers(tables.at(id), recorder, lock, true);
            retireNow(recorder);
        } catch (...) {
            if (!lock.owns_lock()) lock.lock();
            serving.clear();
            serveSerial = 0;
            ++victimEpoch;
            throw;
        }
        serving.clear();
        serveSerial = 0;
        ++victimEpoch;
        ++totals.serves;
    }
    table.Publish(recorder);
    const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    bool lineDue = false;
    {
        std::lock_guard lock(mutex);
        const auto elapsed = Elapsed(started);
        totals.serveNanoseconds += elapsed;
        totals.maxServeNanoseconds = std::max(totals.maxServeNanoseconds, elapsed);
        lineDue = options.lateBinding && options.lateLines && now >= lateLineAt && now - lateLineAt >= options.lateLinePeriodNanoseconds;
    }
    if (!lineDue) return;
    if (const auto line = TakeLateBindingLine(now)) AgcDriver::ProfilePrint_nid_no_patch("%s\n", line->c_str());
}

void TextureService::Publish(Recorder& recorder) {
    Require(GuestMemory::GpuMutex().HeldByThisThread(), "the texture service publishes only under the GPU lock");
    const auto started = std::chrono::steady_clock::now();
    {
        Lock lock(mutex);
        retireNow(recorder);
        resolveMisses(recorder, lock);
        retireNow(recorder);
        ++totals.serves;
    }
    table.Publish(recorder);
    std::lock_guard lock(mutex);
    totals.serveNanoseconds += Elapsed(started);
}

std::uint64_t TextureService::PresentSerial(Recorder& recorder) {
    const auto counts = table.Totals();
    std::lock_guard lock(mutex);
    if (counts.rings == lastRings) return 0u;
    recorder.Submit();
    lastRings = counts.rings;
    return recorder.Submissions();
}

void TextureService::PrepareRevalidation() {
    const auto started = std::chrono::steady_clock::now();
    struct Candidate {
        DeviceImageKeys::Key key;
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;
        std::uint64_t generation = 0;
    };
    std::vector<Candidate> candidates;
    const auto mapping = memory->MappingSerial();
    {
        Lock lock(mutex);
        early.clear();
        candidates.reserve(entries.size());
        for (const auto& [key, entry] : entries) {
            if (entry.resolution.owner == nullptr || entry.resolution.bytes == 0 || entry.binding != Binding::Old) continue;
            candidates.push_back({key, entry.resolution.address, entry.resolution.bytes, entry.resolution.generation});
        }
    }
    std::erase_if(candidates, [&](const Candidate& candidate) { return memory->Unchanged(candidate.address, static_cast<std::size_t>(candidate.bytes), candidate.generation); });
    std::vector<BindlessPrepared> prepared;
    prepared.reserve(candidates.size());
    for (const auto& candidate : candidates) {
        auto item = prepare(candidate.key);
        if (item.refusal.empty()) prepared.push_back(std::move(item));
    }
    Lock lock(mutex);
    early.clear();
    for (auto& item : prepared) {
        const auto key = item.key;
        early.insert_or_assign(key, std::move(item));
    }
    earlyMapping = mapping;
    totals.earlyPrepared += early.size();
    totals.earlyNanoseconds += Elapsed(started);
}

void TextureService::Revalidate(Recorder& recorder) {
    const auto started = std::chrono::steady_clock::now();
    Lock lock(mutex);
    auto prepared = std::exchange(early, {});
    if (!prepared.empty() && memory->MappingSerial() != earlyMapping) {
        totals.earlyDropped += prepared.size();
        prepared.clear();
    }
    checkMapping(recorder);
    if (options.lateBinding) {
        drainNotices();
        reproveDirty(recorder, lock);
        withholdPending(recorder, lock);
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    for (const auto& [key, entry] : entries) {
        if (entry.resolution.bytes != 0 && (entry.resolution.owner != nullptr || entry.retryProducer) && entry.binding == Binding::Old) ranges.emplace_back(entry.resolution.address, entry.resolution.address + entry.resolution.bytes);
    }
    std::sort(ranges.begin(), ranges.end());
    ranges.erase(std::unique(ranges.begin(), ranges.end()), ranges.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    for (const auto& range : ranges) {
        if (!merged.empty() && range.first <= merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
        else merged.push_back(range);
    }
    lock.unlock();
    const auto collectStarted = std::chrono::steady_clock::now();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> uncollected;
    for (const auto& [begin, end] : merged) {
        if (memory->CollectForPresent(begin, static_cast<std::size_t>(end - begin))) continue;
        const auto first = std::lower_bound(ranges.begin(), ranges.end(), std::pair{begin, std::uint64_t{0}});
        for (auto range = first; range != ranges.end() && range->first < end; ++range) {
            if (!memory->CollectForPresent(range->first, static_cast<std::size_t>(range->second - range->first)))
                uncollected.push_back(*range);
        }
    }
    const auto collectNanoseconds = Elapsed(collectStarted);
    lock.lock();
    totals.revalidateCollectNanoseconds += collectNanoseconds;
    const auto checkStarted = std::chrono::steady_clock::now();
    std::vector<DeviceImageKeys::Key> keys;
    keys.reserve(entries.size());
    for (const auto& [key, entry] : entries) {
        if ((entry.resolution.owner != nullptr || entry.retryProducer) && entry.binding == Binding::Old) keys.push_back(key);
    }
    scanProducers(keys);
    std::vector<std::pair<DeviceImageKeys::Key, bool>> stale;
    for (const auto& key : keys) {
        const auto& entry = entries.at(key);
        if (entry.retryProducer) {
            if (!entry.producerPending) stale.emplace_back(key, false);
            continue;
        }
        ++totals.revalidated;
        const auto begin = entry.resolution.address;
        const auto bytes = entry.resolution.bytes;
        const bool covered = !std::binary_search(uncollected.begin(), uncollected.end(), std::pair{begin, begin + bytes});
        const bool unchanged = bytes == 0u || (covered && memory->Unchanged(begin, static_cast<std::size_t>(bytes), entry.resolution.generation));
        if (!entry.producerPending && !entry.producerRefresh && unchanged && resolver->Current(entry.resolution)) continue;
        stale.emplace_back(key, entry.producerPending);
    }
    totals.revalidateCheckNanoseconds += Elapsed(checkStarted);
    for (const auto& [key, pending] : stale) {
        if (!entries.contains(key)) continue;
        ++totals.stale;
        const bool refresh = entries.at(key).producerRefresh;
        const auto now = pendingNow(key, pending);
        const auto found = prepared.find(key);
        if (found == prepared.end()) {
            replace(key, recorder, lock, nullptr, now);
            continue;
        }
        const auto item = std::move(found->second);
        prepared.erase(found);
        replace(key, recorder, lock, now || refresh ? nullptr : &item, now);
    }
    totals.earlyDropped += prepared.size();
    const auto open = recorder.OpenSerial();
    seenSerial = std::max(seenSerial, open);
    const auto idleBefore = open > options.idleSubmits ? open - options.idleSubmits : 0u;
    const auto budget = currentBudget();
    if (budget != 0 && pinnedBytes > budget) {
        if (idleBefore != 0) evictIdle(recorder, 0u, idleBefore, budget / 4u * 3u, RuntimeSwitches::Set(RuntimeSwitch::BindlessKeepRecent));
    }
    if (options.maxIdleTables != 0u && tables.size() > options.maxIdleTables && idleBefore != 0) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> reclaimable;
        for (const auto& [id, tracked] : tables) {
            const auto used = std::max(tracked.lastUsed, tracked.primedSerial);
            if (tracked.state == TableState::Done && used != 0u && used < idleBefore) reclaimable.emplace_back(used, id);
        }
        std::sort(reclaimable.begin(), reclaimable.end());
        for (const auto& [used, id] : reclaimable) {
            if (tables.size() <= options.maxIdleTables) break;
            const auto found = tables.find(id);
            if (found == tables.end()) continue;
            ids.erase(found->second.registration);
            tables.erase(found);
            ++victimEpoch;
            ++idleEpoch;
        }
    }
    retireNow(recorder);
    totals.revalidateNanoseconds += Elapsed(started);
}

void TextureService::AfterPresentWait(Recorder& recorder, std::uint64_t waitedNanoseconds) {
    {
        std::lock_guard lock(mutex);
        ++frame;
        if (waitedNanoseconds != 0) {
            ++totals.presentWaits;
            totals.presentWaitNanoseconds += waitedNanoseconds;
        }
    }
    Revalidate(recorder);
    table.ForgetReportedMisses();
    const auto started = std::chrono::steady_clock::now();
    Lock lock(mutex);
    resolveMisses(recorder, lock);
    retireNow(recorder);
    totals.publishNanoseconds += Elapsed(started);
}

TextureService::Binding TextureService::classify(const BindlessResolution& resolution) {
    if (notices == nullptr || resolution.owner == nullptr || resolution.bytes == 0u || (resolution.perUse && !resolution.converted)) return Binding::Old;
    const auto binding = resolution.converted ? Binding::Converted : resolution.follows != nullptr ? Binding::Follows : Binding::Snapshot;
    const auto covered = [&](std::uint64_t address, std::uint64_t bytes) {
        return bytes == 0u || notices->Cover(*memory, address, address + bytes) == PushCoverage::Trapped;
    };
    if (!covered(resolution.address, resolution.bytes) || !covered(resolution.inputAddress, resolution.inputBytes)) return Binding::Old;
    return binding;
}

bool TextureService::armFor(std::uint64_t address, std::uint64_t bytes) {
    if (notices == nullptr || bytes == 0u) return false;
    const auto started = std::chrono::steady_clock::now();
    const bool held = memory->ArmingHeld(address, static_cast<std::size_t>(bytes));
    const bool covered = notices->Cover(*memory, address, address + bytes) == PushCoverage::Trapped;
    const bool armed = notices->HoldAndArm(*memory, address, address + bytes);
    if (armed && !covered) memory->CollectNow(address, static_cast<std::size_t>(bytes));
    const bool deferred = !armed && (held || memory->ArmingHeld(address, static_cast<std::size_t>(bytes)));
    const auto elapsed = Elapsed(started);
    std::lock_guard lock(mutex);
    if (armed) ++totals.armed;
    totals.armNanoseconds += elapsed;
    return deferred;
}

bool TextureService::armFor(const BindlessPrepared& prepared) {
    const bool surface = armFor(prepared.address, prepared.bytes);
    const bool input = armFor(prepared.inputAddress, prepared.inputBytes);
    return surface || input;
}

void TextureService::index(const DeviceImageKeys::Key& key, const Entry& entry) {
    if (notices == nullptr || entry.resolution.owner == nullptr) return;
    const auto add = [&](std::uint64_t begin, std::uint64_t bytes) {
        if (bytes == 0u) return;
        notices->Hold(begin, begin + bytes);
        byBlock.Add(begin, begin + bytes, &key);
    };
    add(entry.resolution.address, entry.resolution.bytes);
    add(entry.resolution.inputAddress, entry.resolution.inputBytes);
}

void TextureService::unindex(const DeviceImageKeys::Key& key, const Entry& entry) {
    if (notices == nullptr || entry.resolution.owner == nullptr) return;
    const auto remove = [&](std::uint64_t begin, std::uint64_t bytes) {
        if (bytes == 0u) return;
        byBlock.Remove(begin, begin + bytes, &key);
    };
    remove(entry.resolution.address, entry.resolution.bytes);
    remove(entry.resolution.inputAddress, entry.resolution.inputBytes);
}

void TextureService::countBinding(const Entry& entry, bool add) {
    auto* counter = &totals.oldEntries;
    if (entry.resolution.owner == nullptr) return;
    if (entry.binding == Binding::Old) {
        const auto& resolution = entry.resolution;
#ifdef _WIN32
        std::uint32_t protection = 0;
        const bool shared = GuestArena::GuestArenaProtection_nid_postfix(resolution.address, &protection);
#else
        const bool shared = false;
#endif
        auto* reason = resolution.perUse ? &totals.oldPerUse : shared ? &totals.oldShared : &totals.oldOther;
        *reason = add ? *reason + 1u : *reason - std::min<std::uint64_t>(*reason, 1u);
    }
    if (entry.binding == Binding::Follows) counter = &totals.followEntries;
    else if (entry.binding == Binding::Snapshot) counter = &totals.snapshotEntries;
    else if (entry.binding == Binding::Converted) counter = &totals.convertedEntries;
    *counter = add ? *counter + 1u : *counter - std::min<std::uint64_t>(*counter, 1u);
}

void TextureService::rebind(const DeviceImageKeys::Key& key, Entry& entry) {
    const auto binding = classify(entry.resolution);
    if (binding == entry.binding) return;
    const bool wasOld = entry.binding == Binding::Old;
    unindex(key, entry);
    countBinding(entry, false);
    entry.binding = binding;
    index(key, entry);
    countBinding(entry, true);
    if (wasOld != (binding == Binding::Old)) ++surfaceEpoch;
    if (wasOld) unscannedKeys.push_back(key);
}

void TextureService::applyNotice(std::uint64_t begin, std::uint64_t end, PushNotice kind, const void* image) {
    byBlock.ForRange(begin, end, [&](const DeviceImageKeys::Key& key) {
        auto found = entries.find(key);
        if (found == entries.end() || found->second.dirty) return;
        const auto& resolution = found->second.resolution;
        const bool surface = resolution.address < end && begin < resolution.address + resolution.bytes;
        const bool input = resolution.inputBytes != 0u && resolution.inputAddress < end && begin < resolution.inputAddress + resolution.inputBytes;
        if (!surface && !input) return;
        if (kind == PushNotice::Device && image != nullptr && resolution.follows == image) {
            ++totals.noticesFollowed;
            return;
        }
        found->second.dirty = true;
        dirtyKeys.push_back(key);
        ++totals.noticesDirtied;
    });
}

void TextureService::ReleaseNotices() {
    if (notices != nullptr) notices->Leave();
}

bool TextureService::Subscribed() const {
    return notices != nullptr && notices->Live();
}

PushSubscription::Counts TextureService::noticeCounts() const {
    return notices != nullptr ? notices->Notices() : PushSubscription::Counts{};
}

void TextureService::noteDeferredArm(const DeviceImageKeys::Key& key, const Entry& entry) {
    const auto& resolution = entry.resolution;
    if (resolution.armingHeld && resolution.owner != nullptr && entry.binding == Binding::Old && (!resolution.perUse || resolution.converted)) {
        deferredArms.insert(key);
        deferredArmsRetriedAt.reset();
    } else {
        deferredArms.erase(key);
    }
}

void TextureService::retryDeferredArms() {
    if (deferredArms.empty()) return;
    const auto releases = memory->ArmingReleases();
    if (deferredArmsRetriedAt == releases) return;
    deferredArmsRetriedAt = releases;
    totals.deferredArmChecks += deferredArms.size();
    for (auto it = deferredArms.begin(); it != deferredArms.end();) {
        const auto found = entries.find(*it);
        if (found != entries.end() && !found->second.dirty) {
            const auto& resolution = found->second.resolution;
            if (memory->ArmingHeld(resolution.address, static_cast<std::size_t>(resolution.bytes)) || memory->ArmingHeld(resolution.inputAddress, static_cast<std::size_t>(resolution.inputBytes))) {
                ++it;
                continue;
            }
            dirtyKeys.push_back(*it);
            found->second.dirty = true;
        }
        it = deferredArms.erase(it);
    }
}

void TextureService::drainNotices() {
    if (notices == nullptr || !notices->Live()) return;
    retryDeferredArms();
    for (const auto& write : notices->TakeProducerWrites()) applyNotice(write.begin, write.end, PushNotice::Device, write.producer);
    const auto blocks = notices->TakeDirtyPages();
    totals.dirtyBlocks += blocks.size();
    for (const auto& [block, pages] : blocks) {
        bool attempted = false;
        bool collected = false;
        const auto blockBegin = block * PushSubscription::BlockBytes;
        const auto observed = [&](std::uint64_t begin, std::uint64_t bytes) {
            const auto from = std::max(begin, blockBegin);
            const auto to = std::min(begin + bytes, blockBegin + PushSubscription::BlockBytes);
            return collected || from >= to || memory->CollectNow(from, static_cast<std::size_t>(to - from)) != 0u;
        };
        const auto written = [&](std::uint64_t begin, std::uint64_t bytes) {
            if (bytes == 0u) return false;
            const auto end = begin + bytes;
            for (std::uint32_t page = 0; page < PushSubscription::BlockBytes / PushSubscription::PageBytes; ++page) {
                if ((pages & (1u << page)) == 0u) continue;
                const auto pageBegin = blockBegin + page * PushSubscription::PageBytes;
                if (pageBegin < end && begin < pageBegin + PushSubscription::PageBytes) return true;
            }
            return false;
        };
        byBlock.ForBlock(block, [&](const DeviceImageKeys::Key& key) {
            auto entry = entries.find(key);
            if (entry == entries.end() || entry->second.dirty || entry->second.binding == Binding::Old) return;
            const auto& resolution = entry->second.resolution;
            if (!written(resolution.address, resolution.bytes) && !written(resolution.inputAddress, resolution.inputBytes)) {
                ++totals.noticesBeside;
                return;
            }
            const auto bytes = static_cast<std::size_t>(resolution.bytes);
            const auto inputBytes = static_cast<std::size_t>(resolution.inputBytes);
            if (!memory->Armed(resolution.address, bytes) || (inputBytes != 0u && !memory->Armed(resolution.inputAddress, inputBytes))) {
                static_cast<void>(memory->Arm(resolution.address, bytes));
                if (inputBytes != 0u) static_cast<void>(memory->Arm(resolution.inputAddress, inputBytes));
                attempted = false;
            }
            if (!std::exchange(attempted, true)) collected = memory->CollectNow(blockBegin, static_cast<std::size_t>(PushSubscription::BlockBytes)) != 0u;
            const bool seen = observed(resolution.address, resolution.bytes) && observed(resolution.inputAddress, resolution.inputBytes);
            const bool inputQuiet = inputBytes == 0u || (memory->Armed(resolution.inputAddress, inputBytes) && memory->Unchanged(resolution.inputAddress, inputBytes, resolution.inputGeneration));
            if (seen && inputQuiet && memory->Armed(resolution.address, bytes) && memory->Unchanged(resolution.address, bytes, resolution.generation) && resolver->Current(resolution)) {
                ++totals.noticesFiltered;
                return;
            }
            entry->second.dirty = true;
            dirtyKeys.push_back(key);
            ++totals.noticesDirtied;
        });
    }
}

void TextureService::reproveDirty(Recorder& recorder, Lock& lock) {
    if (dirtyKeys.empty()) return;
    const auto started = std::chrono::steady_clock::now();
    auto keys = std::exchange(dirtyKeys, {});
    scanProducers(keys);
    for (std::size_t index = 0; index < keys.size(); ++index) {
        const auto& key = keys[index];
        auto found = entries.find(key);
        if (found == entries.end() || !found->second.dirty) continue;
        found->second.dirty = false;
        ++totals.reproved;
        reprovedTotal.fetch_add(1u, std::memory_order_relaxed);
        try {
            replace(key, recorder, lock, nullptr, pendingNow(key, found->second.producerPending));
        } catch (...) {
            if (!lock.owns_lock()) lock.lock();
            if (const auto failed = entries.find(key); failed != entries.end()) failed->second.dirty = true;
            dirtyKeys.insert(dirtyKeys.begin(), keys.begin() + static_cast<std::ptrdiff_t>(index), keys.end());
            totals.reproveNanoseconds += Elapsed(started);
            throw;
        }
    }
    totals.reproveNanoseconds += Elapsed(started);
}

void TextureService::withholdPending(Recorder& recorder, Lock& lock) {
    if (unscannedKeys.empty()) return;
    const auto keys = std::exchange(unscannedKeys, {});
    try {
        scanProducers(keys);
        for (const auto& key : keys) {
            const auto found = entries.find(key);
            if (found == entries.end() || found->second.binding == Binding::Old) continue;
            const bool refresh = found->second.producerRefresh;
            const bool pending = pendingNow(key, found->second.producerPending);
            if (pending || refresh) replace(key, recorder, lock, nullptr, pending);
        }
    } catch (...) {
        if (!lock.owns_lock()) lock.lock();
        unscannedKeys.insert(unscannedKeys.end(), keys.begin(), keys.end());
        throw;
    }
}

std::optional<std::string> TextureService::TakeLateBindingLine(std::uint64_t nowNanoseconds) {
    if (!options.lateBinding) return std::nullopt;
    const auto ring = table.Totals();
    std::lock_guard lock(mutex);
    if (nowNanoseconds < lateLineAt || nowNanoseconds - lateLineAt < options.lateLinePeriodNanoseconds) return std::nullopt;
    const auto seconds = static_cast<double>(nowNanoseconds - lateLineAt) / 1.0e9;
    lateLineAt = nowNanoseconds;
    auto now = totals;
    now.notices = noticeCounts();
    now.composedImages = StorageTexture::GpuComposedImages();
    now.composedCopies = StorageTexture::ComposedImportCopies();
    now.composingWaits = StorageTexture::ComposingCpuWaits();
    now.cpuWriteWaits = PendingCpuWriteWaits();
    const auto& was = lateReported;
    const auto delta = [](std::uint64_t current, std::uint64_t previous) { return static_cast<unsigned long long>(current - std::min(current, previous)); };
    std::string notices;
    for (std::size_t kind = 0; kind < NoticeKindNames.size(); ++kind) {
        notices += kind == 0u ? "" : " ";
        notices += NoticeKindNames[kind];
        notices += ' ';
        notices += std::to_string(now.notices[kind] - was.notices[kind]);
    }
    const auto serves = now.serves - was.serves;
    char text[2048];
    std::snprintf(text, sizeof(text), "[late-binding] %.1f s: entries follow %llu, converted %llu, snapshot %llu, old path %llu (%llu per-use, %llu in shared views, %llu other); notices %s; dirtied %llu, device writes followed %llu, dirty blocks drained %llu (%llu entries in them unchanged, %llu beside the written pages); re-proved %llu (%.1f ms); old-path checks %llu; arms %llu (%.1f ms); serve %.1f ms over %llu calls (%.3f ms each, max %.2f ms); presents without a wait %llu, misses repaired a present late %llu; composed %llu images with %llu copies from imports, waits for writes the CPU stores: %llu in composing of %llu",
        seconds, static_cast<unsigned long long>(now.followEntries), static_cast<unsigned long long>(now.convertedEntries), static_cast<unsigned long long>(now.snapshotEntries), static_cast<unsigned long long>(now.oldEntries), static_cast<unsigned long long>(now.oldPerUse), static_cast<unsigned long long>(now.oldShared), static_cast<unsigned long long>(now.oldOther), notices.c_str(), delta(now.noticesDirtied, was.noticesDirtied), delta(now.noticesFollowed, was.noticesFollowed), delta(now.dirtyBlocks, was.dirtyBlocks), delta(now.noticesFiltered, was.noticesFiltered), delta(now.noticesBeside, was.noticesBeside), delta(now.reproved, was.reproved), Milliseconds(now.reproveNanoseconds - was.reproveNanoseconds), delta(now.oldChecked, was.oldChecked), delta(now.armed, was.armed), Milliseconds(now.armNanoseconds - was.armNanoseconds), Milliseconds(now.serveNanoseconds - was.serveNanoseconds), static_cast<unsigned long long>(serves), serves == 0u ? 0.0 : Milliseconds(now.serveNanoseconds - was.serveNanoseconds) / static_cast<double>(serves), Milliseconds(now.maxServeNanoseconds), delta(now.unwaitedPresents, was.unwaitedPresents), delta(ring.lateMisses, lateMissesReported), delta(now.composedImages, was.composedImages), delta(now.composedCopies, was.composedCopies), delta(now.composingWaits, was.composingWaits), delta(now.cpuWriteWaits, was.cpuWriteWaits));
    lateReported = now;
    lateMissesReported = ring.lateMisses;
    totals.maxServeNanoseconds = 0;
    ++totals.lateLines;
    return std::string(text);
}

void TextureService::NotePresent(Recorder& recorder) {
    table.MarkPresented(recorder.Submissions());
    std::lock_guard lock(mutex);
    ++totals.unwaitedPresents;
}

std::optional<DeviceImageValue> TextureService::Find(const DeviceImageKeys::Key& key) const {
    std::lock_guard lock(mutex);
    const auto found = entries.find(key);
    if (found == entries.end()) return std::nullopt;
    return found->second.value;
}

std::shared_ptr<void> TextureService::Owner(const DeviceImageKeys::Key& key) const {
    std::lock_guard lock(mutex);
    const auto found = entries.find(key);
    if (found == entries.end()) return nullptr;
    return found->second.resolution.owner;
}

bool TextureService::AppendStorageImages(std::vector<std::pair<VkImage, bool>>& out) const {
    std::lock_guard lock(mutex);
    for (const auto& [image, references] : storageImages) out.emplace_back(image, false);
    return externalImages == 0u;
}

VkImageView TextureService::ImageSlotView(std::uint32_t slot) const {
    std::lock_guard lock(mutex);
    const auto found = std::ranges::find_if(imageSlots, [&](const auto& image) { return image.second.slot == slot; });
    return found == imageSlots.end() ? VK_NULL_HANDLE : found->first;
}

std::optional<std::string> TextureService::Rejection(std::uint32_t fault) const {
    std::lock_guard lock(mutex);
    if (fault == 0u || fault > rejections.size()) return std::nullopt;
    return rejections[fault - 1u];
}

std::size_t TextureService::queueDepth() const {
    std::size_t depth = queue.size();
    for (const auto& batch : missBatches) depth += batch.size();
    for (const auto& [id, tracked] : tables) depth += tracked.pending.size() + (tracked.state == TableState::Reading ? 1u : 0u);
    return depth;
}

void TextureService::hostBytes(Counts& counts) const {
    const auto vectorBytes = [](const auto& values) { return static_cast<std::uint64_t>(values.capacity() * sizeof(values[0])); };
    counts.tables = tables.size();
    counts.tableHostBytes = 0;
    std::set<const BindlessUse*> accountedUses;
    for (const auto& [id, tracked] : tables) {
        counts.tableHostBytes += sizeof(tracked) + vectorBytes(tracked.words) + vectorBytes(tracked.pageGenerations) + vectorBytes(tracked.pending) + vectorBytes(tracked.surfaceKeys);
        counts.tableHostBytes += vectorBytes(tracked.surfaces) + vectorBytes(tracked.perUse) + vectorBytes(tracked.keyUses);
        const auto& uses = tracked.registration.uses;
        if (accountedUses.insert(uses.data()).second) counts.tableHostBytes += uses.size() * sizeof(BindlessUse);
    }
    counts.entryHostBytes = entries.size() * (sizeof(DeviceImageKeys::Key) + sizeof(Entry) + 2u * sizeof(void*)) + entries.bucket_count() * sizeof(void*);
    counts.rejections = rejections.size();
    counts.rejectionHostBytes = (rejectionIndex.size() + permanentRefusals.size()) * (sizeof(DeviceImageKeys::Key) + 4u * sizeof(void*));
    for (const auto& rejection : rejections) counts.rejectionHostBytes += sizeof(rejection) + rejection.capacity();
    for (const auto& [reason, fault] : refusalReasons) counts.rejectionHostBytes += sizeof(reason) + sizeof(fault) + reason.capacity() + 4u * sizeof(void*);
}

TextureService::Counts TextureService::Totals() const {
    std::lock_guard lock(mutex);
    auto counts = totals;
    counts.notices = noticeCounts();
    counts.queued = queueDepth();
    counts.entries = entries.size();
    counts.imageSlots = imageSlots.size();
    counts.samplerSlots = samplerSlots.size();
    counts.pinnedBytes = pinnedBytes;
    counts.budgetBytes = budgetBytes;
    hostBytes(counts);
    return counts;
}

std::string TextureService::TakeFrameLine(std::uint64_t oldPathNanoseconds) {
    const auto ring = table.Totals();
    const auto now = Totals();
    std::lock_guard lock(mutex);
    const auto dropped = ring.dropped - lastDropped;
    lastDropped = ring.dropped;
    const auto records = ring.misses - lastRecords;
    lastRecords = ring.misses;
    const auto clears = ring.seenClears - lastSeenClears;
    lastSeenClears = ring.seenClears;
    const auto oldPath = oldPathNanoseconds - std::min(oldPathNanoseconds, reportedOldPath);
    reportedOldPath = oldPathNanoseconds;
    const auto delta = [](std::uint64_t current, std::uint64_t previous) { return static_cast<unsigned long long>(current - previous); };
    std::string refusals;
    for (std::size_t kind = 0; kind < RefusalKindNames.size(); ++kind) {
        refusals += kind == 0u ? "" : ", ";
        refusals += RefusalKindNames[kind];
        refusals += ' ';
        refusals += std::to_string(now.refusals[kind] - reported.refusals[kind]);
    }
    char text[2048];
    std::snprintf(text, sizeof(text), "[bindless] frame %llu: misses %llu (%llu dropped), created %llu, refused %llu, primed %llu tables (%llu records, %llu new keys, primer %.1f ms), re-decoded %llu pages (%llu records changed), served-checked %llu (%llu stale), queue %llu, revalidated %llu (%llu stale, %llu per-use, %llu dcc, %llu dcc kept), retired %llu (%llu unmapped, %llu evicted, %llu full), serve %.1f ms over %llu calls, present wait %.1f ms, entries %llu, slots %llu+%llu, pinned %.1f MiB of a %llu MiB budget, old-path resolve %.1f ms, refusals (%s), kept refusals %llu, host: tables %llu (%.1f MiB), entries %.1f MiB, rejections %llu (%.1f MiB), miss ring: %llu records, %llu set clears; revalidate %.1f ms under the GPU lock (collect %.1f, check %.1f, prepare %.1f, commit %.1f), publish %.1f ms, early prepare %.1f ms off the lock (%llu prepared, %llu used, %llu dropped), kept recent %llu (APS5_BINDLESS_KEEP_RECENT %s, %llu presents)",
        static_cast<unsigned long long>(frame), delta(now.misses, reported.misses), static_cast<unsigned long long>(dropped), delta(now.created, reported.created), delta(now.refused, reported.refused), delta(now.primed, reported.primed), delta(now.primedRecords, reported.primedRecords), delta(now.primedKeys, reported.primedKeys), Milliseconds(now.primerNanoseconds - reported.primerNanoseconds), delta(now.pagesChanged, reported.pagesChanged), delta(now.recordsChanged, reported.recordsChanged), delta(now.servedChecked, reported.servedChecked), delta(now.servedStale, reported.servedStale), static_cast<unsigned long long>(now.queued), delta(now.revalidated, reported.revalidated), delta(now.stale, reported.stale), delta(now.refreshed, reported.refreshed), delta(now.dccRefreshed, reported.dccRefreshed), delta(now.dccKept, reported.dccKept), delta(now.retired, reported.retired), delta(now.unmapped, reported.unmapped), delta(now.evicted, reported.evicted), delta(now.fullEvictions, reported.fullEvictions), Milliseconds(now.serveNanoseconds - reported.serveNanoseconds), delta(now.serves, reported.serves), Milliseconds(now.presentWaitNanoseconds - reported.presentWaitNanoseconds), static_cast<unsigned long long>(now.entries), static_cast<unsigned long long>(now.imageSlots), static_cast<unsigned long long>(now.samplerSlots), static_cast<double>(now.pinnedBytes) / static_cast<double>(1u << 20u), static_cast<unsigned long long>(now.budgetBytes >> 20u), Milliseconds(oldPath), refusals.c_str(), delta(now.keptRefusals, reported.keptRefusals), static_cast<unsigned long long>(now.tables), static_cast<double>(now.tableHostBytes) / static_cast<double>(1u << 20u), static_cast<double>(now.entryHostBytes) / static_cast<double>(1u << 20u), static_cast<unsigned long long>(now.rejections), static_cast<double>(now.rejectionHostBytes) / static_cast<double>(1u << 20u), static_cast<unsigned long long>(records), static_cast<unsigned long long>(clears), Milliseconds(now.revalidateNanoseconds - reported.revalidateNanoseconds), Milliseconds(now.revalidateCollectNanoseconds - reported.revalidateCollectNanoseconds), Milliseconds(now.revalidateCheckNanoseconds - reported.revalidateCheckNanoseconds), Milliseconds(now.replacePrepareNanoseconds - reported.replacePrepareNanoseconds), Milliseconds(now.replaceCommitNanoseconds - reported.replaceCommitNanoseconds), Milliseconds(now.publishNanoseconds - reported.publishNanoseconds), Milliseconds(now.earlyNanoseconds - reported.earlyNanoseconds), delta(now.earlyPrepared, reported.earlyPrepared), delta(now.earlyUsed, reported.earlyUsed), delta(now.earlyDropped, reported.earlyDropped), delta(now.keptRecent, reported.keptRecent), RuntimeSwitches::Set(RuntimeSwitch::BindlessKeepRecent) ? "set" : "unset", static_cast<unsigned long long>(options.keepPresents));
    reported = now;
    return text;
}

}
