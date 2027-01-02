#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERREGISTRY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERREGISTRY_HPP

#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/QueueState.hpp"
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

struct Shader;

namespace ShaderRecompiler {
class ShaderPreparationContext;
struct LinkedCalls;
}

namespace AgcDriver {
class VulkanDevice;
}

namespace AgcDriver::DriverDetail {

struct ShaderSnapshot;

struct UserDataCallSites;
class ShaderRegistry {
    using Chunk = std::map<std::uint64_t, std::vector<std::shared_ptr<const ShaderSnapshot>>>;
    using Chunks = std::vector<std::shared_ptr<Chunk>>;

public:
    using key_type = std::uint64_t;
    using mapped_type = Chunk::mapped_type;
    using value_type = Chunk::value_type;

    class const_iterator {
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = ShaderRegistry::value_type;
        using difference_type = std::ptrdiff_t;
        using pointer = const value_type*;
        using reference = const value_type&;

        const_iterator() = default;
        reference operator*() const { return *entry; }
        pointer operator->() const { return &*entry; }
        const_iterator& operator++() {
            if (++entry == (*chunk)->end()) {
                ++chunk;
                entry = chunk == last ? Chunk::const_iterator{} : (*chunk)->cbegin();
            }
            return *this;
        }
        const_iterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }
        const_iterator& operator--() {
            if (chunk == last || entry == (*chunk)->cbegin()) {
                --chunk;
                entry = std::prev((*chunk)->cend());
            } else {
                --entry;
            }
            return *this;
        }
        const_iterator operator--(int) {
            auto previous = *this;
            --*this;
            return previous;
        }
        bool operator==(const const_iterator& other) const { return chunk == other.chunk && entry == other.entry; }

    private:
        friend class ShaderRegistry;
        const_iterator(Chunks::const_iterator chunk, Chunks::const_iterator last, Chunk::const_iterator entry) : chunk(chunk), last(last), entry(entry) {}
        Chunks::const_iterator chunk{};
        Chunks::const_iterator last{};
        Chunk::const_iterator entry{};
    };
    using iterator = const_iterator;

    ShaderRegistry() = default;
    ShaderRegistry(std::initializer_list<value_type> entries) {
        for (const auto& [address, headers] : entries) emplace(address, headers);
    }

    const_iterator begin() const { return chunks.empty() ? end() : const_iterator(chunks.cbegin(), chunks.cend(), chunks.front()->cbegin()); }
    const_iterator end() const { return const_iterator(chunks.cend(), chunks.cend(), {}); }
    const_iterator find(std::uint64_t address) const;
    const_iterator upper_bound(std::uint64_t address) const;
    bool contains(std::uint64_t address) const { return find(address) != end(); }
    const mapped_type& at(std::uint64_t address) const;
    std::size_t size() const { return count; }
    bool empty() const { return count == 0; }
    mapped_type& operator[](std::uint64_t address);
    std::pair<const_iterator, bool> emplace(std::uint64_t address, mapped_type headers);
    std::size_t erase(std::uint64_t address);
    void clear() {
        chunks.clear();
        count = 0;
    }

private:
    static constexpr std::size_t ChunkEntries = 64;

    std::size_t chunkFor(std::uint64_t address) const;
    Chunk& writable(std::size_t index);

    Chunks chunks;
    std::size_t count = 0;
};

struct PreparedShaderState {
    struct Entry {
        std::size_t codeOffset;
        std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
        bool fromDeferredAbi = false;
        bool matched = false;
    };
    struct Rectangle {
        std::uint64_t vertexId;
        std::uint64_t fragmentId;
        std::shared_ptr<const ShaderRecompiler::RectListShaders> shaders;
    };
    struct RectangleProgress {
        std::weak_ptr<const ShaderSnapshot> fragment;
        std::size_t vertexCount;
        std::size_t fragmentCount;
    };
    struct GraphicsAbi {
        std::vector<std::uint64_t> key;
        std::weak_ptr<const ShaderRegistry> registry;
        std::vector<std::weak_ptr<const ShaderSnapshot>> stages;
    };
    struct UserDataLink {
        std::size_t codeOffset = 0;
        std::uint32_t userDataBaseRegister = 0;
        std::uint32_t userDataCount = 0;
        std::uint32_t waveSize = 0;
        std::shared_ptr<const UserDataCallSites> sites;
        std::vector<std::uint64_t> callees;
        std::vector<std::vector<std::uint32_t>> code;
        std::shared_ptr<const ShaderRecompiler::LinkedCalls> linked;
        std::vector<std::uint32_t> tableUserData;
        std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> dependencies;
        std::vector<std::weak_ptr<const ShaderRecompiler::SrtGuestWords>> keptDependencies;

