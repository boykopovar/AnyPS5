#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr VkQueueFlags Graphics = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
constexpr VkQueueFlags Sparse = VK_QUEUE_SPARSE_BINDING_BIT;
constexpr std::uint32_t Own = VK_QUEUE_FAMILY_IGNORED;

struct Case {
    const char* name;
    std::vector<VkQueueFamilyProperties> families;
    bool settles;
    std::uint32_t mainCount;
    bool settle;
    std::uint32_t settleFamily;
    std::uint32_t settleIndex;
    bool sparseBinding;
    std::uint32_t sparseFamily;
    std::uint32_t sparseIndex;
};

VkQueueFamilyProperties family(VkQueueFlags flags, std::uint32_t queues) {
    VkQueueFamilyProperties properties{};
    properties.queueFlags = flags;
    properties.queueCount = queues;
    return properties;
}

std::string describe(const AgcDriver::DeviceQueuePlan& plan) {
    return "main " + std::to_string(plan.mainCount) + " queues, present " + (plan.present ? std::to_string(plan.presentIndex) : std::string("none")) + ", settle " + (plan.settle ? std::to_string(plan.settleFamily) + ":" + std::to_string(plan.settleIndex) : std::string("none")) + ", sparse " + (!plan.sparseBinding ? std::string("none") : plan.sparseFamily == Own ? std::string("on the main queue") : std::to_string(plan.sparseFamily) + ":" + std::to_string(plan.sparseIndex));
}

void check(const Case& test) {
    const auto plan = AgcDriver::PlanDeviceQueues(test.families, 0, test.settles, true, false);
    const auto dense = AgcDriver::PlanDeviceQueues(test.families, 0, test.settles, false, false);
    Require(plan.mainCount == dense.mainCount && plan.settle == dense.settle && plan.settleFamily == dense.settleFamily && plan.settleIndex == dense.settleIndex, std::string("device queue plan, ") + test.name + ": sparse binding changed the queues: " + describe(dense) + " without it, " + describe(plan) + " with it");
    Require(!dense.sparseBinding && dense.sparseFamily == Own, std::string("device queue plan, ") + test.name + ": a device without sparse binding got a sparse queue: " + describe(dense));
    const bool expected = plan.mainCount == test.mainCount && plan.settle == test.settle && (!test.settle || (plan.settleFamily == test.settleFamily && plan.settleIndex == test.settleIndex)) && plan.sparseBinding == test.sparseBinding && plan.sparseFamily == test.sparseFamily && (test.sparseFamily == Own || plan.sparseIndex == test.sparseIndex);
    Require(expected && !plan.present, std::string("device queue plan, ") + test.name + ": got " + describe(plan));
    const auto windowed = AgcDriver::PlanDeviceQueues(test.families, 0, test.settles, true, true);
    const bool kept = windowed.settle == plan.settle && windowed.settleFamily == plan.settleFamily && windowed.settleIndex == plan.settleIndex && windowed.sparseBinding == plan.sparseBinding && windowed.sparseFamily == plan.sparseFamily && windowed.sparseIndex == plan.sparseIndex;
    const bool counted = windowed.present ? windowed.presentIndex == plan.mainCount && windowed.mainCount == plan.mainCount + 1 : windowed.mainCount == plan.mainCount && plan.mainCount >= test.families[0].queueCount;
    Require(kept && counted, std::string("device queue plan, ") + test.name + ": a window changed more than the presentation queue: " + describe(plan) + " without it, " + describe(windowed) + " with it");
}

struct WindowCase {
    const char* name;
    std::vector<VkQueueFamilyProperties> families;
    bool settles;
    std::uint32_t mainCount;
    bool present;
    std::uint32_t presentIndex;
    bool settle;
    std::uint32_t settleFamily;
    std::uint32_t settleIndex;
    std::uint32_t sparseFamily;
    std::uint32_t sparseIndex;
};

void check(const WindowCase& test) {
    const auto plan = AgcDriver::PlanDeviceQueues(test.families, 0, test.settles, true, true);
    const bool expected = plan.mainCount == test.mainCount && plan.present == test.present && (!test.present || plan.presentIndex == test.presentIndex) && plan.settle == test.settle && (!test.settle || (plan.settleFamily == test.settleFamily && plan.settleIndex == test.settleIndex)) && plan.sparseFamily == test.sparseFamily && (test.sparseFamily == Own || plan.sparseIndex == test.sparseIndex);
    Require(expected, std::string("device queue plan with a window, ") + test.name + ": got " + describe(plan));
}

