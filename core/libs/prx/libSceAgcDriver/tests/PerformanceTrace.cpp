#include <cstdlib>
#include <optional>

#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/TraceFile.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "zlib.h"
#include <atomic>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>

namespace {

using AgcDriver::TraceFormat;
using AgcDriver::TraceThread;
using AgcDriver::TraceWindow;
using AgcDriver::TransferBytes;
using AgcDriver::TransferBytesSince;
using AgcDriver::TransferReason;
using Clock = std::chrono::steady_clock;
using Edge = TraceWindow::Edge;
using std::chrono::microseconds;
using std::chrono::milliseconds;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void WindowByFrames() {
    auto window = TraceWindow::Parse("3:2", nullptr).value();
    std::vector<Edge> edges;
    for (std::uint64_t present = 0; present < 8; ++present) edges.push_back(window.Present(present, std::chrono::seconds(present)));
    Check(edges == std::vector<Edge>{Edge::None, Edge::None, Edge::None, Edge::Open, Edge::None, Edge::Close, Edge::None, Edge::None}, "frame window opened or closed at the wrong present");
    Check(window.Describe() == "frames 3:2", "frame window description changed");
}

void WindowBySeconds() {
    auto window = TraceWindow::Parse(nullptr, "2:1").value();
    std::vector<Edge> edges;
    for (const auto elapsed : {milliseconds(0), milliseconds(1999), milliseconds(2000), milliseconds(2999), milliseconds(3000), milliseconds(5000)})
        edges.push_back(window.Present(0, elapsed));
    Check(edges == std::vector<Edge>{Edge::None, Edge::None, Edge::Open, Edge::None, Edge::Close, Edge::None}, "seconds window opened or closed at the wrong present");
    Check(window.Describe() == "seconds 2:1", "seconds window description changed");
}

void WindowRejects() {
    Check(!TraceWindow::Parse(nullptr, nullptr).has_value(), "a window was made without a switch");
    for (const auto* text : {"5", "a:1", "1:0", "1:", ":1", "1:2:3", "-1:2"}) {
        bool rejected = false;
        try { TraceWindow::Parse(text, nullptr); }
        catch (const std::invalid_argument&) { rejected = true; }
        Check(rejected, "a malformed window was accepted");
    }
    bool rejected = false;
    try { TraceWindow::Parse("1:1", "1:1"); }
    catch (const std::invalid_argument&) { rejected = true; }
    Check(rejected, "frames and seconds were accepted together");
}

void WindowTrigger() {
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-trigger-test-" + std::to_string(Clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(directory);
    const auto cleanup = std::unique_ptr<const std::filesystem::path, void(*)(const std::filesystem::path*)>(&directory, [](const auto* path) {
        std::error_code error;
        std::filesystem::remove_all(*path, error);
    });
    const auto path = directory / std::filesystem::path(u8"scene-\u00e9.ready");
    const auto utf8 = path.u8string();
    const std::string trigger(utf8.begin(), utf8.end());
    auto seconds = TraceWindow::Parse(nullptr, "2:1", trigger.c_str()).value();
    Check(seconds.Present(0, milliseconds(2000)) == Edge::None, "missing trigger opened the window");
    std::ofstream(path).close();
    Check(seconds.Present(1, milliseconds(2249)) == Edge::None, "trigger polling was not throttled");
    Check(seconds.Present(2, milliseconds(2250)) == Edge::Open, "trigger did not open the seconds window");
    std::filesystem::remove(path);
    Check(seconds.Present(3, milliseconds(3249)) == Edge::None, "seconds duration began before the trigger");
    Check(seconds.Present(4, milliseconds(3250)) == Edge::Close, "seconds window did not close after its full duration");
    std::ofstream(path).close();
    Check(seconds.Present(5, milliseconds(5000)) == Edge::None, "trigger reopened a completed window");
    auto frames = TraceWindow::Parse("3:2", nullptr, trigger.c_str()).value();
    Check(frames.Present(2, milliseconds(0)) == Edge::None, "preexisting trigger bypassed the frame lower bound");
    Check(frames.Present(3, milliseconds(1)) == Edge::Open, "preexisting trigger did not open at the frame lower bound");
    Check(frames.Present(4, milliseconds(2)) == Edge::None, "trigger shortened the frame window");
    Check(frames.Present(5, milliseconds(3)) == Edge::Close, "triggered frame window did not close");
    std::filesystem::remove(path);
    auto late = TraceWindow::Parse("3:2", nullptr, trigger.c_str()).value();
    Check(late.Present(100, milliseconds(0)) == Edge::None, "late frame window opened without a trigger");
    std::ofstream(path).close();
    Check(late.Present(120, milliseconds(250)) == Edge::Open, "late frame trigger was ignored");
    Check(late.Present(121, milliseconds(500)) == Edge::None, "frame duration began at its original lower bound");
    Check(late.Present(122, milliseconds(750)) == Edge::Close, "late frame window did not close after its full length");
    auto early = TraceWindow::Parse(nullptr, "2:1", trigger.c_str()).value();
    Check(early.Present(0, milliseconds(1999)) == Edge::None, "preexisting trigger bypassed the time lower bound");
    Check(early.Present(1, milliseconds(2000)) == Edge::Open, "preexisting trigger did not open at the time lower bound");
    const auto reject = [](auto&& action) {
        bool rejected = false;
        try { action(); }
        catch (const std::exception&) { rejected = true; }
        Check(rejected, "invalid trigger configuration was accepted");
    };
    reject([] { TraceWindow::Parse(nullptr, nullptr, "scene.ready"); });
    reject([] { TraceWindow::Parse("0:1", nullptr, ""); });
    const auto dirText = directory.string();
    reject([&] { TraceWindow::Parse("0:1", nullptr, dirText.c_str())->Present(0, milliseconds(0)); });
    const auto badPath = trigger + "/child";
    std::error_code error;
    const auto status = std::filesystem::status(std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(badPath.c_str()))), error);
    Check(!std::filesystem::exists(status), "a path beneath a regular file unexpectedly exists");
    Check(error == std::errc::not_a_directory || error == std::errc::no_such_file_or_directory, "unexpected error for a trigger beneath a regular file");
    if (error == std::errc::not_a_directory)
        reject([&] { TraceWindow::Parse("0:1", nullptr, badPath.c_str())->Present(0, milliseconds(0)); });
    else
        Check(TraceWindow::Parse("0:1", nullptr, badPath.c_str())->Present(0, milliseconds(0)) == Edge::None, "a missing trigger beneath a regular file opened the window");
}

void WindowEnvironment() {
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-trigger-env-" + std::to_string(Clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(directory);
    const auto files = std::unique_ptr<const std::filesystem::path, void(*)(const std::filesystem::path*)>(&directory, [](const auto* path) {
        std::error_code error;
        std::filesystem::remove_all(*path, error);
    });
    const auto marker = directory / std::filesystem::path(u8"scene-\u00e9-\u6f22.ready");
#ifdef _WIN32
    using Text = std::wstring;
    const std::array names{L"APS5_TRACE_FRAMES", L"APS5_TRACE_SECONDS", L"APS5_TRACE_TRIGGER_FILE"};
    const auto get = [](const auto* name) { return _wgetenv(name); };
    const auto set = [](const auto* name, const wchar_t* value) { return _wputenv_s(name, value != nullptr ? value : L""); };
    const Text frameSpec = L"0:1";
#else
    using Text = std::string;
    const std::array names{"APS5_TRACE_FRAMES", "APS5_TRACE_SECONDS", "APS5_TRACE_TRIGGER_FILE"};
    const auto get = [](const auto* name) { return std::getenv(name); };
    const auto set = [](const auto* name, const char* value) { return value != nullptr ? setenv(name, value, 1) : unsetenv(name); };
    const Text frameSpec = "0:1";
#endif
    std::array<std::optional<Text>, 3> saved;
    for (std::size_t index = 0; index < names.size(); ++index)
        if (const auto* value = get(names[index])) saved[index] = value;
    int token = 0;
    const auto restore = [&](int*) {
        for (std::size_t index = 0; index < names.size(); ++index) set(names[index], saved[index] ? saved[index]->c_str() : nullptr);
    };
    const auto environment = std::unique_ptr<int, decltype(restore)>(&token, restore);
    Check(set(names[0], frameSpec.c_str()) == 0 && set(names[1], nullptr) == 0 && set(names[2], marker.c_str()) == 0, "cannot configure the native trace environment");
    Check(TraceWindow::TriggerConfigured(), "the native trigger environment was not detected");
    auto window = TraceWindow::FromEnvironment().value();
    Check(window.Present(0, milliseconds(0)) == Edge::None, "environment trace opened before the marker existed");
    std::ofstream(marker).close();
    Check(window.Present(1, milliseconds(250)) == Edge::Open, "environment reader did not use the Unicode marker path");
    std::filesystem::remove(marker);
    Check(window.Present(2, milliseconds(251)) == Edge::Close, "environment trace did not retain its bounded frame window");
    Check(set(names[2], nullptr) == 0 && !TraceWindow::TriggerConfigured(), "clearing the native trigger environment did not disable its gate");
    Check(TraceWindow::FromEnvironment()->Present(0, milliseconds(0)) == Edge::Open, "an unset environment marker changed ordinary tracing");
    Check(set(names[0], nullptr) == 0 && set(names[2], marker.c_str()) == 0, "cannot configure the missing-window environment case");
    bool rejected = false;
    try { TraceWindow::FromEnvironment(); }
    catch (const std::invalid_argument&) { rejected = true; }
    Check(rejected, "an environment trigger was accepted without a trace window");
}

