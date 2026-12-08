#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/Recipe.hpp"
#include "VulkanTestDevice.hpp"
#include <exception>
#include <future>
#include <iostream>
#include <latch>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static std::shared_ptr<DrawEntry> Insert(std::uint64_t key, std::uint32_t wordOffset = 0) {
        auto variant = std::make_shared<DispatchVariant>();
        variant->words = {static_cast<std::uint32_t>(key) + wordOffset};
        std::vector<std::shared_ptr<DispatchVariant>> stages{variant};
        auto& driver = Driver::Get();
        driver.insertDrawEntry(key, stages, nullptr);
        std::lock_guard lock(driver.drawCacheMutex);
        return driver.drawCache.at(key);
    }

    static void Attach(std::uint64_t key, const std::shared_ptr<DrawEntry>& entry, std::size_t targetCount, std::size_t rank = 0) {
        auto recipe = std::make_shared<DrawRecipe>();
        recipe->targets.resize(targetCount);
        recipe->targetViews.resize(targetCount);
        recipe->key.resize(targetCount);
        Driver::Get().attachDrawRecipe(key, {entry->stages.front().at(rank)}, std::move(recipe), entry);
    }

    static std::shared_ptr<DrawEntry> Promote(std::uint64_t key) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.drawCacheMutex);
        auto& entry = driver.drawCache.at(key);
        const std::size_t ranks[]{1};
        const std::shared_ptr<DispatchVariant> matched[]{entry->stages.front().at(1)};
        driver.promoteDrawEntry(entry, ranks, matched);
        return entry;
    }

    static void Erase(std::uint64_t key) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.drawCacheMutex);
        const auto entry = driver.drawCache.at(key);
        driver.eraseDrawEntry(key, entry);
    }
};

}

int main(int argc, char** argv) {
    using AgcDriver::DriverDetail::Driver;
    using AgcDriver::DriverDetail::DriverTestAccess;
    using AgcDriver::Graphics::Require;
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc == 2 && std::string_view(argv[1]) == "--byte-budget") {
            DriverTestAccess::Insert(1);
            const auto second = DriverTestAccess::Insert(2);
            Require(Driver::Get().DrawCacheSize().entries == 2, "the cache must start below the byte budget");
            DriverTestAccess::Attach(2, second, 4096);
            Require(Driver::Get().DrawCacheSize().entries == 1, "attachment did not evict the oldest entry over the byte budget");
            DriverTestAccess::Erase(2);
            Require(Driver::Get().DrawCacheSize().variantBytes == 0, "an empty draw cache retains a recipe charge");
            return 0;
        }
        Require(argc == 1, "unexpected draw recipe capacity test argument");
        Require(Driver::DrawCacheEntries() == 1, "the test needs APS5_DRAW_CACHE_ENTRIES=1");
        const auto charge = [](std::size_t entries) {
            const auto footprint = Driver::Get().DrawCacheSize();
            Require(footprint.entries == entries, "unexpected draw cache entry count");
            Require(footprint.variantBytes <= Driver::DrawCacheBytes(), "draw cache charges exceed the budget");
            return footprint.variantBytes;
        };
        const auto first = DriverTestAccess::Insert(1);
        const auto base = charge(1);
        DriverTestAccess::Attach(1, first, 4096);
        const auto large = charge(1);
        Require(large > base, "attaching a recipe did not charge its bytes");
        DriverTestAccess::Attach(1, first, 1);
        const auto small = charge(1);
        Require(small > base && small < large, "replacing a recipe did not update its charge");
        const auto replacement = DriverTestAccess::Insert(1);
        Require(charge(1) == small, "replacing an entry changed the charge of its retained recipe");
        DriverTestAccess::Attach(1, first, 4096);
        Require(charge(1) == small, "attaching to a replaced entry changed the draw cache charge");
        const auto second = DriverTestAccess::Insert(2);
        Require(charge(1) == base, "evicting a draw entry did not refund its recipe");
        DriverTestAccess::Attach(1, replacement, 4096);
        Require(charge(1) == base, "attaching to an evicted entry changed the draw cache charge");
        DriverTestAccess::Attach(2, second, 4096);
        const auto beforePromotion = DriverTestAccess::Insert(2, 1);
        const auto promotedCharge = charge(1);
        const auto promoted = DriverTestAccess::Promote(2);
        Require(charge(1) == promotedCharge, "promoting a variant changed the charge of its retained recipe");
        DriverTestAccess::Attach(2, beforePromotion, 1);
        Require(charge(1) == promotedCharge, "attaching to an entry detached by promotion changed the charge");
        std::latch ready(2);
        auto other = std::async(std::launch::async, [&] {
            ready.arrive_and_wait();
            DriverTestAccess::Attach(2, promoted, 4096, 1);
        });
        ready.arrive_and_wait();
        DriverTestAccess::Attach(2, promoted, 4096, 0);
        other.get();
        Require(promoted->recipes.load()->size() == 2, "concurrent attachments lost a recipe");
        Require(charge(1) > promotedCharge + 4096 * sizeof(std::uint32_t), "the draw cache did not charge both recipes");
        DriverTestAccess::Erase(2);
        Require(charge(0) == 0, "an empty draw cache retains a recipe charge");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "draw recipe capacity: " << error.what() << '\n';
        return 1;
    }
}
