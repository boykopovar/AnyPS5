#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_WINDOWSMAPPINGS_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_WINDOWSMAPPINGS_HPP

#ifdef _WIN32
#include <windows.h>
#include "GuestArena.hpp"
#include "HostThreadSlot.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>

namespace GuestArena {

class WindowsMappings {
public:
    enum class Collection { All, Armed, Fresh };

    static void SetArmGate(bool (*gate)()) {
        armGate.store(gate, std::memory_order_release);
    }

    static void SetArmHook(void (*hook)(std::uintptr_t block)) {
        armHook.store(hook, std::memory_order_release);
    }

    static WindowsMappings& Get() {
        static auto* mappings = new WindowsMappings;
        return *mappings;
    }

#ifdef APS5_COUNT_MAPPING_QUERIES
    static std::uint64_t MemoryQueries() {
        return queries.load(std::memory_order_relaxed);
    }

    static std::uint64_t KnownZeroLocks() {
        return knownZeroLocks.load(std::memory_order_relaxed);
    }

    bool ResidentRunHasNoAccess(std::uintptr_t address) {
        std::lock_guard lock(mutex);
        const auto next = residentRuns.upper_bound(address);
        if (next == residentRuns.begin()) return false;
        const auto run = std::prev(next);
        return address < run->second.end && run->second.hasNoAccess;
    }

    void UseLargeZeroViews(bool use) {
        std::lock_guard lock(mutex);
        largeZeroViews = use;
    }

    void UseShortcuts(bool use) {
        std::lock_guard lock(mutex);
        shortcuts = use;
    }
#endif

    void* Reserve(void* address, std::size_t bytes) {
        return allocate(GetCurrentProcess(), address, bytes, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0);
    }

    std::vector<std::pair<std::uintptr_t, std::size_t>> Commit(void* address, std::size_t bytes, DWORD protection, std::size_t granule, bool watched) {
        if (granule == 0) throw std::invalid_argument("guest memory commit granule is zero");
        std::vector<std::pair<std::uintptr_t, std::size_t>> created;
        std::unique_lock lock(mutex);
        waitForFences(lock, reinterpret_cast<std::uintptr_t>(address), reinterpret_cast<std::uintptr_t>(address) + bytes);
        collectableRanges.clear();
        disown(reinterpret_cast<std::uintptr_t>(address), reinterpret_cast<std::uintptr_t>(address) + bytes);
        const DWORD flags = MEM_RESERVE | MEM_COMMIT | MEM_REPLACE_PLACEHOLDER | (watched ? MEM_WRITE_WATCH : 0);
        const auto cut = [](std::uintptr_t at, std::size_t size, const char* operation) {
            if (!VirtualFree(reinterpret_cast<void*>(at), size, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail(operation);
        };
        const auto replace = [&](std::uintptr_t at, std::size_t size) {
            if (!allocate(GetCurrentProcess(), reinterpret_cast<void*>(at), size, flags, protection, nullptr, 0)) fail("replace guest placeholder with private memory");
            privateAllocations.emplace(at, at + size);
            if (watched) markZero(at, at + size);
            if (!created.empty() && created.back().first + created.back().second == at) created.back().second += size;
            else created.emplace_back(at, size);
        };
        const auto end = reinterpret_cast<std::uintptr_t>(address) + bytes;
        for (auto cursor = reinterpret_cast<std::uintptr_t>(address); cursor < end;) {
            const auto memory = query(cursor);
            const auto regionEnd = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
            const auto stop = std::min(end, regionEnd);
            if (memory.State == MEM_RESERVE && std::min(end, cursor + granule) <= regionEnd) {
                privateAllocations.erase(privateAllocations.lower_bound(cursor), privateAllocations.lower_bound(stop));
                forgetClean(cursor, stop);
                forgetArmed(cursor, stop);
                const auto holder = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
                if (holder != cursor) cut(holder, cursor - holder, "split guest placeholder prefix");
                if (stop != regionEnd) cut(cursor, stop - cursor, "split guest placeholder suffix");
                while (cursor < stop && std::min(end, cursor + granule) <= stop) {
                    const auto size = std::min(end, cursor + granule) - cursor;
                    if (cursor + size != stop) cut(cursor, size, "split guest placeholder suffix");
                    replace(cursor, size);
                    cursor += size;
                }
                continue;
            }
            if (memory.State == MEM_RESERVE) {
                const auto limit = std::min(end, cursor + granule);
                auto placeholderEnd = stop;
                while (placeholderEnd < limit) {
                    const auto next = query(placeholderEnd);
                    if (next.State != MEM_RESERVE) break;
                    placeholderEnd = reinterpret_cast<std::uintptr_t>(next.BaseAddress) + next.RegionSize;
                }
                const auto size = std::min(limit, placeholderEnd) - cursor;
                reset(cursor, size);
                replace(cursor, size);
                cursor += size;
            } else {
                if (memory.State != MEM_COMMIT) throw std::runtime_error("guest memory is not committed");
                for (auto mapped = views.lower_bound(cursor & ~(pageBytes - 1)); mapped != views.end() && mapped->first < stop; ++mapped) {
                    mapped->second.protection = protection;
                    mapped->second.armed = 0;
                    invalidate(mapped->first, mapped->second);
                }
                updateResidentNoAccess(cursor & ~(pageBytes - 1), stop, protection);
                DWORD previous;
                if (!VirtualProtect(reinterpret_cast<void*>(cursor), stop - cursor, protection, &previous)) fail("protect guest memory");
                cursor = stop;
            }
        }
        return created;
    }

    void Reset(void* address, std::size_t bytes) {
        std::unique_lock lock(mutex);
        waitForFences(lock, reinterpret_cast<std::uintptr_t>(address), reinterpret_cast<std::uintptr_t>(address) + bytes);
        reset(reinterpret_cast<std::uintptr_t>(address), bytes);
    }

    void MapZero(void* address, std::size_t bytes) {
        std::unique_lock lock(mutex);
        waitForFences(lock, reinterpret_cast<std::uintptr_t>(address), reinterpret_cast<std::uintptr_t>(address) + bytes);
        if (zeroSection == nullptr && (zeroSection = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READONLY, 0, static_cast<DWORD>(zeroViewBytes), nullptr)) == nullptr) fail("create the read-only zero guest pages");
        const auto start = reinterpret_cast<std::uintptr_t>(address);
        const auto end = start + bytes;
        reset(start, bytes);
        const auto largest = largeZeroViews ? zeroViewBytes : pageBytes;
        for (auto cursor = start; cursor < end;) {
            const auto size = std::min(end - cursor, largest - cursor % largest);
            if (size != end - cursor && !VirtualFree(reinterpret_cast<void*>(cursor), size, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("split the placeholder for a read-only zero guest view");
            mapZeroView(cursor, size);
            remember(zeroViews, cursor, cursor + size);
            cursor += size;
        }
    }

    void Map(void* address, std::size_t bytes, HANDLE section, std::uint64_t offset, DWORD protection, bool watched = false, bool resident = false, DWORD viewProtection = PAGE_EXECUTE_READWRITE, std::size_t sectionBytes = SIZE_MAX, std::vector<std::pair<std::uintptr_t, std::size_t>>* createdPrivate = nullptr) {
        if (sectionBytes < bytes && (resident || sectionBytes == 0 || bytes - sectionBytes >= pageBytes)) throw std::runtime_error("shared guest mapping extends a whole page past its section");
        std::unique_lock lock(mutex);
        waitForFences(lock, reinterpret_cast<std::uintptr_t>(address), reinterpret_cast<std::uintptr_t>(address) + bytes);
        collectableRanges.clear();
        auto cursor = reinterpret_cast<std::uintptr_t>(address);
        if (createdPrivate != nullptr) createdPrivate->reserve(createdPrivate->size() + bytes / pageBytes);
        reset(cursor, bytes);
        if (resident) watchResident = watched;
        const auto key = reinterpret_cast<std::uintptr_t>(section);
        const auto owned = ownedSection(section);
        const auto slotOf = [&](std::size_t done) -> const std::shared_ptr<Physical>& {
            auto& slot = physical[std::make_pair(key, offset + done)];
            if (!slot) slot = std::make_shared<Physical>();
            return slot;
        };
        const auto pageOf = [](Physical& slot) {
            auto shared = slot.page.lock();
            if (!shared) {
                shared = std::make_shared<SharedPage>();
                shared->comparedWhenShared = slot.comparedWhenShared;
                slot.page = shared;
            }
            return shared;
        };
        const auto single = [&](std::size_t done) {
            if (!resident || residentRun(key, offset + done) != residentRuns.end()) return false;
            const auto found = physical.find(std::make_pair(key, offset + done));
            if (found == physical.end()) return true;
            const auto shared = found->second->page.lock();
            return !found->second->stored && (!shared || shared->aliases.empty());
        };
        const bool perPage = !resident && sectionBytes == SIZE_MAX;
        if (perPage) commitSection(section, offset, bytes);
        for (std::size_t done = 0; done < bytes;) {
            const auto base = cursor + done;
            if (single(done)) {
                auto runBytes = pageBytes;
                while (done + runBytes < bytes && (base + runBytes) % chunkBytes != 0 && single(done + runBytes)) runBytes += pageBytes;
                takeFront(base, runBytes, bytes - done);
                commitResident(base, runBytes);
                if (createdPrivate != nullptr) {
                    if (!createdPrivate->empty() && createdPrivate->back().first + createdPrivate->back().second == base) createdPrivate->back().second += runBytes;
                    else createdPrivate->emplace_back(base, runBytes);
                }
                const auto run = residentRuns.emplace(base, Run{base + runBytes, {}, static_cast<std::uint32_t>(runBytes >> 12), key, offset + done}).first;
                run->second.watched = watchResident;
                run->second.hasNoAccess = protection == PAGE_NOACCESS;
                residentIndex.emplace(std::make_pair(key, offset + done), run);
                for (std::size_t at = 0; at < runBytes; at += pageBytes) {
                    bool compared = false;
                    if (const auto found = physical.find(std::make_pair(key, offset + done + at)); found != physical.end()) {
                        const auto& slot = *found->second;
                        if (slot.saved) {
                            std::memcpy(reinterpret_cast<void*>(base + at), slot.saved->bytes + slot.savedOffset, pageBytes);
                            forgetZero(base + at, base + at + pageBytes);
                        }
                        compared = slot.comparedWhenShared;
                        physical.erase(found);
                    }
                    views.emplace(base + at, View{nullptr, protection, {}, 0, compared, 0, owned, offset + done + at, 0, 0, true});
                }
                forgetClean(base, base + runBytes);
                remember(freshRanges, base, base + runBytes);
                DWORD previous;
                if (protection != PAGE_READWRITE && !VirtualProtect(reinterpret_cast<void*>(base), runBytes, protection, &previous)) fail("protect resident guest pages");
                done += runBytes;
                continue;
            }
            if (sectionBytes != SIZE_MAX) {
                if (const auto run = residentRun(key, offset + done); run != residentRuns.end()) demote(run->first);
                const auto slot = slotOf(done);
                const auto shared = pageOf(*slot);
                for (const auto alias : shared->aliases) {
                    if (views.at(alias).readTrapped != 0) throw std::runtime_error("cannot map an alias onto a read-trapped shared guest page");
                    views.at(alias).aliasDemoted = false;
                }
                const auto viewBytes = std::min(pageBytes, sectionBytes - done);
                split(base, pageBytes);
                mapShared(base, section, offset + done, protection, viewProtection, viewBytes);
                slot->stored = true;
                shared->aliases.push_back(base);
                shared->aliasStamp = aliasSerial.fetch_add(1, std::memory_order_acq_rel) + 1;
                const auto created = views.emplace(base, View{shared, protection, {}, 0, false, 0, owned, offset + done, 0, 0, false, slot, hostPages(viewBytes)}).first;
                created->second.fileBacked = true;
                fenceNewView(base);
                if (shared->comparedWhenShared) created->second.unreported = allSubpages;
                remember(freshRanges, base, base + pageBytes);
                invalidate(*shared);
                done += pageBytes;
                continue;
            }
            std::vector<std::pair<std::shared_ptr<Physical>, std::shared_ptr<SharedPage>>> pages;
            pages.reserve((bytes - done) / pageBytes);
            auto runBytes = std::size_t{0};
            bool stored = shortcuts;
            do {
                if (const auto run = residentRun(key, offset + done + runBytes); run != residentRuns.end()) demote(run->first);
                const auto slot = slotOf(done + runBytes);
                const auto shared = pageOf(*slot);
                for (const auto alias : shared->aliases) {
                    if (views.at(alias).readTrapped != 0) throw std::runtime_error("cannot map an alias onto a read-trapped shared guest page");
                    views.at(alias).aliasDemoted = false;
                }
                stored = stored && slot->stored;
                pages.emplace_back(slot, shared);
                runBytes += pageBytes;
            } while (done + runBytes < bytes && !single(done + runBytes));
            if (!perPage && !stored) commitSection(section, offset + done, runBytes);
            takeFront(base, runBytes, bytes - done);
            mapRun(base, runBytes, section, offset + done);
            DWORD previous;
            if (!VirtualProtect(reinterpret_cast<void*>(base), runBytes, protection, &previous)) fail("protect shared guest pages");
            if (verifyShortcuts && !perPage && stored) requireCommitted(base, runBytes);
            collectableRanges.clear();
            for (std::size_t at = 0; at < runBytes; at += pageBytes) {
                auto& [slot, shared] = pages[at / pageBytes];
                slot->stored = true;
                shared->aliases.push_back(base + at);
                shared->aliasStamp = aliasSerial.fetch_add(1, std::memory_order_acq_rel) + 1;
                invalidate(*shared);
                const auto created = views.emplace(base + at, View{std::move(shared), protection, {}, 0, false, 0, owned, offset + done + at, 0, 0, false, std::move(slot)}).first;
                if (created->second.page->comparedWhenShared) created->second.unreported = allSubpages;
                fenceNewView(base + at);
            }
            remember(freshRanges, base, base + runBytes);
            done += runBytes;
        }
    }

    void SetProtection(std::uintptr_t address, std::size_t bytes, DWORD protection) {
        std::unique_lock lock(mutex);
        waitForFences(lock, address, address + bytes);
        disown(address, address + bytes);
        reopenPartialArmed(address, address + bytes);
        forgetArmed(address, address + bytes);
        collectableRanges.clear();
        for (auto it = views.lower_bound(address); it != views.end() && it->first < address + bytes; ++it) {
            it->second.protection = protection;
            it->second.armed = 0;
            invalidate(it->first, it->second);
        }
        updateResidentNoAccess(address, address + bytes, protection);
    }

    void Pin(std::uintptr_t address, std::size_t bytes) {
        std::unique_lock lock(mutex);
        waitForFences(lock, address, address + bytes);
        disown(address, address + bytes);
        openArmed(address, address + bytes);
        ownedPins.emplace(address, address + bytes);
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < address + bytes; ++it) {
            if (it->second.resident) {
                if (it->second.armed != 0) resumeResidentWrites(it->first);
                ++it->second.pins;
                invalidate(it->first, it->second);
                continue;
            }
            auto& page = *it->second.page;
            ++page.pins;
            for (const auto alias : page.aliases) {
                auto& view = views.at(alias);
                if (view.armed == 0) continue;
                const auto protectMask = static_cast<std::uint8_t>(view.armed & ~view.readTrapped);
                if (protectMask != 0) protectSubpages(alias, protectMask, view.protection, "pin shared guest page writable", view.viewBytes);
                view.armed = 0;
            }
            invalidate(page);
        }
    }

    void Unpin(std::uintptr_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        disown(address, address + bytes);
        eraseOwnedRange(ownedPins, address, address + bytes);
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < address + bytes; ++it) {
            auto& pins = it->second.resident ? it->second.pins : it->second.page->pins;
            if (pins != 0) --pins;
            invalidate(it->first, it->second);
        }
    }

    void SetArmResident(bool on) {
        std::lock_guard lock(mutex);
        armResidentFlag().store(on, std::memory_order_relaxed);
        if (on) return;
        for (const auto& [start, run] : residentRuns) resumeResidentWrites(start, false);
    }

    void CompareWhenShared(std::uintptr_t address, std::size_t bytes, bool residentOnly = false) {
        std::unique_lock lock(mutex);
        waitForFences(lock, address, address + bytes);
        collectableRanges.clear();
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < address + bytes; ++it) {
            if (residentOnly && !it->second.resident && !it->second.aliasDemoted) continue;
            if (it->second.resident) {
                it->second.comparedWhenShared = true;
                continue;
            }
            auto& page = *it->second.page;
            const bool marked = page.comparedWhenShared;
            page.comparedWhenShared = true;
            it->second.slot->comparedWhenShared = true;
            for (const auto alias : page.aliases) {
                auto& view = views.at(alias);
                if (view.resident) continue;
                if (!marked) view.unreported = allSubpages;
                if (view.armed == 0) continue;
                const auto protectMask = static_cast<std::uint8_t>(view.armed & ~view.readTrapped);
                if (protectMask != 0) protectSubpages(alias, protectMask, view.protection, "stop arming a compared shared page", view.viewBytes);
                view.armed = 0;
            }
        }
    }

    void ComparedPages(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool unreported) {
        std::lock_guard lock(mutex);
        const auto capacity = *count;
        *count = 0;
        const auto end = address + bytes;
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < end; ++it) {
            auto& view = it->second;
            if (view.resident || !view.page->comparedWhenShared) continue;
            const auto listed = static_cast<std::uint8_t>(subpagesOf(it->first, address, end) & (unreported ? view.unreported : allSubpages));
            for (std::size_t sub = 0; sub < subpages; ++sub) {
                const auto bit = static_cast<std::uint8_t>(1u << sub);
                if ((listed & bit) == 0) continue;
                if (*count == capacity) return;
                pages[(*count)++] = reinterpret_cast<void*>(it->first + sub * subpageBytes);
                if (unreported) view.unreported &= static_cast<std::uint8_t>(~bit);
            }
        }
    }

