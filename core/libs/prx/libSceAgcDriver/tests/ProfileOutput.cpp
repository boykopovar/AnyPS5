#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libc/include/general/LogMacros.hpp"
#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void FormatAndDrain() {
    std::string written;
    const std::string longLine(6000, 'x');
    {
        AgcDriver::ProfileOutput output([&](std::string_view text) { written += text; });
        output.Print("%s %.2f %llu\n", "shader", 1.25, 42ull);
        output.Print("%s\n", longLine.c_str());
    }
    Check(written == "shader 1.25 42\n" + longLine + "\n", "formatting or shutdown drain changed the output");
}

void SlowWriter() {
    std::mutex mutex;
    std::condition_variable release;
    bool released = false;
    std::promise<void> entered;
    bool first = true;
    std::string written;
    AgcDriver::ProfileOutput output([&](std::string_view text) {
        if (first) {
            first = false;
            entered.set_value();
            std::unique_lock lock(mutex);
            release.wait(lock, [&] { return released; });
        }
        written += text;
    }, 16);
    std::future<bool> producer;
    struct Release {
        std::mutex& mutex;
        std::condition_variable& changed;
        bool& released;
        ~Release() {
            {
                std::lock_guard lock(mutex);
                released = true;
            }
            changed.notify_one();
        }
    } cleanup{mutex, release, released};
    Check(output.Write("12345678"), "first write was rejected");
    Check(entered.get_future().wait_for(std::chrono::seconds(2)) == std::future_status::ready, "writer did not start");
    producer = std::async(std::launch::async, [&] { return output.Write("abcdefgh"); });
    Check(producer.wait_for(std::chrono::seconds(2)) == std::future_status::ready, "producer blocked behind the diagnostic writer");
    Check(producer.get(), "write within the bound was rejected");
    Check(!output.Write("z"), "queue bound did not include the in-flight output");
    {
        std::lock_guard lock(mutex);
        released = true;
    }
    release.notify_one();
    output.Flush();
    Check(written.starts_with("12345678abcdefgh"), "accepted chunks changed order");
    Check(written.find("[profile-output] dropped 1 chunks") != std::string::npos, "bounded overflow was not reported");
}

void ConcurrentWriters() {
    std::string written;
    AgcDriver::ProfileOutput output([&](std::string_view text) { written += text; });
    std::vector<std::thread> producers;
    for (int thread = 0; thread < 8; ++thread) {
        producers.emplace_back([&, thread] {
            for (int item = 0; item < 100; ++item) output.Print("%d:%d\n", thread, item);
        });
    }
    for (auto& producer : producers) producer.join();
    output.Flush();
    std::istringstream stream(written);
    std::vector<std::string> lines;
    for (std::string line; std::getline(stream, line);) lines.push_back(line);
    std::sort(lines.begin(), lines.end());
    Check(lines.size() == 800 && std::adjacent_find(lines.begin(), lines.end()) == lines.end(), "concurrent writes lost or duplicated chunks");
    for (int thread = 0; thread < 8; ++thread) {
        for (int item = 0; item < 100; ++item)
            Check(std::binary_search(lines.begin(), lines.end(), std::to_string(thread) + ":" + std::to_string(item)), "concurrent formatting changed a chunk");
    }
}

void WriterFailure() {
    AgcDriver::ProfileOutput output([](std::string_view) { throw std::runtime_error("test writer failure"); }, 8192);
    output.Write("test");
    for (int operation = 0; operation < 6; ++operation) {
        bool failed = false;
        try {
            if (operation == 0) output.Flush();
            else if (operation == 1) output.Write("next");
            else if (operation == 2) { output.Stop(); output.Write("after failed stop"); }
            else if (operation == 3) output.Print("late failure");
            else if (operation == 4) output.Print("%s", std::string(6000, 'x').c_str());
            else output.Print("%s", std::string(10000, 'x').c_str());
        } catch (const std::runtime_error& error) {
            failed = std::string(error.what()) == "test writer failure";
        }
        Check(failed, "writer failure was not propagated");
    }
}

void ExplicitStop() {
    std::string written;
    AgcDriver::ProfileOutput output([&](std::string_view text) { written += text; }, 8192);
    output.Write("pending output");
    output.Stop();
    output.Stop();
    output.Flush();
    Check(written == "pending output", "explicit stop did not drain pending output");
    Check(!output.Write("after stop"), "write after stop was accepted");
    Check(!output.Write(""), "empty write after stop was accepted");
    output.Print("late small diagnostic %d", 1);
    output.Print("%s", std::string(6000, 'x').c_str());
    output.Print("%s", std::string(10000, 'x').c_str());
    output.Flush();
    Check(written == "pending output", "late output reached the stopped writer");
}

void StopWithProducers() {
    std::string written;
    AgcDriver::ProfileOutput output([&](std::string_view text) { written += text; });
    std::atomic<unsigned> accepted{0};
    std::atomic<bool> start{false};
    std::vector<std::thread> producers;
    for (int thread = 0; thread < 8; ++thread) {
        producers.emplace_back([&] {
            start.wait(false);
            for (int item = 0; item < 1000; ++item) {
                if (output.Write("x")) ++accepted;
            }
        });
    }
    Check(output.Write("x"), "initial write was rejected");
    ++accepted;
    start.store(true);
    start.notify_all();
    output.Stop();
    for (auto& producer : producers) producer.join();
    output.Flush();
    Check(written == std::string(accepted.load(), 'x'), "stop did not drain exactly the accepted output");
    Check(!output.Write("late"), "concurrent stop left the writer open");
}

int MergedChild() {
    const std::string payload(3000, 'x');
    const std::string largePayload(1100000, 'x');
    std::vector<std::thread> threads;
    for (int thread = 0; thread < 2; ++thread) {
        threads.emplace_back([thread] {
            for (int line = thread; line < 2000; line += 2) APS5_LOG_OUT("stdout-line %d end", line);
        });
        threads.emplace_back([thread, &payload, &largePayload] {
            for (int frame = thread; frame < 200; frame += 2) {
                AgcDriver::ProfilePrint_nid_no_patch("[bindless] frame %d %s end %d\n", frame, (frame == 0 ? largePayload : payload).c_str(), frame);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    AgcDriver::ProfileOutput_nid_no_patch().Flush();
    std::cout << "profile output merged child passed" << std::endl;
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        if (argc >= 2 && std::string(argv[1]) == "--merged-child") return MergedChild();
        FormatAndDrain();
        SlowWriter();
        ConcurrentWriters();
        WriterFailure();
        ExplicitStop();
        StopWithProducers();
        std::cout << "profile output tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
