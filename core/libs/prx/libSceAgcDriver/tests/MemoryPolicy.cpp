#include "prx/libSceAgcDriver/Graphics/include/MemoryPolicy.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>

namespace {

using AgcDriver::Graphics::ChooseMemoryPolicy;
using AgcDriver::Graphics::ClassifyMemoryDevice;
using AgcDriver::Graphics::MemoryDevice;
using AgcDriver::Graphics::MemoryDeviceClass;
using AgcDriver::Graphics::MemoryPolicy;

constexpr std::uint64_t KiB = 1024;
constexpr std::uint64_t MiB = KiB * 1024;
constexpr std::uint64_t GiB = MiB * 1024;
constexpr VkMemoryPropertyFlags DeviceLocal = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
constexpr VkMemoryPropertyFlags HostVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

int failures = 0;

const std::pair<const char*, const char*>* environmentEntries = nullptr;
std::size_t environmentCount = 0;

const char* FakeEnvironment(const char* name) {
    for (std::size_t index = 0; index < environmentCount; ++index) {
        if (std::strcmp(environmentEntries[index].first, name) == 0) return environmentEntries[index].second;
    }
    return nullptr;
}

const char* EmptyEnvironment(const char*) {
    return nullptr;
}

template <std::size_t Count>
MemoryPolicy ChooseWith(const MemoryDevice& device, const std::pair<const char*, const char*> (&entries)[Count]) {
    environmentEntries = entries;
    environmentCount = Count;
    const auto policy = ChooseMemoryPolicy(device, FakeEnvironment);
    environmentEntries = nullptr;
    environmentCount = 0;
    return policy;
}

void AddHeap(VkPhysicalDeviceMemoryProperties& memory, VkDeviceSize size, VkMemoryHeapFlags flags) {
    memory.memoryHeaps[memory.memoryHeapCount++] = {size, flags};
}

void AddType(VkPhysicalDeviceMemoryProperties& memory, VkMemoryPropertyFlags flags, std::uint32_t heap) {
    memory.memoryTypes[memory.memoryTypeCount++] = {flags, heap};
}

VkPhysicalDeviceMemoryProperties ApuMemory() {
    VkPhysicalDeviceMemoryProperties memory{};
    AddHeap(memory, 2 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT);
    AddHeap(memory, 16 * GiB, 0);
    AddType(memory, DeviceLocal, 0);
    AddType(memory, HostVisible, 1);
    AddType(memory, DeviceLocal | HostVisible, 0);
    return memory;
}

VkPhysicalDeviceMemoryProperties ResizableBarMemory() {
    VkPhysicalDeviceMemoryProperties memory{};
    AddHeap(memory, 16 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT);
    AddHeap(memory, 32 * GiB, 0);
    AddType(memory, DeviceLocal, 0);
    AddType(memory, HostVisible, 1);
    AddType(memory, DeviceLocal | HostVisible, 0);
    return memory;
}

VkPhysicalDeviceMemoryProperties SmallBarMemory() {
    VkPhysicalDeviceMemoryProperties memory{};
    AddHeap(memory, 16 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT);
    AddHeap(memory, 32 * GiB, 0);
    AddHeap(memory, 256 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT);
    AddType(memory, DeviceLocal, 0);
    AddType(memory, HostVisible, 1);
    AddType(memory, DeviceLocal | HostVisible, 2);
    return memory;
}

VkPhysicalDeviceMemoryProperties NoBarMemory() {
    VkPhysicalDeviceMemoryProperties memory{};
    AddHeap(memory, 8 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT);
    AddHeap(memory, 32 * GiB, 0);
    AddType(memory, DeviceLocal, 0);
    AddType(memory, HostVisible, 1);
    return memory;
}

VkPhysicalDeviceMemoryProperties HostMemory() {
    VkPhysicalDeviceMemoryProperties memory{};
    AddHeap(memory, 32 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT);
    AddType(memory, DeviceLocal | HostVisible, 0);
    return memory;
}

MemoryDevice Device(VkDriverId driver, VkPhysicalDeviceType type, bool windows, bool hostPointerImport, bool dmaBufImport, const VkPhysicalDeviceMemoryProperties& memory) {
    MemoryDevice device;
    device.driver = driver;
    device.type = type;
    device.windows = windows;
    device.hostPointerImport = hostPointerImport;
    device.dmaBufImport = dmaBufImport;
    device.memory = memory;
    return device;
}

MemoryPolicy Expected(MemoryDeviceClass deviceClass, bool inPlace, std::size_t below, bool readTraps, std::uint64_t writtenMax, std::uint64_t sweptMax, bool stridedSwept, bool systemPool, bool gds) {
    MemoryPolicy policy;
    policy.deviceClass = deviceClass;
    policy.drawInputsInPlace = inPlace;
    policy.drawInputsInPlaceBelow = below;
    policy.readTrapsOverHostPointerImports = readTraps;
    policy.writtenShadowMin = stridedSwept ? KiB : 16 * KiB;
    policy.writtenShadowMax = writtenMax;
    policy.sweptShadowMax = sweptMax;
    policy.stridedWritesSwept = stridedSwept;
    policy.residentOnlyStaging = stridedSwept;
    policy.stagingPoolInSystemMemory = systemPool;
    policy.importableGds = gds;
    return policy;
}

MemoryPolicy IntegratedDecisions(bool inPlace, std::size_t below, bool readTraps, bool gds) {
    return Expected(MemoryDeviceClass::Integrated, inPlace, below, readTraps, 2 * MiB, 16 * MiB, false, true, gds);
}

MemoryPolicy DiscreteDecisions(MemoryDeviceClass deviceClass, bool inPlace, std::size_t below, bool readTraps) {
    return Expected(deviceClass, inPlace, below, readTraps, 8 * MiB, 256 * MiB, true, false, false);
}

MemoryPolicy OtherDecisions(bool inPlace, std::size_t below, bool readTraps) {
    return Expected(MemoryDeviceClass::Other, inPlace, below, readTraps, 2 * MiB, 16 * MiB, false, false, false);
}

void Check(const char* name, const MemoryPolicy& got, const MemoryPolicy& want) {
    const auto mismatch = [&](const char* field, unsigned long long gotValue, unsigned long long wantValue) {
        if (gotValue == wantValue) return;
        std::fprintf(stderr, "%s: %s is %llu, expected %llu\n", name, field, gotValue, wantValue);
        ++failures;
    };
    if (got.deviceClass != want.deviceClass) {
        std::fprintf(stderr, "%s: device class is %s, expected %s\n", name, AgcDriver::Graphics::Name(got.deviceClass), AgcDriver::Graphics::Name(want.deviceClass));
        ++failures;
    }
    mismatch("drawInputsInPlace", got.drawInputsInPlace, want.drawInputsInPlace);
    mismatch("drawInputsInPlaceBelow", got.drawInputsInPlaceBelow, want.drawInputsInPlaceBelow);
    mismatch("readTrapsOverHostPointerImports", got.readTrapsOverHostPointerImports, want.readTrapsOverHostPointerImports);
    mismatch("writtenShadowMin", got.writtenShadowMin, want.writtenShadowMin);
    mismatch("writtenShadowMax", got.writtenShadowMax, want.writtenShadowMax);
    mismatch("sweptShadowMax", got.sweptShadowMax, want.sweptShadowMax);
    mismatch("residentBudget", got.residentBudget, want.residentBudget);
    mismatch("stridedWritesSwept", got.stridedWritesSwept, want.stridedWritesSwept);
    mismatch("residentOnlyStaging", got.residentOnlyStaging, want.residentOnlyStaging);
    mismatch("stagingPoolInSystemMemory", got.stagingPoolInSystemMemory, want.stagingPoolInSystemMemory);
    mismatch("importableGds", got.importableGds, want.importableGds);
}

void DeviceClasses() {
    Check("AMD APU on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, true, true, false, ApuMemory()), EmptyEnvironment), IntegratedDecisions(true, 0, true, true));
    Check("AMD discrete with resizable BAR on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, ResizableBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::DiscreteResizableBar, false, 1024, true));
    Check("AMD discrete with a 256 MiB BAR on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, SmallBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::Discrete, false, 1024, true));
    Check("NVIDIA discrete on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, SmallBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 1024, true));
    Check("NVIDIA discrete with resizable BAR on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, ResizableBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 1024, true));
    Check("Intel discrete with resizable BAR on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, ResizableBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::DiscreteResizableBar, true, 0, false));
    Check("Intel discrete with a 256 MiB BAR on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, SmallBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::Discrete, true, 0, false));
    Check("Intel discrete without host-visible device-local memory on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, NoBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::Discrete, true, 0, false));
    Check("Intel integrated on Windows", ChooseMemoryPolicy(Device(VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, true, true, false, ApuMemory()), EmptyEnvironment), IntegratedDecisions(true, 0, false, true));
}

struct DriverCase {
    const char* name;
    VkDriverId driver;
    bool windows;
    VkPhysicalDeviceType type;
    VkPhysicalDeviceMemoryProperties (*memory)();
    MemoryDeviceClass deviceClass;
    bool inPlace;
    bool readTraps;
};

void DriverExceptions() {
    const DriverCase cases[]{
        {"NVIDIA discrete on Linux", VK_DRIVER_ID_NVIDIA_PROPRIETARY, false, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, SmallBarMemory, MemoryDeviceClass::Discrete, false, true},
        {"NVIDIA discrete with resizable BAR on Linux", VK_DRIVER_ID_NVIDIA_PROPRIETARY, false, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, ResizableBarMemory, MemoryDeviceClass::DiscreteResizableBar, false, true},
        {"AMD discrete on Linux", VK_DRIVER_ID_AMD_PROPRIETARY, false, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, SmallBarMemory, MemoryDeviceClass::Discrete, true, false},
        {"RADV discrete", VK_DRIVER_ID_MESA_RADV, false, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, ResizableBarMemory, MemoryDeviceClass::DiscreteResizableBar, true, false},
        {"NVK discrete", VK_DRIVER_ID_MESA_NVK, false, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, SmallBarMemory, MemoryDeviceClass::Discrete, true, false},
        {"Intel Mesa integrated", VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA, false, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, ApuMemory, MemoryDeviceClass::Integrated, true, false},
        {"MoltenVK integrated", VK_DRIVER_ID_MOLTENVK, false, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, ApuMemory, MemoryDeviceClass::Integrated, true, false},
        {"lavapipe", VK_DRIVER_ID_MESA_LLVMPIPE, false, VK_PHYSICAL_DEVICE_TYPE_CPU, HostMemory, MemoryDeviceClass::Other, true, false},
        {"lavapipe on Windows", VK_DRIVER_ID_MESA_LLVMPIPE, true, VK_PHYSICAL_DEVICE_TYPE_CPU, HostMemory, MemoryDeviceClass::Other, true, false},
        {"NVIDIA virtual GPU on Windows", VK_DRIVER_ID_NVIDIA_PROPRIETARY, true, VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU, SmallBarMemory, MemoryDeviceClass::Other, false, true},
    };
    for (const auto& item : cases) {
        const auto device = Device(item.driver, item.type, item.windows, true, false, item.memory());
        const bool discrete = item.type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        const bool integrated = item.type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        const auto want = Expected(item.deviceClass, item.inPlace, item.inPlace ? 0 : 1024, item.readTraps, discrete ? 8 * MiB : 2 * MiB, discrete ? 256 * MiB : 16 * MiB, discrete, integrated, integrated);
        Check(item.name, ChooseMemoryPolicy(device, EmptyEnvironment), want);
        if (ClassifyMemoryDevice(device) != item.deviceClass) {
            std::fprintf(stderr, "%s: ClassifyMemoryDevice disagrees with the policy's class\n", item.name);
            ++failures;
        }
    }
}

void WithoutImports() {
    Check("NVIDIA discrete on Windows without imports", ChooseMemoryPolicy(Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, false, false, SmallBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, true, 0, false));
    Check("AMD discrete on Windows without imports", ChooseMemoryPolicy(Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, false, false, ResizableBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::DiscreteResizableBar, true, 0, false));
    Check("AMD APU on Windows without imports", ChooseMemoryPolicy(Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, true, false, false, ApuMemory()), EmptyEnvironment), IntegratedDecisions(true, 0, false, false));
    Check("lavapipe without imports", ChooseMemoryPolicy(Device(VK_DRIVER_ID_MESA_LLVMPIPE, VK_PHYSICAL_DEVICE_TYPE_CPU, false, false, false, HostMemory()), EmptyEnvironment), OtherDecisions(true, 0, false));
    const MemoryPolicy defaults;
    Check("a default policy", defaults, OtherDecisions(true, 0, false));
}

void ImportableGds() {
    Check("AMD APU with dma-buf imports only", ChooseMemoryPolicy(Device(VK_DRIVER_ID_MESA_RADV, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, false, false, true, ApuMemory()), EmptyEnvironment), IntegratedDecisions(true, 0, false, false));
    Check("AMD APU with both imports", ChooseMemoryPolicy(Device(VK_DRIVER_ID_MESA_RADV, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, false, true, true, ApuMemory()), EmptyEnvironment), IntegratedDecisions(true, 0, false, true));
    Check("NVIDIA discrete on Linux with dma-buf imports only", ChooseMemoryPolicy(Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, false, false, true, SmallBarMemory()), EmptyEnvironment), DiscreteDecisions(MemoryDeviceClass::Discrete, false, 1024, true));
}

void DrawInputOverrides() {
    const auto nvidia = Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, SmallBarMemory());
    const auto intel = Device(VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, ResizableBarMemory());
    const auto amdApu = Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, true, true, false, ApuMemory());
    const auto nvidiaWithoutImports = Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, false, false, SmallBarMemory());
    const std::pair<const char*, const char*> none[]{{"APS5_NO_DRAW_INPUTS_IN_PLACE", "1"}};
    const std::pair<const char*, const char*> noneAndForced[]{{"APS5_DRAW_INPUTS_IN_PLACE", "1"}, {"APS5_NO_DRAW_INPUTS_IN_PLACE", "1"}};
    const std::pair<const char*, const char*> noneAndBelow[]{{"APS5_NO_DRAW_INPUTS_IN_PLACE", ""}, {"APS5_DRAW_INPUTS_IN_PLACE_BELOW", "4096"}};
    const std::pair<const char*, const char*> forced[]{{"APS5_DRAW_INPUTS_IN_PLACE", "0"}};
    const std::pair<const char*, const char*> below4096[]{{"APS5_DRAW_INPUTS_IN_PLACE_BELOW", "4096"}};
    const std::pair<const char*, const char*> below0[]{{"APS5_DRAW_INPUTS_IN_PLACE_BELOW", "0"}};
    const std::pair<const char*, const char*> forcedAndBelow[]{{"APS5_DRAW_INPUTS_IN_PLACE", "1"}, {"APS5_DRAW_INPUTS_IN_PLACE_BELOW", "64"}};
    Check("APS5_NO_DRAW_INPUTS_IN_PLACE on Intel", ChooseWith(intel, none), DiscreteDecisions(MemoryDeviceClass::DiscreteResizableBar, false, 0, false));
    Check("APS5_NO_DRAW_INPUTS_IN_PLACE on NVIDIA", ChooseWith(nvidia, none), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 0, true));
    Check("APS5_NO_DRAW_INPUTS_IN_PLACE on an APU", ChooseWith(amdApu, none), IntegratedDecisions(false, 0, true, true));
    Check("APS5_NO_DRAW_INPUTS_IN_PLACE with APS5_DRAW_INPUTS_IN_PLACE on Intel", ChooseWith(intel, noneAndForced), DiscreteDecisions(MemoryDeviceClass::DiscreteResizableBar, false, 0, false));
    Check("APS5_NO_DRAW_INPUTS_IN_PLACE with APS5_DRAW_INPUTS_IN_PLACE_BELOW on NVIDIA", ChooseWith(nvidia, noneAndBelow), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 0, true));
    Check("APS5_DRAW_INPUTS_IN_PLACE on NVIDIA", ChooseWith(nvidia, forced), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, true, 1024, true));
    Check("APS5_DRAW_INPUTS_IN_PLACE_BELOW=4096 on NVIDIA", ChooseWith(nvidia, below4096), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 4096, true));
    Check("APS5_DRAW_INPUTS_IN_PLACE_BELOW=0 on NVIDIA", ChooseWith(nvidia, below0), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 0, true));
    Check("APS5_DRAW_INPUTS_IN_PLACE_BELOW=4096 on Intel", ChooseWith(intel, below4096), DiscreteDecisions(MemoryDeviceClass::DiscreteResizableBar, true, 4096, false));
    Check("APS5_DRAW_INPUTS_IN_PLACE with APS5_DRAW_INPUTS_IN_PLACE_BELOW on NVIDIA", ChooseWith(nvidia, forcedAndBelow), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, true, 64, true));
    Check("APS5_NO_DRAW_INPUTS_IN_PLACE without imports", ChooseWith(nvidiaWithoutImports, none), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, true, 0, false));
    Check("APS5_DRAW_INPUTS_IN_PLACE_BELOW without imports", ChooseWith(nvidiaWithoutImports, below4096), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, true, 0, false));
}