    bool HandleWrite(std::uintptr_t address) {
        if (mutex.HeldByThisThread()) return false;
        std::unique_lock lock(mutex);
        const auto base = address & ~(pageBytes - 1);
        waitForFences(lock, address, address + 1);
        const auto found = views.find(base);
        if (const auto block = address & ~(ownedBlockBytes - 1); !armedPrivate.empty() && (found == views.end() || found->second.resident)) {
            if (const auto armed = armedPrivate.find(block); armed != armedPrivate.end()) {
                if (armed->second.armed != 0) {
                    ownedPending[block] |= static_cast<std::uint16_t>(std::uint16_t{1} << ((address - block) / 4096));
                    openArmedBlock(block, armed->second);
                    if (armed->second.faults < ArmFaultLimit) ++armed->second.faults;
                    return true;
                }
                const auto memory = query(address);
                if (memory.State == MEM_COMMIT && (memory.Protect & 0xffu) == PAGE_READWRITE) return true;
            }
        }
        if (found == views.end() || !writable(found->second.protection)) return false;
        auto& view = found->second;
        if (view.resident) {
            if ((view.armed & subpagesOf(base, address, address + 1)) != 0) {
                resumeResidentWrites(base);
                return true;
            }
            const auto memory = query(address);
            return memory.State == MEM_COMMIT && writable(memory.Protect & 0xffu);
        }
        const auto written = subpagesOf(base, address, address + 1);
        if ((view.readTrapped & written) != 0) return true;
        invalidate(*view.page, written);
        if (OwnStores::Get() == 0) {
            for (std::size_t sub = 0; sub < subpages; ++sub) {
                if ((written & (1u << sub)) != 0) view.page->stored[sub] = view.page->generation[sub];
            }
        }
        protectSubpages(base, written, view.protection, "resume shared memory write", view.viewBytes);
        view.armed &= static_cast<std::uint8_t>(~written);
        return true;
    }

    bool HandleRead(std::uintptr_t address) {
        if (mutex.HeldByThisThread()) return false;
        std::lock_guard lock(mutex);
        if (!views.contains(address & ~(pageBytes - 1)) && rangeEnd(zeroViews, address) == 0) return false;
        return readable(query(address));
    }

    MEMORY_BASIC_INFORMATION QuerySettled(std::uintptr_t address) {
        std::lock_guard lock(mutex);
        return query(address);
    }

    bool ReadSettled(std::uintptr_t source, void* destination, std::size_t bytes) {
        std::lock_guard lock(mutex);
        if (!readable(query(source))) return false;
        SIZE_T copied = 0;
        return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(source), destination, bytes, &copied) != 0 && copied == bytes;
    }

    bool ResidentSpan(std::uintptr_t address, std::size_t bytes, std::uintptr_t* start, std::uintptr_t* end) {
        std::lock_guard lock(mutex);
        auto run = residentRuns.upper_bound(address);
        if (run != residentRuns.begin() && std::prev(run)->second.end > address) --run;
        if (run == residentRuns.end() || run->first >= address + bytes) return false;
        *start = run->first;
        for (; run != residentRuns.end() && run->first < address + bytes; ++run) *end = run->second.end;
        return true;
    }

    bool TrapFenceSpan(std::uintptr_t address, std::size_t bytes, std::uintptr_t* start, std::uintptr_t* end) {
        if (bytes == 0) return false;
        std::lock_guard lock(mutex);
        bool found = false;
        auto lo = address;
        auto hi = address + bytes;
        auto run = residentRuns.upper_bound(address);
        if (run != residentRuns.begin() && std::prev(run)->second.end > address) --run;
        for (; run != residentRuns.end() && run->first < address + bytes; ++run) {
            lo = found ? std::min(lo, run->first) : std::min(lo, run->first);
            hi = std::max(hi, run->second.end);
            found = true;
        }
        std::uintptr_t lastAlloc = 0;
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < address + bytes; ++it) {
            if (it->second.resident) continue;
            const auto memory = query(it->first);
            if (memory.State == MEM_FREE || memory.Type != MEM_MAPPED) continue;
            const auto allocBase = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
            if (allocBase == lastAlloc) continue;
            lastAlloc = allocBase;
            const auto parts = viewParts(allocBase);
            if (parts.empty()) continue;
            lo = std::min(lo, allocBase);
            hi = std::max(hi, parts.back().end);
            found = true;
        }
        if (found) {
            *start = lo;
            *end = hi;
        }
        return found;
    }

    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> ResidentRunsOfSection(HANDLE section, std::uint64_t offset, std::size_t bytes) {
        std::lock_guard lock(mutex);
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
        const auto key = reinterpret_cast<std::uintptr_t>(section);
        for (std::size_t done = 0; done < bytes;) {
            const auto run = residentRun(key, offset + done);
            if (run == residentRuns.end()) {
                done += pageBytes;
                continue;
            }
            runs.emplace_back(run->first, run->second.end);
            done += run->second.end - run->first - (offset + done - run->second.offset);
        }
        return runs;
    }

    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> SectionTrapRuns(HANDLE section, std::uint64_t offset, std::size_t bytes) {
        std::lock_guard lock(mutex);
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
        const auto key = reinterpret_cast<std::uintptr_t>(section);
        for (std::size_t done = 0; done < bytes;) {
            const auto run = residentRun(key, offset + done);
            if (run != residentRuns.end()) {
                runs.emplace_back(run->first, run->second.end);
                done += run->second.end - run->first - (offset + done - run->second.offset);
                continue;
            }
            if (const auto found = physical.find(std::make_pair(key, offset + done)); found != physical.end()) {
                if (const auto shared = found->second->page.lock()) {
                    for (const auto alias : shared->aliases) runs.emplace_back(alias, alias + pageBytes);
                }
            }
            done += pageBytes;
        }
        if (runs.size() > 1) {
            std::sort(runs.begin(), runs.end());
            std::size_t out = 0;
            for (const auto& interval : runs) {
                if (out > 0 && interval.first <= runs[out - 1].second) runs[out - 1].second = std::max(runs[out - 1].second, interval.second);
                else runs[out++] = interval;
            }
            runs.resize(out);
        }
        return runs;
    }

    bool ForgetSection(HANDLE section) {
        std::lock_guard lock(mutex);
        const auto key = reinterpret_cast<std::uintptr_t>(section);
        ownedSections.erase(key);
        const auto first = physical.lower_bound(std::make_pair(key, std::uint64_t{0}));
        const auto last = physical.lower_bound(std::make_pair(key + 1, std::uint64_t{0}));
        bool blank = std::none_of(first, last, [](const auto& entry) { return entry.second->stored || !entry.second->page.expired(); });
        physical.erase(first, last);
        for (auto run = residentIndex.lower_bound(std::make_pair(key, std::uint64_t{0})); run != residentIndex.end() && run->first.first == key; run = residentIndex.erase(run)) blank = false;
        return blank;
    }

    std::uint64_t Replacements() const noexcept { return mutex.Replacements(); }

    bool ReplacedSince(std::uint64_t replacements) {
        std::lock_guard lock(mutex);
        return mutex.Replacements() != replacements;
    }

    bool BeginHostWrite(std::uintptr_t address, std::size_t bytes, bool store = true) {
        std::unique_lock lock(mutex);
        const auto end = address + bytes;
        if (store) waitForPointerImports(lock, address, end);
        const auto first = views.lower_bound(address & ~(pageBytes - 1));
        for (auto it = first; it != views.end() && it->first < end; ++it) {
            if (writable(it->second.protection)) continue;
            if (store) hostStoresEnded.fetch_add(1, std::memory_order_release);
            return false;
        }
        disown(address, end);
        openArmed(address, end);
        forgetZero(address, end);
        for (auto it = first; it != views.end() && it->first < end; ++it) {
            auto& view = it->second;
            const auto written = subpagesOf(it->first, address, end);
            if (store) invalidate(it->first, view, written);
            else if (view.resident) forgetClean(it->first, it->first + pageBytes);
            const auto opened = static_cast<std::uint8_t>((store || view.resident) ? view.armed & written : 0);
            if (opened == 0) continue;
            const auto protectMask = static_cast<std::uint8_t>(opened & ~view.readTrapped);
            if (protectMask != 0) protectSubpages(it->first, protectMask, view.protection, "open shared memory to a host write", view.viewBytes, &view.armed);
            view.armed &= static_cast<std::uint8_t>(~opened);
        }
        const auto access = ownedHostAccess.emplace(address, end);
        if (store) {
            try {
                ownedHostStores.emplace(address, end);
            } catch (...) {
                ownedHostAccess.erase(access);
                throw;
            }
        }
        for (auto it = first; it != views.end() && it->first < end; ++it) {
            auto& view = it->second;
            if (store) ++view.hostWrites;
            else {
                ++view.hostImports;
                if (view.resident) markImported(it->first);
            }
        }
        return true;
    }

    void EndHostWrite(std::uintptr_t address, std::size_t bytes, bool store = true) {
        std::lock_guard lock(mutex);
        const auto end = address + bytes;
        disown(address, end);
        eraseOwnedRange(ownedHostAccess, address, end);
        if (store) {
            eraseOwnedRange(ownedHostStores, address, end);
            hostStoresEnded.fetch_add(1, std::memory_order_release);
        }
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < end; ++it) {
            if (store) --it->second.hostWrites;
            else --it->second.hostImports;
            if (store) invalidate(it->first, it->second, subpagesOf(it->first, address, end));
            else if (it->second.resident) forgetClean(it->first, it->first + pageBytes);
        }
    }

    std::uint64_t HostStoresEnded() const noexcept { return hostStoresEnded.load(std::memory_order_acquire); }

    bool HostStoresOverlap(std::uintptr_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        if (ownedHostStores.empty() && waitingHostStores.empty()) return false;
        return hostStoresOverlap({{address, address + bytes}}) || hostStoresOverlap(pointerImportSpans(address, address + bytes));
    }

    bool BeginPointerImport(std::uintptr_t address, std::size_t bytes, bool fence = false) {
        std::lock_guard lock(mutex);
        const auto end = address + bytes;
        auto spans = pointerImportSpans(address, end);
        if (hostStoresOverlap(spans)) return false;
        openPointerImports.push_back({GetCurrentThreadId(), address, end, std::move(spans), fence});
        if (!fence) return true;
        try {
            fencePages(address, end);
        } catch (...) {
            openPointerImports.pop_back();
            pointerImportsDone.notify_all();
            throw;
        }
        return true;
    }

    void EndPointerImport(std::uintptr_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        const auto thread = GetCurrentThreadId();
        const auto end = address + bytes;
        const auto found = std::find_if(openPointerImports.rbegin(), openPointerImports.rend(), [&](const PointerImport& open) { return open.thread == thread && open.address == address && open.end == end; });
        if (found == openPointerImports.rend()) return;
        const bool fence = found->fence;
        openPointerImports.erase(std::next(found).base());
        pointerImportsDone.notify_all();
        if (fence) unfencePages(address, end);
    }

    static std::vector<bool> TouchedPages(std::uintptr_t start, std::size_t pages, void* const* written, std::size_t count) {
        std::vector<bool> touched(pages);
        for (std::size_t index = 0; index < count; ++index) {
            const auto page = (reinterpret_cast<std::uintptr_t>(written[index]) - start) / pageBytes;
            if (page < pages) touched[page] = true;
        }
        return touched;
    }

    void markImported(std::uintptr_t page) {
        const auto next = residentRuns.upper_bound(page);
        if (next == residentRuns.begin()) return;
        const auto run = std::prev(next);
        if (page < run->second.end) run->second.imported = true;
    }

    bool Aliasable(std::uintptr_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        if (bytes == 0 || address % pageBytes != 0 || bytes % pageBytes != 0) return false;
        const auto end = address + bytes;
        auto page = address;
        for (auto it = views.lower_bound(address); page < end; ++it, page += pageBytes) {
            if (it == views.end() || it->first != page || it->second.viewBytes != pageBytes) return false;
            if (it->second.resident ? it->second.comparedWhenShared : it->second.page == nullptr || it->second.page->comparedWhenShared) return false;
            if ((it->second.resident ? it->second.pins : it->second.page->pins) != 0) return false;
            if (!it->second.resident) continue;
            const auto run = std::prev(residentRuns.upper_bound(page));
            if (run->first < address || run->second.end > end) return false;
        }
        return true;
    }

    bool MappedOnce(std::uintptr_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        if (bytes == 0) return false;
        auto page = address & ~(pageBytes - 1);
        for (auto it = views.lower_bound(page); page < address + bytes; ++it, page += pageBytes) {
            if (it == views.end() || it->first != page || it->second.fileBacked) return false;
            if (!it->second.resident && (it->second.page == nullptr || it->second.page->aliases.size() != 1)) return false;
        }
        return true;
    }

    void KeepTracking(std::uintptr_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < address + bytes; ++it) it->second.aliasDemoted = false;
    }

    void* MapAlias(std::uintptr_t address, std::size_t bytes, bool* boundsRefused = nullptr) {
        std::lock_guard lock(mutex);
        if (boundsRefused != nullptr) *boundsRefused = false;
        const auto refuse = [&](const char* reason) {
            char text[192];
            std::snprintf(text, sizeof(text), "read-write alias of shared guest memory 0x%llx+0x%llx: %s", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), reason);
            return std::runtime_error(text);
        };
        if (address % pageBytes != 0 || bytes % pageBytes != 0 || bytes == 0) throw refuse("the range is not made of whole shared pages");
        for (std::size_t done = 0; done < bytes; done += pageBytes) {
            const auto found = views.find(address + done);
            if (found == views.end() || !found->second.resident) continue;
            const auto run = std::prev(residentRuns.upper_bound(address + done));
            if (run->first < address || run->second.end > address + bytes) {
                if (boundsRefused != nullptr) *boundsRefused = true;
                throw refuse("a resident run of direct memory extends outside the range");
            }
            for (auto page = views.find(run->first); page != views.end() && page->first < run->second.end; ++page) {
                if (page->second.hostWrites != 0) return nullptr;
            }
        }
        for (std::size_t done = 0; done < bytes; done += pageBytes) {
            const auto found = views.find(address + done);
            if (found != views.end() && found->second.resident) demote(address + done, true);
        }
        auto view = views.find(address);
        if (view == views.end()) throw refuse("the range does not start at a shared view");
        const auto section = view->second.section;
        const auto offset = view->second.offset;
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        bool contiguous = true;
        for (std::size_t done = 0; done < bytes; done += pageBytes) {
            const auto page = views.find(address + done);
            if (page == views.end()) throw refuse("the range is not a run of shared views");
            if (page->second.viewBytes != pageBytes) throw refuse("a page extends past the end of its file");
            if (page->second.offset != offset + done || (page->second.section != section && !sameSection(page->second.section->handle, section->handle))) contiguous = false;
        }
        if (!contiguous) return mapAliasRuns(address, bytes);
        const auto lead = offset % system.dwAllocationGranularity;
        void* alias = map(section->handle, GetCurrentProcess(), nullptr, offset - lead, lead + bytes, 0, PAGE_READWRITE, nullptr, 0);
        if (alias == nullptr) {
            char text[160];
            std::snprintf(text, sizeof(text), "MapViewOfFile3 of a read-write alias of shared guest memory 0x%llx+0x%llx", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes));
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), text);
        }
        return static_cast<char*>(alias) + lead;
    }

    void UnmapAlias(void* alias) {
        if (alias == nullptr) return;
        {
            std::lock_guard lock(mutex);
            if (const auto found = splitAliases.find(reinterpret_cast<std::uintptr_t>(alias)); found != splitAliases.end()) {
                const auto error = releaseAlias(found->first, found->second);
                splitAliases.erase(found);
                if (error != ERROR_SUCCESS) throw std::system_error(static_cast<int>(error), std::system_category(), "unmap a run of a shared guest alias");
                return;
            }
        }
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        const auto base = reinterpret_cast<std::uintptr_t>(alias) & ~(static_cast<std::uintptr_t>(system.dwAllocationGranularity) - 1);
        if (!unmap(GetCurrentProcess(), reinterpret_cast<void*>(base), 0)) fail("unmap shared guest alias");
    }

    bool ProtectsItself(std::uintptr_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < address + bytes; ++it) {
            const auto& view = it->second;
            if (!view.resident) {
                if (view.aliasDemoted || view.fileBacked || view.page == nullptr || view.page->comparedWhenShared || view.page->aliases.size() != 1 || view.page->fences != 0 || view.page->pins != 0 || !writable(view.protection)) return true;
                continue;
            }
            if (view.aliasDemoted || view.pins != 0) return true;
        }
        return false;
    }

    bool BeginReadTrap(std::uintptr_t first, std::uintptr_t last) {
        std::lock_guard lock(mutex);
        if (last <= first) return false;
        const auto firstView = views.lower_bound(first & ~(pageBytes - 1));
        const bool hasViews = firstView != views.end() && firstView->first < last;
        if (hasViews) {
            for (auto it = firstView; it != views.end() && it->first < last; ++it) {
                const auto& view = it->second;
                if (view.aliasDemoted) return false;
                if (view.resident && view.pins != 0) return false;
                if (!view.resident && (view.fileBacked || view.page == nullptr || view.page->comparedWhenShared || view.page->aliases.size() != 1 || view.page->fences != 0 || view.page->pins != 0 || !writable(view.protection))) return false;
            }
        }
        struct TrapRegion {
            std::uintptr_t start;
            std::uintptr_t stop;
            DWORD protect;
        };
        std::vector<TrapRegion> regions;
        for (auto cursor = first; cursor < last;) {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory) || memory.State != MEM_COMMIT) return false;
            const auto stop = std::min(last, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
            if (memory.Protect != PAGE_READWRITE) {
                bool allowed = false;
                if (hasViews) {
                    const auto found = views.find(cursor & ~(pageBytes - 1));
                    if (found != views.end() && !found->second.resident && found->second.page != nullptr) {
                        const DWORD ro = found->second.protection == PAGE_EXECUTE_READWRITE ? PAGE_EXECUTE_READ : PAGE_READONLY;
                        const auto mask = subpagesOf(found->first, cursor, stop);
                        if (memory.Protect == ro && (found->second.armed & mask) == mask) allowed = true;
                    }
                }
                if (!allowed) return false;
            }
            regions.push_back({cursor, stop, memory.Protect});
            cursor = stop;
        }
        std::size_t protectedCount = 0;
        for (const auto& region : regions) {
            DWORD previous = 0;
            if (!VirtualProtect(reinterpret_cast<void*>(region.start), region.stop - region.start, PAGE_NOACCESS, &previous)) {
                while (protectedCount-- > 0) {
                    const auto& prior = regions[protectedCount];
                    DWORD ignored = 0;
                    VirtualProtect(reinterpret_cast<void*>(prior.start), prior.stop - prior.start, prior.protect, &ignored);
                }
                return false;
            }
            ++protectedCount;
        }
        if (hasViews) {
            for (auto it = firstView; it != views.end() && it->first < last; ++it) {
                const auto mask = subpagesOf(it->first, first, last);
                it->second.readTrapped |= mask;
                it->second.readTrapOpen &= static_cast<std::uint8_t>(~mask);
            }
        }
        return true;
    }

    bool RearmReadTrap(std::uintptr_t first, std::uintptr_t last) {
        std::lock_guard lock(mutex);
        if (last <= first) return true;
        for (auto it = views.lower_bound(first & ~(pageBytes - 1)); it != views.end() && it->first < last; ++it) {
            const auto& view = it->second;
            if (view.resident ? view.pins != 0 : (view.page != nullptr && view.page->pins != 0)) return false;
        }
        struct TrapRegion {
            std::uintptr_t start;
            std::uintptr_t stop;
            DWORD protect;
        };
        std::vector<TrapRegion> regions;
        for (auto cursor = first; cursor < last;) {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory) || memory.State != MEM_COMMIT) return false;
            const auto stop = std::min(last, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
            regions.push_back({cursor, stop, memory.Protect});
            cursor = stop;
        }
        std::size_t protectedCount = 0;
        for (const auto& region : regions) {
            DWORD previous = 0;
            if (!VirtualProtect(reinterpret_cast<void*>(region.start), region.stop - region.start, PAGE_NOACCESS, &previous)) {
                while (protectedCount-- > 0) {
                    const auto& prior = regions[protectedCount];
                    DWORD ignored = 0;
                    VirtualProtect(reinterpret_cast<void*>(prior.start), prior.stop - prior.start, prior.protect, &ignored);
                }
                return false;
            }
            ++protectedCount;
        }
        for (auto it = views.lower_bound(first & ~(pageBytes - 1)); it != views.end() && it->first < last; ++it) {
            it->second.readTrapOpen &= static_cast<std::uint8_t>(~subpagesOf(it->first, first, last));
        }
        return true;
    }

    void EndReadTrap(std::uintptr_t first, std::uintptr_t last, bool restoreProtection) {
        std::lock_guard lock(mutex);
        std::uintptr_t rwStart = 0;
        std::uintptr_t rwEnd = 0;
        const auto flushRw = [&] {
            if (rwEnd <= rwStart) return;
            for (auto at = rwStart; at < rwEnd;) {
                MEMORY_BASIC_INFORMATION memory{};
                if (VirtualQuery(reinterpret_cast<const void*>(at), &memory, sizeof(memory)) != sizeof(memory)) break;
                const auto stop = std::min(rwEnd, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
                if (memory.State == MEM_COMMIT) {
                    DWORD previous = 0;
                    if (!VirtualProtect(reinterpret_cast<void*>(at), stop - at, PAGE_READWRITE, &previous)) fail("restore private guest page after read trap");
                }
                at = stop;
            }
            rwStart = rwEnd = 0;
        };
        for (auto cursor = first; cursor < last;) {
            const auto page = cursor & ~(pageBytes - 1);
            const auto stop = std::min(last, page + pageBytes);
            const auto found = views.find(page);
            if (found != views.end()) {
                auto& view = found->second;
                const auto mask = subpagesOf(page, cursor, stop);
                view.readTrapped &= static_cast<std::uint8_t>(~mask);
                view.readTrapOpen &= static_cast<std::uint8_t>(~mask);
                if (!view.resident && view.page != nullptr) {
                    flushRw();
                    const DWORD ro = view.protection == PAGE_EXECUTE_READWRITE ? PAGE_EXECUTE_READ : PAGE_READONLY;
                    if (view.page->fences != 0 && view.page->pins == 0) {
                        protectSubpages(page, mask, ro, "restore fenced shared guest page after read trap", view.viewBytes);
                    } else {
                        for (std::size_t sub = 0; sub < subpages; ++sub) {
                            const auto bit = static_cast<std::uint8_t>(1u << sub);
                            if ((mask & bit) == 0) continue;
                            if (!restoreProtection && (view.armed & bit) == 0) continue;
                            const DWORD prot = (view.armed & bit) != 0 ? ro : view.protection;
                            protectSubpages(page, bit, prot, "restore shared guest page after read trap", view.viewBytes);
                        }
                    }
                    cursor = stop;
                    continue;
                }
            }
            if (restoreProtection) {
                if (rwEnd != cursor) {
                    flushRw();
                    rwStart = cursor;
                }
                rwEnd = stop;
            }
            cursor = stop;
        }
        flushRw();
    }

    bool OpenReadTrapBypass(std::uintptr_t page) {
        const auto act = [&]() -> bool {
            const auto base = page & ~(pageBytes - 1);
            const auto found = views.find(base);
            DWORD prot = PAGE_READWRITE;
            const bool shared = found != views.end() && !found->second.resident && found->second.page != nullptr;
            if (shared && found->second.page->fences != 0 && found->second.page->pins == 0) {
                prot = found->second.protection == PAGE_EXECUTE_READWRITE ? PAGE_EXECUTE_READ : PAGE_READONLY;
            }
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<const void*>(page), &memory, sizeof(memory)) != sizeof(memory) || memory.State != MEM_COMMIT) return false;
            DWORD previous = 0;
            if (!VirtualProtect(reinterpret_cast<void*>(page), subpageBytes, prot, &previous)) return false;
            if (shared) {
                const auto bit = subpagesOf(base, page, page + subpageBytes);
                found->second.armed &= static_cast<std::uint8_t>(~bit);
                found->second.readTrapOpen |= bit;
                invalidate(*found->second.page, bit);
            }
            return true;
        };
        if (mutex.HeldByThisThread()) return act();
        std::lock_guard lock(mutex);
        return act();
    }

    bool Protection(std::uintptr_t address, std::uint32_t* protection) {
        std::lock_guard lock(mutex);
        const auto found = views.find(address & ~(pageBytes - 1));
        if (found == views.end()) return false;
        *protection = found->second.protection;
        return true;
    }

