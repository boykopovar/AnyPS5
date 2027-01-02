#include "prx/libSceRudp/include/Api.hpp"
#include "SceTypes.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <vector>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

constexpr int NotInitialized = static_cast<int>(0x80770001u);
constexpr int InvalidContext = static_cast<int>(0x80770003u);
constexpr int InvalidArgument = static_cast<int>(0x80770004u);
constexpr int InvalidMuxMode = static_cast<int>(0x80770006u);
constexpr int NotAcceptable = static_cast<int>(0x80770011u);
constexpr int Cancelled = static_cast<int>(0x80770014u);
constexpr int InvalidVport = static_cast<int>(0x80770015u);
constexpr int WouldBlock = static_cast<int>(0x80770016u);
constexpr int VportInUse = static_cast<int>(0x80770017u);
constexpr int VportExhausted = static_cast<int>(0x80770018u);
constexpr int AlreadyBound = static_cast<int>(0x8077001Du);
constexpr int InProgress = static_cast<int>(0x80770021u);
constexpr int NoEventHandler = static_cast<int>(0x80770022u);
constexpr int NonBlockOption = 7;

using ListenFn = int (APS5_VABI*)(int, int);
using AcceptFn = int (APS5_VABI*)(int, GuestRudpEventHandler, void*, int*, void*, std::uint32_t*, std::uint16_t*);

template <typename Function>
Function Resolve(const char* name) {
#ifdef _WIN32
    void* symbol = reinterpret_cast<void*>(GetProcAddress(LoadLibraryA("libSceRudp.prx"), name));
#else
    void* symbol = dlsym(RTLD_DEFAULT, name);
#endif
    if (!symbol) {
        std::fprintf(stderr, "%s is not exported by libSceRudp\n", name);
        std::abort();
    }
    return reinterpret_cast<Function>(symbol);
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "Rudp listen: %s\n", message);
    std::abort();
}

void APS5_VABI Handler(int, int, int, void*) {}
int APS5_VABI SocketHandler(int, int, const std::uint8_t*, std::uint32_t, const void*, std::uint32_t, void*) { return 0; }

int NewContext() {
    int context = -1;
    Require(sceRudpCreateContext(Handler, nullptr, &context) == 0 && context >= 0, "sceRudpCreateContext failed");
    return context;
}

int Bound(int socket, std::uint16_t vport, std::uint8_t muxMode) {
    const int context = NewContext();
    Require(sceRudpBind(context, socket, vport, muxMode) == 0, "a bind expected to succeed failed");
    return context;
}

int BindResult(int socket, std::uint16_t vport, std::uint8_t muxMode) {
    const int context = NewContext();
    const int result = sceRudpBind(context, socket, vport, muxMode);
    Require(sceRudpTerminate(context) == 0, "terminating a probe context failed");
    return result;
}

void Terminate(std::initializer_list<int> contexts) {
    for (const int context : contexts) {
        Require(sceRudpTerminate(context) == 0, "sceRudpTerminate failed");
    }
}

void CheckSocketRecords(ListenFn listen) {
    Require(BindResult(12, 0, 1) == InvalidVport && BindResult(12, 0, 2) == 0, "a failed bind left a record on its socket");

    const int first = Bound(10, 0, 2);
    const int second = Bound(10, 0, 2);
    Require(BindResult(10, 0x2711, 2) == VportInUse && BindResult(10, 0x2712, 2) == VportInUse, "vport 0 did not hand out 0x2711 and then 0x2712");
    Terminate({first});
    const int reused = Bound(10, 0x2711, 2);
    const int third = Bound(10, 0, 2);
    Require(BindResult(10, 0x2713, 2) == VportInUse, "vport 0 did not go on to 0x2713 while the socket kept a context");
    const int manual = Bound(10, 0x2714, 2);
    const int skipping = Bound(10, 0, 2);
    Require(BindResult(10, 0x2715, 2) == VportInUse, "vport 0 did not skip a vport bound by hand");
    Terminate({second, reused, third, manual, skipping});

    const int p2p = Bound(10, 1000, 1);
    const int sameVport = Bound(10, 1000, 1);
    Require(BindResult(10, 0, 2) == InvalidMuxMode, "mux mode 2 was taken on a socket with mux mode 1 contexts");
    Terminate({p2p, sameVport});
    const int restarted = Bound(10, 0, 2);
    Require(BindResult(10, 0x2711, 2) == VportInUse, "vport 0 did not start again at 0x2711 after the socket's last context left");
    Terminate({restarted});

    const int listener = Bound(11, 0, 2);
    Require(listen(listener, 1) == 0, "listen failed");
    Terminate({listener});
    Require(sceRudpTerminate(listener) == InvalidContext, "a terminated listening context was still known");
    Require(BindResult(11, 0x2711, 2) == VportInUse, "a listening context's vport was freed before sceRudpProcessEvents");
    Require(BindResult(11, 1000, 1) == InvalidMuxMode, "a listening context's socket was freed before sceRudpProcessEvents");
    Require(sceRudpProcessEvents(0) == 0, "sceRudpProcessEvents failed");
    Require(BindResult(11, 1000, 1) == 0 && BindResult(11, 0x2711, 2) == 0, "sceRudpProcessEvents did not free a terminated listening context's socket");
}