struct HeadsetCase {
    const char* name;
    std::vector<VkQueueFamilyProperties> families;
    bool settles;
    std::uint32_t mainCount;
    bool headset;
    std::uint32_t headsetIndex;
    bool present;
    bool settle;
    std::uint32_t settleFamily;
};

void check(const HeadsetCase& test) {
    for (const bool sparse : {false, true}) {
        const auto plan = AgcDriver::PlanDeviceQueues(test.families, 0, test.settles, sparse, true, true);
        const bool expected = plan.mainCount == test.mainCount && plan.headset == test.headset && (!test.headset || plan.headsetIndex == test.headsetIndex) && plan.present == test.present && plan.settle == test.settle && (!test.settle || plan.settleFamily == test.settleFamily);
        const bool apart = !plan.headset || (plan.headsetIndex != 0 && !(plan.present && plan.presentIndex == plan.headsetIndex) && !(plan.settle && plan.settleFamily == 0 && plan.settleIndex == plan.headsetIndex));
        Require(expected && apart, std::string("device queue plan with a headset, ") + test.name + ": got " + describe(plan) + ", headset " + (plan.headset ? std::to_string(plan.headsetIndex) : std::string("none")));
    }
}

struct TransferCase {
    const char* name;
    std::vector<VkQueueFamilyProperties> families;
    bool settles;
    bool transfer;
    std::uint32_t transferFamily;
    std::uint32_t transferIndex;
};

void check(const TransferCase& test) {
    for (const bool presents : {false, true}) {
        const auto shared = AgcDriver::PlanDeviceQueues(test.families, 0, test.settles, true, presents);
        const auto plan = AgcDriver::PlanDeviceQueues(test.families, 0, test.settles, true, presents, false, true);
        const std::string got = describe(plan) + ", transfer " + (plan.transfer ? std::to_string(plan.transferFamily) + ":" + std::to_string(plan.transferIndex) : std::string("none"));
        Require(!shared.transfer, std::string("device queue plan, ") + test.name + ": a transfer queue was planned without being asked for");
        const bool kept = plan.mainCount == shared.mainCount && plan.present == shared.present && plan.presentIndex == shared.presentIndex && plan.settle == shared.settle && plan.settleFamily == shared.settleFamily && plan.settleIndex == shared.settleIndex && plan.sparseBinding == shared.sparseBinding && plan.sparseFamily == shared.sparseFamily && plan.sparseIndex == shared.sparseIndex;
        Require(kept, std::string("device queue plan, ") + test.name + ": the transfer queue changed the other queues: " + got);
        const bool expected = plan.transfer == test.transfer && (!test.transfer || (plan.transferFamily == test.transferFamily && plan.transferIndex == test.transferIndex));
        Require(expected, std::string("device queue plan with a transfer queue, ") + test.name + ": got " + got);
    }
}

}