        void AppendRegions(std::vector<ShaderRecompiler::MemoryRegion>& regions) const;
        void VouchRegions(std::span<const ShaderRecompiler::MemoryRegion> regions, std::vector<VouchedRegions>& vouched) const;
        static bool Restamp(const ShaderRecompiler::SrtGuestWords& block, ShaderMemory::PendingWriteQuery pending);
        bool Overlaps(std::uint64_t address, std::size_t bytes) const;
    };
    std::vector<Entry> entries;
    std::vector<UserDataLink> userDataLinks;
    std::vector<std::vector<std::uint64_t>> registeredAbis;
    std::vector<GraphicsAbi> graphicsAbis;
    std::vector<Rectangle> rectangles;
    std::vector<RectangleProgress> rectangleProgress;
    std::vector<std::weak_ptr<const ShaderSnapshot>> fragments;
    bool rectangleRequested = false;
    bool deferred = false;
};
struct PreparedShaders : PreparedShaderState {
    static inline std::atomic<std::uint64_t> nextId{1};
    const std::uint64_t id = nextId.fetch_add(1, std::memory_order_relaxed);
    struct DeferredAbi {
        std::vector<std::uint64_t> key;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> context;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> primitive;
        std::weak_ptr<VulkanDevice> device;
    };
    std::vector<DeferredAbi> deferredAbis;
    std::size_t resolving = 0;
    bool deferredPreparing = false;
    bool deferredWaited = false;
    std::mutex mutex;
    std::condition_variable settled;
    std::exception_ptr failure;
    std::atomic<bool> demanded{false};
    std::atomic<bool> dispatched{false};
    bool pending = false;
    bool pendingWaited = false;
    std::vector<std::size_t> convertedSamples;
    std::vector<std::size_t> layerRowSamples;
    std::vector<std::size_t> speculating;
    std::vector<std::size_t> speculationFailed;
};

class SharedCode {
public:
    SharedCode() = default;
    SharedCode(std::vector<std::uint32_t> values) : words(std::make_shared<std::vector<std::uint32_t>>(std::move(values))) {}
    SharedCode(std::initializer_list<std::uint32_t> values) : SharedCode(std::vector<std::uint32_t>(values)) {}
    template<std::input_iterator TIterator>
    SharedCode(TIterator first, TIterator last) : SharedCode(std::vector<std::uint32_t>(first, last)) {}

    operator const std::vector<std::uint32_t>&() const { return Words(); }
    [[nodiscard]] const std::vector<std::uint32_t>& Words() const { return words != nullptr ? *words : none(); }
    [[nodiscard]] const std::uint32_t* data() const { return Words().data(); }
    [[nodiscard]] std::size_t size() const { return Words().size(); }
    [[nodiscard]] bool empty() const { return Words().empty(); }
    [[nodiscard]] const std::uint32_t* begin() const { return Words().data(); }
    [[nodiscard]] const std::uint32_t* end() const { return Words().data() + Words().size(); }
    [[nodiscard]] std::uint32_t operator[](std::size_t index) const { return Words()[index]; }
    [[nodiscard]] bool SharesWith(const SharedCode& other) const { return words != nullptr && words == other.words; }
    bool operator==(const SharedCode& other) const { return words == other.words || Words() == other.Words(); }
    bool operator==(const std::vector<std::uint32_t>& other) const { return Words() == other; }

    std::vector<std::uint32_t>& Mutable() {
        if (words == nullptr) words = std::make_shared<std::vector<std::uint32_t>>();
        else if (words.use_count() > 1) words = std::make_shared<std::vector<std::uint32_t>>(*words);
        return *words;
    }
    void resize(std::size_t count) { Mutable().resize(count); }
    template<typename TIterator>
    void assign(TIterator first, TIterator last) { Mutable().assign(first, last); }

private:
    static const std::vector<std::uint32_t>& none() {
        static const std::vector<std::uint32_t> none;
        return none;
    }

    std::shared_ptr<std::vector<std::uint32_t>> words;
};

class RegisterList {
public:
    using Entry = std::pair<std::uint32_t, std::uint32_t>;
    using const_iterator = std::vector<Entry>::const_iterator;

    RegisterList() = default;
    explicit RegisterList(const Registers& registers) {
        entries.reserve(registers.size());
        registers.ForEach([&](std::uint32_t offset, std::uint32_t value) { entries.emplace_back(offset, value); });
    }