void BufferCap() {
    std::atomic<std::uint64_t> presents{1};
    TraceThread thread("queue worker 0x0", presents, 2);
    const auto origin = Clock::now();
    for (int index = 0; index < 3; ++index) thread.Add("Driver.Packet", nullptr, origin + milliseconds(index), origin + milliseconds(index) + microseconds(30));
    const auto snapshot = thread.Collect();
    Check(snapshot.slices.size() == 2 && snapshot.dropped, "a full buffer did not stop and set the dropped flag");
    Check(snapshot.eventsLost == 1 && snapshot.eventsFullAt == origin + milliseconds(2) && !snapshot.totalsFull, "a full buffer did not report the lost slice and its time apart from the totals");
    Check(snapshot.totals.size() == 1 && snapshot.totals[0].count == 3 && snapshot.totals[0].length == microseconds(90), "totals missed a slice past the cap");
}

void LostEventsCount() {
    std::atomic<std::uint64_t> presents{1};
    TraceThread thread("queue worker 0x0", presents, 2);
    const auto origin = Clock::now();
    Check(!thread.Collect().eventsFullAt && thread.Collect().eventsLost == 0, "a thread that lost nothing reported a loss");
    for (int index = 0; index < 10; ++index) thread.Add("Driver.Packet", nullptr, origin + milliseconds(index), origin + milliseconds(index) + microseconds(30));
    const auto snapshot = thread.Collect();
    Check(snapshot.eventsLost == 8 && snapshot.eventsFullAt == origin + milliseconds(2), "the lost slices were not counted from the first one");
}

void TotalsOverflow() {
    static char scopes[600];
    std::atomic<std::uint64_t> presents{1};
    TraceThread thread("presenter", presents, 4096);
    const auto origin = Clock::now();
    for (const auto& scope : scopes) thread.Add(&scope, nullptr, origin, origin + microseconds(30));
    const auto snapshot = thread.Collect();
    Check(snapshot.totalsFull && snapshot.dropped && snapshot.eventsLost == 0 && !snapshot.eventsFullAt, "a full totals table was not reported apart from the event buffer");
    Check(snapshot.totals.size() == 512 && snapshot.slices.size() == 600, "a full totals table stopped the event buffer or kept more than its entries");
    TraceThread weighted("weighted", presents, 1);
    weighted.Count("OwnedDraw.blocks", 17);
    weighted.Count("OwnedDraw.blocks", 3);
    weighted.Count("OwnedDraw.zero", 0);
    const auto weightedSnapshot = weighted.Collect();
    Check(weightedSnapshot.totals.size() == 1 && weightedSnapshot.totals[0].count == 20 && weightedSnapshot.slices.empty(), "weighted counts were not accumulated without trace slices");
    TraceThread countThread("count worker", presents, 1);
    for (std::size_t index = 0; index < 512; ++index) countThread.Count(&scopes[index]);
    countThread.Count("OwnedDraw.arm_attempt");
    countThread.Count("OwnedDraw.arm_blocks_requested", 17);
    const auto counts = countThread.Collect();
    Check(counts.totalsFull && counts.dropped && counts.slices.empty(), "a lost owned counter did not mark the totals full");
    const auto line = TraceFormat::Summary(AgcDriver::TraceSummary{}, std::vector<TraceThread::Snapshot>{counts}, {});
    Check(line.find("\"trace_dropped\":true") != std::string::npos && line.find("\"totals_full\":true") != std::string::npos, "the summary hid a lost owned counter");
}

void CapacitySettings() {
    Check(TraceThread::ParseCapacity(nullptr) == TraceThread::DefaultCapacity, "the default event capacity changed");
    Check(TraceThread::ParseCapacity("1") == 1, "the smallest event capacity was rejected");
    Check(TraceThread::ParseCapacity("3145728") == 3145728, "a larger event capacity was rejected");
    Check(TraceThread::ParseCapacity("4194304") == TraceThread::MaximumCapacity, "the maximum event capacity was rejected");
    std::atomic<std::uint64_t> presents{1};
    const auto requested = std::to_string(TraceThread::DefaultCapacity + 1);
    TraceThread thread("queue worker 0x0", presents, TraceThread::ParseCapacity(requested.c_str()));
    const auto origin = Clock::now();
    for (std::size_t index = 0; index <= TraceThread::DefaultCapacity; ++index)
        thread.Add("Driver.Packet", nullptr, origin, origin + microseconds(30));
    auto snapshot = thread.Collect();
    Check(snapshot.slices.size() == TraceThread::DefaultCapacity + 1 && !snapshot.dropped, "the configured buffer stopped at the default capacity");
    thread.Add("Driver.Packet", nullptr, origin, origin + microseconds(30));
    snapshot = thread.Collect();
    Check(snapshot.slices.size() == TraceThread::DefaultCapacity + 1 && snapshot.dropped, "the configured buffer grew beyond its capacity");
    Check(snapshot.totals.size() == 1 && snapshot.totals[0].count == TraceThread::DefaultCapacity + 2, "totals lost the event past the configured capacity");
    for (const auto* text : {"", "0", "-1", "+1", "1.5", " 1", "1 ", "1x", "4194305", "18446744073709551616"}) {
        bool rejected = false;
        try { TraceThread::ParseCapacity(text); }
        catch (const std::invalid_argument& error) { rejected = std::string_view(error.what()).starts_with("APS5_TRACE_EVENTS="); }
        Check(rejected, "an invalid event capacity did not report its setting");
    }
}

void FoldShortSlices() {
    std::atomic<std::uint64_t> presents{1};
    TraceThread thread("queue worker 0x0", presents, 16);
    const auto origin = Clock::now();
    thread.Add("Driver.Packet", nullptr, origin, origin + microseconds(5));
    thread.Add("Driver.Packet", "draw", origin + microseconds(5), origin + microseconds(10));
    thread.Add("Driver.Draw", nullptr, origin + microseconds(10), origin + microseconds(40));
    presents.store(2);
    thread.Add("Driver.Completion", nullptr, origin + microseconds(50), origin + microseconds(90));
    const auto snapshot = thread.Collect();
    Check(snapshot.slices.size() == 3 && !snapshot.dropped, "short slices were written or long ones lost");
    Check(std::string_view(snapshot.slices[0].scope) == "Driver.Draw", "the first long slice is missing");
    Check(snapshot.slices[1].scope == nullptr && snapshot.slices[1].begin == origin && snapshot.slices[1].length == microseconds(10), "the folded sample of the previous present is wrong");
    Check(std::string_view(snapshot.slices[2].scope) == "Driver.Completion", "the slice after the present is missing");
    Check(snapshot.totals.size() == 4, "totals did not keep scope and stage apart");
    for (const auto& total : snapshot.totals) Check(total.count == 1, "a total counted a slice twice");
}

void EscapeStrings() {
    std::string output;
    TraceFormat::AppendString(output, "a\"b\\c\n\xe9");
    Check(output == "\"a\\\"b\\\\c\\u000a\\u00e9\"", "string escaping is not valid JSON");
}

void Utf8Strings() {
    std::string output;
    TraceFormat::AppendString(output, "Ghost of Y\xc5\x8dtei \xe2\x84\xa2 \xf0\x9f\x8e\xae");
    Check(output == "\"Ghost of Y\xc5\x8dtei \xe2\x84\xa2 \xf0\x9f\x8e\xae\"", "a UTF-8 title was not written as its own characters");
    output.clear();
    TraceFormat::AppendString(output, "\xc0\xaf\xed\xa0\x80\xf4\x90\x80\x80\xe2\x84\x7f\xc5");
    Check(output == "\"\\u00c0\\u00af\\u00ed\\u00a0\\u0080\\u00f4\\u0090\\u0080\\u0080\\u00e2\\u0084\\u007f\\u00c5\"", "a byte outside a valid UTF-8 sequence was not escaped");
    AgcDriver::TraceSummary summary;
    summary.title = AgcDriver::TraceTitle{"PPSA26344", "Ghost of Y\xc5\x8dtei", "01.000.000"};
    const auto origin = Clock::now();
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16)};
    Check(TraceFormat::Summary(summary, {}, presents).find("\"title\":\"Ghost of Y\xc5\x8dtei\"") != std::string::npos, "the summary line did not keep a UTF-8 title");
}