void WrittenShadowOverrides() {
    const auto nvidia = Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, SmallBarMemory());
    const auto amdApu = Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, true, true, false, ApuMemory());
    const auto lavapipe = Device(VK_DRIVER_ID_MESA_LLVMPIPE, VK_PHYSICAL_DEVICE_TYPE_CPU, false, false, false, HostMemory());
    const std::pair<const char*, const char*> small[]{{"APS5_WRITTEN_SHADOW_MAX_KIB", "512"}};
    const std::pair<const char*, const char*> large[]{{"APS5_WRITTEN_SHADOW_MAX_KIB", "65536"}};
    const std::pair<const char*, const char*> huge[]{{"APS5_WRITTEN_SHADOW_MAX_KIB", "524288"}};
    const std::pair<const char*, const char*> zero[]{{"APS5_WRITTEN_SHADOW_MAX_KIB", "0"}};
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=512 on NVIDIA", ChooseWith(nvidia, small), Expected(MemoryDeviceClass::NvidiaWindows, false, 1024, true, 512 * KiB, 256 * MiB, true, false, false));
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=512 on an APU", ChooseWith(amdApu, small), Expected(MemoryDeviceClass::Integrated, true, 0, true, 512 * KiB, 16 * MiB, false, true, true));
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=65536 on an APU", ChooseWith(amdApu, large), Expected(MemoryDeviceClass::Integrated, true, 0, true, 64 * MiB, 64 * MiB, false, true, true));
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=65536 on NVIDIA", ChooseWith(nvidia, large), Expected(MemoryDeviceClass::NvidiaWindows, false, 1024, true, 64 * MiB, 256 * MiB, true, false, false));
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=524288 on NVIDIA", ChooseWith(nvidia, huge), Expected(MemoryDeviceClass::NvidiaWindows, false, 1024, true, 512 * MiB, 512 * MiB, true, false, false));
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=512 on lavapipe without imports", ChooseWith(lavapipe, small), Expected(MemoryDeviceClass::Other, true, 0, false, 512 * KiB, 16 * MiB, false, false, false));
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=0 on NVIDIA", ChooseWith(nvidia, zero), DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 1024, true));
    Check("APS5_WRITTEN_SHADOW_MAX_KIB=0 on an APU", ChooseWith(amdApu, zero), IntegratedDecisions(true, 0, true, true));
    const std::pair<const char*, const char*> minimum[]{{"APS5_WRITTEN_SHADOW_MIN_KIB", "16"}};
    const std::pair<const char*, const char*> lowMinimum[]{{"APS5_WRITTEN_SHADOW_MIN_KIB", "4"}};
    const std::pair<const char*, const char*> noMinimum[]{{"APS5_WRITTEN_SHADOW_MIN_KIB", "0"}};
    auto want = DiscreteDecisions(MemoryDeviceClass::NvidiaWindows, false, 1024, true);
    want.writtenShadowMin = 16 * KiB;
    Check("APS5_WRITTEN_SHADOW_MIN_KIB=16 on NVIDIA", ChooseWith(nvidia, minimum), want);
    want.writtenShadowMin = 0;
    Check("APS5_WRITTEN_SHADOW_MIN_KIB=0 on NVIDIA", ChooseWith(nvidia, noMinimum), want);
    want = IntegratedDecisions(true, 0, true, true);
    want.writtenShadowMin = 4 * KiB;
    Check("APS5_WRITTEN_SHADOW_MIN_KIB=4 on an APU", ChooseWith(amdApu, lowMinimum), want);
}

