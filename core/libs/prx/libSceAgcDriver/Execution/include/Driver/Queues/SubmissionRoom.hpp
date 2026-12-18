#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_QUEUES_SUBMISSIONROOM_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_QUEUES_SUBMISSIONROOM_HPP

#include <chrono>
#include <cstdint>

namespace AgcDriver::DriverDetail {

struct SubmissionRoom {
    std::uint64_t graphicsExpired = 0;
    std::uint64_t anyExpired = 0;

    bool Exempt(std::uint64_t serial) const {
        return serial == graphicsExpired || serial == anyExpired;
    }

    bool GraphicsFull(std::uint64_t ahead, std::uint64_t accepted, std::uint64_t oldestGraphics) const {
        return ahead != 0 && oldestGraphics != 0 && !Exempt(oldestGraphics) && accepted - oldestGraphics >= ahead;
    }

    bool AnyFull(std::uint64_t aheadAll, std::uint64_t accepted, std::uint64_t oldestGraphics, std::uint64_t oldestAny) const {
        return aheadAll != 0 && oldestGraphics != 0 && oldestAny != 0 && !Exempt(oldestAny) && accepted - oldestAny >= aheadAll;
    }
};

struct SubmissionRoomBlocker {
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::seconds Timeout{1};
    std::uint64_t serial = 0;
    Clock::time_point deadline;

    SubmissionRoomBlocker(std::uint64_t serial, Clock::time_point now) : serial(serial), deadline(now + Timeout) {}

    bool Expired(std::uint64_t serialNow, Clock::time_point now) {
        if (serialNow != serial) {
            serial = serialNow;
            deadline = now + Timeout;
            return false;
        }
        return serial != 0 && now >= deadline;
    }
};

struct SubmissionRoomWait {
    using Clock = SubmissionRoomBlocker::Clock;
    static constexpr auto Timeout = SubmissionRoomBlocker::Timeout;
    SubmissionRoomBlocker graphics;
    SubmissionRoomBlocker any;

    SubmissionRoomWait(std::uint64_t graphics, std::uint64_t any, Clock::time_point now) : graphics(graphics, now), any(any, now) {}

    void Expire(SubmissionRoom& room, std::uint64_t graphicsNow, std::uint64_t anyNow, Clock::time_point now) {
        if (graphics.Expired(graphicsNow, now)) room.graphicsExpired = graphics.serial;
        if (any.Expired(anyNow, now)) room.anyExpired = any.serial;
    }
};

}

#endif