void EventsShape() {
    const auto origin = Clock::now();
    const std::vector<TraceThread::Slice> slices{
        {"Driver.Packet", nullptr, origin + microseconds(10), microseconds(30)},
        {"Driver.Packet", "draw", origin + microseconds(12), microseconds(25)},
        {nullptr, nullptr, origin, milliseconds(2)},
    };
    const std::vector<TraceThread::Snapshot> threads{{"queue worker 0x0", slices, {}, false}};
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16)};
    const auto json = TraceFormat::Events(7, origin, threads, 0, presents, 5);
    const std::string expected =
        "{\"traceEvents\":[\n"
        "{\"name\":\"process_name\",\"ph\":\"M\",\"ts\":0.000,\"pid\":7,\"tid\":0,\"args\":{\"name\":\"AnyPS5\"}},\n"
        "{\"name\":\"thread_name\",\"ph\":\"M\",\"ts\":0.000,\"pid\":7,\"tid\":1,\"args\":{\"name\":\"queue worker 0x0\"}},\n"
        "{\"name\":\"queue worker 0x0 folded\",\"ph\":\"C\",\"ts\":0.000,\"pid\":7,\"tid\":1,\"args\":{\"ms\":2.000}},\n"
        "{\"name\":\"Driver.Packet\",\"ph\":\"X\",\"ts\":10.000,\"pid\":7,\"tid\":1,\"dur\":30.000},\n"
        "{\"name\":\"Driver.Packet.draw\",\"ph\":\"X\",\"ts\":12.000,\"pid\":7,\"tid\":1,\"dur\":25.000},\n"
        "{\"name\":\"present\",\"ph\":\"i\",\"ts\":0.000,\"pid\":7,\"tid\":1,\"s\":\"g\",\"args\":{\"present\":5}},\n"
        "{\"name\":\"present window end\",\"ph\":\"i\",\"ts\":16000.000,\"pid\":7,\"tid\":1,\"s\":\"g\"}\n"
        "]}\n";
    Check(json == expected, "trace events changed shape");
}

void BatchIds() {
    const auto origin = Clock::now();
    const std::vector<TraceThread::Slice> slices{{"Driver.Packet", "dispatch", origin + microseconds(10), microseconds(30), 42}};
    const std::vector<TraceThread::Snapshot> threads{{"queue worker 0x0", slices, {}, false}};
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16)};
    const auto json = TraceFormat::Events(7, origin, threads, 0, presents, 5);
    Check(json.find("{\"name\":\"Driver.Packet.dispatch\",\"ph\":\"X\",\"ts\":10.000,\"pid\":7,\"tid\":1,\"dur\":30.000,\"args\":{\"batch\":42}}") != std::string::npos, "a slice's batch id was not written");
    std::atomic<std::uint64_t> count{1};
    TraceThread thread("queue worker 0x0", count, 4);
    AgcDriver::TraceBatchTag = 9;
    thread.Add("Driver.Packet", nullptr, origin, origin + microseconds(30));
    AgcDriver::TraceBatchTag = 0;
    thread.Add("Driver.Packet", nullptr, origin + milliseconds(1), origin + milliseconds(1) + microseconds(30));
    thread.AddBatchDetail("Recorder.Batch.open", nullptr, origin, origin, 42);
    thread.AddBatchDetail("Recorder.Batch.wait", "unlocked", origin, origin + microseconds(1), 42);
    thread.AddBatchDetail("Recorder.Batch.open", nullptr, origin, origin, 0);
    const auto snapshot = thread.Collect();
    Check(snapshot.slices.size() == 4 && snapshot.slices[0].batch == 9 && snapshot.slices[1].batch == 0, "a slice did not take its thread's batch id");
    Check(snapshot.slices[2].batch == 42 && snapshot.slices[2].length == Clock::duration{}, "an explicit zero-duration batch event was lost");
    Check(snapshot.slices[3].batch == 42 && snapshot.slices[3].length == microseconds(1), "a short batch wait was lost or inherited the thread batch id");
    const AgcDriver::TraceClockSample first{1000.0, origin + microseconds(10)};
    const AgcDriver::TraceClockSample last{41000.0, origin + microseconds(30)};
    const std::vector<AgcDriver::TraceGpuRange> ranges{{"batch", 5000.0, 9000.0, 3}};
    Check(TraceFormat::GpuSlices(ranges, first, last, origin)[0].batch == 3, "a GPU range lost its batch id");
}

void FirstBatchArgs() {
    const auto origin = Clock::now();
    const std::vector<TraceThread::Snapshot> threads{{"queue worker 0x0", {}, {}, false}};
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16), origin + milliseconds(32)};
    const std::vector<std::uint64_t> firstBatches{4, 0, 9};
    const auto json = TraceFormat::Events(7, origin, threads, 0, presents, 5, firstBatches);
    Check(json.find("\"args\":{\"present\":5,\"first_batch\":4}}") != std::string::npos, "a present's first batch was not written");
    Check(json.find("\"args\":{\"present\":6}}") != std::string::npos, "a present with no known first batch got one");
    Check(json.find("\"present\":7") == std::string::npos, "the window's last present was written");
    Check(TraceFormat::Events(7, origin, threads, 0, presents, 5).find("first_batch") == std::string::npos, "a trace without first batches wrote one");
}

void FullBufferEvents() {
    const auto origin = Clock::now();
    const std::vector<TraceThread::Slice> slices{{"Driver.Packet", nullptr, origin + milliseconds(1), microseconds(30)}};
    TraceThread::Snapshot snapshot{"queue worker 0x0", slices, {}, true, 7, origin + milliseconds(3), false};
    const std::vector<TraceThread::Snapshot> threads{snapshot};
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16)};
    const auto json = TraceFormat::Events(7, origin, threads, 0, presents, 5);
    const std::string expected =
        "{\"name\":\"trace buffer full\",\"ph\":\"i\",\"ts\":3000.000,\"pid\":7,\"tid\":1,\"s\":\"t\",\"args\":{\"events_lost\":7}},\n"
        "{\"name\":\"present\"";
    Check(json.find(expected) != std::string::npos, "the cut-off instant event is missing or has the wrong shape");
    snapshot.eventsLost = 0;
    snapshot.eventsFullAt.reset();
    Check(TraceFormat::Events(7, origin, std::vector<TraceThread::Snapshot>{snapshot}, 0, presents, 5).find("trace buffer full") == std::string::npos, "a thread that lost nothing got a cut-off event");
}

void SummaryAllPhaseTotals() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16), origin + milliseconds(32)};
    std::vector<TraceThread::Total> totals;
    for (const auto* scope : {"A", "B", "C", "D", "E", "F", "G", "H", "I"}) totals.push_back({scope, nullptr, milliseconds(1), 1});
    totals.push_back({"Small", nullptr, microseconds(5), 2});
    totals.push_back({"Driver.WorkerWait", nullptr, milliseconds(3), 4});
    const std::vector<TraceThread::Snapshot> threads{{"a", {}, totals, false}, {"b", {}, {{"Small", nullptr, microseconds(7), 3}, {"Driver.WorkerWait", nullptr, milliseconds(2), 1}}, false}};
    const auto compact = TraceFormat::Summary(summary, threads, presents);
    Check(compact.find("\"phase_totals\":{") == std::string::npos, "compact summary exported the gated phase totals");
    Check(compact.find("\"Small\":{") == std::string::npos, "compact summary carried per-phase count objects");
    summary.environment = {{"APS5_TRACE_ALL_PHASES", "1"}};
    const auto full = TraceFormat::Summary(summary, threads, presents);
    Check(full.find("\"phase_totals\":{") != std::string::npos, "full phase totals were not exported");
    Check(full.find("\"Small\":{\"count\":5,\"sum_ms\":0.012,\"ms_per_present\":0.006}") != std::string::npos, "short phase totals or counts did not merge across threads");
    Check(full.find("\"Driver.WorkerWait\":{\"count\":5,\"sum_ms\":5.000,\"ms_per_present\":2.500}") != std::string::npos, "the wait scope is missing from the phase totals");
    const auto topBegin = full.find("\"top_phases_ms_per_frame\":{");
    Check(topBegin != std::string::npos, "the top phases section is missing");
    Check(full.substr(topBegin, full.find('}', topBegin) - topBegin).find("Driver.WorkerWait") == std::string::npos, "the wait scope leaked into the top phases");
}

