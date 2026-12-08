#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

constexpr double BusyMs = 200;
constexpr double PrintedSlackMs = 0.01;
constexpr double TickMs = 15.625;

void Check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

#ifdef _WIN32
double ThreadCpuMs() {
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    Check(::GetThreadTimes(::GetCurrentThread(), &created, &exited, &kernel, &user) != 0, "GetThreadTimes failed");
    const auto units = [](const FILETIME& value) { return (static_cast<std::uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime; };
    return static_cast<double>(units(kernel) + units(user)) / 10000.0;
}
#endif

double Spin(double length = BusyMs) {
    volatile std::uint64_t sink = 0;
#ifdef _WIN32
    const auto start = ThreadCpuMs();
    double spent = 0;
    while ((spent = ThreadCpuMs() - start) < length) {
        for (int index = 0; index < 10000; ++index) sink = sink + static_cast<std::uint64_t>(index);
    }
    return spent;
#else
    const auto start = Clock::now();
    while (Clock::now() - start < std::chrono::duration<double, std::milli>(length / 4)) sink = sink + 1;
    return 0;
#endif
}

std::optional<double> Number(const std::string& line, std::string_view object, std::string_view key) {
    std::size_t from = 0;
    std::size_t end = line.size();
    if (!object.empty()) {
        const auto open = line.find("\"" + std::string(object) + "\":{");
        if (open == std::string::npos) return std::nullopt;
        from = open;
        end = line.find('}', open);
    }
    const auto at = line.find("\"" + std::string(key) + "\":", from);
    if (at == std::string::npos || at > end) return std::nullopt;
    return std::strtod(line.c_str() + at + key.size() + 3, nullptr);
}

class Gate {
public:
    void Open() {
        {
            std::lock_guard lock(mutex);
            open = true;
        }
        changed.notify_all();
    }

    void Wait() {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return open; });
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool open = false;
};

std::vector<std::string> SummaryLines(const std::filesystem::path& directory, std::string_view marker, std::size_t count) {
    std::ifstream file(directory / "aps5-summary.jsonl");
    std::string line;
    std::vector<std::string> found;
    while (std::getline(file, line)) {
        if (line.find(marker) == std::string::npos) continue;
        std::cout << line << '\n';
        found.push_back(line);
    }
    Check(found.size() == count, "the runtime wrote " + std::to_string(found.size()) + " summary lines with " + std::string(marker) + ", not " + std::to_string(count));
    return found;
}

std::string SummaryLine(const std::filesystem::path& directory, std::string_view marker) {
    return SummaryLines(directory, marker, 1).front();
}

void CheckAbsent(const std::string& line) {
    Check(line.find("process_cpu_ms_per_present") == std::string::npos && line.find("thread_cpu_ms_per_present") == std::string::npos,
          "a summary line off Windows has CPU time fields: " + line);
}

#ifdef _WIN32
double Total(const std::string& line, std::string_view object, std::string_view key) {
    const auto presents = Number(line, "", "presents");
    const auto value = Number(line, object, key);
    Check(presents && *presents > 0, "the summary line has no presents: " + line);
    Check(value.has_value(), "the summary line has no " + std::string(object.empty() ? key : object) + " entry for " + std::string(key) + ": " + line);
    return *value * *presents;
}
#endif

void CheckThread(const std::string& line, std::string_view thread, double spent) {
#ifdef _WIN32
    const auto total = Total(line, "thread_cpu_ms_per_present", thread);
    std::ostringstream detail;
    detail << " (" << thread << " spun " << spent << " ms, reported " << total << " ms): " << line;
    Check(total + PrintedSlackMs >= spent, "the thread's CPU time does not cover the time it spun" + detail.str());
    Check(total <= spent + 2 * TickMs, "the thread's CPU time includes time it spent before the line's span or before its binding" + detail.str());
#else
    static_cast<void>(thread);
    static_cast<void>(spent);
    CheckAbsent(line);
#endif
}

void CheckProcess(const std::string& line, double spent) {
#ifdef _WIN32
    const auto total = Total(line, "", "process_cpu_ms_per_present");
    std::ostringstream detail;
    detail << " (threads spun " << spent << " ms inside the span, process reported " << total << " ms): " << line;
    Check(total + PrintedSlackMs >= spent, "the process CPU time does not cover the time its threads spun" + detail.str());
    Check(total <= spent + BusyMs / 2, "the process CPU time includes time spent before the line's span" + detail.str());
#else
    static_cast<void>(spent);
    CheckAbsent(line);
#endif
}

