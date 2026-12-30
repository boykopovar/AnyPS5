#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>

class PadGyroBias {
public:
    using Axes = std::array<float, 3>;

    bool Add(const Axes& gyro, std::uint64_t time) {
        if (samples != 0 && (time < last || time - last > kLongestGap)) samples = 0;
        if (samples == 0) {
            started = time;
            lowest = highest = gyro;
            sums = {};
        }
        last = time;
        ++samples;
        for (std::size_t axis = 0; axis < gyro.size(); ++axis) {
            lowest[axis] = std::min(lowest[axis], gyro[axis]);
            highest[axis] = std::max(highest[axis], gyro[axis]);
            sums[axis] += gyro[axis];
        }
        if (time - started < kWindow) return false;
        return CloseWindow();
    }

    void Skip() { samples = 0; }

    const Axes& Value() const { return bias; }

private:
    static constexpr std::uint64_t kWindow = 1000000;
    static constexpr std::uint64_t kLongestGap = 250000;
    static constexpr float kDegree = std::numbers::pi_v<float> / 180.0f;
    static constexpr float kStillDeviation = 1.0f * kDegree;
    static constexpr float kQuietDeviation = 3.0f * kDegree;
    static constexpr float kStillStep = 6.0f * kDegree;
    static constexpr float kQuietStep = 0.5f * kDegree;
    static constexpr int kQuietWindows = 6;
    static constexpr int kQuietWindowsNeeded = 4;

    bool CloseWindow() {
        Axes mean;
        for (std::size_t axis = 0; axis < mean.size(); ++axis) mean[axis] = static_cast<float>(sums[axis] / samples);
        samples = 0;
        ++windows;
        if (Within(mean, kStillDeviation)) {
            MoveTo(mean, kStillStep);
            RestartWindows();
            return true;
        }
        if (Within(mean, kQuietDeviation)) {
            for (std::size_t axis = 0; axis < mean.size(); ++axis) quietMeans[axis] += mean[axis];
            ++quiet;
        }
        if (windows != kQuietWindows) return false;
        const bool moved = quiet >= kQuietWindowsNeeded;
        if (moved) {
            for (float& value : quietMeans) value /= static_cast<float>(quiet);
            MoveTo(quietMeans, kQuietStep);
        }
        RestartWindows();
        return moved;
    }

    bool Within(const Axes& mean, float deviation) const {
        for (std::size_t axis = 0; axis < mean.size(); ++axis) {
            const float above = highest[axis] - mean[axis];
            const float below = mean[axis] - lowest[axis];
            if (above * above + below * below >= 2.0f * deviation * deviation) return false;
        }
        return true;
    }

    void MoveTo(const Axes& target, float step) {
        for (std::size_t axis = 0; axis < bias.size(); ++axis) bias[axis] += std::clamp(target[axis] - bias[axis], -step, step);
    }

    void RestartWindows() {
        quietMeans = {};
        windows = 0;
        quiet = 0;
    }

    Axes bias{};
    Axes lowest{};
    Axes highest{};
    Axes quietMeans{};
    std::array<double, 3> sums{};
    std::uint64_t started = 0;
    std::uint64_t last = 0;
    std::uint32_t samples = 0;
    int windows = 0;
    int quiet = 0;
};
