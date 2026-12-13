#ifndef CORE_LIBS_PRX_LIBSCEPAD_CONTROLLERASSIGNMENT_HPP
#define CORE_LIBS_PRX_LIBSCEPAD_CONTROLLERASSIGNMENT_HPP

#include <array>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace Pad {

inline constexpr std::size_t ControllerAssignmentSlots = 4;
using ControllerSerials = std::array<std::string, ControllerAssignmentSlots>;

class ControllerAssignment {
public:
    explicit ControllerAssignment(ControllerSerials configured = {}) : configured(std::move(configured)) {
        for (std::size_t slot = 0; slot < this->configured.size(); ++slot) {
            if (this->configured[slot].empty()) continue;
            for (std::size_t earlier = 0; earlier < slot; ++earlier) {
                if (this->configured[slot] == this->configured[earlier]) {
                    throw std::runtime_error("Pad: the same controller serial is assigned to multiple player slots");
                }
            }
        }
    }

    static ControllerAssignment FromEnvironment() {
        ControllerSerials serials;
        const auto assign = [&](std::size_t slot, const char* value) {
            if (value != nullptr) serials[slot] = value;
        };
        assign(0, std::getenv("ANYPS5_PAD_PLAYER_1_SERIAL"));
        assign(1, std::getenv("ANYPS5_PAD_PLAYER_2_SERIAL"));
        assign(2, std::getenv("ANYPS5_PAD_PLAYER_3_SERIAL"));
        assign(3, std::getenv("ANYPS5_PAD_PLAYER_4_SERIAL"));
        return ControllerAssignment(std::move(serials));
    }

    int SelectSlot(std::string_view serial, const std::array<bool, ControllerAssignmentSlots>& occupied) const {
        if (!serial.empty()) {
            for (std::size_t slot = 0; slot < configured.size(); ++slot) {
                if (configured[slot] != serial) continue;
                return occupied[slot] || active[slot] || !connected[slot].empty() || AlreadyConnected(serial) ? -1 : static_cast<int>(slot);
            }
            if (AlreadyConnected(serial)) return -1;
        }
        for (std::size_t slot = 0; slot < configured.size(); ++slot) {
            if (!occupied[slot] && !active[slot] && connected[slot].empty() && configured[slot].empty()) return static_cast<int>(slot);
        }
        return -1;
    }

    void Connect(int slot, std::string_view serial) {
        if (slot < 0 || static_cast<std::size_t>(slot) >= connected.size()) {
            throw std::out_of_range("Pad: controller slot is out of range");
        }
        const auto index = static_cast<std::size_t>(slot);
        if (active[index]) {
            throw std::runtime_error("Pad: controller slot is already connected");
        }
        if (!configured[index].empty() && configured[index] != serial) {
            throw std::runtime_error("Pad: controller serial does not match configured slot");
        }
        if (!serial.empty()) {
            for (std::size_t other = 0; other < configured.size(); ++other) {
                if (other != index && configured[other] == serial) {
                    throw std::runtime_error("Pad: controller serial is reserved for another slot");
                }
            }
            if (AlreadyConnected(serial)) {
                throw std::runtime_error("Pad: controller serial is already connected");
            }
        }
        connected[index] = serial;
        active[index] = true;
    }

    void Disconnect(int slot) {
        if (slot < 0 || static_cast<std::size_t>(slot) >= connected.size()) return;
        const auto index = static_cast<std::size_t>(slot);
        active[index] = false;
        connected[index].clear();
    }

private:
    bool AlreadyConnected(std::string_view serial) const {
        if (serial.empty()) return false;
        for (std::size_t slot = 0; slot < connected.size(); ++slot) {
            if (active[slot] && !connected[slot].empty() && connected[slot] == serial) return true;
        }
        return false;
    }

    ControllerSerials configured;
    ControllerSerials connected;
    std::array<bool, ControllerAssignmentSlots> active{};
};

}

#endif