void CheckVportWrap() {
    const int kept = Bound(20, 0, 2);
    for (unsigned vport = 0x2712; vport <= 0xFFFF; ++vport) {
        if (BindResult(20, 0, 2) != 0) Require(false, "an automatic vport below 0xFFFF failed");
    }
    Require(BindResult(20, 0xFFFF, 2) == 0, "0xFFFF was still bound after its probe left");
    const int wrapped = Bound(20, 0, 2);
    Require(BindResult(20, 0x2710, 2) == VportInUse, "vport 0 did not hand out 0x2710 after 0xFFFF");
    const int next = Bound(20, 0, 2);
    Require(BindResult(20, 0x2712, 2) == VportInUse, "vport 0 did not skip 0x2711, still bound, after wrapping");
    Terminate({kept, wrapped, next});

    std::vector<int> all;
    all.reserve(0x10000 - 0x2710);
    for (unsigned vport = 0x2710; vport <= 0xFFFF; ++vport) all.push_back(Bound(21, static_cast<std::uint16_t>(vport), 2));
    Require(BindResult(21, 0, 2) == VportExhausted, "vport 0 with every vport from 0x2710 to 0xFFFF bound did not return 0x80770018");
    for (auto context = all.rbegin(); context != all.rend(); ++context) Require(sceRudpTerminate(*context) == 0, "sceRudpTerminate failed");
    Require(BindResult(21, 0, 2) == 0, "vport 0 failed after the socket's contexts left");
}

struct SocketEvent {
    int event;
    int socket;
    const std::uint8_t* data;
    std::uint32_t dataLength;
    const void* address;
    std::uint32_t addressLength;
    void* arg;
};

std::vector<SocketEvent> socketEvents;
int contextEvents = 0;

int APS5_VABI RecordSocketEvent(int event, int socket, const std::uint8_t* data, std::uint32_t dataLength, const void* address, std::uint32_t addressLength, void* arg) {
    socketEvents.push_back({event, socket, data, dataLength, address, addressLength, arg});
    return 0;
}

void APS5_VABI CountContextEvent(int, int, int, void*) {
    ++contextEvents;
}

int RecordedContext(int socket, std::uint16_t vport, std::uint8_t muxMode) {
    int context = -1;
    Require(sceRudpCreateContext(CountContextEvent, nullptr, &context) == 0 && context >= 0, "sceRudpCreateContext failed");
    Require(sceRudpBind(context, socket, vport, muxMode) == 0, "a bind expected to succeed failed");
    return context;
}

std::vector<SocketEvent> Processed() {
    Require(socketEvents.empty(), "the handler was called outside sceRudpProcessEvents");
    Require(sceRudpProcessEvents(0) == 0, "sceRudpProcessEvents failed");
    std::vector<SocketEvent> events;
    events.swap(socketEvents);
    return events;
}

bool ProcessedRelease(int socket, void* arg) {
    const auto events = Processed();
    if (events.size() != 1) return false;
    const SocketEvent& event = events.front();
    return event.event == 2 && event.socket == socket && event.data == nullptr && event.dataLength == 0 && event.address == nullptr && event.addressLength == 0 && event.arg == arg;
}

bool ProcessedNothing() {
    return Processed().empty();
}