    [[nodiscard]] Registers Expand() const {
        Registers registers;
        if (!entries.empty()) registers.emplace(entries.back().first, entries.back().second);
        for (const auto& [offset, value] : entries) registers.emplace(offset, value);
        return registers;
    }
    [[nodiscard]] const_iterator begin() const { return entries.begin(); }
    [[nodiscard]] const_iterator end() const { return entries.end(); }
    [[nodiscard]] const_iterator find(std::uint32_t offset) const {
        const auto found = std::lower_bound(entries.begin(), entries.end(), offset, [](const Entry& entry, std::uint32_t wanted) { return entry.first < wanted; });
        return found != entries.end() && found->first == offset ? found : entries.end();
    }
    [[nodiscard]] std::uint32_t at(std::uint32_t offset) const {
        const auto found = find(offset);
        if (found == end()) throw std::out_of_range("register is not set");
        return found->second;
    }
    [[nodiscard]] std::size_t size() const { return entries.size(); }
    [[nodiscard]] bool empty() const { return entries.empty(); }
    template<class TVisit>
    void ForEach(TVisit&& visit) const {
        for (const auto& [offset, value] : entries) visit(offset, value);
    }
    void emplace(std::uint32_t offset, std::uint32_t value) {
        const auto found = std::lower_bound(entries.begin(), entries.end(), offset, [](const Entry& entry, std::uint32_t wanted) { return entry.first < wanted; });
        if (found == entries.end() || found->first != offset) entries.insert(found, {offset, value});
    }

    bool operator==(const RegisterList&) const = default;

private:
    std::vector<Entry> entries;
};

struct DecodedShaderState {
    Registers shader;
    Registers context;
    Registers userConfig;
};

struct RegisteredShaderState {
    RegisteredShaderState() = default;
    RegisteredShaderState(const DecodedShaderState& decoded) : shader(decoded.shader), context(decoded.context), userConfig(decoded.userConfig) {}

    RegisterList shader;
    RegisterList context;
    RegisterList userConfig;

    bool operator==(const RegisteredShaderState&) const = default;
};

struct ShaderSnapshot {
    std::uint64_t codeAddress;
    std::uint64_t headerAddress;
    std::uint8_t type;
    SharedCode code;
    std::vector<std::byte> header;
    std::shared_ptr<PreparedShaders> prepared = std::make_shared<PreparedShaders>();
    std::shared_ptr<const RegisteredShaderState> registeredState;
    std::shared_ptr<std::atomic<std::uint8_t>> workgroupUse = std::make_shared<std::atomic<std::uint8_t>>(0u);
    std::shared_ptr<std::atomic<std::uint8_t>> positionVectorUse = std::make_shared<std::atomic<std::uint8_t>>(0u);
    std::shared_ptr<std::atomic<std::uint8_t>> memoryWrites = std::make_shared<std::atomic<std::uint8_t>>(0u);
    std::shared_ptr<std::atomic<bool>> rawGraphicsNoted = std::make_shared<std::atomic<bool>>(false);
    std::optional<std::uint32_t> userDataTailRegister;
};


std::shared_ptr<const ShaderSnapshot> ReadRawShader(std::uint64_t address, const std::shared_ptr<const ShaderSnapshot>& retained = {});
std::shared_ptr<const ShaderSnapshot> ReadUserDataTailContinuation(std::span<const std::uint32_t> code, std::uint32_t userDataBase, std::span<const std::uint32_t> userData);
std::shared_ptr<const ShaderSnapshot> ProgramSnapshot(const ShaderRegistry& shaders, std::uint64_t address, std::initializer_list<std::uint8_t> types);
void NoteRawGraphicsDraw(const ShaderSnapshot& snapshot);
bool RawGraphicsDrawn();
bool RawGraphicsDrawnIn(std::uint64_t begin, std::uint64_t end);
bool ProgramUsesWorkgroup(const ShaderSnapshot& snapshot, std::size_t codeOffset);
bool ProgramWritesMemory(const ShaderSnapshot& snapshot, std::size_t codeOffset);
// The PA_CL_VS_OUT_CNTL position export bits a vertex program is compiled with: none for a program
// without pos1..pos3 exports, so its artifact does not depend on them.
std::uint32_t PositionExportLayout(const ShaderSnapshot* snapshot, std::size_t codeOffset, std::span<const std::uint32_t> code, std::uint32_t paClVsOutCntl, const ShaderSnapshot* continuation = nullptr);
bool VertexWorkgroupRequired(const QueueState& queue, const ShaderRegistry& registry);