void SummaryFields() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    summary.commit = "abc";
    summary.dirty = false;
    summary.environment = {{"APS5_TRACE_FRAMES", "3:2"}};
    summary.gpu = "GPU";
    summary.driver = "Driver 1";
    summary.os = "OS 1";
    summary.width = 1920;
    summary.height = 1080;
    summary.window = "frames 3:2";
    summary.firstPresent = 3;
    summary.gpuBusyMs = 20;
    summary.trace = "aps5-trace-abc-7.json.gz";
    const std::vector<TraceThread::Snapshot> threads{
        {"queue worker 0x0", {}, {{"Driver.Packet", nullptr, milliseconds(12), 4}, {"Driver.WorkerWait", nullptr, milliseconds(8), 4}, {"Driver.Completion", nullptr, milliseconds(2), 4}, {"Driver.Packet", "draw", milliseconds(10), 2}}, false},
        {"presenter", {}, {{"Driver.Present", nullptr, milliseconds(6), 2}, {"Driver.Present", "inflight_wait", milliseconds(4), 2}}, false},
    };
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16), origin + milliseconds(40)};
    const auto line = TraceFormat::Summary(summary, threads, presents);
    const std::string expected =
        "{\"commit\":\"abc\",\"dirty\":false,\"env\":{\"APS5_TRACE_FRAMES\":\"3:2\"},\"gpu\":\"GPU\",\"driver\":\"Driver 1\",\"os\":\"OS 1\","
        "\"resolution\":\"1920x1080\",\"window\":{\"spec\":\"frames 3:2\",\"first_present\":3,\"ms\":40.000},\"presents\":2,"
        "\"frame_ms\":{\"p50\":24.000,\"p90\":24.000,\"p99\":24.000,\"max\":24.000},\"gpu_busy_ms_per_present\":10.000,"
        "\"worker_busy_pct\":{\"queue worker 0x0\":35.000},"
        "\"phase_totals_ms\":{\"Driver.Completion\":2.000,\"Driver.Packet\":12.000,\"Driver.Packet.draw\":10.000,\"Driver.Present\":6.000,\"Driver.Present.inflight_wait\":4.000},"
        "\"top_phases_ms_per_frame\":{\"Driver.Packet\":6.000,\"Driver.Packet.draw\":5.000,\"Driver.Present\":3.000,\"Driver.Present.inflight_wait\":2.000,\"Driver.Completion\":1.000},"
        "\"owned_draw_counts\":{},\"owned_storage_counts\":{},\"encoder\":{\"posts\":0,\"commands\":0,\"waits\":0,\"wait_ms_per_frame\":0.000},\"graphics_track\":{},"
        "\"trace_dropped\":false,\"trace\":\"aps5-trace-abc-7.json.gz\"}\n";
    Check(line == expected, "summary line changed");
    auto unboundSummary = summary;
    unboundSummary.ownedDrawUnbound = 3;
    const auto unboundLine = TraceFormat::Summary(unboundSummary, threads, presents);
    Check(unboundLine.find("\"owned_draw_counts\":{\"OwnedDraw.unbound\":3},\"owned_storage_counts\":{},\"encoder\":{\"posts\":0,\"commands\":0,\"waits\":0,\"wait_ms_per_frame\":0.000},\"graphics_track\":{},\"trace_dropped\":true") != std::string::npos, "unbound draw counts were not marked as incomplete");
    auto drained = threads;
    drained[0].totals.push_back({"Driver.FinisherDrain", nullptr, milliseconds(4), 2});
    Check(TraceFormat::Summary(summary, drained, presents).find("\"worker_busy_pct\":{\"queue worker 0x0\":45.000}") != std::string::npos, "the queue worker's waits for the draw finisher were not counted as busy");
    auto encoded = threads;
    encoded[0].totals.push_back({"Encoder.post", nullptr, {}, 3});
    encoded[1].totals.push_back({"Encoder.post", nullptr, {}, 2});
    encoded[0].totals.push_back({"Encoder.command", nullptr, {}, 40});
    encoded[1].totals.push_back({"Encoder.wait", nullptr, milliseconds(6), 4});
    const auto encodedLine = TraceFormat::Summary(summary, encoded, presents);
    Check(encodedLine.find("\"encoder\":{\"posts\":5,\"commands\":40,\"waits\":4,\"wait_ms_per_frame\":3.000}") != std::string::npos, "encoder posts, commands and waits were not summed across threads");
    Check(encodedLine.find("Encoder.") == std::string::npos, "encoder scopes were listed as phases");
    auto counted = threads;
    counted[0].totals.push_back({"OwnedDraw.arm_attempt", nullptr, {}, 5});
    counted[1].totals.push_back({"OwnedDraw.arm_attempt", nullptr, {}, 3});
    counted[1].totals.push_back({"OwnedDraw.reused", nullptr, {}, 2});
    counted[0].totals.push_back({"OwnedDraw.arm_blocks_requested", nullptr, {}, 17});
    counted[0].totals.push_back({"OwnedStorage.reused", nullptr, {}, 4});
    const auto countedLine = TraceFormat::Summary(summary, counted, presents);
    Check(countedLine.find("\"owned_draw_counts\":{\"OwnedDraw.arm_attempt\":8,\"OwnedDraw.arm_blocks_requested\":17,\"OwnedDraw.reused\":2}") != std::string::npos, "named owned counts were not summed across threads");
    Check(countedLine.find("\"owned_storage_counts\":{\"OwnedStorage.reused\":4}") != std::string::npos, "storage counts were not separated from draw counts");
    counted[0].totals.push_back({"Graphics.Barrier.draw", nullptr, {}, 4});
    counted[1].totals.push_back({"Graphics.Barrier.draw", nullptr, {}, 3});
    counted[1].totals.push_back({"Graphics.Copy.bytes", nullptr, {}, 65536});
    counted[0].totals.push_back({"Graphics.RenderPass", nullptr, {}, 2});
    counted[0].totals.push_back({"Graphics.Draw", nullptr, milliseconds(5), 1});
    const auto graphicsLine = TraceFormat::Summary(summary, counted, presents);
    Check(graphicsLine.find("\"graphics_track\":{\"Graphics.Barrier.draw\":7,\"Graphics.Copy.bytes\":65536,\"Graphics.RenderPass\":2}") != std::string::npos, "graphics counts were not summed across threads");
    Check(graphicsLine.find("\"Graphics.Draw\":2.500") != std::string::npos, "a timed Graphics scope was taken out of the phases");
    Check(line.find("transfer_bytes") == std::string::npos, "a summary without transfer totals wrote transfer fields");
    auto transferSummary = summary;
    TransferBytes moved{};
    moved[static_cast<std::size_t>(TransferReason::StagingCopyIn)] = 256;
    moved[static_cast<std::size_t>(TransferReason::StagingCopyBack)] = 3;
    moved[static_cast<std::size_t>(TransferReason::StorageImageWriteBack)] = 65536;
    moved[static_cast<std::size_t>(TransferReason::HostImportBound)] = 3u << 20u;
    transferSummary.transferBytes = moved;
    const auto transferLine = TraceFormat::Summary(transferSummary, threads, presents);
    Check(transferLine.find(
              "\"graphics_track\":{},\"transfer_bytes\":{\"buffer_upload\":0,\"input_mirror\":0,\"resident_mirror\":0,\"resident_mirror_readback\":0,"
              "\"staging_copy_in\":256,\"staging_copy_back\":3,\"buffer_write_back\":0,\"storage_image_write_back\":65536,\"detile_upload\":0,"
              "\"host_import_bound\":3145728,\"draw_input\":0,\"draw_input_mirror\":0,\"color_target_upload\":0,\"color_target_write_back\":0,"
              "\"present_upload\":0,\"total\":3211523},\"transfer_bytes_per_present\":{\"buffer_upload\":0.000,\"input_mirror\":0.000,"
              "\"resident_mirror\":0.000,\"resident_mirror_readback\":0.000,\"staging_copy_in\":128.000,\"staging_copy_back\":1.500,"
              "\"buffer_write_back\":0.000,\"storage_image_write_back\":32768.000,\"detile_upload\":0.000,\"host_import_bound\":1572864.000,"
              "\"draw_input\":0.000,\"draw_input_mirror\":0.000,\"color_target_upload\":0.000,\"color_target_write_back\":0.000,"
              "\"present_upload\":0.000,\"total\":1605761.500},\"trace_dropped\":false") != std::string::npos,
          "transfer bytes were not written by reason with their total and per present");
    const TransferBytes earlier{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    const TransferBytes later{1, 5, 3, 4, 300, 6, 7, 8, 9, 1034};
    const auto delta = TransferBytesSince(later, earlier);
    Check(delta == TransferBytes{0, 3, 0, 0, 295, 0, 0, 0, 0, 1024}, "interval transfer bytes were not reduced by the totals at its start");
    Check(TraceFormat::Summary(transferSummary, threads, {}).find("\"transfer_bytes_per_present\":{\"buffer_upload\":0.000") != std::string::npos, "transfer bytes per present were not zero without presents");
    const std::vector<TraceThread::Total> before{{"OwnedDraw.arm_attempt", nullptr, {}, 2}};
    const std::vector<TraceThread::Total> after{{"OwnedDraw.arm_attempt", nullptr, {}, 5}};
    const auto countDelta = TraceFormat::Since(after, before);
    Check(countDelta.size() == 1 && countDelta[0].count == 3, "interval owned count was not reduced by its previous total");
    auto dropped = threads;
    dropped[1].dropped = true;
    Check(TraceFormat::Summary(summary, dropped, presents).find("\"trace_dropped\":true") != std::string::npos, "a dropped thread did not mark the summary");
    Check(line.find("trace_dropped_threads") == std::string::npos, "a summary without drops listed threads");
    dropped[0].dropped = true;
    dropped[0].eventsLost = 2240000;
    dropped[0].eventsFullAt = presents.front() + milliseconds(32);
    dropped[1].totalsFull = true;
    const auto detailed = TraceFormat::Summary(summary, dropped, presents);
    Check(detailed.find("\"trace_dropped\":true,\"trace_dropped_threads\":{\"queue worker 0x0\":{\"events_full_after_s\":0.032,\"events_lost\":2240000,\"totals_full\":false},\"presenter\":{\"totals_full\":true}},\"trace\":") != std::string::npos, "the dropped threads were not listed with their reasons");
    auto shared = threads;
    shared.push_back({"shader prepare", {}, {}, true});
    shared.push_back({"shader prepare", {}, {}, true});
    shared[2].eventsLost = 5;
    shared[2].eventsFullAt = presents.front() + milliseconds(30);
    shared[3].eventsLost = 7;
    shared[3].eventsFullAt = presents.front() + milliseconds(10);
    shared[3].totalsFull = true;
    const auto merged = TraceFormat::Summary(summary, shared, presents);
    Check(merged.find("\"trace_dropped_threads\":{\"shader prepare\":{\"events_full_after_s\":0.010,\"events_lost\":12,\"totals_full\":true}},\"trace\":") != std::string::npos, "threads with one name were not merged into one entry");
    Check(merged.find("shader prepare") == merged.rfind("shader prepare"), "threads with one name were listed twice");
}