void BusyWindow(const std::filesystem::path& directory) {
    Gate bound;
    Gate start;
    double spent = 0;
    std::thread worker([&] {
        AgcDriver::PerformanceTrace::BindThread("cpu probe");
        Spin(BusyMs);
        bound.Open();
        start.Wait();
        spent = Spin();
    });
    bound.Wait();
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    start.Open();
    worker.join();
    double unbound = 0;
    double late = 0;
    std::thread lateWorker([&] {
        unbound = Spin(BusyMs / 2);
        AgcDriver::PerformanceTrace::BindThread("late probe");
        late = Spin(BusyMs / 2);
    });
    lateWorker.join();
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    AgcDriver::PerformanceTrace::StopOutput();
    const auto line = SummaryLine(directory, "\"window\"");
    CheckThread(line, "cpu probe", spent);
    CheckThread(line, "late probe", late);
    CheckProcess(line, spent + unbound + late);
}

void BusyInterval(const std::filesystem::path& directory) {
    Gate bound;
    Gate start;
    double spent = 0;
    std::thread worker([&] {
        AgcDriver::PerformanceTrace::BindThread("cpu probe");
        Spin(BusyMs);
        bound.Open();
        start.Wait();
        spent = Spin();
    });
    bound.Wait();
    const auto opened = Clock::now();
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    start.Open();
    worker.join();
    std::this_thread::sleep_until(opened + std::chrono::milliseconds(1100));
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    std::this_thread::sleep_until(opened + std::chrono::milliseconds(2200));
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    AgcDriver::PerformanceTrace::StopOutput();
    const auto lines = SummaryLines(directory, "\"interval_start_s\"", 2);
    CheckThread(lines[0], "cpu probe", spent);
    CheckProcess(lines[0], spent);
#ifdef _WIN32
    Check(Total(lines[1], "thread_cpu_ms_per_present", "cpu probe") <= TickMs, "the interval after the busy one repeated the busy thread's CPU time: " + lines[1]);
    Check(Total(lines[1], "", "process_cpu_ms_per_present") <= 4 * TickMs, "the interval after the busy one repeated the process CPU time: " + lines[1]);
#else
    CheckAbsent(lines[1]);
#endif
}

void IdleWorker(const std::filesystem::path& directory) {
    Gate bound;
    Gate start;
    std::thread worker([&] {
        AgcDriver::PerformanceTrace::BindThread("queue worker 0x0");
        bound.Open();
        start.Wait();
        AgcDriver::PerformanceTimer packet("Driver.Packet");
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    });
    bound.Wait();
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    start.Open();
    worker.join();
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    AgcDriver::PerformanceTrace::Present(1, 1, nullptr);
    AgcDriver::PerformanceTrace::StopOutput();
    const auto line = SummaryLine(directory, "\"window\"");
    const auto occupancy = Number(line, "worker_busy_pct", "queue worker 0x0");
    Check(occupancy && *occupancy >= 80, "the blocked worker's Driver.Packet scope did not fill most of the window: " + line);
#ifdef _WIN32
    const auto presents = Number(line, "", "presents");
    const auto cpu = Number(line, "thread_cpu_ms_per_present", "queue worker 0x0");
    Check(presents && *presents > 0, "the summary line has no presents: " + line);
    Check(cpu.has_value(), "the summary line has no thread_cpu_ms_per_present entry for the blocked worker: " + line);
    Check(*cpu * *presents < 20, "a worker blocked in a busy scope reported CPU time: " + line);
#else
    CheckAbsent(line);
#endif
}

int Run(int argc, char** argv) {
    Check(argc == 2, "expected busy-window, busy-interval or idle-worker");
    const std::string_view mode = argv[1];
    Check(AgcDriver::PerformanceTrace::Configured(), "run with APS5_TRACE_FRAMES or APS5_TRACE_SUMMARY_EVERY set");
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-summary-cpu-" + std::to_string(Clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
#ifdef _WIN32
    Check(_wputenv_s(L"APS5_TRACE_DIR", directory.c_str()) == 0, "could not set the trace directory");
#else
    Check(setenv("APS5_TRACE_DIR", directory.c_str(), 1) == 0, "could not set the trace directory");
#endif
    if (mode == "busy-window") BusyWindow(directory);
    else if (mode == "busy-interval") BusyInterval(directory);
    else if (mode == "idle-worker") IdleWorker(directory);
    else throw std::invalid_argument("unknown mode " + std::string(mode));
    std::filesystem::remove_all(directory);
    std::cout << "summary CPU time " << mode << " passed\n";
    return 0;
}

}

int main(int argc, char** argv) {
    int result = 1;
    try {
        result = Run(argc, argv);
    } catch (const std::exception& error) {
        AgcDriver::PerformanceTrace::StopOutput();
        std::cerr << error.what() << '\n';
    }
    try {
        AgcDriverShutdown_nid_postfix();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    return result;
}
