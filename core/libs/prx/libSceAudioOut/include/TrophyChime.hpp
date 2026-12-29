#ifndef ANYPS5_TROPHY_CHIME_HPP
#define ANYPS5_TROPHY_CHIME_HPP

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <numbers>
#include <type_traits>

extern "C" void PlayTrophyChime_nid_no_patch();

class TrophyChime {
    using Clock = std::chrono::steady_clock;
    std::atomic<bool> active{};
    std::mutex mutex;
    Clock::time_point deadline;
    const void* output{};
    unsigned position{};

    static float Bell(double t, double frequency, double duration) {
        if (t < 0 || t >= duration) return 0;
        const double phase = 2 * std::numbers::pi * frequency * t;
        const double envelope = std::min(t / 0.006, 1.0) * std::exp(-7 * t / duration);
        return static_cast<float>(envelope * (std::sin(phase) + 0.22 * std::sin(2.002 * phase)));
    }

public:
    void Play() {
        std::lock_guard lock(mutex);
        output = nullptr;
        position = 0;
        deadline = Clock::now() + std::chrono::milliseconds(1500);
        active = true;
    }

    bool Active() const { return active.load(std::memory_order_relaxed); }

    template<typename T>
    void Mix(const void* stream, T* data, unsigned rate, std::size_t frames, unsigned channels) {
        if (!Active() || !rate) return;
        std::lock_guard lock(mutex);
        if (!Active()) return;
        const auto now = Clock::now();
        if (now >= deadline) {
            active = false;
            return;
        }
        if (output && output != stream) return;
        output = stream;
        deadline = now + std::chrono::milliseconds(1500);
        for (std::size_t i = 0; i < frames; ++i) {
            const double t = static_cast<double>(position++) / rate;
            if (t >= 1.1) {
                active = false;
                break;
            }
            const float sample = 0.09f * Bell(t - 0.02, 587.32, 0.6) + 0.1f * Bell(t - 0.15, 880, 0.95);
            for (unsigned c = 0; c < std::min(channels, 2u); ++c) {
                auto& value = data[i * channels + c];
                if constexpr (std::is_same_v<T, float>) value = std::clamp(value + sample, std::min(value, -1.0f), std::max(value, 1.0f));
                else value = static_cast<T>(std::clamp(value + static_cast<int>(sample * 32767), -32768, 32767));
            }
        }
    }
};

inline TrophyChime trophyChime;

#endif