void CheckSocketReleaseEvents(ListenFn listen) {
    int marker = 0;
    void* const arg = &marker;
    Require(sceRudpProcessEvents(0) == 0, "sceRudpProcessEvents failed");
    Require(sceRudpSetEventHandler(RecordSocketEvent, arg) == 0, "setting the recording event handler failed");
    contextEvents = 0;

    Terminate({RecordedContext(30, 0, 2)});
    Require(ProcessedRelease(30, arg), "a released mux mode 2 socket was not reported once with (2, socket, 0, 0, 0, 0, arg)");
    Require(ProcessedNothing(), "a second sceRudpProcessEvents reported the release again");
    Terminate({RecordedContext(31, 1000, 1)});
    Require(ProcessedRelease(31, arg), "a released mux mode 1 socket was not reported");

    const int listener = RecordedContext(32, 0, 2);
    Require(listen(listener, 1) == 0, "listen failed");
    Terminate({listener});
    Require(ProcessedRelease(32, arg), "the sceRudpProcessEvents that freed a listening context's socket did not report it");

    std::array<unsigned char, 0x10> address{};
    for (const int muxMode : {1, 2}) {
        const int activated = RecordedContext(33, muxMode == 1 ? 1000 : 0, static_cast<std::uint8_t>(muxMode));
        Require(sceRudpActivate(activated, address.data(), static_cast<std::uint32_t>(address.size())) == 0, "sceRudpActivate failed");
        Terminate({activated});
        Require(ProcessedRelease(33, arg), "an activated context's released socket was not reported");
    }

    Terminate({RecordedContext(34, 0, 2)});
    const int rebound = RecordedContext(34, 0, 2);
    Require(ProcessedNothing(), "a socket bound again before sceRudpProcessEvents was reported");
    Terminate({rebound});
    Require(ProcessedRelease(34, arg), "the socket was not reported after its new context left");

    const int kept = RecordedContext(35, 0, 2);
    Terminate({RecordedContext(35, 0, 2)});
    Require(ProcessedNothing(), "a socket that kept a context was reported");
    Terminate({kept});
    Require(ProcessedRelease(35, arg), "the socket was not reported after its last context left");

    Require(contextEvents == 0, "a context's own handler was called");
    Require(sceRudpSetEventHandler(SocketHandler, nullptr) == 0, "restoring the event handler failed");
}

std::vector<int> callbackResults;

int APS5_VABI SetHandlerOnSocketEvent(int event, int socket, const std::uint8_t* data, std::uint32_t dataLength, const void* address, std::uint32_t addressLength, void* arg) {
    RecordSocketEvent(event, socket, data, dataLength, address, addressLength, arg);
    callbackResults.push_back(sceRudpSetEventHandler(RecordSocketEvent, nullptr));
    return 0;
}

int APS5_VABI EndOnSocketEvent(int event, int socket, const std::uint8_t* data, std::uint32_t dataLength, const void* address, std::uint32_t addressLength, void* arg) {
    RecordSocketEvent(event, socket, data, dataLength, address, addressLength, arg);
    callbackResults.push_back(sceRudpEnd());
    return 0;
}

void ReleaseTwo(int firstSocket, int secondSocket) {
    const int first = RecordedContext(firstSocket, 0, 2);
    const int second = RecordedContext(secondSocket, 0, 2);
    Terminate({first, second});
}