void SummarySubmitWaits() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    summary.commit = "abc";
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16), origin + milliseconds(32), origin + milliseconds(48), origin + milliseconds(64)};
    Check(TraceFormat::Summary(summary, {}, presents).find("submits") == std::string::npos, "a summary without submit counts wrote submits");
    Check(TraceFormat::Summary(summary, {}, presents).find("gpu_write_waits") == std::string::npos, "a summary without wait counts wrote gpu_write_waits");
    AgcDriver::SubmitWaitCounts counts;
    counts.submits = {8, 4, 5, 2, 1, 3, 7, 6};
    counts.gpuWriteWaits = 2;
    counts.gpuWriteWaitNs = 3'000'000;
    summary.submitWaits = counts;
    const auto line = TraceFormat::Summary(summary, {}, presents);
    Check(line.find("\"submits\":{\"label_deadline\":8,\"batch_cap\":4,\"gpu_idle\":5,\"guest_wait\":2,\"end_of_submission\":1,\"open_work\":3,\"label_read\":7,\"other\":6,\"total\":36}") != std::string::npos, "the summary line's submits by cause or their total changed");
    Check(line.find("\"submits_per_present\":{\"label_deadline\":2.000,\"batch_cap\":1.000,\"gpu_idle\":1.250,\"guest_wait\":0.500,\"end_of_submission\":0.250,\"open_work\":0.750,\"label_read\":1.750,\"other\":1.500,\"total\":9.000}") != std::string::npos, "the summary line's submits were not divided by the four presents");
    Check(line.find("\"gpu_write_waits\":{\"count\":2,\"ms\":3.000}") != std::string::npos, "the summary line's waits for GPU writes changed");
    Check(line.find("\"gpu_write_waits_per_present\":{\"count\":0.500,\"ms\":0.750}") != std::string::npos, "the summary line's waits for GPU writes were not divided by the four presents");
    const auto none = TraceFormat::Summary(summary, {}, {});
    Check(none.find("\"submits\":{\"label_deadline\":8,") != std::string::npos && none.find("\"submits_per_present\":{\"label_deadline\":0.000,\"batch_cap\":0.000,\"gpu_idle\":0.000,\"guest_wait\":0.000,\"end_of_submission\":0.000,\"open_work\":0.000,\"label_read\":0.000,\"other\":0.000,\"total\":0.000}") != std::string::npos, "a summary without presents did not write zero submits per present");
    Check(none.find("\"gpu_write_waits_per_present\":{\"count\":0.000,\"ms\":0.000}") != std::string::npos, "a summary without presents did not write zero waits per present");
    AgcDriver::SubmitWaitCounts later = counts;
    later.submits[0] += 5;
    later.submits[6] += 1;
    later.gpuWriteWaits += 1;
    later.gpuWriteWaitNs += 250;
    const auto since = AgcDriver::SubmitWaitCountsSince(later, counts);
    Check(since.submits == std::array<std::uint64_t, 8>{5, 0, 0, 0, 0, 0, 1, 0} && since.gpuWriteWaits == 1 && since.gpuWriteWaitNs == 250, "the counts since a snapshot are not the difference");
}

void SummaryCpuTime() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    summary.commit = "abc";
    summary.window = "frames 0:4";
    summary.gpuBusyMs = 8;
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16), origin + milliseconds(32), origin + milliseconds(48), origin + milliseconds(64)};
    std::vector<TraceThread::Snapshot> threads{
        {"queue worker 0x0", {}, {{"Driver.Packet", nullptr, milliseconds(32), 4}}, false},
        {"shader prepare", {}, {}, false},
        {"shader prepare", {}, {}, false},
        {"presenter", {}, {}, false},
        {"title", {}, {}, false},
    };
    const auto without = TraceFormat::Summary(summary, threads, presents);
    Check(without.find("process_cpu_ms_per_present") == std::string::npos, "a summary without process CPU time wrote process_cpu_ms_per_present");
    Check(without.find("thread_cpu_ms_per_present") == std::string::npos, "a summary without process or thread CPU time wrote thread_cpu_ms_per_present");
    threads[0].cpu = microseconds(1000);
    threads[1].cpu = milliseconds(3);
    threads[2].cpu = milliseconds(5);
    threads[3].cpu = microseconds(0);
    summary.processCpu = milliseconds(50);
    const auto line = TraceFormat::Summary(summary, threads, presents);
    Check(line.find("\"gpu_busy_ms_per_present\":2.000,\"process_cpu_ms_per_present\":12.500,\"thread_cpu_ms_per_present\":{\"presenter\":0.000,\"queue worker 0x0\":0.250,\"shader prepare\":2.000},\"worker_busy_pct\":{\"queue worker 0x0\":50.000}") != std::string::npos,
          "the CPU times per present were not written after gpu_busy_ms_per_present, per thread name, with shared names summed and threads without a time left out");
    Check(line.find("\"title\"") == std::string::npos, "a thread without a CPU time was listed");
    auto processFailed = summary;
    processFailed.processCpu.reset();
    const auto threadsOnly = TraceFormat::Summary(processFailed, threads, presents);
    Check(threadsOnly.find("\"gpu_busy_ms_per_present\":2.000,\"thread_cpu_ms_per_present\":{\"presenter\":0.000,\"queue worker 0x0\":0.250,\"shader prepare\":2.000},\"worker_busy_pct\":") != std::string::npos,
          "a summary without process CPU time dropped the thread CPU times it had");
    Check(threadsOnly.find("process_cpu_ms_per_present") == std::string::npos, "a summary without process CPU time wrote process_cpu_ms_per_present");
    auto empty = summary;
    empty.processCpu = Clock::duration{};
    std::vector<TraceThread::Snapshot> none{{"presenter", {}, {}, false}};
    Check(TraceFormat::Summary(empty, none, presents).find("\"process_cpu_ms_per_present\":0.000,\"thread_cpu_ms_per_present\":{},") != std::string::npos, "a process CPU time of zero with no thread times was not written as zero and an empty object");
    const std::vector<Clock::time_point> single{origin};
    const auto unpresented = TraceFormat::Summary(summary, threads, single);
    Check(unpresented.find("\"presents\":0,") != std::string::npos && unpresented.find("\"process_cpu_ms_per_present\":0.000,\"thread_cpu_ms_per_present\":{\"presenter\":0.000,\"queue worker 0x0\":0.000,\"shader prepare\":0.000}") != std::string::npos,
          "a summary with no presents did not write zero CPU time per present");
    Check(TraceFormat::Summary(summary, threads, {}).find("\"process_cpu_ms_per_present\":0.000") != std::string::npos, "a summary with no present timestamps did not write zero CPU time per present");
}

void SummaryRetainsAllPhases() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    const std::array<const char*, 9> names{"phase0", "phase1", "phase2", "phase3", "phase4", "phase5", "phase6", "phase7", "rare"};
    std::vector<TraceThread::Snapshot> threads{{"worker", {}, {}, false}, {"another worker", {}, {{"rare", nullptr, milliseconds(1), 1}}, false}};
    for (std::size_t index = 0; index < names.size(); ++index) threads[0].totals.push_back({names[index], nullptr, milliseconds(10 - index), 1});
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16), origin + milliseconds(32)};
    const auto line = TraceFormat::Summary(summary, threads, presents);
    const auto totals = line.substr(line.find("\"phase_totals_ms\":"), line.find("\"top_phases_ms_per_frame\":") - line.find("\"phase_totals_ms\":"));
    Check(totals.find("\"phase0\":10.000") != std::string::npos, "raw totals were divided by the present count");
    Check(totals.find("\"rare\":3.000") != std::string::npos, "a phase outside the top eight was lost or not summed across threads");
    Check(line.substr(line.find("\"top_phases_ms_per_frame\":")).find("\"rare\"") == std::string::npos, "the top eight phases no longer have their original limit");
    const auto empty = TraceFormat::Summary(summary, threads, {});
    Check(empty.find(totals) != std::string::npos, "raw totals were lost without presents");
    Check(TraceFormat::Summary(summary, {}, {}).find("\"phase_totals_ms\":{}") != std::string::npos, "empty totals did not produce an empty object");
}

void GpuClock() {
    const auto origin = Clock::now();
    const AgcDriver::TraceClockSample first{1000.0, origin + microseconds(10)};
    const AgcDriver::TraceClockSample last{41000.0, origin + microseconds(30)};
    const std::vector<AgcDriver::TraceGpuRange> ranges{{"batch", 5000.0, 9000.0}, {"draw", 6000.0, 7000.0}, {"batch", -39000.0, -30000.0}, {"copy", 8000.0, 8000.0}};
    const auto slices = TraceFormat::GpuSlices(ranges, first, last, origin);
    Check(slices.size() == 2, "a GPU range before the window or without length was kept");
    Check(std::string_view(slices[0].scope) == "batch" && slices[0].stage == nullptr && slices[0].begin == origin + microseconds(12) && slices[0].length == microseconds(2), "a GPU range was not mapped between the two calibrations");
    Check(std::string_view(slices[1].scope) == "draw" && slices[1].begin == origin + std::chrono::nanoseconds(12500) && slices[1].length == std::chrono::nanoseconds(500), "a nested GPU range was not mapped");
    const AgcDriver::TraceClockSample same{1000.0, origin + microseconds(10)};
    Check(TraceFormat::GpuSlices(ranges, same, same, origin)[0].begin == origin + microseconds(14), "one calibration does not map at the CPU rate");
}

