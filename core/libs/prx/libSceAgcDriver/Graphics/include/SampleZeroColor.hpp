#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SAMPLEZEROCOLOR_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SAMPLEZEROCOLOR_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ImageMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <cstdint>
#include <string>

namespace AgcDriver::Graphics {

class SampleZeroColor {
public:
    SampleZeroColor(const Context& context, VkFormat format, VkFormat elementFormat, VkExtent2D extent, std::uint32_t samples, VkImageView target);
    ~SampleZeroColor();
    SampleZeroColor(const SampleZeroColor&) = delete;
    SampleZeroColor& operator=(const SampleZeroColor&) = delete;

    VkImage Image() const { return image; }
    VkImageView View() const { return view; }
    const ImageAllocation& Memory() const { return allocation; }
    void RecordLoad(VkCommandBuffer commands) const;
    void RecordStore(VkCommandBuffer commands) const;

private:
    void release() noexcept;
    void dispatch(VkCommandBuffer commands, bool store) const;

    Context context;
    VkFormat elementFormat;
    VkExtent2D extent;
    VkImage image = VK_NULL_HANDLE;
    ImageAllocation allocation;
    VkImageView view = VK_NULL_HANDLE;
    VkImageView elementView = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
};

bool DrawsSampleZeroColor(const Context& context, const State& state);
[[noreturn]] void RefuseSampleZeroColor(const std::string& reason);
std::string SampleZeroColorRefusal(const Context& context, const State& state);
void ClearSampleZeroColors(VkDevice device);

}

#endif