void CheckReleaseCallbackChanges(void* pool, int poolSize) {
    int marker = 0;
    socketEvents.clear();
    callbackResults.clear();
    Require(sceRudpSetEventHandler(SetHandlerOnSocketEvent, &marker) == 0, "setting the handler-swapping event handler failed");
    ReleaseTwo(40, 41);
    Require(sceRudpProcessEvents(0) == 0, "sceRudpProcessEvents failed");
    Require(callbackResults.size() == 1 && callbackResults.front() == 0, "the release callback did not run once");
    Require(socketEvents.size() == 1 && socketEvents.front().socket == 40 && socketEvents.front().arg == &marker, "a release callback that set another handler did not stop the rest of the batch");
    socketEvents.clear();
    Require(ProcessedNothing(), "the rest of a stopped batch was reported later");

    callbackResults.clear();
    Require(sceRudpSetEventHandler(EndOnSocketEvent, &marker) == 0, "setting the ending event handler failed");
    ReleaseTwo(42, 43);
    Require(sceRudpProcessEvents(0) == 0, "sceRudpProcessEvents whose callback called sceRudpEnd failed");
    Require(callbackResults.size() == 1 && callbackResults.front() == 0, "sceRudpEnd from the release callback did not run once and succeed");
    Require(socketEvents.size() == 1 && socketEvents.front().socket == 42, "a release callback that called sceRudpEnd did not stop the rest of the batch");
    socketEvents.clear();
    Require(sceRudpProcessEvents(0) == NotInitialized, "the library was still initialized after a release callback called sceRudpEnd");
    Require(sceRudpInit_nid_postfix(pool, poolSize) == 0, "sceRudpInit after a release callback called sceRudpEnd failed");
    Require(sceRudpSetEventHandler(RecordSocketEvent, &marker) == 0, "setting the recording event handler after sceRudpInit failed");
    Require(ProcessedNothing(), "a release from before sceRudpEnd was reported after sceRudpInit");
}

}

