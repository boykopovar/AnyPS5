#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace AgcDriver::Graphics {

namespace {

constexpr std::uint32_t StartupMoveExtent = 64u;

}

void TextureDetiler::SubmitStartupMove(const Context& context) {
    TextureDetiler detiler(context);
    TileMipLayout layout{};
    layout.width = StartupMoveExtent;
    layout.height = StartupMoveExtent;
    layout.pitchBytes = StartupMoveExtent;
    layout.linearSize = static_cast<std::uint64_t>(layout.pitchBytes) * layout.height;
    layout.tiledSize = layout.linearSize;
    Buffer source(context, static_cast<std::size_t>(layout.tiledSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer destination(context, static_cast<std::size_t>(layout.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::ranges::fill(source.Bytes(), std::byte{0});
    CommandBatch batch(context);
    detiler.BeginBatch();
    detiler.Dispatch(batch.Handle(), TextureTileMode::kLinear, 1u, source.Handle(), 0, destination.Handle(), 0, layout);
    batch.SubmitAndWait();
}

}