std::shared_ptr<const ShaderRecompiler::SourceHandle> PrepareShaderWithDiagnostics(const ShaderRecompiler::RecompileRequest& request, ShaderRecompiler::ShaderPreparationContext* preparation = nullptr);
int RequestDumpLimit();
std::string CapRequestDump(std::uint64_t shader, const std::string& what, int limit = RequestDumpLimit());

std::uint64_t NullPixelProgramAddress();
ShaderSnapshot PrepareNullPixelProgram(const VulkanDevice& device);
std::uint64_t DepthCopyPixelProgramAddress(bool multisampled);
std::uint32_t DepthCopyPixelUserWords(bool multisampled);
ShaderSnapshot PrepareDepthCopyPixelProgram(bool multisampled);
bool DriverOwnedProgram(std::uint64_t codeAddress);
std::uint64_t StencilCopyPixelProgramAddress(bool multisampled);
ShaderSnapshot PrepareStencilCopyPixelProgram(bool multisampled);
std::optional<ShaderRecompiler::ShaderFloatMode> RegisteredFloatMode(const ShaderSnapshot& snapshot);
std::optional<ShaderRecompiler::ShaderFloatMode> DispatchFloatMode(const ShaderSnapshot& snapshot, const Registers& live);
std::shared_ptr<const ShaderSnapshot> RegisteredHeader(const ShaderRegistry& registry, const Shader* shader);
std::shared_ptr<const ShaderSnapshot> RegisteredProgram(const ShaderRegistry& registry, std::uint64_t address, std::initializer_list<std::uint8_t> types);
void PublishRegisteredShader(std::shared_ptr<ShaderRegistry>& registry, const std::shared_ptr<const ShaderSnapshot>& snapshot);
void SubmitRegistrationPreparation(std::function<void()> task, const PreparedShaders* prepared = nullptr);
void PrioritizeRegistrationPreparation(PreparedShaders& prepared);
void AwaitRegistrationPreparation();
void AwaitReferencedPreparations(const ShaderRegistry& registry, std::span<const std::uint64_t> addresses);
void SubmitLibraryPrebuild(std::function<void()> task, std::uint64_t program = 0);
void SubmitUrgentLibraryPrebuild(std::function<void()> task);
bool LibraryPrebuildsWaiting();
void PrioritizeLibraryPrebuilds(std::span<const std::uint64_t> programs);
void SubmitComputePrebuild(std::function<void()> task);
bool TrySubmitComputePrebuild(std::function<void()> task);
bool SubmitPipelinePrebuild(std::function<void()> task);
bool SubmitIdleComputePrebuild(std::function<void()> task);
bool IdleComputePrebuildsPossible();
bool SkippedDispatchPrebuildEnabled();
void StartSkippedDispatchPrebuilds();
[[noreturn]] void PrepareSpeculatively(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& source);
[[noreturn]] void LoadPlanSpeculatively(const ShaderRecompiler::PreparedShaderInvocation& invocation);
class SpeculativePreparation {
public:
    using Admit = std::function<std::shared_ptr<void>(std::size_t bytes)>;
    SpeculativePreparation(Admit admit, std::function<void()> started, std::shared_ptr<const void> owner);
    ~SpeculativePreparation();
    SpeculativePreparation(const SpeculativePreparation&) = delete;
    SpeculativePreparation& operator=(const SpeculativePreparation&) = delete;

private:
    Admit admit;
    std::function<void()> started;
    std::shared_ptr<const void> owner;
    SpeculativePreparation* previous;
    friend void PrepareSpeculatively(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& source);
    friend void LoadPlanSpeculatively(const ShaderRecompiler::PreparedShaderInvocation& invocation);
};
void DropIdleComputePrebuilds();
void AwaitLibraryPrebuilds();
void CloseRegistrationPreparation();
unsigned RegistrationPreparationThreads();
std::optional<std::size_t> RegistrationPreparationsPending();

void ResolvePreparedGraphics(const ShaderSnapshot& front, const std::shared_ptr<const ShaderSnapshot>& fragment, std::uint32_t primitiveType, const ShaderRecompiler::SpirvTarget& target, bool deferUnprepared = false, std::optional<bool> allowRectangle = std::nullopt);