int main() {
    const auto listen = Resolve<ListenFn>("sceRudpListen");
    const auto accept = Resolve<AcceptFn>("sceRudpAccept");
    alignas(16) static std::array<unsigned char, 0x10000> pool{};
    int accepted = -1;

    Require(sceRudpSetEventHandler(SocketHandler, nullptr) == NotInitialized, "a handler was set before sceRudpInit");
    Require(sceRudpBind(0, 5, 0, 2) == NotInitialized && listen(0, 1) == NotInitialized, "bind or listen ran before sceRudpInit");
    Require(accept(0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) == NotInitialized, "accept ran before sceRudpInit");

    Require(sceRudpInit_nid_postfix(pool.data(), static_cast<int>(pool.size())) == 0, "sceRudpInit failed");
    Require(sceRudpSetEventHandler(nullptr, nullptr) == NoEventHandler, "a null handler was taken");

    const int server = NewContext();
    Require(sceRudpBind(-1, 5, 0, 2) == InvalidArgument && sceRudpBind(server, -1, 0, 2) == InvalidArgument, "a negative id or socket was taken");
    Require(sceRudpBind(12345, 5, 0, 0) == InvalidMuxMode && sceRudpBind(server, 5, 0, 3) == InvalidMuxMode, "a mux mode other than 1 or 2 was taken");
    Require(sceRudpBind(12345, 5, 0, 2) == InvalidContext, "an unknown context was bound");
    Require(sceRudpBind(server, 5, 0, 2) == 0, "binding with mux mode 2 and vport 0 failed");
    Require(sceRudpBind(server, 5, 0x3000, 2) == AlreadyBound, "a second bind was taken");
    Require(sceRudpBind(server, 5, 0x2711, 2) == AlreadyBound && sceRudpBind(server, 5, 0x3000, 1) == AlreadyBound && sceRudpBind(server, 6, 0, 1) == AlreadyBound, "a bound context reached the socket checks");
    Require(sceRudpBind(server, 5, 0, 3) == InvalidMuxMode, "a bound context took mux mode 3");

    const int second = NewContext();
    Require(sceRudpBind(second, 5, 0x2711, 2) == VportInUse, "the first automatic vport was not 0x2711");
    Require(sceRudpBind(second, 5, 0x3000, 1) == InvalidMuxMode, "another mux mode on the same socket was taken");
    Require(sceRudpBind(second, 5, 0, 2) == 0, "a second automatic vport failed");
    const int third = NewContext();
    Require(sceRudpBind(third, 5, 0, 1) == InvalidMuxMode, "mux mode 1 with vport 0 on a mux mode 2 socket did not fail the mux mode check");
    Require(sceRudpBind(third, 5, 0x2712, 2) == VportInUse, "the second automatic vport was not 0x2712");
    Require(sceRudpBind(third, 6, 0, 1) == InvalidVport, "vport 0 with mux mode 1 was taken");
    Require(sceRudpBind(third, 7, 0, 2) == 0, "an automatic vport on another socket failed");
    const int fourth = NewContext();
    Require(sceRudpBind(fourth, 7, 0x2711, 2) == VportInUse, "another socket did not start again at 0x2711");
    Require(sceRudpBind(fourth, 8, 0x100, 1) == 0, "binding with mux mode 1 failed");

    Require(listen(-1, 1) == InvalidArgument && listen(server, 0) == InvalidArgument, "a negative id or backlog was taken");
    Require(listen(server, 1) == NoEventHandler && listen(12345, 1) == NoEventHandler, "listen ran without an event handler");
    Require(sceRudpSetEventHandler(SocketHandler, nullptr) == 0, "setting the event handler failed");
    Require(listen(12345, 1) == InvalidContext, "listen took an unknown context");
    Require(listen(fourth, 1) == NotAcceptable, "listen took a mux mode 1 context");
    const int unbound = NewContext();
    Require(listen(unbound, 1) == NotAcceptable, "listen took an unbound context");

    Require(accept(-1, nullptr, nullptr, &accepted, nullptr, nullptr, nullptr) == InvalidArgument, "accept took a negative id");
    Require(accept(server, Handler, nullptr, nullptr, nullptr, nullptr, nullptr) == InvalidArgument, "accept took a null new context id");
    Require(accept(12345, Handler, nullptr, &accepted, nullptr, nullptr, nullptr) == InvalidContext, "accept took an unknown context");
    Require(accept(server, Handler, nullptr, &accepted, nullptr, nullptr, nullptr) == NotAcceptable, "accept took a context that is not listening");

    Require(listen(server, 0x1000) == 0, "listen failed on a bound mux mode 2 context");
    Require(listen(server, 1) == InProgress, "a second listen was taken");
    Require(sceRudpBind(server, 5, 0x3000, 2) == NotAcceptable, "a listening context did not answer NOT_ACCEPTABLE to a bind");
    Require(accept(server, Handler, nullptr, &accepted, nullptr, nullptr, nullptr) == WouldBlock && accepted == -1, "a non-blocking accept with nothing pending did not return WOULDBLOCK");

    const std::uint32_t blocking = 0;
    Require(sceRudpSetOption(server, NonBlockOption, &blocking, sizeof(blocking)) == 0, "clearing the non-blocking option failed");
    int blockedResult = 0;
    std::thread waiter([&] { blockedResult = accept(server, Handler, nullptr, &accepted, nullptr, nullptr, nullptr); });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(sceRudpTerminate(server) == 0, "terminating the listening context failed");
    waiter.join();
    Require(blockedResult == Cancelled && accepted == -1, "a blocking accept was not cancelled by sceRudpTerminate");
    CheckSocketRecords(listen);
    CheckVportWrap();
    CheckSocketReleaseEvents(listen);
    CheckReleaseCallbackChanges(pool.data(), static_cast<int>(pool.size()));

    Require(sceRudpEnd() == 0, "sceRudpEnd failed");
    Require(sceRudpInit_nid_postfix(pool.data(), static_cast<int>(pool.size())) == 0, "sceRudpInit after sceRudpEnd failed");
    const int fresh = NewContext();
    Require(sceRudpBind(fresh, 5, 0, 2) == 0, "binding after sceRudpEnd failed");
    Require(listen(fresh, 1) == NoEventHandler, "the event handler survived sceRudpEnd");
    Require(sceRudpSetEventHandler(SocketHandler, nullptr) == 0 && listen(fresh, 1) == 0, "listen after sceRudpEnd failed");
    Require(sceRudpSetOption(fresh, NonBlockOption, &blocking, sizeof(blocking)) == 0, "clearing the non-blocking option after sceRudpEnd failed");
    int endedResult = 0;
    int endedAccepted = -1;
    std::thread endWaiter([&] { endedResult = accept(fresh, Handler, nullptr, &endedAccepted, nullptr, nullptr, nullptr); });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(sceRudpEnd() == 0, "sceRudpEnd with a waiting accept failed");
    endWaiter.join();
    Require(endedResult == Cancelled && endedAccepted == -1, "a blocking accept was not cancelled by sceRudpEnd");
    Require(sceRudpInit_nid_postfix(pool.data(), static_cast<int>(pool.size())) == 0, "sceRudpInit after ending a waiting accept failed");
    Require(sceRudpEnd() == 0, "the last sceRudpEnd failed");

    std::puts("Rudp listen tests passed");
    return 0;
}