#ifdef APS5_COUNT_MAPPING_QUERIES
    void CollectWork(std::uint64_t* systemCalls, std::uint64_t* pieces) {
        std::lock_guard lock(mutex);
        *systemCalls = collectSystemCalls;
        *pieces = collectPieces;
    }
#endif

    static constexpr std::size_t ownedBlockBytes = 0x10000;
#ifdef GUEST_OWNED_LIMIT_TEST
    static constexpr std::size_t ownedEntryLimit = 8;
#else
    static constexpr std::size_t ownedEntryLimit = 65536;
#endif
    static constexpr unsigned OwnedPrivate = 1;

    bool ArmOwned(std::uintptr_t address, std::size_t bytes, std::uint64_t* words, std::size_t count, unsigned flags = 0) {
        std::lock_guard lock(mutex);
        if (words == nullptr || (flags & ~OwnedPrivate) != 0 || !ownedRange(address, bytes, count)) return false;
        if (nextOwned == 0 || count > UINT64_MAX - nextOwned + 1) return false;
        const auto first = address & ~(ownedBlockBytes - 1);
        const auto end = (address + bytes - 1) | (ownedBlockBytes - 1);
        if (count > ownedEntryLimit) return false;
        std::size_t alreadyPending = 0;
        for (auto it = ownedPending.lower_bound(first); it != ownedPending.end() && it->first <= end; ++it) ++alreadyPending;
        if (count - alreadyPending > ownedEntryLimit - ownedPending.size()) return false;
        for (auto block = first; block < end; block += ownedBlockBytes) {
            if (!ownable(block, flags)) return false;
        }
        disown(first, end + 1);
        while (ownedWords.size() > ownedEntryLimit - count) ownedWords.erase(ownedWords.begin());
        for (auto block = first; block < end; block += ownedBlockBytes) {
            auto& pending = ownedPending[block];
            auto run = residentRuns.upper_bound(block);
            if (run != residentRuns.begin() && std::prev(run)->second.end > block) --run;
            for (; run != residentRuns.end() && run->first < block + ownedBlockBytes; ++run) run->second.reset = true;
            std::array<void*, ownedBlockBytes / 4096> written{};
            ULONG_PTR reported = written.size();
            DWORD granularity = 0;
            if (watchWrites(WRITE_WATCH_FLAG_RESET, reinterpret_cast<void*>(block), ownedBlockBytes, written.data(), &reported, &granularity) != 0) return false;
            for (ULONG_PTR index = 0; index < reported; ++index) pending |= std::uint16_t{1} << ((reinterpret_cast<std::uintptr_t>(written[index]) - block) / 4096);
            if (pending == 0) ownedPending.erase(block);
        }
        for (auto block = first; block < end; block += ownedBlockBytes) {
            ownedWords[block] = nextOwned++;
        }
        for (auto block = first; block < end; block += ownedBlockBytes) words[(block - first) / ownedBlockBytes] = ownedWords.at(block);
        return true;
    }

    bool OwnedUnchanged(std::uintptr_t address, std::size_t bytes, const std::uint64_t* words, std::size_t count) {
        std::lock_guard lock(mutex);
        if (words == nullptr || !ownedRange(address, bytes, count)) return false;
        const auto first = address & ~(ownedBlockBytes - 1);
        const auto end = (address + bytes - 1) | (ownedBlockBytes - 1);
        for (auto block = first; block < end; block += ownedBlockBytes) {
            const auto found = ownedWords.find(block);
            if (found == ownedWords.end() || found->second != words[(block - first) / ownedBlockBytes]) return false;
            std::array<void*, ownedBlockBytes / 4096> written{};
            ULONG_PTR reported = written.size();
            DWORD granularity = 0;
            if (watchWrites(0, reinterpret_cast<void*>(block), ownedBlockBytes, written.data(), &reported, &granularity) != 0 || reported != 0) {
                ownedWords.erase(found);
                return false;
            }
        }
        return true;
    }

    void ForgetKnownZero(std::uintptr_t address, std::size_t bytes) {
        if (bytes == 0 || bytes > UINTPTR_MAX - address) return;
        std::lock_guard lock(mutex);
        forgetZero(address, address + bytes);
    }

    std::uint64_t KnownZeroMarks() const {
        return zeroMarks.load(std::memory_order_acquire);
    }

    void KnownZero(std::uintptr_t address, std::size_t bytes, void (*zero)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
        if (bytes == 0 || bytes > UINTPTR_MAX - address) return;
        const auto end = address + bytes;
        if (!maybeZero(address, end)) return;
        std::uintptr_t reportStart = 0;
        std::uintptr_t reportEnd = 0;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> found;
        const auto report = [&](std::uintptr_t from, std::uintptr_t to) {
            from = std::max(from, address);
            to = std::min(to, end);
            if (from >= to) return;
            if (!found.empty() && found.back().second == from) found.back().second = to;
            else found.emplace_back(from, to);
        };
        const auto deliver = [&] {
            for (const auto& [from, to] : found) {
                if (reportEnd == from) {
                    reportEnd = to;
                    continue;
                }
                if (reportEnd > reportStart) zero(context, reportStart, reportEnd);
                reportStart = from;
                reportEnd = to;
            }
            found.clear();
        };
        for (auto cursor = address & ~std::uintptr_t{4095}; cursor < end;) {
            const auto chunk = cursor & ~(chunkBytes - 1);
            const auto chunkEnd = std::min(end, chunk + chunkBytes);
            std::unique_lock lock(mutex);
#ifdef APS5_COUNT_MAPPING_QUERIES
            knownZeroLocks.fetch_add(1, std::memory_order_relaxed);
#endif
            if (zeroPages.empty()) break;
            if (zeroPages.find(chunk) == zeroPages.end()) {
                cursor = chunkEnd;
                continue;
            }
            while (cursor < chunkEnd) {
                const auto limit = zeroSpanEnd(cursor);
                const auto stop = limit == 0 ? std::min(chunkEnd, (cursor & ~(pageBytes - 1)) + pageBytes) : std::min(chunkEnd, limit);
                if (limit == 0) forgetZero(cursor, stop);
                else harvestZero(cursor, stop);
                if (const auto bits = zeroPages.find(chunk); bits != zeroPages.end()) {
                    for (auto page = cursor; page < stop; page += 4096) {
                        const auto bit = (page - chunk) >> 12;
                        if ((bits->second[bit >> 6] >> (bit & 63) & 1) != 0) report(page, page + 4096);
                    }
                }
                cursor = stop;
            }
            lock.unlock();
            deliver();
        }
        deliver();
        if (reportEnd > reportStart) zero(context, reportStart, reportEnd);
    }

    static void BeginOwnStore() noexcept { OwnStores::Set(OwnStores::Get() + 1); }

    static void EndOwnStore() noexcept { OwnStores::Set(OwnStores::Get() - 1); }

    void SetCollectEvidenceHook(CollectEvidenceHook hook) {
        evidenceHook.store(hook, std::memory_order_release);
    }

    bool Collect(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear, Collection collection = Collection::All, bool skipRefused = false) {
        std::lock_guard lock(mutex);
        hearing = evidenceHook.load(std::memory_order_acquire);
        const auto end = address + bytes;
        if (clear) disown(address, end);
        const auto admission = admit(address, end, clear, collection, skipRefused);
        if (!ownedHostStores.empty() && overlapsOwnedRange(ownedHostStores, address, end)) return collectBesideHostStores(address, end, pages, count, clear, collection, skipRefused, admission);
        if (admission == Admission::Walk) return collect(address, end, pages, count, clear, collection, skipRefused);
        *count = 0;
        return admission == Admission::Empty;
    }

    std::uint64_t AliasSerial() const { return aliasSerial.load(std::memory_order_acquire); }

    bool AliasRanges(std::uintptr_t address, std::size_t bytes, std::uintptr_t* ranges, std::size_t capacity, std::size_t* count, std::uint64_t* stamp = nullptr) {
        std::lock_guard lock(mutex);
        *count = 0;
        if (stamp != nullptr) *stamp = 0;
        const auto end = address + bytes;
        const auto add = [&](std::uintptr_t begin, std::uintptr_t stop) {
            for (std::size_t index = 0; index < *count; ++index) {
                auto& first = ranges[2 * index];
                auto& last = ranges[2 * index + 1];
                if (begin > last || first > stop) continue;
                first = std::min(first, begin);
                last = std::max(last, stop);
                return true;
            }
            if (*count == capacity) return false;
            ranges[2 * *count] = begin;
            ranges[2 * *count + 1] = stop;
            ++*count;
            return true;
        };
        if (!add(address, end)) return false;
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < end; ++it) {
            if (it->second.resident) continue;
            if (it->second.fileBacked || it->second.page == nullptr) {
                *count = 0;
                return false;
            }
            if (stamp != nullptr) *stamp = std::max(*stamp, it->second.page->aliasStamp);
            const auto from = std::max(address, it->first) - it->first;
            const auto to = std::min(end, it->first + pageBytes) - it->first;
            for (const auto alias : it->second.page->aliases) {
                if (views.at(alias).fileBacked) {
                    *count = 0;
                    return false;
                }
                if (alias != it->first && !add(alias + from, alias + to)) return false;
            }
        }
        return true;
    }