void IntervalDue() {
    Check(!AgcDriver::TraceInterval::Parse(nullptr).has_value(), "an interval was made without a switch");
    for (const auto* text : {"", "0", "-5", "1.5", "a", "5s", "1:2", "99999999999"}) {
        bool rejected = false;
        try { AgcDriver::TraceInterval::Parse(text); }
        catch (const std::invalid_argument&) { rejected = true; }
        Check(rejected, "a malformed interval was accepted");
    }
    auto interval = AgcDriver::TraceInterval::Parse("30").value();
    Check(interval.Describe() == "summary_every 30", "interval description changed");
    Check(!interval.Due(milliseconds(29999)) && interval.Due(milliseconds(30000)), "the interval was due at the wrong time");
    interval.Restart(milliseconds(30500));
    Check(interval.Begun() == milliseconds(30500) && !interval.Due(milliseconds(60499)) && interval.Due(milliseconds(60500)), "a restarted interval did not count from its restart");
}

void SummaryOnlyThread() {
    std::atomic<std::uint64_t> presents{1};
    std::atomic<bool> buffering{false};
    TraceThread thread("queue worker 0x0", presents, 0, buffering);
    const auto origin = Clock::now();
    thread.Add("Driver.Packet", nullptr, origin, origin + milliseconds(2));
    thread.Add("Driver.Packet", nullptr, origin + milliseconds(3), origin + milliseconds(4));
    presents.store(2);
    thread.Add("Driver.Completion", nullptr, origin + milliseconds(5), origin + microseconds(5005));
    auto snapshot = thread.Collect();
    Check(snapshot.slices.empty() && !snapshot.dropped, "a thread that is not buffering kept a slice");
    Check(snapshot.totals.size() == 2 && snapshot.totals[0].count + snapshot.totals[1].count == 3, "a thread that is not buffering missed a total");
    buffering.store(true);
    thread.Add("Driver.Packet", nullptr, origin + milliseconds(6), origin + milliseconds(7));
    Check(thread.Collect().slices.empty(), "a zero capacity buffer held a slice");
}

void TotalsSince() {
    const std::vector<TraceThread::Total> before{{"Driver.Packet", nullptr, milliseconds(4), 2}, {"Driver.Present", nullptr, milliseconds(1), 1}};
    const std::vector<TraceThread::Total> now{{"Driver.Packet", nullptr, milliseconds(10), 5}, {"Driver.Present", nullptr, milliseconds(1), 1}, {"Driver.Completion", nullptr, milliseconds(3), 2}};
    const auto delta = TraceFormat::Since(now, before);
    Check(delta.size() == 2, "a total without a new slice was kept or a new one lost");
    Check(delta[0].length == milliseconds(6) && delta[0].count == 3, "a total was not reduced by the previous interval");
    Check(std::string_view(delta[1].scope) == "Driver.Completion" && delta[1].length == milliseconds(3) && delta[1].count == 2, "a total without a previous value changed");
    Check(TraceFormat::Since(now, {}).size() == 3, "the first interval dropped a total");
}

void IntervalSummaryFields() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    summary.commit = "abc";
    summary.dirty = true;
    summary.environment = {{"APS5_TRACE_SUMMARY_EVERY", "30"}};
    summary.gpu = "GPU";
    summary.driver = "Driver 1";
    summary.os = "OS 1";
    summary.width = 1920;
    summary.height = 1080;
    summary.window = "summary_every 30";
    summary.firstPresent = 120;
    summary.gpuBusyMs = 20;
    summary.interval = std::make_pair(30.5, 60.25);
    const std::vector<TraceThread::Snapshot> threads{
        {"queue worker 0x0", {}, {{"Driver.Packet", nullptr, milliseconds(12), 4}}, false},
    };
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16), origin + milliseconds(40)};
    const auto line = TraceFormat::Summary(summary, threads, presents);
    const std::string expected =
        "{\"commit\":\"abc\",\"dirty\":true,\"env\":{\"APS5_TRACE_SUMMARY_EVERY\":\"30\"},\"gpu\":\"GPU\",\"driver\":\"Driver 1\",\"os\":\"OS 1\","
        "\"resolution\":\"1920x1080\",\"window\":{\"spec\":\"summary_every 30\",\"first_present\":120,\"ms\":40.000},\"interval_start_s\":30.500,\"interval_end_s\":60.250,\"presents\":2,"
        "\"frame_ms\":{\"p50\":24.000,\"p90\":24.000,\"p99\":24.000,\"max\":24.000},\"gpu_busy_ms_per_present\":10.000,"
        "\"worker_busy_pct\":{\"queue worker 0x0\":30.000},"
        "\"phase_totals_ms\":{\"Driver.Packet\":12.000},"
        "\"top_phases_ms_per_frame\":{\"Driver.Packet\":6.000},"
        "\"owned_draw_counts\":{},\"owned_storage_counts\":{},\"encoder\":{\"posts\":0,\"commands\":0,\"waits\":0,\"wait_ms_per_frame\":0.000},\"graphics_track\":{},\"trace_dropped\":false,\"trace\":\"\"}\n";
    Check(line == expected, "interval summary line changed");
}

void IntervalDroppedThreads() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    summary.interval = std::make_pair(30.0, 60.0);
    std::vector<TraceThread::Snapshot> threads{{"queue worker 0x0", {}, {}, true, 5}};
    const std::vector<Clock::time_point> presents{origin + milliseconds(100), origin + milliseconds(116)};
    threads[0].eventsFullAt = origin + milliseconds(40);
    auto line = TraceFormat::Summary(summary, threads, presents);
    Check(line.find("\"queue worker 0x0\":{\"events_lost\":5,\"totals_full\":false}") != std::string::npos, "a loss before the interval printed its time");
    threads[0].eventsFullAt = origin + milliseconds(104);
    line = TraceFormat::Summary(summary, threads, presents);
    Check(line.find("{\"events_full_after_s\":0.004,\"events_lost\":5,") != std::string::npos, "a loss inside the interval lost its time");
    threads[0].eventsFullAt = origin + milliseconds(120);
    line = TraceFormat::Summary(summary, threads, presents);
    Check(line.find("\"queue worker 0x0\":{\"events_lost\":5,\"totals_full\":false}") != std::string::npos && line.find("events_full_after_s") == std::string::npos, "a loss after the last present printed its time");
    line = TraceFormat::Summary(summary, threads, {});
    Check(line.find("\"queue worker 0x0\":{\"events_lost\":5,\"totals_full\":false}") != std::string::npos && line.find("events_full_after_s") == std::string::npos, "an interval without presents printed a loss time");
}

void SummaryMachineFields() {
    const auto origin = Clock::now();
    AgcDriver::TraceSummary summary;
    summary.commit = "abc";
    summary.dirty = false;
    summary.gpu = "GPU";
    summary.driver = "Driver 1";
    summary.os = "OS 1";
    summary.width = 1920;
    summary.height = 1080;
    summary.window = "summary_every 30";
    summary.host = AgcDriver::TraceHost{"CPU \"X\"", 16, 32000};
    summary.title = AgcDriver::TraceTitle{"PPSA00000", "Example", "01.002.000"};
    const std::vector<Clock::time_point> presents{origin, origin + milliseconds(16)};
    const auto line = TraceFormat::Summary(summary, {}, presents);
    Check(line.find("\"os\":\"OS 1\",\"cpu\":\"CPU \\\"X\\\"\",\"cpu_threads\":16,\"memory_mib\":32000,\"title_id\":\"PPSA00000\",\"title\":\"Example\",\"content_version\":\"01.002.000\",\"resolution\":\"1920x1080\"") != std::string::npos, "the summary line did not name the machine and title");
    summary.title.reset();
    Check(TraceFormat::Summary(summary, {}, presents).find("title_id") == std::string::npos, "a summary without param.json named a title");
    summary.host.reset();
    const auto bare = TraceFormat::Summary(summary, {}, presents);
    Check(bare.find("\"os\":\"OS 1\",\"resolution\":\"1920x1080\"") != std::string::npos && bare.find("cpu") == std::string::npos, "a summary on a host without a CPU name changed its fields");
}

void FrameMicroseconds() {
    const auto origin = Clock::now();
    const std::vector<Clock::time_point> presents{origin, origin + microseconds(16667), origin + microseconds(50000), origin + microseconds(50000)};
    Check(TraceFormat::FrameMicroseconds(presents) == std::vector<std::uint32_t>{16667, 33333, 0}, "frame intervals in microseconds changed");
    Check(TraceFormat::FrameMicroseconds({}).empty(), "no presents gave frame intervals");
}

