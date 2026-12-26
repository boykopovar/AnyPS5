#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelDeadlines.hpp"
#include <chrono>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using AgcDriver::DriverDetail::ReadLabelDeadlines;
using AgcDriver::DriverDetail::ReadTrappedLabelDeadline;
using std::chrono::microseconds;

void require(bool condition, const std::string& reason) {
    if (!condition) throw std::runtime_error(reason);
}

bool checkDeadlines(const char* flushUs, const char* idleUs, bool batchSubmit, int expectedWaiter, int expectedIdle) {
    const auto deadlines = ReadLabelDeadlines(flushUs, idleUs, batchSubmit);
    if (deadlines.waiter == microseconds(expectedWaiter) && deadlines.idle == microseconds(expectedIdle)) return true;
    std::fprintf(stderr, "label deadlines: APS5_LABEL_FLUSH_US=[%s], APS5_LABEL_IDLE_FLUSH_US=[%s], %s: expected (%d, %d), got (%lld, %lld) us\n",
                 flushUs ? flushUs : "unset", idleUs ? idleUs : "unset", batchSubmit ? "batched" : "unbatched", expectedWaiter, expectedIdle,
                 static_cast<long long>(deadlines.waiter.count()), static_cast<long long>(deadlines.idle.count()));
    return false;
}

bool validSettings() {
    struct Input {
        const char* text;
        int value;
    };
    const auto maxValue = std::to_string(std::numeric_limits<int>::max());
    const Input inputs[] = {
        {"0", 0}, {"+0", 0}, {"00050", 50}, {"2000", 2000}, {"60000000", 60000000},
        {" \t\n\v\f\r42\r\f\v\n\t ", 42}, {"+73", 73}, {" \t+525\r\n", 525},
        {maxValue.c_str(), std::numeric_limits<int>::max()},
    };
    bool passed = true;
    for (const bool batchSubmit : {false, true}) {
        const int fallback = batchSubmit ? 100 : 250;
        passed &= checkDeadlines(nullptr, nullptr, batchSubmit, fallback, fallback);
        passed &= checkDeadlines(nullptr, "0", batchSubmit, fallback, fallback);
        for (const auto& input : inputs) {
            passed &= checkDeadlines(input.text, nullptr, batchSubmit, input.value, input.value);
            passed &= checkDeadlines("0", input.text, batchSubmit, 0, input.value);
        }
    }
    return passed;
}

bool invalidSettings() {
    const auto overflow = std::to_string(static_cast<unsigned int>(std::numeric_limits<int>::max()) + 1u);
    const char* inputs[] = {
        "", " \t\n", "abc", "-", "-0", "-1", "+", "++42", "+-42", "+ 42",
        "123junk", "2000 1", "2000.0", "0x10", overflow.c_str(), "999999999999999999999999999999",
    };
    bool passed = true;
    for (const bool batchSubmit : {false, true}) {
        const int fallback = batchSubmit ? 100 : 250;
        for (const char* input : inputs) {
            passed &= checkDeadlines(input, nullptr, batchSubmit, fallback, fallback);
            passed &= checkDeadlines(input, "3000", batchSubmit, fallback, 3000);
            passed &= checkDeadlines("0", input, batchSubmit, 0, 0);
            passed &= checkDeadlines("73", input, batchSubmit, 73, 73);
        }
    }
    return passed;
}

void optIn() {
    require(ReadLabelDeadlines(nullptr, "2000", true).idle == microseconds(2000), "APS5_LABEL_IDLE_FLUSH_US sets the idle deadline");
    require(ReadLabelDeadlines(nullptr, "2000", false).idle == microseconds(2000), "APS5_LABEL_IDLE_FLUSH_US does not depend on batching");
    require(ReadLabelDeadlines(nullptr, "50", true).idle == microseconds(100), "APS5_LABEL_IDLE_FLUSH_US cannot go below the waiter deadline");
    require(ReadLabelDeadlines("60000000", "2000", true).idle == microseconds(60000000), "a waiter deadline past the idle one raises it");
}

void trappedDeadline() {
    require(ReadTrappedLabelDeadline(nullptr, microseconds(1000)) == microseconds(4000), "unset APS5_LABEL_TRAPPED_FLUSH_US is 4000 us");
    require(ReadTrappedLabelDeadline("10000", microseconds(1000)) == microseconds(10000), "APS5_LABEL_TRAPPED_FLUSH_US sets the trapped deadline");
    require(ReadTrappedLabelDeadline("200", microseconds(1000)) == microseconds(1000), "the trapped deadline cannot go below the busy deadline");
    require(ReadTrappedLabelDeadline(nullptr, microseconds(6000)) == microseconds(6000), "a busy deadline past 4000 us raises the trapped default");
}

}

int main() {
    bool passed = validSettings();
    passed &= invalidSettings();
    try {
        optIn();
        trappedDeadline();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "label deadlines: %s\n", error.what());
        return 1;
    }
    return passed ? 0 : 1;
}