private:
    struct OwnStoreSlot {};
    using OwnStores = HostThreadSlot<std::uintptr_t, OwnStoreSlot>;

    enum class Admission { Refused, Empty, Walk };

    bool collectBesideHostStores(std::uintptr_t address, std::uintptr_t end, void** pages, std::size_t* count, bool clear, Collection collection, bool skipRefused, Admission admission) {
        const auto capacity = *count;
        *count = 0;
        if (admission == Admission::Refused) return false;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> spans;
        for (const auto& [first, last] : ownedHostStores) {
            const auto from = std::max(first, address) & ~std::uintptr_t{4095};
            const auto stop = std::min(last, end);
            if (from >= stop) continue;
            const auto to = (stop + 4095) & ~std::uintptr_t{4095};
            if (!spans.empty() && spans.back().second >= from) spans.back().second = std::max(spans.back().second, to);
            else spans.emplace_back(from, to);
        }
        std::size_t delivered = 0;
        std::size_t found = 0;
        const auto walk = [&](std::uintptr_t from, std::uintptr_t to) {
            found = 0;
            if (admission != Admission::Walk || from >= to) return true;
            found = capacity - delivered;
            if (collect(from, to, pages + delivered, &found, clear, collection, skipRefused)) return true;
            *count = delivered + found;
            return false;
        };
        auto cursor = address;
        for (const auto& [first, last] : spans) {
            const auto from = std::max(first, cursor);
            if (!walk(cursor, from)) return false;
            delivered += found;
            if (delivered == capacity) break;
            const auto window = std::min(last, (from & ~std::uintptr_t{4095}) + (capacity - delivered) * 4096);
            if (!walk(from, window)) return false;
            if (hearing != nullptr) hearUnlisted(from, window, pages + delivered, found);
            for (auto page = from & ~std::uintptr_t{4095}; page < window; page += 4096) pages[delivered++] = reinterpret_cast<void*>(std::max(page, address));
            cursor = window;
            if (delivered == capacity) break;
        }
        if (delivered < capacity) {
            if (!walk(cursor, end)) return false;
            delivered += found;
        }
        *count = delivered;
        return true;
    }

    Admission admit(std::uintptr_t address, std::uintptr_t end, bool clear, Collection collection, bool skipRefused) {
        if (collection != Collection::Fresh) return clear && !skipRefused && !collectable(address, end) ? Admission::Refused : Admission::Walk;
        const auto fresh = freshRanges.upper_bound(address);
        if ((fresh == freshRanges.begin() || std::prev(fresh)->second <= address) && (fresh == freshRanges.end() || fresh->first >= end)) return Admission::Empty;
        auto checkRun = residentRuns.upper_bound(address);
        if (checkRun != residentRuns.begin() && std::prev(checkRun)->second.end > address) --checkRun;
        for (auto checkAt = address & ~(pageBytes - 1); checkAt < end;) {
            while (checkRun != residentRuns.end() && checkRun->second.end <= checkAt) ++checkRun;
            if (checkRun != residentRuns.end() && checkRun->first <= checkAt) {
                if (!watchResident) return Admission::Refused;
                checkAt = checkRun->second.end;
                continue;
            }
            const auto stopAt = checkRun == residentRuns.end() ? end : std::min(end, checkRun->first);
            for (auto it = views.lower_bound(checkAt); it != views.end() && it->first < stopAt; ++it) {
                if (it->second.resident) {
                    if (!watchResident) return Admission::Refused;
                    continue;
                }
                if (it->second.page->comparedWhenShared) return Admission::Refused;
                if (it->second.protection != PAGE_NOACCESS) continue;
                for (auto at = std::max(address, it->first); at < std::min(end, it->first + pageBytes); at += 4096) {
                    if ((it->second.collected & (1u << ((at - it->first) / 4096))) == 0) return Admission::Refused;
                }
            }
            checkAt = stopAt;
        }
        return Admission::Walk;
    }

    bool collect(std::uintptr_t address, std::uintptr_t end, void** pages, std::size_t* count, bool clear, Collection collection, bool skipRefused) {
        const auto capacity = *count;
        *count = 0;
        auto resIt = residentRuns.upper_bound(address);
        if (resIt != residentRuns.begin() && std::prev(resIt)->second.end > address) --resIt;
        bool viewsReady = false;
        Views::iterator position = views.end();
        std::uintptr_t cleanStart = 0;
        std::uintptr_t cleanEnd = 0;
        const auto flushClean = [&] {
            if (cleanEnd > cleanStart) rememberClean(cleanStart, cleanEnd);
            cleanStart = cleanEnd = 0;
        };
        for (auto cursor = address; cursor < end;) {
            auto cleanLimit = end;
            if (!cleanRanges.empty()) {
                const auto nextClean = cleanRanges.upper_bound(cursor);
                if (nextClean != cleanRanges.begin()) {
                    const auto clean = std::prev(nextClean);
                    if (cursor < clean->second) {
                        cursor = std::min(end, clean->second);
                        continue;
                    }
                }
                if (nextClean != cleanRanges.end() && nextClean->first < cleanLimit) cleanLimit = nextClean->first;
            }
            while (resIt != residentRuns.end() && resIt->second.end <= cursor) ++resIt;
            if (resIt != residentRuns.end() && resIt->first <= cursor) {
                flushClean();
                if (!watchResident) {
                    if (!skipRefused) return false;
                    cursor = std::min(end, resIt->second.end);
                    continue;
                }
                const auto available = capacity - *count;
                if (available == 0) return true;
                const auto stop = std::min({cleanLimit, resIt->second.end, (cursor & ~std::uintptr_t{4095}) + available * 4096});
                collectResident(resIt->first, resIt->second, cursor, stop, pages, count, clear, collection);
                if (*count == capacity) return true;
                cursor = stop;
                continue;
            }
            const auto base = cursor & ~(pageBytes - 1);
            if (!viewsReady) {
                position = views.lower_bound(base);
                viewsReady = true;
            }
            const auto found = viewAt(base, position);
            if (found != views.end()) {
                auto& view = found->second;
                auto stop = std::min(cleanLimit, base + pageBytes);
                if (collection != Collection::All) {
                    const auto selected = [&](std::uintptr_t at) {
                        const bool collected = (view.collected & (1u << ((at - base) / 4096))) != 0;
                        return collection == Collection::Armed ? collected : !collected;
                    };
                    while (cursor < stop && !selected(cursor)) cursor = std::min(stop, cursor + 4096);
                    if (cursor == stop) continue;
                    for (auto at = cursor + 4096; at < stop; at += 4096) {
                        if (!selected(at)) {
                            stop = at;
                            break;
                        }
                    }
                }
                if (skipRefused && view.page->comparedWhenShared) {
                    flushClean();
                    cursor = stop;
                    continue;
                }
                if (view.protection == PAGE_NOACCESS && !skipRefused) {
                    flushClean();
                    return false;
                }
                const bool pinned = view.page->pins != 0;
                std::uint8_t settled = 0;
                auto settledEnd = cursor;
                bool full = false;
                for (std::size_t sub = 0; sub < subpages; ++sub) {
                    const auto from = std::max(cursor, base + sub * subpageBytes);
                    const auto to = std::min(stop, base + (sub + 1) * subpageBytes);
                    if (from >= to) continue;
                    if (collection == Collection::Fresh || pinned || view.seen[sub] != view.page->generation[sub]) {
                        if (*count == capacity) {
                            full = true;
                            break;
                        }
                        pages[(*count)++] = reinterpret_cast<void*>(from);
                        if (hearing != nullptr) hear(from, view.page->stored[sub] > view.seen[sub] ? CollectEvidence::Stored : CollectEvidence::Unknown);
                    }
                    settled |= static_cast<std::uint8_t>(1u << sub);
                    settledEnd = to;
                }
                if (clear) {
                    for (std::size_t sub = 0; sub < subpages; ++sub) {
                        const auto bit = static_cast<std::uint8_t>(1u << sub);
                        if ((settled & bit) == 0 || (view.collected & bit) != 0) continue;
                        view.collected |= bit;
                        forget(freshRanges, base + sub * subpageBytes, base + (sub + 1) * subpageBytes);
                    }
                }
                if (clear && !pinned && settled != 0) {
                    std::uint8_t untracked = 0;
                    for (const auto alias : view.page->aliases) {
                        auto& other = views.at(alias);
                        if (other.resident) continue;
                        const auto arming = static_cast<std::uint8_t>(settled & ~other.armed);
                        if (!writable(other.protection) || arming == 0) continue;
                        if (other.hostWrites != 0) {
                            untracked |= arming;
                            continue;
                        }
                        const auto openBypass = static_cast<std::uint8_t>(arming & other.readTrapOpen);
                        untracked |= openBypass;
                        const auto armable = static_cast<std::uint8_t>(arming & ~openBypass);
                        if (armable == 0) continue;
                        const DWORD protection = other.protection == PAGE_EXECUTE_READWRITE ? PAGE_EXECUTE_READ : PAGE_READONLY;
                        const auto protectMask = static_cast<std::uint8_t>(armable & ~other.readTrapped);
                        if (protectMask != 0) protectSubpages(alias, protectMask, protection, "arm shared memory write tracking", other.viewBytes);
                        other.armed |= armable;
                    }
                    const auto tracked = static_cast<std::uint8_t>(settled & ~untracked);
                    for (std::size_t sub = 0; sub < subpages; ++sub) {
                        if ((tracked & (1u << sub)) == 0) continue;
                        const auto from = std::max(cursor, base + sub * subpageBytes);
                        const auto to = std::min(settledEnd, base + (sub + 1) * subpageBytes);
                        if (from == base + sub * subpageBytes && to == base + (sub + 1) * subpageBytes) view.seen[sub] = view.page->generation[sub];
                        if (from != cleanEnd) {
                            flushClean();
                            cleanStart = from;
                        }
                        cleanEnd = to;
                    }
                }
                if (full) {
                    flushClean();
                    return true;
                }
                cursor = stop;
            } else {
                flushClean();
                if (collection == Collection::Fresh) {
                    const auto next = views.lower_bound(cursor);
                    cursor = next == views.end() ? end : std::min(end, next->first);
                    continue;
                }
                if (const auto zeroEnd = rangeEnd(zeroViews, cursor); zeroEnd != 0) {
                    cursor = std::min(end, zeroEnd);
                    continue;
                }
                const auto allocationEnd = privateAllocationEnd(cursor);
                if (allocationEnd == 0) {
                    if (!skipRefused) return false;
                    const auto nextView = views.lower_bound(cursor);
                    const auto nextPrivate = privateAllocations.upper_bound(cursor);
                    cursor = std::min({end, nextView == views.end() ? end : nextView->first, nextPrivate == privateAllocations.end() ? end : nextPrivate->first});
                    continue;
                }
                if (capacity == *count) return true;
                auto stop = ownedPending.empty() ? std::min(end, allocationEnd) : std::min({end, allocationEnd, (cursor & ~std::uintptr_t{4095}) + (capacity - *count) * 4096});
                const bool arming = armPrivateBlocks() && collection == Collection::All;
                if (arming) {
                    const auto open = skipArmed(cursor, stop);
                    if (open != cursor) {
                        cursor = open;
                        continue;
                    }
                    stop = beforeArmed(cursor, stop);
                }
                const auto reportedBefore = *count;
                const auto touched = (((stop + 4095) & ~static_cast<std::uintptr_t>(4095)) - (cursor & ~static_cast<std::uintptr_t>(4095))) / 4096;
                ULONG_PTR available = std::min<ULONG_PTR>(capacity - *count, touched);
                DWORD granularity = 0;
#ifdef APS5_COUNT_MAPPING_QUERIES
                ++collectSystemCalls;
                collectPieces += (stop + pageBytes - 1) / pageBytes - cursor / pageBytes;
#endif
                const bool committed = !verifyDirect() || committedPrivate(cursor, stop);
                if (collectOwnedWrites(clear ? WRITE_WATCH_FLAG_RESET : 0, reinterpret_cast<void*>(cursor), stop - cursor, pages + *count, &available, &granularity) != 0) {
                    const auto memory = query(cursor);
                    if (memory.State != MEM_COMMIT || memory.Type != MEM_PRIVATE) {
                        if (!skipRefused) return false;
                        cursor = std::min(stop, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
                        continue;
                    }
                    fail("collect private guest writes");
                }
                if (!committed) staleProof(cursor, stop);
                *count += available;
                if (arming && clear && *count < capacity) noteWalkedBlocks(cursor, stop, pages + reportedBefore, *count - reportedBefore);
                if (*count == capacity) return true;
                cursor = stop;
            }
        }
        flushClean();
        return true;
    }

private:
    using OwnedRanges = std::multimap<std::uintptr_t, std::uintptr_t>;

    struct ArmedBlock {
        std::uint16_t armed = 0;
        std::uint8_t clean = 0;
        std::uint8_t faults = 0;
    };
    static constexpr std::uint8_t ArmAfterCleanWalks = 3;
    static constexpr std::uint8_t ArmFaultLimit = 4;
    static constexpr std::size_t ArmedBlockLimit = std::size_t{1} << 20;

    static inline std::atomic<bool (*)()> armGate{nullptr};
    static inline std::atomic<void (*)(std::uintptr_t)> armHook{nullptr};

    static bool armPrivateBlocks() {
        const auto gate = armGate.load(std::memory_order_acquire);
        return gate != nullptr && gate();
    }

    bool fullyArmed(std::uintptr_t block) const {
        const auto found = armedPrivate.find(block);
        return found != armedPrivate.end() && found->second.armed == 0xffffu && !ownedPending.contains(block);
    }

    std::uintptr_t skipArmed(std::uintptr_t cursor, std::uintptr_t stop) const {
        while (cursor < stop && fullyArmed(cursor & ~(ownedBlockBytes - 1))) cursor = std::min(stop, (cursor & ~(ownedBlockBytes - 1)) + ownedBlockBytes);
        return cursor;
    }

    std::uintptr_t beforeArmed(std::uintptr_t cursor, std::uintptr_t stop) const {
        if (armedPrivate.empty()) return stop;
        for (auto block = (cursor & ~(ownedBlockBytes - 1)) + ownedBlockBytes; block < stop; block += ownedBlockBytes) {
            if (fullyArmed(block)) return block;
        }
        return stop;
    }

    void openArmedBlock(std::uintptr_t block, ArmedBlock& entry) {
        DWORD previous = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(block), ownedBlockBytes, PAGE_READWRITE, &previous)) fail("reopen an armed private guest block");
        entry.armed = 0;
        entry.clean = 0;
    }

    void openArmed(std::uintptr_t first, std::uintptr_t end) {
        if (armedPrivate.empty() || end <= first) return;
        for (auto block = first & ~(ownedBlockBytes - 1); block < end; block += ownedBlockBytes) {
            const auto found = armedPrivate.find(block);
            if (found == armedPrivate.end() || found->second.armed == 0) continue;
            for (unsigned bit = 0; bit < ownedBlockBytes / 4096; ++bit) {
                const auto page = block + bit * 4096;
                if (page < end && page + 4096 > first) ownedPending[block] |= static_cast<std::uint16_t>(std::uint16_t{1} << bit);
            }
            openArmedBlock(block, found->second);
        }
    }

    void reopenPartialArmed(std::uintptr_t first, std::uintptr_t end) {
        if (armedPrivate.empty() || end <= first) return;
        for (const auto block : {first & ~(ownedBlockBytes - 1), (end - 1) & ~(ownedBlockBytes - 1)}) {
            if (block >= first && block + ownedBlockBytes <= end) continue;
            const auto found = armedPrivate.find(block);
            if (found != armedPrivate.end() && found->second.armed != 0) openArmedBlock(block, found->second);
        }
    }

    void forgetArmed(std::uintptr_t first, std::uintptr_t end) {
        if (armedPrivate.empty() || end <= first) return;
        for (auto block = first & ~(ownedBlockBytes - 1); block < end; block += ownedBlockBytes) armedPrivate.erase(block);
    }

    void armBlock(std::uintptr_t block, ArmedBlock& entry) {
        const auto memory = query(block);
        if (memory.State != MEM_COMMIT || memory.Type != MEM_PRIVATE || memory.Protect != PAGE_READWRITE || reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize < block + ownedBlockBytes) {
            entry.faults = ArmFaultLimit;
            return;
        }
        DWORD previous = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(block), ownedBlockBytes, PAGE_READONLY, &previous)) {
            entry.faults = ArmFaultLimit;
            return;
        }
        if (const auto hook = armHook.load(std::memory_order_acquire)) hook(block);
        std::array<void*, ownedBlockBytes / 4096> written{};
        ULONG_PTR reported = written.size();
        DWORD granularity = 0;
        const bool walked = GetWriteWatch(WRITE_WATCH_FLAG_RESET, reinterpret_cast<void*>(block), ownedBlockBytes, written.data(), &reported, &granularity) == 0;
        if (!walked || reported != 0) {
            auto& pending = ownedPending[block];
            if (walked) {
                for (ULONG_PTR index = 0; index < reported; ++index) pending |= static_cast<std::uint16_t>(std::uint16_t{1} << ((reinterpret_cast<std::uintptr_t>(written[index]) - block) / 4096));
            } else {
                pending = 0xffffu;
            }
            openArmedBlock(block, entry);
            return;
        }
        entry.armed = 0xffffu;
    }

    void noteWalkedBlocks(std::uintptr_t first, std::uintptr_t stop, void* const* written, std::size_t count) {
        const auto begin = (first + ownedBlockBytes - 1) & ~(ownedBlockBytes - 1);
        const auto end = stop & ~(ownedBlockBytes - 1);
        if (end <= begin || armedPrivate.size() >= ArmedBlockLimit) return;
        std::vector<bool> dirty((end - begin) / ownedBlockBytes);
        for (std::size_t index = 0; index < count; ++index) {
            const auto page = reinterpret_cast<std::uintptr_t>(written[index]);
            if (page >= begin && page < end) dirty[(page - begin) / ownedBlockBytes] = true;
        }
        for (auto block = begin; block < end; block += ownedBlockBytes) {
            auto& entry = armedPrivate[block];
            if (entry.armed != 0) continue;
            if (dirty[(block - begin) / ownedBlockBytes]) {
                entry.clean = 0;
                continue;
            }
            if (entry.clean < ArmAfterCleanWalks) ++entry.clean;
            if (entry.clean < ArmAfterCleanWalks || entry.faults >= ArmFaultLimit || ownedPending.contains(block)) continue;
            if (overlapsOwnedRange(ownedPins, block, block + ownedBlockBytes) || overlapsOwnedRange(ownedHostAccess, block, block + ownedBlockBytes)) continue;
            armBlock(block, entry);
        }
    }

    class Lock {
    public:
        Lock() : pthread(std::getenv("APS5_MAPPINGS_PTHREAD_LOCK") != nullptr) {}
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;

        void lock() {
            if (pthread) fallback.lock();
            else AcquireSRWLockExclusive(&native);
            owner.store(GetCurrentThreadId(), std::memory_order_relaxed);
        }
        bool try_lock() {
            if (!(pthread ? fallback.try_lock() : TryAcquireSRWLockExclusive(&native) != 0)) return false;
            owner.store(GetCurrentThreadId(), std::memory_order_relaxed);
            return true;
        }
        void unlock() {
            if (replaced) {
                replaced = false;
                replacements.fetch_add(1, std::memory_order_release);
            }
            owner.store(0, std::memory_order_relaxed);
            if (pthread) fallback.unlock();
            else ReleaseSRWLockExclusive(&native);
        }
        void Replace() noexcept { replaced = true; }
        std::uint64_t Replacements() const noexcept { return replacements.load(std::memory_order_acquire); }
        bool HeldByThisThread() const noexcept { return owner.load(std::memory_order_relaxed) == GetCurrentThreadId(); }

    private:
        SRWLOCK native = SRWLOCK_INIT;
        std::mutex fallback;
        std::atomic<std::uint64_t> replacements{0};
        std::atomic<DWORD> owner{0};
        bool replaced = false;
        bool pthread;
    };

    static bool ownedRange(std::uintptr_t address, std::size_t bytes, std::size_t count) {
        if (address == 0 || bytes == 0 || address >= (std::uintptr_t{1} << 47) || bytes > (std::uintptr_t{1} << 47) - address) return false;
        return count == ((address + bytes - 1) / ownedBlockBytes - address / ownedBlockBytes + 1);
    }

    struct WaitingHostStore {
        DWORD thread;
        std::uintptr_t address;
        std::uintptr_t end;
    };

    struct PointerImport {
        DWORD thread;
        std::uintptr_t address;
        std::uintptr_t end;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> spans;
        bool fence = false;
    };

    struct View;

    struct FencePiece {
        std::uintptr_t start;
        std::uintptr_t end;
        DWORD protection;
    };

    bool fenced(std::uintptr_t address, std::uintptr_t end) const {
        if (fencedPages == 0) return false;
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < end; ++it) {
            if (it->second.page != nullptr && it->second.page->fences != 0) return true;
        }
        return false;
    }

    void waitForFences(std::unique_lock<Lock>& lock, std::uintptr_t address, std::uintptr_t end) {
        if (fenced(address, end)) waitForPointerImports(lock, address, end);
    }

    static void addFencePieces(std::vector<FencePiece>& pieces, std::uintptr_t base, const View& view) {
        if (!writable(view.protection)) return;
        for (std::size_t sub = 0; sub < subpages; ++sub) {
            if ((view.armed & (1u << sub)) != 0 || ((view.readTrapped & ~view.readTrapOpen) & (1u << sub)) != 0) continue;
            const auto start = base + sub * subpageBytes;
            if (!pieces.empty() && pieces.back().end == start && pieces.back().protection == view.protection) pieces.back().end += subpageBytes;
            else pieces.push_back({start, start + subpageBytes, view.protection});
        }
    }

    std::vector<FencePiece> fencePieces(std::uintptr_t address, std::uintptr_t end, const auto& changes) const {
        std::vector<FencePiece> pieces;
        std::vector<FencePiece> others;
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < end; ++it) {
            if (it->second.page == nullptr || !changes(*it->second.page)) continue;
            addFencePieces(pieces, it->first, it->second);
            for (const auto alias : it->second.page->aliases) {
                if (alias != it->first) addFencePieces(others, alias, views.at(alias));
            }
        }
        pieces.insert(pieces.end(), others.begin(), others.end());
        return pieces;
    }

    static bool protectFencePieces(const std::vector<FencePiece>& pieces, bool fence) {
        bool complete = true;
        for (const auto& piece : pieces) {
            const DWORD protection = !fence ? piece.protection : piece.protection == PAGE_EXECUTE_READWRITE ? PAGE_EXECUTE_READ : PAGE_READONLY;
            for (auto cursor = piece.start; cursor < piece.end;) {
                const auto memory = query(cursor);
                const auto stop = std::min(piece.end, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
                DWORD previous;
                if (!VirtualProtect(reinterpret_cast<void*>(cursor), stop - cursor, protection, &previous)) complete = false;
                cursor = stop;
            }
        }
        return complete;
    }

    void fencePages(std::uintptr_t address, std::uintptr_t end) {
        const auto first = views.lower_bound(address & ~(pageBytes - 1));
        for (auto it = first; it != views.end() && it->first < end; ++it) {
            if (it->second.page == nullptr) throw std::logic_error("a fenced host-pointer import covers resident guest memory");
        }
        const auto pieces = fencePieces(address, end, [](const SharedPage& page) { return page.fences == 0 && page.pins == 0; });
        if (!protectFencePieces(pieces, true)) {
            const auto error = GetLastError();
            protectFencePieces(pieces, false);
            throw std::system_error(static_cast<int>(error), std::system_category(), "fence shared guest pages for a host-pointer import");
        }
        for (auto it = first; it != views.end() && it->first < end; ++it) {
            if (it->second.page->fences++ == 0) ++fencedPages;
        }
    }

    void fenceNewView(std::uintptr_t base) {
        const auto& view = views.at(base);
        if (view.page->fences == 0 || view.page->pins != 0) return;
        std::vector<FencePiece> pieces;
        addFencePieces(pieces, base, view);
        if (!protectFencePieces(pieces, true)) fail("fence a new view of shared guest pages");
    }

    void unfencePages(std::uintptr_t address, std::uintptr_t end) {
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < end; ++it) {
            if (it->second.page != nullptr && it->second.page->fences != 0 && --it->second.page->fences == 0) --fencedPages;
        }
        const auto pieces = fencePieces(address, end, [](const SharedPage& page) { return page.fences == 0; });
        if (!protectFencePieces(pieces, false)) fail("open shared guest pages after a host-pointer import");
    }

    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> pointerImportSpans(std::uintptr_t address, std::uintptr_t end) const {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> spans{{address, end}};
        for (auto it = views.lower_bound(address & ~(pageBytes - 1)); it != views.end() && it->first < end; ++it) {
            if (it->second.resident || it->second.page == nullptr) continue;
            const auto from = std::max(address, it->first) - it->first;
            const auto to = std::min(end, it->first + pageBytes) - it->first;
            for (const auto alias : it->second.page->aliases) {
                if (alias == it->first) continue;
                if (spans.size() > 1 && spans.back().second == alias + from) spans.back().second = alias + to;
                else spans.emplace_back(alias + from, alias + to);
            }
        }
        return spans;
    }

    bool hostStoresOverlap(const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& spans) const {
        return std::any_of(spans.begin(), spans.end(), [&](const auto& span) {
            return overlapsOwnedRange(ownedHostStores, span.first, span.second) || std::any_of(waitingHostStores.begin(), waitingHostStores.end(), [&](const WaitingHostStore& waiting) { return waiting.address < span.second && span.first < waiting.end; });
        });
    }

    bool waitsForPointerImport(std::uintptr_t address, std::uintptr_t end, DWORD thread) const {
        const auto stored = pointerImportSpans(address, end);
        return std::any_of(openPointerImports.begin(), openPointerImports.end(), [&](const PointerImport& open) {
            return open.thread != thread && std::any_of(open.spans.begin(), open.spans.end(), [&](const auto& span) {
                return std::any_of(stored.begin(), stored.end(), [&](const auto& store) { return span.first < store.second && store.first < span.second; });
            });
        });
    }

    class WaitingHostStoreEntry {
    public:
        WaitingHostStoreEntry(std::vector<WaitingHostStore>& waiting, WaitingHostStore store) : waiting(waiting), store(store) {
            waiting.push_back(store);
        }

        ~WaitingHostStoreEntry() {
            const auto found = std::find_if(waiting.begin(), waiting.end(), [&](const WaitingHostStore& entry) { return entry.thread == store.thread && entry.address == store.address && entry.end == store.end; });
            if (found != waiting.end()) waiting.erase(found);
        }

        WaitingHostStoreEntry(const WaitingHostStoreEntry&) = delete;
        WaitingHostStoreEntry& operator=(const WaitingHostStoreEntry&) = delete;

    private:
        std::vector<WaitingHostStore>& waiting;
        WaitingHostStore store;
    };

    void waitForPointerImports(std::unique_lock<Lock>& lock, std::uintptr_t address, std::uintptr_t end) {
        if (openPointerImports.empty()) return;
        const auto thread = GetCurrentThreadId();
        if (!waitsForPointerImport(address, end, thread)) return;
        const WaitingHostStoreEntry entry(waitingHostStores, {thread, address, end});
        const auto started = std::chrono::steady_clock::now();
        auto report = started + std::chrono::seconds(2);
        while (waitsForPointerImport(address, end, thread)) {
            pointerImportsDone.wait_until(lock, report);
            const auto now = std::chrono::steady_clock::now();
            if (now < report) continue;
            report = now + std::chrono::seconds(2);
            const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count();
            std::fprintf(stderr, "[mappings] write to 0x%llx+0x%llx has waited %lld ms for a host-pointer import of the same pages\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(end - address), static_cast<long long>(waited));
        }
    }

    static bool overlapsOwnedRange(const OwnedRanges& ranges, std::uintptr_t first, std::uintptr_t end) {
        for (auto it = ranges.begin(); it != ranges.end() && it->first < end; ++it) {
            if (it->second > first) return true;
        }
        return false;
    }

    static void eraseOwnedRange(OwnedRanges& ranges, std::uintptr_t first, std::uintptr_t end) {
        const auto [begin, stop] = ranges.equal_range(first);
        for (auto it = begin; it != stop; ++it) {
            if (it->second == end) {
                ranges.erase(it);
                return;
            }
        }
    }

    void disown(std::uintptr_t first, std::uintptr_t end) {
        if (ownedWords.empty() || end <= first) return;
        ownedWords.erase(ownedWords.lower_bound(first & ~(ownedBlockBytes - 1)), ownedWords.lower_bound(end));
    }

    bool ownable(std::uintptr_t block, unsigned flags) {
        const auto end = block + ownedBlockBytes;
        if (overlapsOwnedRange(ownedPins, block, end) || overlapsOwnedRange(ownedHostAccess, block, end)) return false;
        for (auto cursor = block; cursor < end;) {
            const auto memory = query(cursor);
            if (memory.State != MEM_COMMIT || memory.Type != MEM_PRIVATE || (memory.Protect != PAGE_READWRITE && memory.Protect != PAGE_EXECUTE_READWRITE)) return false;
            const auto found = views.find(cursor & ~(pageBytes - 1));
            if (found != views.end()) {
                const auto& view = found->second;
                if (!view.resident || view.pins != 0 || view.hostWrites != 0 || view.hostImports != 0 || !writable(view.protection)) return false;
                const auto next = residentRuns.upper_bound(cursor);
                if (next == residentRuns.begin() || cursor >= std::prev(next)->second.end || !std::prev(next)->second.watched) return false;
            } else if ((flags & OwnedPrivate) == 0 || privateAllocationEnd(cursor) == 0) return false;
            cursor = std::min({end, (cursor & ~(pageBytes - 1)) + pageBytes, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize});
        }
        std::array<void*, ownedBlockBytes / 4096> written{};
        ULONG_PTR reported = written.size();
        DWORD granularity = 0;
        return watchWrites(0, reinterpret_cast<void*>(block), ownedBlockBytes, written.data(), &reported, &granularity) == 0;
    }

    void forgetOwnedPending(std::uintptr_t first, std::uintptr_t end) {
        for (auto it = ownedPending.lower_bound(first & ~(ownedBlockBytes - 1)); it != ownedPending.end() && it->first < end;) {
            for (unsigned bit = 0; bit < ownedBlockBytes / 4096; ++bit) {
                const auto page = it->first + bit * 4096;
                if (page < end && page + 4096 > first) it->second &= ~(std::uint16_t{1} << bit);
            }
            if (it->second == 0) it = ownedPending.erase(it);
            else ++it;
        }
    }

    void markZero(std::uintptr_t start, std::uintptr_t end) {
        start = (start + 4095) & ~std::uintptr_t{4095};
        end &= ~std::uintptr_t{4095};
        if (start >= end) return;
        while (start < end) {
            const auto chunk = start & ~(chunkBytes - 1);
            const auto stop = std::min(end, chunk + chunkBytes);
            auto* const shared = sharedZeroBits(chunk);
            auto& bits = zeroPages[chunk];
            for (auto bit = (start - chunk) >> 12; bit < (stop - chunk) >> 12; ++bit) {
                const auto mask = std::uint64_t{1} << (bit & 63);
                if ((bits[bit >> 6] & mask) != 0) continue;
                bits[bit >> 6] |= mask;
                if (shared != nullptr) (*shared)[bit >> 6].fetch_or(mask, std::memory_order_release);
            }
            start = stop;
        }
        zeroMarks.fetch_add(1, std::memory_order_release);
    }

    void clearZeroBits(auto& bits, std::uintptr_t chunk, std::uintptr_t from, std::uintptr_t to) {
        auto* const shared = knownZeroBits(chunk);
        for (auto bit = (from - chunk) >> 12; bit < (to - chunk) >> 12; ++bit) {
            const auto mask = std::uint64_t{1} << (bit & 63);
            if ((bits[bit >> 6] & mask) == 0) continue;
            bits[bit >> 6] &= ~mask;
            if (shared != nullptr) (*shared)[bit >> 6].fetch_and(~mask, std::memory_order_release);
        }
    }

    bool maybeZero(std::uintptr_t start, std::uintptr_t end) const {
        for (auto cursor = start & ~std::uintptr_t{4095}; cursor < end;) {
            const auto chunk = cursor & ~(chunkBytes - 1);
            if (chunk / zeroRegionBytes >= zeroRegions.size()) return true;
            const auto stop = std::min(end, chunk + chunkBytes);
            if (const auto* const bits = knownZeroBits(chunk)) {
                for (auto page = cursor; page < stop; page += 4096) {
                    const auto bit = (page - chunk) >> 12;
                    if (((*bits)[bit >> 6].load(std::memory_order_acquire) >> (bit & 63) & 1) != 0) return true;
                }
            }
            cursor = stop;
        }
        return false;
    }

    static bool noZeroBits(const auto& bits) {
        return std::all_of(bits.begin(), bits.end(), [](std::uint64_t word) { return word == 0; });
    }

    void forgetZero(std::uintptr_t start, std::uintptr_t end) {
        if (zeroPages.empty() || end <= start) return;
        start &= ~std::uintptr_t{4095};
        end = (end + 4095) & ~std::uintptr_t{4095};
        if ((end - start) / chunkBytes > zeroPages.size()) {
            for (auto it = zeroPages.begin(); it != zeroPages.end();) {
                const auto chunk = it->first;
                if (chunk + chunkBytes <= start || chunk >= end) {
                    ++it;
                    continue;
                }
                clearZeroBits(it->second, chunk, std::max(start, chunk), std::min(end, chunk + chunkBytes));
                if (noZeroBits(it->second)) it = zeroPages.erase(it);
                else ++it;
            }
            return;
        }
        while (start < end) {
            const auto chunk = start & ~(chunkBytes - 1);
            const auto stop = std::min(end, chunk + chunkBytes);
            if (const auto found = zeroPages.find(chunk); found != zeroPages.end()) {
                clearZeroBits(found->second, chunk, start, stop);
                if (noZeroBits(found->second)) zeroPages.erase(found);
            }
            start = stop;
        }
    }

    bool anyZero(std::uintptr_t start, std::uintptr_t end) const {
        if (zeroPages.empty()) return false;
        start &= ~std::uintptr_t{4095};
        end = (end + 4095) & ~std::uintptr_t{4095};
        while (start < end) {
            const auto chunk = start & ~(chunkBytes - 1);
            const auto stop = std::min(end, chunk + chunkBytes);
            if (const auto found = zeroPages.find(chunk); found != zeroPages.end()) {
                for (auto bit = (start - chunk) >> 12; bit < (stop - chunk) >> 12; ++bit) {
                    if ((found->second[bit >> 6] >> (bit & 63) & 1) != 0) return true;
                }
            }
            start = stop;
        }
        return false;
    }

    bool stillZero(std::uintptr_t page) const {
        const auto found = zeroPages.find(page & ~(chunkBytes - 1));
        if (found == zeroPages.end()) return false;
        const auto bit = (page & (chunkBytes - 1)) >> 12;
        if ((found->second[bit >> 6] >> (bit & 63) & 1) == 0) return false;
        return holdsOnlyZeros(page);
    }

    static bool holdsOnlyZeros(std::uintptr_t page) {
        thread_local std::array<std::uint64_t, 512> bytes{};
        SIZE_T read = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(page), bytes.data(), sizeof(bytes), &read) || read != sizeof(bytes)) return false;
        return std::all_of(bytes.begin(), bytes.end(), [](std::uint64_t word) { return word == 0; });
    }

    UINT watchWrites(DWORD flags, void* address, std::size_t bytes, void** pages, ULONG_PTR* count, DWORD* granularity, bool dropZero = false) {
        const auto capacity = *count;
        const auto result = GetWriteWatch(flags, address, bytes, pages, count, granularity);
        if (result != 0 || zeroPages.empty()) return result;
        const auto first = reinterpret_cast<std::uintptr_t>(address) & ~std::uintptr_t{4095};
        const auto last = (reinterpret_cast<std::uintptr_t>(address) + bytes + 4095) & ~std::uintptr_t{4095};
        const bool complete = dropZero && (*count < capacity || capacity >= (last - first) / 4096);
        ULONG_PTR kept = 0;
        for (ULONG_PTR index = 0; index < *count; ++index) {
            const auto page = reinterpret_cast<std::uintptr_t>(pages[index]) & ~std::uintptr_t{4095};
            if (complete && stillZero(page)) continue;
            forgetZero(page, page + 4096);
            pages[kept++] = pages[index];
        }
        *count = kept;
        return result;
    }

    void harvestZero(std::uintptr_t start, std::uintptr_t end) {
        start &= ~std::uintptr_t{4095};
        end = (end + 4095) & ~std::uintptr_t{4095};
        if (!anyZero(start, end)) return;
        std::vector<void*> written((end - start) / 4096);
        ULONG_PTR reported = written.size();
        DWORD granularity = 0;
        if (watchWrites(0, reinterpret_cast<void*>(start), end - start, written.data(), &reported, &granularity, true) != 0 || reported == written.size()) forgetZero(start, end);
    }

    bool resetWrites(std::uintptr_t start, std::uintptr_t end) {
        if (!anyZero(start, end)) return ResetWriteWatch(reinterpret_cast<void*>(start), end - start) == 0;
        std::vector<void*> written(((end + 4095) & ~std::uintptr_t{4095}) / 4096 - (start & ~std::uintptr_t{4095}) / 4096);
        ULONG_PTR reported = written.size();
        DWORD granularity = 0;
        if (watchWrites(WRITE_WATCH_FLAG_RESET, reinterpret_cast<void*>(start), end - start, written.data(), &reported, &granularity, true) != 0) {
            forgetZero(start, end);
            return false;
        }
        return true;
    }

    std::uintptr_t zeroSpanEnd(std::uintptr_t at) {
        const auto run = residentRuns.upper_bound(at);
        if (run != residentRuns.begin() && std::prev(run)->second.end > at) {
            const auto& resident = std::prev(run)->second;
            return resident.watched && !resident.imported ? resident.end : 0;
        }
        if (views.find(at & ~(pageBytes - 1)) != views.end()) return 0;
        return privateAllocationEnd(at);
    }

    UINT collectOwnedWrites(DWORD flags, void* address, std::size_t bytes, void** pages, ULONG_PTR* count, DWORD* granularity) {
        const auto capacity = *count;
        const auto result = watchWrites(flags, address, bytes, pages, count, granularity);
        if (result != 0 || ownedPending.empty()) return result;
        std::sort(pages, pages + *count);
        const auto reported = *count;
        const auto first = reinterpret_cast<std::uintptr_t>(address);
        const auto end = first + bytes;
        for (auto it = ownedPending.lower_bound(first & ~(ownedBlockBytes - 1)); it != ownedPending.end() && it->first < end; ++it) {
            for (unsigned bit = 0; bit < ownedBlockBytes / 4096; ++bit) {
                const auto page = it->first + bit * 4096;
                if ((it->second & (std::uint16_t{1} << bit)) == 0 || page >= end || page + 4096 <= first) continue;
                auto* pointer = reinterpret_cast<void*>(page);
                if (!std::binary_search(pages, pages + reported, pointer)) {
                    if (*count == capacity) throw std::runtime_error("owned write collection exceeds its page buffer");
                    pages[(*count)++] = pointer;
                }
            }
        }
        std::sort(pages, pages + *count);
        if ((flags & WRITE_WATCH_FLAG_RESET) != 0) forgetOwnedPending(first, end);
        return result;
    }

    void updateResidentNoAccess(std::uintptr_t start, std::uintptr_t end, DWORD protection) {
        if (end <= start) return;
        auto run = residentRuns.upper_bound(start);
        if (run != residentRuns.begin() && std::prev(run)->second.end > start) --run;
        for (; run != residentRuns.end() && run->first < end; ++run) {
            if (protection == PAGE_NOACCESS) {
                run->second.hasNoAccess = true;
            } else if (run->second.hasNoAccess) {
                if (start <= run->first && end >= run->second.end) {
                    run->second.hasNoAccess = false;
                } else {
                    bool anyNoAccess = false;
                    for (auto it = views.lower_bound(run->first); it != views.end() && it->first < run->second.end; ++it) {
                        if (it->second.protection == PAGE_NOACCESS) {
                            anyNoAccess = true;
                            break;
                        }
                    }
                    run->second.hasNoAccess = anyNoAccess;
                }
            }
        }
    }

    bool collectable(std::uintptr_t address, std::uintptr_t end) {
        const auto proven = collectableRanges.upper_bound(address);
        if (proven != collectableRanges.begin() && std::prev(proven)->second >= end) return true;
        auto resIt = residentRuns.upper_bound(address);
        if (resIt != residentRuns.begin() && std::prev(resIt)->second.end > address) --resIt;
        bool viewsReady = false;
        Views::iterator position = views.end();
        for (auto cursor = address; cursor < end;) {
            while (resIt != residentRuns.end() && resIt->second.end <= cursor) ++resIt;
            if (resIt != residentRuns.end() && resIt->first <= cursor && !resIt->second.hasNoAccess) {
                if (!watchResident) return false;
                cursor = std::min(end, resIt->second.end);
                continue;
            }
            const auto base = cursor & ~(pageBytes - 1);
            if (!viewsReady) {
                position = views.lower_bound(base);
                viewsReady = true;
            }
            if (const auto found = viewAt(base, position); found != views.end()) {
                if (found->second.protection == PAGE_NOACCESS || (found->second.resident ? !watchResident : found->second.page->comparedWhenShared)) return false;
                cursor = std::min(end, base + pageBytes);
                continue;
            }
            const auto zeroEnd = rangeEnd(zeroViews, cursor);
            const auto collectableEnd = zeroEnd != 0 ? zeroEnd : privateAllocationEnd(cursor);
            if (collectableEnd == 0) return false;
            cursor = std::min(end, collectableEnd);
        }
        remember(collectableRanges, address, end);
        return true;
    }

    static bool verifyDirect() {
        static const bool verify = std::getenv("APS5_VERIFY_DIRECT_COLLECT") != nullptr;
        return verify;
    }

    static std::atomic<bool>& armResidentFlag() {
        static std::atomic<bool> arm{std::getenv("APS5_ARM_RESIDENT") != nullptr};
        return arm;
    }

    static bool armResidentRuns() {
        return armResidentFlag().load(std::memory_order_relaxed);
    }

    bool armResident(std::uintptr_t from, std::uintptr_t stop) {
        const auto first = views.lower_bound(from & ~(pageBytes - 1));
        if (first == views.end() || first->first > from || !writable(first->second.protection)) return false;
        const auto protection = first->second.protection;
        auto expected = first->first;
        for (auto it = first; it != views.end() && it->first < stop; ++it) {
            const auto& view = it->second;
            if (it->first != expected || !view.resident || view.protection != protection || view.hostWrites != 0 || view.hostImports != 0 || view.pins != 0) return false;
            expected = it->first + pageBytes;
        }
        if (expected < stop) return false;
        DWORD previous;
        const auto readOnly = protection == PAGE_EXECUTE_READWRITE ? PAGE_EXECUTE_READ : PAGE_READONLY;
        if (!VirtualProtect(reinterpret_cast<void*>(from), stop - from, readOnly, &previous)) fail("arm resident memory write tracking");
        for (auto it = first; it != views.end() && it->first < stop; ++it) it->second.armed |= subpagesOf(it->first, from, stop);
        return true;
    }

    void resumeResidentWrites(std::uintptr_t address, bool observed = true) {
        const auto run = std::prev(residentRuns.upper_bound(address));
        if (observed) run->second.writeObserved = true;
        forgetClean(run->first, run->second.end);
        auto spanFirst = views.end();
        std::uintptr_t spanBegin = 0;
        std::uintptr_t spanEnd = 0;
        DWORD spanProtection = 0;
        const auto flush = [&] {
            if (spanBegin == spanEnd) return;
            DWORD previous;
            if (!VirtualProtect(reinterpret_cast<void*>(spanBegin), spanEnd - spanBegin, spanProtection, &previous)) fail("resume resident guest writes");
            for (auto clear = spanFirst; clear != views.end() && clear->first < spanEnd; ++clear) {
                clear->second.armed &= static_cast<std::uint8_t>(~subpagesOf(clear->first, spanBegin, spanEnd));
            }
            spanFirst = views.end();
            spanBegin = spanEnd = 0;
        };
        for (auto it = views.lower_bound(run->first); it != views.end() && it->first < run->second.end; ++it) {
            const std::uint8_t armedMask = it->second.armed;
            if (armedMask == 0) {
                flush();
                continue;
            }
            const auto protection = it->second.protection;
            for (std::size_t sub = 0; sub < subpages; ++sub) {
                const std::uintptr_t subAddr = it->first + sub * subpageBytes;
                if (subAddr >= run->second.end) break;
                const std::uintptr_t subEnd = std::min(subAddr + subpageBytes, run->second.end);
                if ((armedMask & (1u << sub)) != 0) {
                    if (spanBegin != spanEnd && spanEnd == subAddr && spanProtection == protection) {
                        spanEnd = subEnd;
                    } else {
                        flush();
                        spanFirst = it;
                        spanBegin = subAddr;
                        spanEnd = subEnd;
                        spanProtection = protection;
                    }
                } else {
                    flush();
                }
            }
        }
        flush();
    }

    static bool committedPrivate(std::uintptr_t address, std::uintptr_t end) {
        for (auto cursor = address; cursor < end;) {
            const auto memory = query(cursor);
            if (memory.State != MEM_COMMIT || memory.Type != MEM_PRIVATE) return false;
            cursor = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
        }
        return true;
    }

    [[noreturn]] static void staleProof(std::uintptr_t address, std::uintptr_t end) {
        char text[192];
        std::snprintf(text, sizeof(text), "a private collect of guest writes succeeded over 0x%llx+0x%llx, which is no longer committed private memory (APS5_VERIFY_DIRECT_COLLECT)", static_cast<unsigned long long>(address), static_cast<unsigned long long>(end - address));
        throw std::runtime_error(text);
    }

    static std::uintptr_t rangeEnd(const std::map<std::uintptr_t, std::uintptr_t>& ranges, std::uintptr_t address) {
        const auto next = ranges.upper_bound(address);
        if (next == ranges.begin()) return 0;
        const auto allocation = std::prev(next);
        return address < allocation->second ? allocation->second : 0;
    }

    std::uintptr_t privateAllocationEnd(std::uintptr_t address) const {
        return rangeEnd(privateAllocations, address);
    }

    static constexpr std::size_t pageBytes = 0x4000;
    static constexpr std::size_t subpageBytes = 0x1000;
    static_assert(subpageBytes == 4096, "Collect reports one page per subpage");
    static constexpr std::size_t subpages = pageBytes / subpageBytes;
    static constexpr std::uint8_t allSubpages = (1u << subpages) - 1;
    static constexpr std::size_t chunkBytes = 0x200000;
    static constexpr std::size_t zeroRegionBytes = std::size_t{1} << 34;
    static constexpr std::size_t addressBytes = std::size_t{1} << 47;
    using ZeroBits = std::array<std::atomic<std::uint64_t>, chunkBytes / 4096 / 64>;
    using ZeroRegion = std::array<std::atomic<ZeroBits*>, zeroRegionBytes / chunkBytes>;

    ZeroBits* knownZeroBits(std::uintptr_t chunk) const {
        const auto region = chunk / zeroRegionBytes;
        if (region >= zeroRegions.size()) return nullptr;
        const auto* const chunks = zeroRegions[region].load(std::memory_order_acquire);
        return chunks != nullptr ? (*chunks)[chunk % zeroRegionBytes / chunkBytes].load(std::memory_order_acquire) : nullptr;
    }

    ZeroBits* sharedZeroBits(std::uintptr_t chunk) {
        const auto region = chunk / zeroRegionBytes;
        if (region >= zeroRegions.size()) return nullptr;
        auto* chunks = zeroRegions[region].load(std::memory_order_relaxed);
        if (chunks == nullptr) {
            chunks = &zeroRegionStorage.emplace_back();
            zeroRegions[region].store(chunks, std::memory_order_release);
        }
        auto& slot = (*chunks)[chunk % zeroRegionBytes / chunkBytes];
        auto* bits = slot.load(std::memory_order_relaxed);
        if (bits == nullptr) {
            bits = &zeroBitsStorage.emplace_back();
            slot.store(bits, std::memory_order_release);
        }
        return bits;
    }

    static constexpr std::size_t zeroViewBytes = 0x200000;
    struct SharedPage {
        std::array<std::uint64_t, subpages> generation = [] {
            std::array<std::uint64_t, subpages> initial{};
            initial.fill(1);
            return initial;
        }();
        std::vector<std::uintptr_t> aliases;
        std::uint64_t aliasStamp = 0;
        std::uint32_t pins = 0;
        std::uint32_t fences = 0;
        bool comparedWhenShared = false;
        std::array<std::uint64_t, subpages> stored{};
    };
    struct Section {
        HANDLE handle;
        explicit Section(HANDLE handle) : handle(handle) {}
        Section(const Section&) = delete;
        Section& operator=(const Section&) = delete;
        ~Section() { CloseHandle(handle); }
    };
    struct Saved {
        unsigned char* bytes = nullptr;
        std::size_t length;
        std::array<std::uint64_t, chunkBytes / pageBytes / 64> committed{};
        explicit Saved(std::size_t length) : length(length) {
            bytes = static_cast<unsigned char*>(VirtualAlloc(nullptr, length, MEM_RESERVE, PAGE_READWRITE));
            if (bytes == nullptr) fail("reserve unmapped direct memory");
        }
        Saved(const Saved&) = delete;
        Saved& operator=(const Saved&) = delete;
        ~Saved() { VirtualFree(bytes, 0, MEM_RELEASE); }

        void Commit(std::size_t offset) {
            const auto page = offset / pageBytes;
            const auto bit = std::uint64_t{1} << (page & 63);
            if ((committed[page >> 6] & bit) != 0) return;
            if (!VirtualAlloc(bytes + offset, pageBytes, MEM_COMMIT, PAGE_READWRITE)) fail("keep unmapped direct memory");
            committed[page >> 6] |= bit;
        }
    };
    struct Physical {
        std::weak_ptr<SharedPage> page;
        bool stored = false;
        bool comparedWhenShared = false;
        std::shared_ptr<Saved> saved;
        std::size_t savedOffset = 0;
    };
    struct View {
        std::shared_ptr<SharedPage> page;
        DWORD protection;
        std::array<std::uint64_t, subpages> seen;
        std::uint8_t armed;
        bool comparedWhenShared = false;
        std::uint32_t pins = 0;
        std::shared_ptr<Section> section;
        std::uint64_t offset;
        std::uint32_t hostWrites;
        std::uint8_t collected = 0;
        bool resident = false;
        std::shared_ptr<Physical> slot;
        std::size_t viewBytes = pageBytes;
        std::uint32_t hostImports = 0;
        bool aliasDemoted = false;
        std::uint8_t unreported = 0;
        std::uint8_t readTrapped = 0;
        std::uint8_t readTrapOpen = 0;
        bool fileBacked = false;
    };
    struct Run {
        std::uintptr_t end;
        std::array<std::uint64_t, 8> collected;
        std::uint32_t fresh;
        std::uintptr_t key;
        std::uint64_t offset;
        bool watched = false;
        bool reset = false;
        bool imported = false;
        bool writeObserved = false;
        bool hasNoAccess = false;
    };
    struct Window {
        void* view = nullptr;
        unsigned char* bytes = nullptr;
    };
    using Ranges = std::map<std::uintptr_t, std::uintptr_t>;

    static bool runCollected(const Run& run, std::size_t bit) {
        return (run.collected[bit >> 6] >> (bit & 63) & 1) != 0;
    }

    void collectResident(std::uintptr_t start, Run& run, std::uintptr_t from, std::uintptr_t stop, void** pages, std::size_t* count, bool clear, Collection collection) {
        if (clear) run.reset = true;
        const auto first = from & ~std::uintptr_t{4095};
        const auto peeked = hearing != nullptr ? peekWrites(first, stop) : std::vector<std::uintptr_t>{};
        std::vector<std::uintptr_t> blanks;
        std::copy_if(peeked.begin(), peeked.end(), std::back_inserter(blanks), [](std::uintptr_t page) { return holdsOnlyZeros(page); });
        if (run.fresh == 0 && collection == Collection::All && armPrivateBlocks()) {
            auto cursor = first;
            while (cursor < stop) {
                const auto open = skipArmed(cursor, stop);
                if (open != cursor) {
                    cursor = open;
                    continue;
                }
                const auto until = beforeArmed(cursor, stop);
                ULONG_PTR reported = (until - cursor + 4095) / 4096;
                DWORD granularity = 0;
                if (collectOwnedWrites(clear ? WRITE_WATCH_FLAG_RESET : 0, reinterpret_cast<void*>(cursor), until - cursor, pages + *count, &reported, &granularity) != 0) fail("collect resident guest writes");
                if (clear) noteWalkedBlocks(cursor, until, pages + *count, reported);
                if (from != first) {
                    for (ULONG_PTR index = 0; index < reported; ++index) pages[*count + index] = reinterpret_cast<void*>(std::max(from, reinterpret_cast<std::uintptr_t>(pages[*count + index])));
                }
                *count += reported;
                cursor = until;
            }
            for (const auto page : blanks) hear(page, CollectEvidence::Unknown);
            return;
        }
        if (run.fresh == 0) {
            if (collection == Collection::Fresh) return;
            const bool armed = !armPrivateBlocks() && armResidentRuns() && clear && run.watched && !run.writeObserved && !run.hasNoAccess && run.end - start >= 0x40000 && armResident(first, stop);
            ULONG_PTR reported = (stop - first + 4095) / 4096;
            DWORD granularity = 0;
            if (collectOwnedWrites(clear ? WRITE_WATCH_FLAG_RESET : 0, reinterpret_cast<void*>(first), stop - first, pages + *count, &reported, &granularity) != 0) fail("collect resident guest writes");
            if (from != first) {
                for (ULONG_PTR index = 0; index < reported; ++index) pages[*count + index] = reinterpret_cast<void*>(std::max(from, reinterpret_cast<std::uintptr_t>(pages[*count + index])));
            }
            *count += reported;
            if (armed) rememberClean(from, stop);
            for (const auto page : blanks) hear(page, CollectEvidence::Unknown);
            return;
        }
        std::vector<std::uintptr_t> written;
        if (collection == Collection::Fresh) {
            written = peeked;
        } else {
            std::vector<void*> found((stop - first + 4095) / 4096);
            ULONG_PTR reported = found.size();
            DWORD granularity = 0;
            if (collectOwnedWrites(clear ? WRITE_WATCH_FLAG_RESET : 0, reinterpret_cast<void*>(first), stop - first, found.data(), &reported, &granularity) != 0) fail("collect resident guest writes");
            for (ULONG_PTR index = 0; index < reported; ++index) written.push_back(reinterpret_cast<std::uintptr_t>(found[index]));
        }
        auto next = written.begin();
        std::uintptr_t resetFrom = 0;
        const auto flushReset = [&](std::uintptr_t to) {
            if (resetFrom != 0) forgetOwnedPending(resetFrom, to);
            if (resetFrom != 0 && !resetWrites(resetFrom, to)) fail("reset resident guest writes");
            resetFrom = 0;
        };
        for (auto at = first; at < stop; at += 4096) {
            const auto bit = (at - start) >> 12;
            const bool fresh = !runCollected(run, bit);
            bool wrote = false;
            while (next != written.end() && *next < at) ++next;
            if (next != written.end() && *next == at) wrote = true;
            const bool report = collection == Collection::Fresh ? fresh : collection == Collection::Armed ? !fresh && wrote : fresh || wrote;
            if (report) pages[(*count)++] = reinterpret_cast<void*>(std::max(at, from));
            if (hearing != nullptr) {
                const bool blank = std::binary_search(blanks.begin(), blanks.end(), at);
                if (report && (fresh || blank)) hear(at, blank ? CollectEvidence::Unknown : wrote ? CollectEvidence::Stored : CollectEvidence::Untouched);
                else if (fresh && clear && wrote && !blank) hear(at, CollectEvidence::Stored);
            }
            const bool settle = clear && fresh && collection != Collection::Armed;
            if (settle) {
                run.collected[bit >> 6] |= 1ull << (bit & 63);
                --run.fresh;
                forget(freshRanges, at, at + 4096);
                if (collection == Collection::Fresh && resetFrom == 0) resetFrom = at;
            } else if (collection == Collection::Fresh) {
                flushReset(at);
            }
        }
        if (collection == Collection::Fresh) flushReset(stop);
    }

    void hear(std::uintptr_t page, CollectEvidence evidence) {
        page &= ~std::uintptr_t{4095};
        hearing(page, page + 4096, evidence);
    }

    void hearUnlisted(std::uintptr_t from, std::uintptr_t to, void* const* pages, std::size_t count) {
        std::vector<std::uintptr_t> listed;
        for (std::size_t index = 0; index < count; ++index) listed.push_back(reinterpret_cast<std::uintptr_t>(pages[index]) & ~std::uintptr_t{4095});
        std::sort(listed.begin(), listed.end());
        for (auto page = from & ~std::uintptr_t{4095}; page < to; page += 4096) {
            if (!std::binary_search(listed.begin(), listed.end(), page)) hear(page, CollectEvidence::Unknown);
        }
    }

    std::vector<std::uintptr_t> peekWrites(std::uintptr_t first, std::uintptr_t stop) {
        std::vector<void*> found((stop - first + 4095) / 4096);
        ULONG_PTR reported = found.size();
        DWORD granularity = 0;
        if (GetWriteWatch(0, reinterpret_cast<void*>(first), stop - first, found.data(), &reported, &granularity) != 0) fail("peek resident guest writes");
        std::vector<std::uintptr_t> written;
        for (ULONG_PTR index = 0; index < reported; ++index) written.push_back(reinterpret_cast<std::uintptr_t>(found[index]));
        for (auto it = ownedPending.lower_bound(first & ~(ownedBlockBytes - 1)); it != ownedPending.end() && it->first < stop; ++it) {
            for (unsigned bit = 0; bit < ownedBlockBytes / 4096; ++bit) {
                const auto page = it->first + bit * 4096;
                if ((it->second & (std::uint16_t{1} << bit)) != 0 && page >= first && page < stop) written.push_back(page);
            }
        }
        std::sort(written.begin(), written.end());
        written.erase(std::unique(written.begin(), written.end()), written.end());
        return written;
    }

    Window open(HANDLE section, std::uint64_t offset, std::size_t bytes) {
        const auto lead = offset % granularity;
        Window window;
        window.view = map(section, GetCurrentProcess(), nullptr, offset - lead, lead + bytes, 0, PAGE_READWRITE, nullptr, 0);
        if (window.view == nullptr) fail("open a window on direct memory");
        window.bytes = static_cast<unsigned char*>(window.view) + lead;
        return window;
    }

    void close(Window& window) {
        if (window.view != nullptr && !unmap(GetCurrentProcess(), window.view, 0)) fail("close a window on direct memory");
        window = {};
    }

    void commitResident(std::uintptr_t base, std::size_t bytes) {
        forgetArmed(base, base + bytes);
        const DWORD flags = MEM_RESERVE | MEM_COMMIT | MEM_REPLACE_PLACEHOLDER | (watchResident ? MEM_WRITE_WATCH : 0);
        if (!allocate(GetCurrentProcess(), reinterpret_cast<void*>(base), bytes, flags, PAGE_READWRITE, nullptr, 0)) fail("replace guest placeholder with resident direct memory");
        if (watchResident) markZero(base, base + bytes);
    }

    static std::size_t hostPages(std::size_t bytes) {
        return (bytes + subpageBytes - 1) & ~(subpageBytes - 1);
    }

    void commitSection(HANDLE section, std::uint64_t offset, std::size_t bytes) {
        auto window = open(section, offset, bytes);
        const auto memory = query(reinterpret_cast<std::uintptr_t>(window.bytes));
        if ((memory.State != MEM_COMMIT || memory.RegionSize < bytes) && !VirtualAlloc(window.bytes, bytes, MEM_COMMIT, PAGE_READWRITE)) {
            const auto error = GetLastError();
            close(window);
            throw std::system_error(static_cast<int>(error), std::system_category(), "commit direct memory pages");
        }
        close(window);
    }

    void mapShared(std::uintptr_t base, HANDLE section, std::uint64_t offset, DWORD protection, DWORD viewProtection = PAGE_EXECUTE_READWRITE, std::size_t sectionBytes = pageBytes, bool committed = false) {
        void* page = reinterpret_cast<void*>(base);
        const auto viewBytes = hostPages(sectionBytes);
        if (viewBytes != pageBytes) split(base, viewBytes);
        if (!map(section, GetCurrentProcess(), page, offset, sectionBytes, MEM_REPLACE_PLACEHOLDER, viewProtection, nullptr, 0)) fail("map shared guest page");
        if (!committed && query(base).State == MEM_RESERVE && !VirtualAlloc(page, viewBytes, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) fail("commit shared guest page");
        DWORD previous;
        if (!VirtualProtect(page, viewBytes, protection, &previous)) fail("protect shared guest page");
        if (viewBytes == pageBytes) return;
        void* zeros = reinterpret_cast<void*>(base + viewBytes);
        if (!allocate(GetCurrentProcess(), zeros, pageBytes - viewBytes, MEM_RESERVE | MEM_COMMIT | MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0)) fail("replace guest placeholder past the end of a file with zero pages");
        if (!VirtualProtect(zeros, pageBytes - viewBytes, protection, &previous)) fail("protect guest pages past the end of a file");
    }

    void mapRun(std::uintptr_t base, std::size_t bytes, HANDLE section, std::uint64_t offset) {
        if (!map(section, GetCurrentProcess(), reinterpret_cast<void*>(base), offset, bytes, MEM_REPLACE_PLACEHOLDER, PAGE_EXECUTE_READWRITE, nullptr, 0)) fail("map a run of shared guest pages");
    }

    void mapZeroView(std::uintptr_t base, std::size_t bytes) {
        if (!map(zeroSection, GetCurrentProcess(), reinterpret_cast<void*>(base), 0, bytes, MEM_REPLACE_PLACEHOLDER, PAGE_READONLY, nullptr, 0)) fail("map a read-only zero guest view");
    }

    struct ViewPart {
        std::uintptr_t base;
        std::uintptr_t end;
        DWORD protection;
        bool committed;
    };

    static std::vector<ViewPart> viewParts(std::uintptr_t start) {
        std::vector<ViewPart> parts;
        for (auto cursor = start;;) {
            const auto part = query(cursor);
            if (reinterpret_cast<std::uintptr_t>(part.AllocationBase) != start) return parts;
            const auto end = reinterpret_cast<std::uintptr_t>(part.BaseAddress) + part.RegionSize;
            parts.push_back({cursor, end, part.Protect, part.State == MEM_COMMIT});
            cursor = end;
        }
    }

    static void protectSplitView(const std::vector<ViewPart>& parts, std::uintptr_t at) {
        for (const auto& part : parts) {
            if (!part.committed) continue;
            for (const auto [from, to] : {std::pair{part.base, std::min(part.end, at)}, std::pair{std::max(part.base, at), part.end}}) {
                DWORD previous;
                if (from < to && !VirtualProtect(reinterpret_cast<void*>(from), to - from, part.protection, &previous)) fail("protect a split run of shared guest pages");
            }
        }
    }

    void breakZeroView(std::uintptr_t at) {
        if (rangeEnd(zeroViews, at) == 0) return;
        const auto start = reinterpret_cast<std::uintptr_t>(query(at).AllocationBase);
        if (start == at) return;
        const auto parts = viewParts(start);
        if (!unmap(GetCurrentProcess(), reinterpret_cast<void*>(start), MEM_PRESERVE_PLACEHOLDER)) fail("unmap a read-only zero guest view to split it");
        if (!VirtualFree(reinterpret_cast<void*>(start), at - start, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("split the placeholder of a read-only zero guest view");
        mapZeroView(start, at - start);
        mapZeroView(at, parts.back().end - at);
        protectSplitView(parts, at);
    }

    void breakView(std::uintptr_t at) {
        const auto memory = query(at);
        if (memory.State == MEM_FREE || memory.Type != MEM_MAPPED) return;
        const auto start = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
        if (start == at) return;
        const auto first = views.find(start);
        if (first == views.end()) return;
        const auto parts = viewParts(start);
        const auto stop = parts.back().end;
        const auto section = first->second.section;
        const auto offset = first->second.offset;
        std::vector<unsigned char> saved;
        for (auto it = views.lower_bound(start); it != views.end() && it->first < stop; ++it) {
            for (std::size_t sub = 0; sub < subpages; ++sub) {
                const auto* bytes = reinterpret_cast<const unsigned char*>(it->first + sub * subpageBytes);
                if ((it->second.armed & (1u << sub)) != 0) saved.insert(saved.end(), bytes, bytes + subpageBytes);
            }
        }
        if (!unmap(GetCurrentProcess(), reinterpret_cast<void*>(start), MEM_PRESERVE_PLACEHOLDER)) fail("unmap a run of shared guest pages to split it");
        split(start, at - start);
        mapRun(start, at - start, section->handle, offset);
        mapRun(at, stop - at, section->handle, offset + (at - start));
        protectSplitView(parts, at);
        const auto* before = saved.data();
        for (auto it = views.lower_bound(start); it != views.end() && it->first < stop; ++it) {
            std::uint8_t written = 0;
            for (std::size_t sub = 0; sub < subpages; ++sub) {
                if ((it->second.armed & (1u << sub)) == 0) continue;
                if (std::memcmp(reinterpret_cast<const void*>(it->first + sub * subpageBytes), before, subpageBytes) != 0) written |= static_cast<std::uint8_t>(1u << sub);
                before += subpageBytes;
            }
            if (written != 0) invalidate(*it->second.page, written);
        }
    }

    std::optional<std::vector<bool>> touchedPages(const std::pair<const std::uintptr_t, Run>& entry) {
        const auto& [start, run] = entry;
        if (!run.watched || run.reset || run.imported) return std::nullopt;
        std::vector<void*> dirty((run.end - start) / subpageBytes);
        ULONG_PTR reported = dirty.size();
        DWORD granularity = 0;
        if (watchWrites(0, reinterpret_cast<void*>(start), run.end - start, dirty.data(), &reported, &granularity) != 0) return std::nullopt;
        return TouchedPages(start, (run.end - start) / pageBytes, dirty.data(), reported);
    }

    std::shared_ptr<Section> ownedSection(HANDLE section) {
        const auto key = reinterpret_cast<std::uintptr_t>(section);
        if (shortcuts) {
            if (const auto found = ownedSections.find(key); found != ownedSections.end()) {
                if (auto owned = found->second.lock(); owned && sameSection(section, owned->handle)) return owned;
            }
        }
        HANDLE duplicate = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), section, GetCurrentProcess(), &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) fail("keep shared guest section");
        auto owned = std::make_shared<Section>(duplicate);
        if (shortcuts) {
            if (ownedSections.size() >= ownedSectionsSwept) {
                std::erase_if(ownedSections, [](const auto& entry) { return entry.second.expired(); });
                ownedSectionsSwept = std::max<std::size_t>(64, 2 * ownedSections.size());
            }
            ownedSections[key] = owned;
        }
        return owned;
    }

    static bool blank(std::uintptr_t page) {
        const auto* words = reinterpret_cast<const std::uint64_t*>(page);
        for (std::size_t i = 0; i < pageBytes / sizeof(std::uint64_t); ++i) {
            if (words[i] != 0) return false;
        }
        return true;
    }

    std::map<std::uintptr_t, Run>::iterator residentRun(std::uintptr_t key, std::uint64_t offset) {
        const auto next = residentIndex.upper_bound(std::make_pair(key, offset));
        if (next == residentIndex.begin()) return residentRuns.end();
        const auto& [first, run] = *std::prev(next);
        return first.first == key && offset - first.second < run->second.end - run->first ? run : residentRuns.end();
    }

    std::map<std::pair<std::uintptr_t, std::uint64_t>, std::map<std::uintptr_t, Run>::iterator>::iterator indexEntry(std::map<std::uintptr_t, Run>::iterator run) {
        const auto found = residentIndex.find(std::make_pair(run->second.key, run->second.offset));
        return found != residentIndex.end() && found->second == run ? found : residentIndex.end();
    }

    void demote(std::uintptr_t address, bool alias = false) {
        mutex.Replace();
        const auto run = std::prev(residentRuns.upper_bound(address));
        const auto start = run->first;
        const auto stop = run->second.end;
        forgetClean(start, stop);
        disown(start, stop);
        forgetOwnedPending(start, stop);
        forgetZero(start, stop);
        const auto entry = indexEntry(run);
        const bool indexed = entry != residentIndex.end();
        std::vector<std::pair<std::shared_ptr<SharedPage>, std::shared_ptr<Physical>>> created;
        created.reserve((stop - start) / pageBytes);
        std::map<std::pair<std::uintptr_t, std::uint64_t>, std::shared_ptr<Physical>> staged;
        for (auto page = start; page < stop; page += pageBytes) {
            const auto& view = views.at(page);
            auto shared = std::make_shared<SharedPage>();
            shared->aliases.push_back(page);
            shared->aliasStamp = aliasSerial.fetch_add(1, std::memory_order_acq_rel) + 1;
            shared->pins = view.pins;
            shared->comparedWhenShared = view.comparedWhenShared;
            auto slot = std::make_shared<Physical>();
            slot->page = shared;
            slot->comparedWhenShared = view.comparedWhenShared;
            if (indexed) staged.emplace(std::make_pair(run->second.key, view.offset), slot);
            created.emplace_back(std::move(shared), std::move(slot));
        }
        DWORD previous;
        if (!VirtualProtect(reinterpret_cast<void*>(start), stop - start, PAGE_READONLY, &previous)) fail("fence resident guest pages");
        const auto section = views.at(start).section;
        const auto touched = shortcuts ? touchedPages(*run) : std::nullopt;
        auto window = open(section->handle, views.at(start).offset, stop - start);
        const auto backing = query(reinterpret_cast<std::uintptr_t>(window.bytes));
        const bool uniform = backing.RegionSize >= stop - start;
        const bool neverStored = uniform && backing.State == MEM_RESERVE;
        if (backing.State == MEM_RESERVE && !VirtualAlloc(window.bytes, stop - start, MEM_COMMIT, PAGE_READWRITE)) fail("commit direct memory pages");
        if (!touched || !neverStored) std::memcpy(window.bytes, reinterpret_cast<const void*>(start), stop - start);
        else {
            for (auto page = start; page < stop; page += pageBytes) {
                if ((*touched)[(page - start) / pageBytes]) std::memcpy(window.bytes + (page - start), reinterpret_cast<const void*>(page), pageBytes);
                else if (verifyShortcuts && !blank(page)) fail("a guest page left out of a shared copy holds data");
            }
        }
        close(window);
        forgetArmed(start, stop);
        if (!VirtualFree(reinterpret_cast<void*>(start), stop - start, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("release resident guest pages");
        physical.merge(staged);
        for (auto& [key, slot] : staged) physical.find(key)->second = std::move(slot);
        for (auto page = start; page < stop; page += pageBytes) {
            auto& view = views.at(page);
            takeFront(page, pageBytes, stop - page);
            mapShared(page, view.section->handle, view.offset, view.protection, PAGE_EXECUTE_READWRITE, pageBytes, shortcuts && uniform);
            auto& [shared, slot] = created[(page - start) / pageBytes];
            view.page = std::move(shared);
            view.slot = std::move(slot);
            view.slot->stored = true;
            view.resident = false;
            view.aliasDemoted = alias;
            view.unreported = view.page->comparedWhenShared ? allSubpages : std::uint8_t{0};
            view.seen.fill(0);
            view.armed = 0;
            view.collected = 0;
            for (std::size_t sub = 0; sub < subpages; ++sub) {
                if (runCollected(run->second, ((page - start) >> 12) + sub)) view.collected |= static_cast<std::uint8_t>(1u << sub);
            }
            invalidate(*view.page);
        }
        if (indexed) residentIndex.erase(entry);
        forgetArmed(run->first, run->second.end);
        residentRuns.erase(run);
    }

    void breakRun(std::uintptr_t at) {
        const auto next = residentRuns.upper_bound(at);
        if (next == residentRuns.begin()) return;
        const auto run = std::prev(next);
        if (at > run->first && at < run->second.end) demote(at);
    }

    void evict(std::map<std::uintptr_t, Run>::iterator run) {
        const auto start = run->first;
        const auto stop = run->second.end;
        disown(start, stop);
        forgetOwnedPending(start, stop);
        forgetZero(start, stop);
        DWORD previous;
        if (!VirtualProtect(reinterpret_cast<void*>(start), stop - start, PAGE_READONLY, &previous)) fail("open resident guest pages");
        const auto entry = indexEntry(run);
        const bool indexed = entry != residentIndex.end();
        const auto touched = indexed ? touchedPages(*run) : std::nullopt;
        std::shared_ptr<Saved> saved;
        for (auto page = start; page < stop; page += pageBytes) {
            const auto found = views.find(page);
            const auto& view = found->second;
            const bool written = indexed && (!touched || (*touched)[(page - start) / pageBytes]) && !blank(page);
            if (written || (indexed && view.comparedWhenShared)) {
                auto& slot = physical[std::make_pair(run->second.key, view.offset)];
                if (!slot) slot = std::make_shared<Physical>();
                slot->comparedWhenShared = view.comparedWhenShared;
                if (written) {
                    if (!saved) saved = savedMemory(stop - start);
                    saved->Commit(page - start);
                    std::memcpy(saved->bytes + (page - start), reinterpret_cast<const void*>(page), pageBytes);
                    slot->saved = saved;
                    slot->savedOffset = page - start;
                }
            }
            views.erase(found);
        }
        if (indexed) residentIndex.erase(entry);
        forget(freshRanges, start, stop);
        forgetArmed(run->first, run->second.end);
        residentRuns.erase(run);
    }

    std::shared_ptr<Saved> savedMemory(std::size_t bytes) {
        for (const auto& saved : savedPool) {
            if (saved.use_count() == 1 && saved->length == bytes) return saved;
        }
        constexpr std::size_t limit = 32u * 1024u * 1024u;
        const auto reserved = (bytes + granularity - 1) / granularity * granularity;
        for (auto it = savedPool.begin(); reserved <= limit && savedPoolBytes > limit - reserved && it != savedPool.end();) {
            if (it->use_count() != 1) {
                ++it;
                continue;
            }
            savedPoolBytes -= ((*it)->length + granularity - 1) / granularity * granularity;
            it = savedPool.erase(it);
        }
        auto saved = std::make_shared<Saved>(bytes);
        if (reserved <= limit && savedPoolBytes <= limit - reserved) {
            savedPool.push_back(saved);
            savedPoolBytes += reserved;
        }
        return saved;
    }

    static void forget(Ranges& ranges, std::uintptr_t start, std::uintptr_t end) {
        auto it = ranges.lower_bound(start);
        if (it != ranges.begin() && std::prev(it)->second > start) --it;
        while (it != ranges.end() && it->first < end) {
            const auto first = it->first;
            const auto last = it->second;
            it = ranges.erase(it);
            if (first < start) ranges.emplace(first, start);
            if (last > end) it = ranges.emplace(end, last).first;
        }
    }

    static void remember(Ranges& ranges, std::uintptr_t start, std::uintptr_t end) {
        auto it = ranges.lower_bound(start);
        if (it != ranges.begin() && std::prev(it)->second >= start) --it;
        while (it != ranges.end() && it->first <= end) {
            start = std::min(start, it->first);
            end = std::max(end, it->second);
            it = ranges.erase(it);
        }
        ranges.emplace(start, end);
    }

    void forgetClean(std::uintptr_t start, std::uintptr_t end) {
        forget(cleanRanges, start, end);
    }

    void rememberClean(std::uintptr_t start, std::uintptr_t end) {
        remember(cleanRanges, start, end);
    }

    void invalidate(SharedPage& page, std::uint8_t mask = allSubpages) {
        for (std::size_t sub = 0; sub < subpages; ++sub) {
            if ((mask & (1u << sub)) == 0) continue;
            ++page.generation[sub];
            for (const auto alias : page.aliases) forgetClean(alias + sub * subpageBytes, alias + (sub + 1) * subpageBytes);
        }
    }

    void invalidate(std::uintptr_t base, const View& view, std::uint8_t mask = allSubpages) {
        if (view.page) {
            invalidate(*view.page, mask);
            return;
        }
        for (std::size_t sub = 0; sub < subpages; ++sub) {
            if ((mask & (1u << sub)) != 0) forgetClean(base + sub * subpageBytes, base + (sub + 1) * subpageBytes);
        }
    }

    static std::uint8_t subpagesOf(std::uintptr_t base, std::uintptr_t address, std::uintptr_t end) {
        const auto from = std::max(address, base);
        const auto to = std::min(end, base + pageBytes);
        if (to <= from) return 0;
        const auto first = (from - base) / subpageBytes;
        const auto last = (to - 1 - base) / subpageBytes;
        return static_cast<std::uint8_t>(((1u << (last + 1)) - 1) & ~((1u << first) - 1));
    }

    static void protectSubpages(std::uintptr_t base, std::uint8_t mask, DWORD protection, const char* operation,
        std::size_t viewBytes = pageBytes, std::uint8_t* armed = nullptr) {
        for (std::size_t sub = 0; sub < subpages;) {
            if ((mask & (1u << sub)) == 0) {
                ++sub;
                continue;
            }
            auto stop = sub + 1;
            while (stop < subpages && (mask & (1u << stop)) != 0 && stop * subpageBytes != viewBytes) ++stop;
            DWORD previous;
            if (!VirtualProtect(reinterpret_cast<void*>(base + sub * subpageBytes), (stop - sub) * subpageBytes, protection, &previous)) fail(operation);
            if (armed != nullptr) {
                const auto changed = static_cast<std::uint8_t>(((1u << stop) - 1) & ~((1u << sub) - 1));
                *armed &= static_cast<std::uint8_t>(~changed);
            }
            sub = stop;
        }
    }

    bool sameSection(HANDLE first, HANDLE second) const {
        return compare != nullptr && compare(first, second);
    }

    static bool writable(DWORD protection) {
        return protection == PAGE_READWRITE || protection == PAGE_EXECUTE_READWRITE;
    }
    static bool readable(const MEMORY_BASIC_INFORMATION& memory) {
        const auto protection = memory.Protect & 0xffu;
        return memory.State == MEM_COMMIT && (memory.Protect & PAGE_GUARD) == 0 &&
            (protection == PAGE_READONLY || protection == PAGE_READWRITE || protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_READ || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY);
    }
    using AllocateFunction = PVOID (WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    using MapFunction = PVOID (WINAPI*)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    using UnmapFunction = BOOL (WINAPI*)(HANDLE, PVOID, ULONG);
    using CompareFunction = BOOL (WINAPI*)(HANDLE, HANDLE);

    WindowsMappings() {
        const auto module = GetModuleHandleW(L"KernelBase.dll");
        if (!module) fail("load Windows memory API");
        allocate = reinterpret_cast<AllocateFunction>(GetProcAddress(module, "VirtualAlloc2"));
        map = reinterpret_cast<MapFunction>(GetProcAddress(module, "MapViewOfFile3"));
        unmap = reinterpret_cast<UnmapFunction>(GetProcAddress(module, "UnmapViewOfFile2"));
        if (!allocate || !map || !unmap) throw std::runtime_error("Windows placeholder memory APIs are required");
        compare = reinterpret_cast<CompareFunction>(GetProcAddress(module, "CompareObjectHandles"));
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        granularity = system.dwAllocationGranularity;
    }

    [[noreturn]] static void fail(const char* operation) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
    }

    static MEMORY_BASIC_INFORMATION query(std::uintptr_t address) {
        MEMORY_BASIC_INFORMATION memory{};
#ifdef APS5_COUNT_MAPPING_QUERIES
        queries.fetch_add(1, std::memory_order_relaxed);
#endif
        if (VirtualQuery(reinterpret_cast<void*>(address), &memory, sizeof(memory)) != sizeof(memory)) fail("query guest memory");
        return memory;
    }

    static std::uintptr_t split(std::uintptr_t address, std::size_t bytes) {
        auto memory = query(address);
        memory = query(reinterpret_cast<std::uintptr_t>(memory.AllocationBase));
        if (memory.State != MEM_RESERVE) throw std::runtime_error("guest mapping requires a placeholder");
        const auto base = reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
        if (address != base) {
            if (!VirtualFree(reinterpret_cast<void*>(base), address - base, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("split guest placeholder prefix");
            memory = query(address);
        }
        if (memory.RegionSize < bytes) throw std::runtime_error("guest placeholder is too small");
        if (memory.RegionSize != bytes && !VirtualFree(reinterpret_cast<void*>(address), bytes, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("split guest placeholder suffix");
        return address + memory.RegionSize;
    }

    void takeFront(std::uintptr_t address, std::size_t bytes, std::size_t placeholderBytes) {
        if (!shortcuts) split(address, bytes);
        else if (bytes != placeholderBytes && !VirtualFree(reinterpret_cast<void*>(address), bytes, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("split guest placeholder suffix");
    }

    static void requireCommitted(std::uintptr_t address, std::size_t bytes) {
        for (auto cursor = address; cursor < address + bytes;) {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<void*>(cursor), &memory, sizeof(memory)) != sizeof(memory)) fail("query guest memory");
            if (memory.State != MEM_COMMIT) fail("a shared guest page taken for stored is not committed");
            cursor = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
        }
    }

    void requireUnmapped(std::uintptr_t address, std::uintptr_t end) const {
        const auto view = views.lower_bound(address);
        const auto run = residentRuns.lower_bound(address);
        if ((view != views.end() && view->first < end) || (run != residentRuns.end() && run->first < end)) fail("a reserved guest range still has mapped pages");
    }

    static bool cutPlaceholder(std::uintptr_t address, std::size_t bytes) {
        const auto memory = query(address);
        if (memory.State != MEM_RESERVE || memory.Type != MEM_PRIVATE || memory.RegionSize < bytes) return false;
        const auto base = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
        if (base != address) {
            const auto front = query(base);
            if (front.State != MEM_RESERVE || front.RegionSize < address - base) return false;
            if (!VirtualFree(reinterpret_cast<void*>(base), address - base, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("split guest placeholder prefix");
        }
        if (memory.RegionSize != bytes && !VirtualFree(reinterpret_cast<void*>(address), bytes, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("split guest placeholder suffix");
        return true;
    }

    void reset(std::uintptr_t address, std::size_t bytes) {
        mutex.Replace();
        disown(address, address + bytes);
        forgetOwnedPending(address, address + bytes);
        forgetZero(address, address + bytes);
        collectableRanges.clear();
        const auto end = address + bytes;
        privateAllocations.erase(privateAllocations.lower_bound(address), privateAllocations.lower_bound(end));
        breakZeroView(address);
        breakZeroView(end);
        forget(zeroViews, address, end);
        forgetClean(address, end);
        forgetArmed(address, end);
        breakRun(address);
        breakRun(end);
        if (shortcuts && cutPlaceholder(address, bytes)) {
            if (verifyShortcuts) requireUnmapped(address, end);
            return;
        }
        breakView(address);
        breakView(end);
        if (const auto run = residentRuns.find(address); run != residentRuns.end() && run->second.end == end) {
            const auto memory = query(address);
            if (reinterpret_cast<std::uintptr_t>(memory.AllocationBase) != address) throw std::runtime_error("cannot release part of a host allocation");
            if (memory.Type != MEM_PRIVATE) throw std::runtime_error("resident guest mapping is not private memory");
            auto allocationEnd = address;
            do {
                const auto part = query(allocationEnd);
                if (part.AllocationBase != memory.AllocationBase) break;
                allocationEnd = reinterpret_cast<std::uintptr_t>(part.BaseAddress) + part.RegionSize;
            } while (allocationEnd < end);
            if (allocationEnd != end || query(end).AllocationBase == memory.AllocationBase) throw std::runtime_error("guest release truncates a host allocation");
            evict(run);
            if (!VirtualFree(reinterpret_cast<void*>(address), bytes, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("release private guest memory");
            return;
        }
        for (auto cursor = address; cursor < end;) {
            const auto memory = query(cursor);
            if (memory.State == MEM_RESERVE) {
                cursor = std::min(end, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
                continue;
            }
            if (reinterpret_cast<std::uintptr_t>(memory.AllocationBase) != cursor) throw std::runtime_error("cannot release part of a host allocation");
            auto allocationEnd = cursor;
            do {
                const auto part = query(allocationEnd);
                if (part.AllocationBase != memory.AllocationBase) break;
                allocationEnd = reinterpret_cast<std::uintptr_t>(part.BaseAddress) + part.RegionSize;
            } while (allocationEnd < end);
            if (allocationEnd > end || query(allocationEnd).AllocationBase == memory.AllocationBase) throw std::runtime_error("guest release truncates a host allocation");
            if (memory.Type == MEM_MAPPED) {
                if (!unmap(GetCurrentProcess(), reinterpret_cast<void*>(cursor), MEM_PRESERVE_PLACEHOLDER)) fail("unmap shared guest page");
                for (auto found = views.lower_bound(cursor); found != views.end() && found->first < allocationEnd;) {
                    if (found->second.page != nullptr) {
                        std::erase(found->second.page->aliases, found->first);
                        found->second.page->aliasStamp = aliasSerial.fetch_add(1, std::memory_order_acq_rel) + 1;
                    }
                    found = views.erase(found);
                }
                forget(freshRanges, cursor, allocationEnd);
            } else if (memory.Type == MEM_PRIVATE) {
                if (const auto run = residentRuns.find(cursor); run != residentRuns.end()) evict(run);
                if (!VirtualFree(reinterpret_cast<void*>(cursor), allocationEnd - cursor, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) fail("release private guest memory");
            } else {
                throw std::runtime_error("unsupported guest mapping type");
            }
            cursor = allocationEnd;
        }
        const auto last = query(reinterpret_cast<std::uintptr_t>(query(end - 1).AllocationBase));
        const auto lastBase = reinterpret_cast<std::uintptr_t>(last.BaseAddress);
        if (lastBase + last.RegionSize > end) split(lastBase, end - lastBase);
        const auto first = query(address);
        split(address, std::min(bytes, reinterpret_cast<std::uintptr_t>(first.BaseAddress) + first.RegionSize - address));
        if (query(address).RegionSize != bytes && !VirtualFree(reinterpret_cast<void*>(address), bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS)) fail("coalesce guest placeholders");
    }

    void* mapAliasRuns(std::uintptr_t address, std::size_t bytes) {
        auto* reserved = allocate(GetCurrentProcess(), nullptr, bytes, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0);
        if (reserved == nullptr) fail("reserve a read-write alias of shared guest memory");
        const auto base = reinterpret_cast<std::uintptr_t>(reserved);
        try {
            for (std::size_t done = 0; done < bytes;) {
                const auto& first = views.at(address + done);
                auto run = pageBytes;
                while (done + run < bytes) {
                    const auto& next = views.at(address + done + run);
                    if (next.offset != first.offset + run || (next.section != first.section && !sameSection(next.section->handle, first.section->handle))) break;
                    run += pageBytes;
                }
                split(base + done, run);
                if (!map(first.section->handle, GetCurrentProcess(), reinterpret_cast<void*>(base + done), first.offset, run, MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0)) fail("map a run of a read-write alias of shared guest memory");
                done += run;
            }
        } catch (...) {
            releaseAlias(base, bytes);
            throw;
        }
        splitAliases.emplace(base, bytes);
        return reserved;
    }

    DWORD releaseAlias(std::uintptr_t base, std::size_t bytes) {
        DWORD error = ERROR_SUCCESS;
        for (auto cursor = base; cursor < base + bytes;) {
            const auto memory = query(cursor);
            const auto released = memory.State == MEM_RESERVE ? VirtualFree(memory.BaseAddress, 0, MEM_RELEASE) : unmap(GetCurrentProcess(), memory.BaseAddress, 0);
            if (!released && error == ERROR_SUCCESS) error = GetLastError();
            cursor = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
        }
        return error;
    }

    std::map<std::uintptr_t, std::uint64_t> ownedWords;
    std::map<std::uintptr_t, std::uint16_t> ownedPending;
    std::unordered_map<std::uintptr_t, ArmedBlock> armedPrivate;
    OwnedRanges ownedPins;
    OwnedRanges ownedHostAccess;
    OwnedRanges ownedHostStores;
    std::vector<PointerImport> openPointerImports;
    std::size_t fencedPages = 0;
    std::vector<WaitingHostStore> waitingHostStores;
    std::atomic<std::uint64_t> hostStoresEnded{0};
    std::condition_variable_any pointerImportsDone;
    std::uint64_t nextOwned = 1;
    Ranges cleanRanges;
    Ranges collectableRanges;
    Ranges privateAllocations;
    Ranges zeroViews;
#ifdef APS5_COUNT_MAPPING_QUERIES
    std::uint64_t collectSystemCalls = 0;
    std::uint64_t collectPieces = 0;
#endif
    Ranges freshRanges;
    std::unordered_map<std::uintptr_t, std::array<std::uint64_t, chunkBytes / 4096 / 64>> zeroPages;
    std::array<std::atomic<ZeroRegion*>, addressBytes / zeroRegionBytes> zeroRegions{};
    std::deque<ZeroRegion> zeroRegionStorage;
    std::deque<ZeroBits> zeroBitsStorage;
    std::atomic<std::uint64_t> zeroMarks{0};
    std::map<std::uintptr_t, View> views;

    using Views = std::map<std::uintptr_t, View>;

    Views::iterator viewAt(std::uintptr_t base, Views::iterator& position) {
        if (position != views.end() && position->first < base) {
            ++position;
            if (position != views.end() && position->first < base) position = views.lower_bound(base);
        }
        return position != views.end() && position->first == base ? position : views.end();
    }
    std::map<std::pair<std::uintptr_t, std::uint64_t>, std::shared_ptr<Physical>> physical;
    std::map<std::uintptr_t, Run> residentRuns;
    std::map<std::pair<std::uintptr_t, std::uint64_t>, std::map<std::uintptr_t, Run>::iterator> residentIndex;
    std::vector<std::shared_ptr<Saved>> savedPool;
    std::size_t savedPoolBytes = 0;
    std::map<std::uintptr_t, std::size_t> splitAliases;
    std::size_t granularity = 0x10000;
    bool watchResident = false;
    bool largeZeroViews = std::getenv("APS5_NO_LARGE_ZERO_VIEWS") == nullptr;
    bool shortcuts = std::getenv("APS5_NO_MAPPING_SHORTCUT") == nullptr;
    bool verifyShortcuts = std::getenv("APS5_VERIFY_MAPPING_SHORTCUT") != nullptr;
    std::unordered_map<std::uintptr_t, std::weak_ptr<Section>> ownedSections;
    std::size_t ownedSectionsSwept = 64;
    std::atomic<std::uint64_t> aliasSerial{1};
    std::atomic<CollectEvidenceHook> evidenceHook{nullptr};
    CollectEvidenceHook hearing = nullptr;
#ifdef APS5_COUNT_MAPPING_QUERIES
    static inline std::atomic<std::uint64_t> queries{0};
    static inline std::atomic<std::uint64_t> knownZeroLocks{0};
#endif
    Lock mutex;
    HANDLE zeroSection = nullptr;
    AllocateFunction allocate = nullptr;
    MapFunction map = nullptr;
    UnmapFunction unmap = nullptr;
    CompareFunction compare = nullptr;
};

}
#endif

#endif