int main() {
    try {
        const std::vector<Case> cases{
            {"one family with one queue", {family(Graphics | Sparse, 1)}, true, 1, false, 0, 0, true, Own, 0},
            {"one family with one queue, no settles", {family(Graphics | Sparse, 1)}, false, 1, false, 0, 0, true, Own, 0},
            {"settle family with one queue that also binds", {family(Graphics | Sparse, 1), family(VK_QUEUE_TRANSFER_BIT | Sparse, 1)}, true, 1, true, 1, 0, true, Own, 0},
            {"settle family with two queues that also binds", {family(Graphics, 1), family(VK_QUEUE_TRANSFER_BIT | Sparse, 2)}, true, 1, true, 1, 0, true, 1, 1},
            {"settle on the main family", {family(Graphics | Sparse, 2), family(VK_QUEUE_TRANSFER_BIT | Sparse, 1)}, true, 2, true, 0, 1, true, 1, 0},
            {"sparse-only family preferred", {family(Graphics | Sparse, 16), family(VK_QUEUE_TRANSFER_BIT | Sparse, 2), family(Sparse, 1)}, true, 2, true, 0, 1, true, 2, 0},
            {"no settles, a second family binds", {family(Graphics | Sparse, 1), family(VK_QUEUE_TRANSFER_BIT | Sparse, 1)}, false, 1, false, 0, 0, true, 1, 0},
            {"no queue binds", {family(Graphics, 1), family(VK_QUEUE_TRANSFER_BIT, 1)}, true, 1, true, 1, 0, false, Own, 0},
            {"only the settle queue binds", {family(Graphics, 1), family(VK_QUEUE_TRANSFER_BIT | Sparse, 1)}, true, 1, true, 1, 0, false, Own, 0},
        };
        for (const auto& test : cases) check(test);
        const std::vector<WindowCase> windowCases{
            {"one queue with a window", {family(Graphics | Sparse, 1)}, true, 1, false, 0, false, 0, 0, Own, 0},
            {"two queues, no settles, with a window", {family(Graphics, 2)}, false, 2, true, 1, false, 0, 0, Own, 0},
            {"two queues taken by the main and settle queues, with a window", {family(Graphics, 2)}, true, 2, false, 0, true, 0, 1, Own, 0},
            {"settle on the main family, three queues, with a window", {family(Graphics | Sparse, 3), family(VK_QUEUE_TRANSFER_BIT | Sparse, 1)}, true, 3, true, 2, true, 0, 1, 1, 0},
            {"one main queue and settle on another family, with a window", {family(Graphics, 1), family(VK_QUEUE_TRANSFER_BIT, 1)}, true, 1, false, 0, true, 1, 0, Own, 0},
            {"sparse-only family preferred, with a window", {family(Graphics | Sparse, 16), family(VK_QUEUE_TRANSFER_BIT | Sparse, 2), family(Sparse, 1)}, true, 3, true, 2, true, 0, 1, 2, 0},
        };
        for (const auto& test : windowCases) check(test);
        const std::vector<HeadsetCase> headsetCases{
            {"one queue", {family(Graphics | Sparse, 1)}, false, 1, false, 0, false, false, 0},
            {"two queues, the headset before the presentation queue", {family(Graphics | Sparse, 2)}, false, 2, true, 1, false, false, 0},
            {"two queues, the headset before the settle queue", {family(Graphics | Sparse, 2)}, true, 2, true, 1, false, false, 0},
            {"two queues and settle on another family", {family(Graphics | Sparse, 2), family(VK_QUEUE_TRANSFER_BIT, 1)}, true, 2, true, 1, false, true, 1},
            {"sixteen queues", {family(Graphics | Sparse, 16)}, true, 4, true, 3, true, true, 0},
        };
        for (const auto& test : headsetCases) check(test);
        constexpr VkQueueFlags Transfer = VK_QUEUE_TRANSFER_BIT;
        const std::vector<TransferCase> transferCases{
            {"a transfer-only family", {family(Graphics | Sparse, 16), family(Transfer, 2), family(VK_QUEUE_COMPUTE_BIT | Transfer, 8)}, true, true, 1, 0},
            {"a transfer-only family that also binds", {family(Graphics, 16), family(Transfer | Sparse, 2)}, true, true, 1, 1},
            {"a transfer-only family listed after a compute family", {family(Graphics, 16), family(VK_QUEUE_COMPUTE_BIT | Transfer, 8), family(Transfer, 1)}, true, true, 2, 0},
            {"only graphics and compute families", {family(Graphics, 16), family(VK_QUEUE_COMPUTE_BIT | Transfer, 8)}, true, false, 0, 0},
            {"one family", {family(Graphics, 1)}, true, false, 0, 0},
            {"settle took the one queue of the transfer family", {family(Graphics, 1), family(Transfer, 1)}, true, false, 0, 0},
            {"settle took the first queue of the transfer family", {family(Graphics, 1), family(Transfer, 2)}, true, true, 1, 1},
            {"settle and sparse took two queues of the transfer family", {family(Graphics, 1), family(Transfer | Sparse, 2)}, true, false, 0, 0},
            {"settle and sparse took two of three queues", {family(Graphics, 1), family(Transfer | Sparse, 3)}, true, true, 1, 2},
            {"no settles, a one-queue transfer family", {family(Graphics, 1), family(Transfer, 1)}, false, true, 1, 0},
        };
        for (const auto& test : transferCases) check(test);
        std::puts("device queue plan tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