void BenchFormat() {
    AgcDriver::TraceSummary summary;
    summary.commit = "abc";
    summary.environment = {{"APS5_TRACE_BENCH", "1"}};
    summary.gpu = "GPU";
    summary.driver = "Driver 1";
    summary.os = "OS 1";
    summary.host = AgcDriver::TraceHost{"CPU", 8, 16000};
    const AgcDriver::TraceBenchIntervals intervals{
        std::make_shared<const AgcDriver::TraceBenchInterval>(AgcDriver::TraceBenchInterval{0, 30.5, 0, 1920, 1080, 120.25, {16667, 16666}}),
        std::make_shared<const AgcDriver::TraceBenchInterval>(AgcDriver::TraceBenchInterval{30.5, 61, 1830, 2560, 1440, 98.5, {}}),
    };
    const std::string expected =
        "{\"format\":\"aps5-bench/1\",\"commit\":\"abc\",\"dirty\":null,\"env\":{\"APS5_TRACE_BENCH\":\"1\"},\"gpu\":\"GPU\",\"driver\":\"Driver 1\",\"os\":\"OS 1\","
        "\"cpu\":\"CPU\",\"cpu_threads\":8,\"memory_mib\":16000,\"intervals_dropped\":3,\"intervals\":[\n"
        "{\"start_s\":0.000,\"end_s\":30.500,\"first_present\":0,\"resolution\":\"1920x1080\",\"gpu_busy_ms\":120.250,\"frame_us\":[16667,16666]},\n"
        "{\"start_s\":30.500,\"end_s\":61.000,\"first_present\":1830,\"resolution\":\"2560x1440\",\"gpu_busy_ms\":98.500,\"frame_us\":[]}\n]}\n";
    Check(TraceFormat::Bench(summary, intervals, 3) == expected, "benchmark file changed");
}

void BenchRotation() {
    AgcDriver::TraceBenchIntervals kept;
    std::uint64_t dropped = 0;
    for (std::size_t index = 0; index < AgcDriver::TraceBench::MaximumIntervals; ++index) AgcDriver::TraceBench::Keep(kept, std::make_shared<const AgcDriver::TraceBenchInterval>(AgcDriver::TraceBenchInterval{static_cast<double>(index)}), dropped);
    Check(kept.size() == AgcDriver::TraceBench::MaximumIntervals && dropped == 0, "intervals were dropped before the file was full");
    for (std::size_t index = 0; index < 5; ++index) AgcDriver::TraceBench::Keep(kept, std::make_shared<const AgcDriver::TraceBenchInterval>(AgcDriver::TraceBenchInterval{static_cast<double>(AgcDriver::TraceBench::MaximumIntervals + index)}), dropped);
    Check(kept.size() == AgcDriver::TraceBench::MaximumIntervals && dropped == 5, "a full file did not drop one interval per new one");
    Check(kept.front()->startS == 5 && kept.back()->startS == static_cast<double>(AgcDriver::TraceBench::MaximumIntervals + 4), "the file did not keep the newest intervals");
    const auto file = TraceFormat::Bench({}, kept, dropped);
    Check(file.find("\"intervals_dropped\":5,") != std::string::npos && file.find("{\"start_s\":5.000,") != std::string::npos && file.find("{\"start_s\":4.000,") == std::string::npos, "the file does not match the kept intervals");
}

void BenchWriterKeepsNewest() {
    std::mutex mutex;
    std::condition_variable changed;
    bool entered = false;
    bool release = false;
    std::vector<std::uint64_t> written;
    AgcDriver::TraceBenchWriter writer([&](const AgcDriver::TraceBenchSnapshot& snapshot) {
        std::unique_lock lock(mutex);
        written.push_back(snapshot.dropped);
        entered = true;
        changed.notify_all();
        changed.wait(lock, [&] { return release; });
    });
    writer.Write({{}, {}, 1});
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return entered; });
    }
    writer.Write({{}, {}, 2});
    writer.Write({{}, {}, 3});
    writer.Write({{}, {}, 4});
    {
        std::lock_guard lock(mutex);
        release = true;
    }
    changed.notify_all();
    writer.Flush();
    writer.Stop();
    Check(written == std::vector<std::uint64_t>{1, 4}, "a benchmark snapshot was written after a newer one replaced it");
    Check(writer.Superseded() == 2, "replaced benchmark snapshots were not counted");
}

void BenchWriterStopWrites() {
    std::vector<std::uint64_t> written;
    {
        AgcDriver::TraceBenchWriter writer([&](const AgcDriver::TraceBenchSnapshot& snapshot) { written.push_back(snapshot.dropped); });
        writer.Write({{}, {}, 7});
    }
    Check(written == std::vector<std::uint64_t>{7}, "stopping the benchmark writer lost its pending snapshot");
}

std::string ReadGzip(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    Check(bytes.size() > 18, "the gzip file is truncated");
    std::size_t size = 0;
    for (unsigned index = 0; index < 4; ++index) size |= static_cast<std::size_t>(bytes[bytes.size() - 4 + index]) << (8 * index);
    z_stream stream{};
    Check(inflateInit2(&stream, -MAX_WBITS) == Z_OK, "inflateInit2 failed");
    std::string inflated(size, 0);
    stream.next_in = const_cast<Bytef*>(bytes.data() + 10);
    stream.avail_in = static_cast<uInt>(bytes.size() - 18);
    stream.next_out = reinterpret_cast<Bytef*>(inflated.data());
    stream.avail_out = static_cast<uInt>(inflated.size());
    const int status = inflate(&stream, Z_FINISH);
    inflateEnd(&stream);
    Check(status == Z_STREAM_END && stream.avail_out == 0, "the gzip file does not inflate to its size");
    return inflated;
}

void ReplaceGzipFile() {
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-bench-test-" + std::to_string(Clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto path = directory / "aps5-bench.json.gz";
    auto temporary = path;
    temporary += ".tmp";
    AgcDriver::TraceFile::ReplaceGzip(path, "{\"first\":1}\n");
    AgcDriver::TraceFile::ReplaceGzip(path, "{\"second\":2}\n");
    Check(ReadGzip(path) == "{\"second\":2}\n" && !std::filesystem::exists(temporary), "the benchmark file was not replaced");
    const auto blocked = directory / "aps5-bench-blocked.json.gz";
    auto blockedTemporary = blocked;
    blockedTemporary += ".tmp";
    std::filesystem::create_directory(blocked);
    bool failed = false;
    try { AgcDriver::TraceFile::ReplaceGzip(blocked, "{\"third\":3}\n"); } catch (const std::system_error&) { failed = true; }
    const bool blockedKept = std::filesystem::is_directory(blocked);
    const bool temporaryLeft = std::filesystem::exists(blockedTemporary);
    const auto kept = ReadGzip(path);
    std::filesystem::create_directory(temporary);
    bool writeFailed = false;
    try { AgcDriver::TraceFile::ReplaceGzip(path, "{\"third\":3}\n"); } catch (const std::ios_base::failure&) { writeFailed = true; }
    const auto keptAfterWrite = ReadGzip(path);
#ifdef __linux__
    bool fullFailed = false;
    bool fullLeft = false;
    if (std::filesystem::exists("/dev/full")) {
        const auto fullPath = directory / "aps5-bench-full.json.gz";
        auto fullTemporary = fullPath;
        fullTemporary += ".tmp";
        std::filesystem::create_symlink("/dev/full", fullTemporary);
        try { AgcDriver::TraceFile::ReplaceGzip(fullPath, "{\"full\":1}\n"); } catch (const std::exception&) { fullFailed = true; }
        std::error_code linkError;
        fullLeft = std::filesystem::symlink_status(fullTemporary, linkError).type() != std::filesystem::file_type::not_found;
    } else {
        fullFailed = true;
    }
#endif
    std::filesystem::remove_all(directory);
    Check(failed && blockedKept && !temporaryLeft, "a replace that could not move its file over the destination did not fail cleanly or left its temporary file");
    Check(kept == "{\"second\":2}\n", "a failed replace of another file damaged the benchmark file");
#ifdef __linux__
    Check(fullFailed && !fullLeft, "a replace whose write failed left its temporary file behind");
#endif
    Check(writeFailed && keptAfterWrite == "{\"second\":2}\n", "a failed rewrite damaged the previous benchmark file");
}

void BenchSwitch() {
    Check(!AgcDriver::TraceBench::Parse(nullptr, false), "the benchmark file was enabled without its switch");
    Check(AgcDriver::TraceBench::Parse("1", true), "APS5_TRACE_BENCH=1 was not accepted");
    for (const auto& [text, every] : {std::pair{"1", false}, std::pair{"0", true}, std::pair{"yes", true}, std::pair{"", true}}) {
        bool rejected = false;
        try { AgcDriver::TraceBench::Parse(text, every); }
        catch (const std::invalid_argument&) { rejected = true; }
        Check(rejected, "a malformed or unsupported APS5_TRACE_BENCH was accepted");
    }
}