ShaderRecompiler::RectListShaders PreparedRectangle(const ShaderSnapshot& snapshot, std::uint64_t vertexId, std::uint64_t fragmentId);
ShaderRecompiler::RectListShaders DrawRectangle(const ShaderSnapshot& front, const std::shared_ptr<const ShaderSnapshot>& fragment, std::uint64_t vertexId, std::uint64_t fragmentId, const ShaderRecompiler::SpirvTarget& target);

std::shared_ptr<const ShaderRecompiler::SourceHandle> SourceHandleFor(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request);
std::vector<ShaderRecompiler::RecompileRequest> RegistrationRequests(const ShaderRecompiler::RecompileRequest& request);
std::uint64_t PushlessPixelVariantsSkipped();
struct SplitTableCallParts;
struct SplitTableCallPart {
    std::shared_ptr<const ShaderRecompiler::ResourceCapture> capture;
    std::shared_ptr<const ShaderRecompiler::RecompileResult> result;
};
constexpr std::uint64_t SplitTableCallMaxCalleeBytes = 64u << 20u;
std::shared_ptr<SplitTableCallParts> SplitTableCallPartsFor(const ShaderRecompiler::RecompileRequest& request, std::uint32_t vectorCount, const std::function<void()>& beforeRead);
std::size_t SplitTableCallPartCount(const SplitTableCallParts& parts);
std::uint32_t SplitTableCallStateSlots(const SplitTableCallParts& parts);
bool SplitTableCallContinues(const SplitTableCallParts& parts);
std::optional<std::size_t> SplitTableCallRepeatPart(const SplitTableCallParts& parts);
std::optional<std::size_t> SplitTableCallPartOf(const SplitTableCallParts& parts, std::uint64_t target);
std::uint32_t SplitTableCallTargetSlot(const SplitTableCallParts& parts);
void NoteSplitTableCallPartBuilding(SplitTableCallParts& parts, std::optional<std::size_t> part);
std::vector<std::size_t> SplitTableCallPartsToTryFirst(SplitTableCallParts& parts, std::span<const std::size_t> which);
std::uint64_t SplitTableCallPartsPrepared();
SplitTableCallPart CompileSplitTableCallPart(ShaderMemory& memory, SplitTableCallParts& parts, std::size_t part, const ShaderRecompiler::RecompileRequest& request, bool pausePreparation);
std::vector<SplitTableCallPart> CompileSplitTableCallParts(std::span<ShaderMemory* const> memories, SplitTableCallParts& parts, std::span<const std::size_t> which, const ShaderRecompiler::RecompileRequest& request, bool pausePreparation);
void ForEachSplitTableCallPart(std::size_t count, const std::function<void(std::size_t)>& work);
struct OwnedRecompileRequest {
    ShaderRecompiler::RecompileRequest request;
    std::vector<std::uint32_t> code;
    std::vector<std::byte> header;
    std::vector<std::uint32_t> userData;
    std::vector<std::uint32_t> fallbacks;
    std::vector<std::uint32_t> splitState;
    std::vector<std::uint32_t> liftedOffsets;
    std::vector<std::vector<std::byte>> regionBytes;
    std::vector<ShaderRecompiler::MemoryRegion> regions;
    std::vector<std::vector<std::uint32_t>> linkedWords;
    std::vector<std::vector<std::byte>> linkedHeaders;
    std::vector<ShaderRecompiler::LinkedProgram> linked;
};

std::shared_ptr<OwnedRecompileRequest> OwnRecompileRequest(const ShaderRecompiler::RecompileRequest& source, ShaderRecompiler::MemoryRegionView memory);
ShaderRecompiler::PreparedShaderInvocation InvocationFor(const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request, bool deferPreparation = false, std::shared_ptr<const PreparedShaderState::UserDataLink>* linking = nullptr, bool pausePreparation = false);
std::shared_ptr<const ShaderRecompiler::RecompileResult> MaterializeInBackground(const ShaderRecompiler::PreparedShaderInvocation& invocation, const std::shared_ptr<const ShaderRecompiler::ResourceCapture>& capture, ShaderRecompiler::MemoryRegionView memory, std::uint64_t address);
std::shared_ptr<const ShaderRecompiler::ResourceCapture> CaptureInvocation(ShaderMemory& memory, const ShaderSnapshot& snapshot, std::size_t codeOffset, const ShaderRecompiler::RecompileRequest& request, ShaderRecompiler::PreparedShaderInvocation& invocation, std::shared_ptr<const PreparedShaderState::UserDataLink>* linking = nullptr, bool pausePreparation = false);
bool StageLinksUserDataCallees(const ShaderSnapshot& snapshot, std::size_t codeOffset);

}

#endif
