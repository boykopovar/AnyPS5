#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"

namespace AgcDriver {

namespace {

std::atomic<ProfileOutput*> createdProfileOutput{nullptr};

}

ProfileOutput& ProfileOutput_nid_no_patch() {
    static auto* output = new ProfileOutput([](std::string_view text) {
        if (!log_file::LogFileWriteStreamWhole_nid_no_patch(stderr, text.data(), text.size())) throw std::runtime_error("profile output write failed");
    });
    createdProfileOutput.store(output, std::memory_order_release);
    return *output;
}

void StopProfileOutput_nid_no_patch() {
    if (auto* output = createdProfileOutput.load(std::memory_order_acquire)) output->Stop();
}

}