void CaptureOwnsSnapshots() {
    auto capture = std::make_shared<AgcDriver::TraceCapture>();
    const auto origin = Clock::now();
    capture->process = 7;
    capture->summary.commit = "capture";
    capture->summary.trace = "aps5-trace-capture-7.json.gz";
    capture->summary.firstPresent = 5;
    capture->presents = {origin, origin + milliseconds(16)};
    std::string expectedEvents, expectedSummary;
    {
        std::string scope = "Driver.Packet", stage = "draw", gpuName = "batch";
        std::atomic<std::uint64_t> presents{1};
        TraceThread thread("queue worker 0x0", presents, 2);
        thread.Add(scope.c_str(), stage.c_str(), origin + milliseconds(2), origin + milliseconds(2) + microseconds(30));
        thread.Add(scope.c_str(), nullptr, origin + milliseconds(1), origin + milliseconds(1) + microseconds(40));
        thread.Add(scope.c_str(), nullptr, origin + milliseconds(3), origin + milliseconds(3) + microseconds(30));
        auto snapshot = thread.Collect();
        std::vector<TraceThread::Slice> gpu{{gpuName.c_str(), nullptr, origin + microseconds(5), microseconds(10), 42}};
        std::vector<TraceThread::Snapshot> snapshots{snapshot, {"gpu", gpu, {}, false}};
        expectedEvents = TraceFormat::Events(7, origin, snapshots, 0, capture->presents, 5);
        expectedSummary = TraceFormat::Summary(capture->summary, snapshots, capture->presents);
        for (auto& value : snapshots) capture->Add(std::move(value));
        thread.Add(scope.c_str(), nullptr, origin + milliseconds(4), origin + milliseconds(4) + microseconds(30));
        gpu.clear();
        scope.assign("changed scope");
        stage.assign("changed stage");
        gpuName.assign("changed gpu");
    }
    Check(TraceFormat::Events(capture->process, capture->presents.front(), capture->threads, capture->presenter, capture->presents, capture->summary.firstPresent) == expectedEvents, "closed capture borrowed slices or labels, changed ordering or included a late append");
    Check(TraceFormat::Summary(capture->summary, capture->threads, capture->presents) == expectedSummary, "closed capture changed totals or loss cutoff");
}

void CaptureWriterDrainAndFailure() {
    for (const bool fail : {false, true}) {
        auto capture = std::make_shared<AgcDriver::TraceCapture>();
        capture->process = 7;
        capture->summary.trace = "aps5-trace-capture-7.json.gz";
        const auto origin = Clock::now();
        capture->presents = {origin, origin + milliseconds(16)};
        std::weak_ptr<AgcDriver::TraceCapture> released = capture;
        unsigned calls = 0;
        std::string events, line;
        AgcDriver::ProfileOutput output([capture = std::move(capture), &calls, &events, &line, fail](std::string_view) mutable {
            auto closed = std::move(capture);
            ++calls;
            const auto text = TraceFormat::Events(closed->process, closed->presents.front(), closed->threads, closed->presenter, closed->presents, closed->summary.firstPresent);
            if (fail) throw std::runtime_error("closed capture write failed");
            events = text;
            line = TraceFormat::Summary(closed->summary, closed->threads, closed->presents);
        });
        Check(output.Write("aps5-trace-capture-7.json.gz"), "closed capture was not queued");
        output.Stop();
        bool failed = false;
        try { output.Flush(); }
        catch (const std::runtime_error& error) { failed = std::string_view(error.what()) == "closed capture write failed"; }
        Check(failed == fail && calls == 1 && released.expired(), "closed capture stop lost or repeated its job, hid a failure or retained its payload");
        Check(fail ? events.empty() && line.empty() : !events.empty() && line.find("aps5-trace-capture-7.json.gz") != std::string::npos, "closed capture events and summary lost their pairing");
    }
}

void GzipFile() {
    std::string text;
    for (int index = 0; index < 20000; ++index) text += "{\"name\":\"Driver.Packet\",\"ph\":\"X\",\"ts\":" + std::to_string(index) + "}\n";
    const auto stem = "aps5-trace-test-" + std::to_string(Clock::now().time_since_epoch().count());
    const auto path = std::filesystem::temp_directory_path() / (stem + ".json.gz");
    AgcDriver::TraceFile::WriteGzip(path, text);
    std::ifstream input(path, std::ios::binary);
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);
    Check(bytes.size() > 18 && bytes[0] == 0x1f && bytes[1] == 0x8b && bytes[2] == 8 && bytes[3] == 0, "the gzip header is wrong");
    z_stream stream{};
    Check(inflateInit2(&stream, -MAX_WBITS) == Z_OK, "inflateInit2 failed");
    std::string inflated(text.size() + 1, 0);
    stream.next_in = const_cast<Bytef*>(bytes.data() + 10);
    stream.avail_in = static_cast<uInt>(bytes.size() - 18);
    stream.next_out = reinterpret_cast<Bytef*>(inflated.data());
    stream.avail_out = static_cast<uInt>(inflated.size());
    const int status = inflate(&stream, Z_FINISH);
    inflated.resize(inflated.size() - stream.avail_out);
    const bool consumed = stream.avail_in == 0;
    inflateEnd(&stream);
    Check(status == Z_STREAM_END && consumed, "the deflate stream does not end at the trailer");
    Check(inflated == text, "the gzip file does not hold the text");
    const auto word = [&](std::size_t at) {
        std::uint32_t value = 0;
        for (unsigned index = 0; index < 4; ++index) value |= static_cast<std::uint32_t>(bytes[at + index]) << (8 * index);
        return value;
    };
    Check(word(bytes.size() - 8) == crc32(0, reinterpret_cast<const Bytef*>(text.data()), static_cast<uInt>(text.size())), "the CRC-32 is wrong");
    Check(word(bytes.size() - 4) == text.size(), "the size is wrong");
}

void Directory() {
#ifdef _WIN32
    const auto* previous = _wgetenv(L"APS5_TRACE_DIR");
    struct Restore {
        std::optional<std::wstring> value;
        ~Restore() { _wputenv_s(L"APS5_TRACE_DIR", value ? value->c_str() : L""); }
    } restore{previous != nullptr ? std::optional<std::wstring>(previous) : std::nullopt};
    Check(_wputenv_s(L"APS5_TRACE_DIR", L"") == 0, "clearing the trace directory failed");
    Check(AgcDriver::TraceFile::Directory() == std::filesystem::path(L"."), "the default trace directory changed");
    Check(_wputenv_s(L"APS5_TRACE_DIR", L"trace-output") == 0, "setting an ASCII trace directory failed");
    Check(AgcDriver::TraceFile::Directory() == std::filesystem::path(L"trace-output"), "the ASCII trace directory changed");
    const auto expected = std::filesystem::temp_directory_path() / (L"aps5-trace-\u2122-\u65e5\u672c\u8a9e-" + std::to_wstring(Clock::now().time_since_epoch().count()));
    Check(_wputenv_s(L"APS5_TRACE_DIR", expected.c_str()) == 0, "setting a Unicode trace directory failed");
    const auto directory = AgcDriver::TraceFile::Directory();
    Check(directory == expected, "the Unicode trace directory was not preserved");
    std::filesystem::create_directories(directory);
    struct Remove {
        std::filesystem::path path;
        ~Remove() { std::error_code error; std::filesystem::remove_all(path, error); }
    } remove{directory};
    AgcDriver::TraceFile::AppendLine(directory / "aps5-summary.jsonl", "{\"presents\":1}\n");
    AgcDriver::TraceFile::WriteGzip(directory / "aps5-trace.json.gz", "{\"traceEvents\":[]}");
    std::ifstream summary(expected / "aps5-summary.jsonl", std::ios::binary);
    const std::string written((std::istreambuf_iterator<char>(summary)), std::istreambuf_iterator<char>());
    Check(written == "{\"presents\":1}\n", "the summary was not written in the Unicode directory");
    Check(std::filesystem::file_size(expected / "aps5-trace.json.gz") > 18, "the trace was not written in the Unicode directory");
#endif
}

void AppendLines() {
    const auto path = std::filesystem::temp_directory_path() / ("aps5-summary-test-" + std::to_string(Clock::now().time_since_epoch().count()) + ".jsonl");
    AgcDriver::TraceFile::AppendLine(path, "{\"presents\":1}\n");
    AgcDriver::TraceFile::AppendLine(path, "{\"presents\":2}\n");
    std::ifstream input(path, std::ios::binary);
    const std::string written((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);
    Check(written == "{\"presents\":1}\n{\"presents\":2}\n", "summary lines were not appended");
}

}

int main() {
    try {
        Directory();
        WindowByFrames();
        WindowBySeconds();
        WindowRejects();
        WindowTrigger();
        WindowEnvironment();
        BufferCap();
        LostEventsCount();
        TotalsOverflow();
        CapacitySettings();
        FullBufferEvents();
        FoldShortSlices();
        EscapeStrings();
        Utf8Strings();
        EventsShape();
        BatchIds();
        FirstBatchArgs();
        SummaryFields();
        SummarySubmitWaits();
        SummaryCpuTime();
        SummaryRetainsAllPhases();
        SummaryAllPhaseTotals();
        GpuClock();
        IntervalDue();
        SummaryOnlyThread();
        TotalsSince();
        IntervalSummaryFields();
        IntervalDroppedThreads();
        SummaryMachineFields();
        FrameMicroseconds();
        BenchFormat();
        BenchRotation();
        BenchWriterKeepsNewest();
        BenchWriterStopWrites();
        BenchSwitch();
        CaptureOwnsSnapshots();
        CaptureWriterDrainAndFailure();
        GzipFile();
        ReplaceGzipFile();
        AppendLines();
        std::cout << "performance trace tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
