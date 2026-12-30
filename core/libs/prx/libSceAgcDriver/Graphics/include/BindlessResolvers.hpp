#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_BINDLESSRESOLVERS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_BINDLESSRESOLVERS_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace ShaderRecompiler {
struct BindlessInterface;
}

namespace AgcDriver::Graphics {

class GuestBindlessMemory final : public BindlessMemory {
public:
    bool Read(std::uint64_t address, std::span<std::uint32_t> words) override;
    std::uint64_t Collect(std::uint64_t address, std::size_t bytes) override;
    bool CollectForPresent(std::uint64_t address, std::size_t bytes) override;
    bool Unchanged(std::uint64_t address, std::size_t bytes, std::uint64_t generation) override;
    std::uint64_t MappingSerial() override;
    bool Mapped(std::uint64_t address, std::size_t bytes) override;
    std::optional<std::array<std::uint64_t, 4>> CommittedLayout() override;
    std::uint64_t CollectCommitted(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) override;
    bool UnchangedCommitted(std::uint64_t address, std::size_t bytes, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::uint64_t generation) override;
    bool WritePending(std::uint64_t address, std::size_t bytes) override;
};

class DriverBindlessResolver final : public BindlessResolver {
public:
    using InterfaceLookup = std::function<std::shared_ptr<const ShaderRecompiler::BindlessInterface>(std::uint64_t)>;
    explicit DriverBindlessResolver(const Context& context, InterfaceLookup lookup = {});
    BindlessPrepared Prepare(const DeviceImageKeys::Key& key) override;
    BindlessResolution Commit(const BindlessPrepared& prepared) override;
    bool Current(const BindlessResolution& resolution) override;
    void ScanProducers(std::span<BindlessProducerQuery> queries) override;
    std::optional<std::uint64_t> ProducerSerial() override;
    std::optional<std::uint64_t> LookupSerial() override;
    bool Reuse(const BindlessResolution& resolution) override;
    bool RefreshGeneration(BindlessPrepared& prepared) override;

private:
    Context context;
    InterfaceLookup lookup;
};

}

#endif