void ResidentBudgets() {
    const auto device = Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, SmallBarMemory());
    const auto check = [&](const char* name, const char* setting, std::uint64_t want) {
        const std::pair<const char*, const char*> entries[]{{"APS5_RESIDENT_BUDGET_MIB", setting}};
        if (const auto got = ChooseWith(device, entries).residentBudget; got != want) {
            std::fprintf(stderr, "%s: the resident budget is %llu, expected %llu\n", name, static_cast<unsigned long long>(got), static_cast<unsigned long long>(want));
            ++failures;
        }
    };
    check("no APS5_RESIDENT_BUDGET_MIB", nullptr, 256 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB=0", "0", 256 * MiB);
    check("an empty APS5_RESIDENT_BUDGET_MIB", "", 256 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB=max", "max", 256 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB=1", "1", MiB);
    check("APS5_RESIDENT_BUDGET_MIB=384", "384", 384 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB=65536 on 16 GiB", "65536", 64 * GiB);
    check("APS5_RESIDENT_BUDGET_MIB=12abc", "12abc", 256 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB=1.5", "1.5", 256 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB=-1", "-1", 256 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB=+384", "+384", 256 * MiB);
    check("APS5_RESIDENT_BUDGET_MIB with a leading space", " 384", 256 * MiB);
    check("the largest APS5_RESIDENT_BUDGET_MIB that fits 64 bits in bytes", "17592186044415", 17592186044415u * MiB);
    check("the first APS5_RESIDENT_BUDGET_MIB past 64 bits in bytes", "17592186044416", 256 * MiB);
    check("the second APS5_RESIDENT_BUDGET_MIB past 64 bits in bytes", "17592186044417", 256 * MiB);
    check("an APS5_RESIDENT_BUDGET_MIB past 64 bits", "18446744073709551616", 256 * MiB);
}

void ClassificationEdges() {
    VkPhysicalDeviceMemoryProperties empty{};
    if (ClassifyMemoryDevice(Device(VK_DRIVER_ID_AMD_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, true, true, false, empty)) != MemoryDeviceClass::Discrete) {
        std::fprintf(stderr, "a discrete GPU reporting no heaps was not classed as discrete without resizable BAR\n");
        ++failures;
    }
    VkPhysicalDeviceMemoryProperties hostOnlyLarger{};
    AddHeap(hostOnlyLarger, 8 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT);
    AddHeap(hostOnlyLarger, 64 * GiB, 0);
    AddType(hostOnlyLarger, DeviceLocal, 0);
    AddType(hostOnlyLarger, HostVisible, 1);
    AddType(hostOnlyLarger, HostVisible, 0);
    if (ClassifyMemoryDevice(Device(VK_DRIVER_ID_MESA_RADV, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, false, true, false, hostOnlyLarger)) != MemoryDeviceClass::Discrete) {
        std::fprintf(stderr, "a host-visible type without DEVICE_LOCAL on the VRAM heap was taken for resizable BAR\n");
        ++failures;
    }
    if (ClassifyMemoryDevice(Device(VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, true, true, false, ApuMemory())) != MemoryDeviceClass::Integrated) {
        std::fprintf(stderr, "an integrated NVIDIA GPU on Windows was not classed as integrated\n");
        ++failures;
    }
    const MemoryDeviceClass discreteClasses[]{MemoryDeviceClass::DiscreteResizableBar, MemoryDeviceClass::Discrete, MemoryDeviceClass::NvidiaWindows};
    for (const auto deviceClass : discreteClasses) {
        if (!AgcDriver::Graphics::Discrete(deviceClass)) {
            std::fprintf(stderr, "%s is not counted as discrete\n", AgcDriver::Graphics::Name(deviceClass));
            ++failures;
        }
    }
    if (AgcDriver::Graphics::Discrete(MemoryDeviceClass::Integrated) || AgcDriver::Graphics::Discrete(MemoryDeviceClass::Other)) {
        std::fprintf(stderr, "an integrated or other device is counted as discrete\n");
        ++failures;
    }
}

}

int main() {
    DeviceClasses();
    DriverExceptions();
    WithoutImports();
    ImportableGds();
    DrawInputOverrides();
    WrittenShadowOverrides();
    ResidentBudgets();
    ClassificationEdges();
    return failures == 0 ? 0 : 1;
}
