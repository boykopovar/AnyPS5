#include "prx/libSceRudp/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libSceNet/include/Net.hpp"

// Offline reliable-UDP: the library initialises and contexts can be created and bound, but no connection can
// ever be established because there is no network.

namespace {
constexpr int RUDP_ERROR_NOT_INITIALIZED = static_cast<int>(0x80770001u);
constexpr int RUDP_ERROR_ALREADY_INITIALIZED = static_cast<int>(0x80770002u);
constexpr int RUDP_ERROR_INVALID_CONTEXT_ID = static_cast<int>(0x80770003u);
constexpr int RUDP_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80770004u);
constexpr int RUDP_ERROR_INVALID_OPTION = static_cast<int>(0x80770005u);
constexpr int RUDP_ERROR_INVALID_MUXMODE = static_cast<int>(0x80770006u);
constexpr int RUDP_ERROR_MEMORY = static_cast<int>(0x80770007u);
constexpr int RUDP_ERROR_CONN_REFUSED = static_cast<int>(0x8077000Au);
constexpr int RUDP_ERROR_INTERNAL_IO_THREAD_ENABLED = static_cast<int>(0x80770010u);
constexpr int RUDP_ERROR_NOT_ACCEPTABLE = static_cast<int>(0x80770011u);
constexpr int RUDP_ERROR_NOT_BOUND = static_cast<int>(0x80770013u);
constexpr int RUDP_ERROR_CANCELLED = static_cast<int>(0x80770014u);
constexpr int RUDP_ERROR_INVALID_VPORT = static_cast<int>(0x80770015u);
constexpr int RUDP_ERROR_WOULDBLOCK = static_cast<int>(0x80770016u);
constexpr int RUDP_ERROR_VPORT_IN_USE = static_cast<int>(0x80770017u);
constexpr int RUDP_ERROR_VPORT_EXHAUSTED = static_cast<int>(0x80770018u);
constexpr int RUDP_ERROR_INVALID_SOCKET = static_cast<int>(0x80770019u);
constexpr int RUDP_ERROR_ALREADY_BOUND = static_cast<int>(0x8077001Du);
constexpr int RUDP_ERROR_INVALID_POLL_ID = static_cast<int>(0x8077001Fu);
constexpr int RUDP_ERROR_TOO_MANY_CONTEXTS = static_cast<int>(0x80770020u);
constexpr int RUDP_ERROR_IN_PROGRESS = static_cast<int>(0x80770021u);
constexpr int RUDP_ERROR_NO_EVENT_HANDLER = static_cast<int>(0x80770022u);
constexpr uint8_t RUDP_MUXMODE_P2P = 1;
constexpr uint8_t RUDP_MUXMODE_SERVER = 2;
constexpr uint16_t RUDP_AUTO_VPORT_BASE = 0x2710;
constexpr int RUDP_EVENT_SOCKET_RELEASED = 2;
constexpr std::size_t RUDP_AUTO_VPORT_COUNT = 0x10000 - RUDP_AUTO_VPORT_BASE;
constexpr int RUDP_MAX_BACKLOG = 0x80;
constexpr std::uint32_t RUDP_GETSOCKNAME_LENGTH = 0x10;

constexpr int RUDP_POLL_OP_ADD = 1;
constexpr int RUDP_POLL_OP_MODIFY = 2;
constexpr int RUDP_POLL_OP_REMOVE = 3;
constexpr uint64_t RUDP_POLL_WAIT_MAX_USEC = static_cast<uint64_t>(std::numeric_limits<int64_t>::max() / 2000);
constexpr uint64_t RUDP_PROCESS_EVENTS_SLACK_USEC = 125;
constexpr uint64_t RUDP_PROCESS_EVENTS_SLEEP_USEC = 1000000;
constexpr uint64_t RUDP_PROCESS_EVENTS_MAX_DEADLINE_USEC =
    static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) + RUDP_PROCESS_EVENTS_SLACK_USEC;

constexpr int RUDP_POOL_MIN_SIZE = 0xC58;
constexpr std::uintptr_t RUDP_POOL_ALIGNMENT = 8;
constexpr std::size_t RUDP_STATUS_SIZE = 0xF8;
constexpr std::size_t RUDP_CONTEXT_STATUS_SIZE = 0x30;
constexpr std::size_t RUDP_CONTEXT_STATUS_PARENT = 4;
constexpr std::size_t RUDP_CONTEXT_STATUS_STATE = 0;
constexpr std::int32_t RUDP_CONTEXT_STATE_ACTIVATED = 1;
constexpr std::int32_t RUDP_CONTEXT_STATE_LISTENING = 6;
constexpr std::size_t RUDP_STATUS_CURRENT_CONTEXTS = 0x64;
constexpr std::size_t RUDP_CONTEXT_BUFFER_STATUS_SIZE = 16;
constexpr uint16_t RUDP_MAX_SEGMENT_SIZE = 1410;

enum RudpOption {
    RUDP_OPTION_MAX_PAYLOAD = 1,
    RUDP_OPTION_SNDBUF = 2,
    RUDP_OPTION_RCVBUF = 3,
    RUDP_OPTION_NODELAY = 4,
    RUDP_OPTION_DELIVERY_CRITICAL = 5,
    RUDP_OPTION_ORDER_CRITICAL = 6,
    RUDP_OPTION_NONBLOCK = 7,
    RUDP_OPTION_STREAM = 8,
    RUDP_OPTION_CONNECTION_TIMEOUT = 9,
    RUDP_OPTION_CLOSE_WAIT_TIMEOUT = 10,
    RUDP_OPTION_AGGREGATION_TIMEOUT = 11,
    RUDP_OPTION_12 = 12,
    RUDP_OPTION_13 = 13,
    RUDP_OPTION_LAST_ERROR = 14,
    RUDP_OPTION_READ_TIMEOUT = 15,
    RUDP_OPTION_WRITE_TIMEOUT = 16,
    RUDP_OPTION_FLUSH_TIMEOUT = 17,
    RUDP_OPTION_KEEP_ALIVE_INTERVAL = 18,
    RUDP_OPTION_KEEP_ALIVE_TIMEOUT = 19,
    RUDP_OPTION_20 = 20,
};

constexpr std::array<uint32_t, 21> DefaultContextOptions() {
    std::array<uint32_t, 21> options{};
    options[RUDP_OPTION_MAX_PAYLOAD] = 1346;
    options[RUDP_OPTION_SNDBUF] = 65536;
    options[RUDP_OPTION_RCVBUF] = 65536;
    options[RUDP_OPTION_NODELAY] = 0;
    options[RUDP_OPTION_DELIVERY_CRITICAL] = 1;
    options[RUDP_OPTION_ORDER_CRITICAL] = 1;
    options[RUDP_OPTION_NONBLOCK] = 1;
    options[RUDP_OPTION_STREAM] = 0;
    options[RUDP_OPTION_CONNECTION_TIMEOUT] = 60000;
    options[RUDP_OPTION_CLOSE_WAIT_TIMEOUT] = 0;
    options[RUDP_OPTION_AGGREGATION_TIMEOUT] = 30;
    options[RUDP_OPTION_12] = 1;
    options[RUDP_OPTION_13] = 10;
    options[RUDP_OPTION_READ_TIMEOUT] = 0;
    options[RUDP_OPTION_WRITE_TIMEOUT] = 0;
    options[RUDP_OPTION_FLUSH_TIMEOUT] = 0;
    options[RUDP_OPTION_KEEP_ALIVE_INTERVAL] = 0;
    options[RUDP_OPTION_KEEP_ALIVE_TIMEOUT] = 20000;
    return options;
}

std::mutex g_mutex;
bool g_inited = false;
template <typename K, typename V>
class FlatSortedMap {
public:
    using Entry = std::pair<K, V>;
    using iterator = typename std::vector<Entry>::iterator;
    using const_iterator = typename std::vector<Entry>::const_iterator;

    bool empty() const noexcept { return items_.empty(); }
    std::size_t size() const noexcept { return items_.size(); }
    void clear() noexcept { items_.clear(); }
    iterator begin() noexcept { return items_.begin(); }
    iterator end() noexcept { return items_.end(); }
    const_iterator begin() const noexcept { return items_.begin(); }
    const_iterator end() const noexcept { return items_.end(); }

    iterator find(const K& key) noexcept {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (it->first == key) return it;
                if (it->first > key) return items_.end();
            }
            return items_.end();
        }
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    const_iterator find(const K& key) const noexcept {
        if (items_.size() <= 16) {
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (it->first == key) return it;
                if (it->first > key) return items_.end();
            }
            return items_.end();
        }
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    std::size_t count(const K& key) const noexcept { return find(key) != items_.end() ? 1u : 0u; }
    bool contains(const K& key) const noexcept { return find(key) != items_.end(); }

    template <typename... Args>
    std::pair<iterator, bool> emplace(const K& key, Args&&... args) {
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        if (it != items_.end() && it->first == key) return {it, false};
        it = items_.emplace(it, key, V(std::forward<Args>(args)...));
        return {it, true};
    }

    V& operator[](const K& key) {
        auto it = std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
        if (it == items_.end() || it->first != key) it = items_.emplace(it, key, V{});
        return it->second;
    }

    iterator erase(const_iterator it) { return items_.erase(it); }

    std::size_t erase(const K& key) {
        auto it = find(key);
        if (it == items_.end()) return 0u;
        items_.erase(it);
        return 1u;
    }

    void merge(FlatSortedMap& src) {
        for (auto it = src.items_.begin(); it != src.items_.end();) {
            if (emplace(it->first, std::move(it->second)).second) {
                it = src.items_.erase(it);
            } else {
                ++it;
            }
        }
    }

private:
    std::vector<Entry> items_;
};

template <typename K>
class FlatSortedSet {
public:
    bool empty() const noexcept { return items_.empty(); }
    void clear() noexcept { items_.clear(); }

    std::size_t count(const K& key) const noexcept {
        if (items_.size() <= 16) {
            for (const K& item : items_) {
                if (item == key) return 1u;
                if (item > key) return 0u;
            }
            return 0u;
        }
        return std::binary_search(items_.begin(), items_.end(), key) ? 1u : 0u;
    }

    void insert(const K& key) {
        auto it = std::lower_bound(items_.begin(), items_.end(), key);
        if (it == items_.end() || *it != key) items_.insert(it, key);
    }

    std::size_t erase(const K& key) {
        auto it = std::lower_bound(items_.begin(), items_.end(), key);
        if (it == items_.end() || *it != key) return 0u;
        items_.erase(it);
        return 1u;
    }

private:
    std::vector<K> items_;
};

bool g_internal_io_thread_enabled = false;
uint16_t g_max_segment_size = RUDP_MAX_SEGMENT_SIZE;
int g_next_ctx = 0;
struct RudpContext {
    bool bound = false;
    int socketId = -1;
    uint16_t vport = 0;
    uint8_t muxMode = 0;
    bool listening = false;
    bool activated = false;
    int backlog = 0;
    std::array<uint32_t, 21> options = DefaultContextOptions();
};
FlatSortedMap<int, RudpContext> g_ctx;
GuestRudpSocketEventHandler g_handler = nullptr;
void* g_handler_arg = nullptr;
std::uint64_t g_handler_registration = 0;
struct RudpSocket {
    uint8_t muxMode = 0;
    int contexts = 0;
    FlatSortedSet<uint16_t> vports;
    uint16_t lastVport = RUDP_AUTO_VPORT_BASE;
};
FlatSortedMap<int, RudpSocket> g_sockets;
std::vector<std::pair<int, uint16_t>> g_held_bindings;
std::vector<int> g_released_sockets;
TimedWait::Condition g_accept_changed;
int g_accept_waiters = 0;
bool g_ending = false;

struct RudpPoll {
    std::size_t capacity;
    FlatSortedMap<int, uint16_t> entries;
    int waiters = 0;
    int draining = 0;
    uint64_t cancels = 0;
    bool cancelPending = false;
};

int g_next_poll = 1;
FlatSortedMap<int, RudpPoll> g_polls;
FlatSortedMap<int, int> g_polls_leaving;
TimedWait::Condition g_polls_changed;

bool g_endingAbandoned = false;

void CompleteAbandonedEnd() {
    if (!g_ending || !g_endingAbandoned || !g_polls_leaving.empty() || g_accept_waiters != 0) return;
    g_ending = false;
    g_endingAbandoned = false;
    g_polls_changed.NotifyAll();
    g_accept_changed.NotifyAll();
}

void RetirePollWait(int pollId, uint64_t cancels) {
    const auto poll = g_polls.find(pollId);
    if (poll == g_polls.end()) {
        const auto leaving = g_polls_leaving.find(pollId);
        if (leaving != g_polls_leaving.end() && --leaving->second == 0) g_polls_leaving.erase(leaving);
    } else if (poll->second.cancels == cancels) {
        --poll->second.waiters;
    } else {
        --poll->second.draining;
    }
    CompleteAbandonedEnd();
    g_polls_changed.NotifyAll();
}

void RetireAcceptWait() {
    if (--g_accept_waiters == 0) {
        CompleteAbandonedEnd();
        g_accept_changed.NotifyAll();
    }
}

struct RudpPollWaitRegistration {
    int pollId;
    uint64_t cancels;
    std::unique_lock<std::mutex>& lock;

    ~RudpPollWaitRegistration() {
        if (!lock.owns_lock()) {
            lock.lock();
        }
        RetirePollWait(pollId, cancels);
    }
};

struct RudpAcceptWaitRegistration {
    std::unique_lock<std::mutex>& lock;

    ~RudpAcceptWaitRegistration() {
        if (!lock.owns_lock()) {
            lock.lock();
        }
        RetireAcceptWait();
    }
};

struct RudpPollWaitExit {
    int pollId;
    uint64_t cancels;
    std::unique_lock<std::mutex>* lock;
};

void RetirePollWaitOnThreadExit(void* raw) {
    auto* context = static_cast<RudpPollWaitExit*>(raw);
    if (context->lock->owns_lock()) context->lock->unlock();
    const std::lock_guard<std::mutex> lock(g_mutex);
    RetirePollWait(context->pollId, context->cancels);
}

struct RudpAcceptWaitExit {
    std::unique_lock<std::mutex>* lock;
};

void RetireAcceptWaitOnThreadExit(void* raw) {
    auto* context = static_cast<RudpAcceptWaitExit*>(raw);
    if (context->lock->owns_lock()) context->lock->unlock();
    const std::lock_guard<std::mutex> lock(g_mutex);
    RetireAcceptWait();
}

struct RudpEndExit {
    std::unique_lock<std::mutex>* lock;
};

void CompleteAbandonedEndOnThreadExit(void* raw) {
    auto* context = static_cast<RudpEndExit*>(raw);
    if (context->lock->owns_lock()) context->lock->unlock();
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_endingAbandoned = true;
    CompleteAbandonedEnd();
}

bool valid_ctx(int ctx) {
    return g_ctx.count(ctx) != 0;
}

void remove_ctx_from_polls(int ctx) {
    for (auto& [id, poll] : g_polls) {
        poll.entries.erase(ctx);
    }
}

int waiters_inside(const RudpPoll& poll) {
    return poll.waiters + poll.draining;
}

void release_binding(int socketId, uint16_t vport) {
    const auto socket = g_sockets.find(socketId);
    socket->second.vports.erase(vport);
    if (--socket->second.contexts == 0) {
        g_sockets.erase(socket);
        if (std::find(g_released_sockets.begin(), g_released_sockets.end(), socketId) == g_released_sockets.end()) g_released_sockets.push_back(socketId);
    }
}

int enable_internal_io_thread() {
    if (!g_inited) return RUDP_ERROR_NOT_INITIALIZED;
    if (!g_ctx.empty()) return RUDP_ERROR_NOT_ACCEPTABLE;
    if (g_internal_io_thread_enabled) return RUDP_ERROR_INTERNAL_IO_THREAD_ENABLED;
    g_internal_io_thread_enabled = true;
    return 0;
}

}  // namespace

extern "C" {

int APS5_VABI sceRudpInit_nid_postfix(void* mem_pool, int mem_pool_size) {
    std::unique_lock<std::mutex> lk(g_mutex);
    g_polls_changed.Wait(lk, [] { return !g_ending; });
    if (g_inited) {
        return RUDP_ERROR_ALREADY_INITIALIZED;
    }
    if (mem_pool == nullptr || mem_pool_size <= 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (mem_pool_size < RUDP_POOL_MIN_SIZE || reinterpret_cast<std::uintptr_t>(mem_pool) % RUDP_POOL_ALIGNMENT != 0) {
        return RUDP_ERROR_MEMORY;
    }
    g_internal_io_thread_enabled = false;
    g_inited = true;
    return 0;
}

int APS5_VABI sceRudpActivate(std::int32_t contextId, const void* address, std::uint32_t addressLength) {
    std::lock_guard lock(g_mutex);
    if (!g_inited) return RUDP_ERROR_NOT_INITIALIZED;
    if (contextId < 0 || !address) return RUDP_ERROR_INVALID_ARGUMENT;
    static_cast<void>(addressLength);
    if (g_handler == nullptr) return RUDP_ERROR_NO_EVENT_HANDLER;
    const auto found = g_ctx.find(contextId);
    if (found == g_ctx.end()) return RUDP_ERROR_INVALID_CONTEXT_ID;
    auto& context = found->second;
    if (!context.bound) return RUDP_ERROR_NOT_BOUND;
    if (context.listening) return RUDP_ERROR_NOT_ACCEPTABLE;
    if (context.activated) return RUDP_ERROR_IN_PROGRESS;
    context.activated = true;
    return 0;
}

int APS5_VABI sceRudpGetStatus(void* status, std::size_t size) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (status == nullptr || size == 0 || size > RUDP_STATUS_SIZE) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    unsigned char report[RUDP_STATUS_SIZE] = {};
    const auto contexts = static_cast<uint32_t>(g_ctx.size());
    std::memcpy(report + RUDP_STATUS_CURRENT_CONTEXTS, &contexts, sizeof(contexts));
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(status, report, size);
    errno = savedErrno;
    if (!copied) return RUDP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceRudpEnd(void) {
    std::unique_lock<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    FlatSortedMap<int, int> leaving;
    for (const auto& [id, poll] : g_polls) {
        if (const int inside = waiters_inside(poll)) leaving.emplace(id, inside);
    }
    g_inited = false;
    g_ending = true;
    g_ctx.clear();
    g_polls.clear();
    g_handler = nullptr;
    g_handler_arg = nullptr;
    ++g_handler_registration;
    g_sockets.clear();
    g_held_bindings.clear();
    g_released_sockets.clear();
    g_polls_leaving.merge(leaving);
    g_polls_changed.NotifyAll();
    g_accept_changed.NotifyAll();
    RudpEndExit exitContext{&lk};
    TimedWait::ThreadExitCleanup exitCleanup;
    exitCleanup.Register(CompleteAbandonedEndOnThreadExit, &exitContext);
    g_polls_changed.Wait(lk, [] { return g_polls_leaving.empty(); });
    g_accept_changed.Wait(lk, [] { return g_accept_waiters == 0; });
    exitCleanup.Unregister();
    g_ending = false;
    g_polls_changed.NotifyAll();
    return 0;
}

int APS5_VABI sceRudpTerminate(int ctx_id) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    const auto context = g_ctx.find(ctx_id);
    if (context == g_ctx.end()) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    if (context->second.listening) {
        g_held_bindings.emplace_back(context->second.socketId, context->second.vport);
    } else if (context->second.bound) {
        release_binding(context->second.socketId, context->second.vport);
    }
    g_ctx.erase(context);
    remove_ctx_from_polls(ctx_id);
    g_accept_changed.NotifyAll();
    return 0;
}

int APS5_VABI sceRudpEnableInternalIOThread(uint32_t stack_size, uint32_t priority) {
    (void)stack_size;
    (void)priority;
    std::lock_guard<std::mutex> lk(g_mutex);
    return enable_internal_io_thread();
}

int APS5_VABI sceRudpEnableInternalIOThread2(uint32_t stack_size, uint32_t priority, uint64_t affinity) {
    (void)stack_size;
    (void)priority;
    (void)affinity;
    std::lock_guard<std::mutex> lk(g_mutex);
    return enable_internal_io_thread();
}

int APS5_VABI sceRudpSetEventHandler(GuestRudpSocketEventHandler handler, void* arg) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (handler == nullptr) {
        return RUDP_ERROR_NO_EVENT_HANDLER;
    }
    g_handler = handler;
    g_handler_arg = arg;
    ++g_handler_registration;
    return 0;
}

int APS5_VABI sceRudpCreateContext(GuestRudpEventHandler handler, void* arg, int* ctxId) {
    (void)handler;
    (void)arg;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId == nullptr) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const int id = g_next_ctx;
    if (!GuestCopyOut_nid_no_patch(ctxId, &id, sizeof(id))) return RUDP_ERROR_INVALID_ARGUMENT;
    ++g_next_ctx;
    g_ctx.emplace(id, RudpContext{});
    return 0;
}

int APS5_VABI sceRudpBind(int ctxId, int socketId, uint16_t vport, uint8_t muxMode) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId < 0 || socketId < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (muxMode != RUDP_MUXMODE_P2P && muxMode != RUDP_MUXMODE_SERVER) {
        return RUDP_ERROR_INVALID_MUXMODE;
    }
    const auto found = g_ctx.find(ctxId);
    if (found == g_ctx.end()) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    auto& context = found->second;
    if (context.listening) {
        return RUDP_ERROR_NOT_ACCEPTABLE;
    }
    if (context.bound) {
        return RUDP_ERROR_ALREADY_BOUND;
    }
    const auto existing = g_sockets.find(socketId);
    if (existing != g_sockets.end() && existing->second.muxMode != muxMode) {
        return RUDP_ERROR_INVALID_MUXMODE;
    }
    if (muxMode == RUDP_MUXMODE_P2P && vport == 0) {
        return RUDP_ERROR_INVALID_VPORT;
    }
    if (muxMode == RUDP_MUXMODE_SERVER && vport != 0 && existing != g_sockets.end() && existing->second.vports.count(vport) != 0) {
        return RUDP_ERROR_VPORT_IN_USE;
    }
    auto& socket = g_sockets[socketId];
    if (muxMode == RUDP_MUXMODE_SERVER) {
        if (vport == 0) {
            vport = socket.lastVport;
            std::size_t tried = 0;
            do {
                if (tried++ == RUDP_AUTO_VPORT_COUNT) return RUDP_ERROR_VPORT_EXHAUSTED;
                vport = vport == std::numeric_limits<uint16_t>::max() ? RUDP_AUTO_VPORT_BASE : static_cast<uint16_t>(vport + 1);
            } while (socket.vports.count(vport) != 0);
            socket.lastVport = vport;
        }
        socket.vports.insert(vport);
    }
    socket.muxMode = muxMode;
    ++socket.contexts;
    context.bound = true;
    context.socketId = socketId;
    context.vport = vport;
    context.muxMode = muxMode;
    return 0;
}

int APS5_VABI sceRudpSetOption(int ctxId, int option, const void* value, uint32_t len) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    const auto context = g_ctx.find(ctxId);
    if (context == g_ctx.end()) return RUDP_ERROR_INVALID_CONTEXT_ID;
    if (option < RUDP_OPTION_MAX_PAYLOAD || option > RUDP_OPTION_KEEP_ALIVE_TIMEOUT) return RUDP_ERROR_INVALID_OPTION;
    if (option == RUDP_OPTION_LAST_ERROR) return value == nullptr ? RUDP_ERROR_INVALID_ARGUMENT : RUDP_ERROR_INVALID_OPTION;
    uint32_t optionValue;
    if (value == nullptr || len != sizeof(optionValue)) return RUDP_ERROR_INVALID_ARGUMENT;
    if (!GuestCopyIn_nid_no_patch(&optionValue, value, sizeof(optionValue))) return RUDP_ERROR_INVALID_ARGUMENT;
    if (option == RUDP_OPTION_12) optionValue = optionValue != 0 ? 1 : 0;
    context->second.options[option] = optionValue;
    return 0;
}

int APS5_VABI sceRudpGetOption(int ctxId, int option, void* value, std::uint64_t len) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId < 0 || value == nullptr) return RUDP_ERROR_INVALID_ARGUMENT;
    const auto context = g_ctx.find(ctxId);
    if (context == g_ctx.end()) return RUDP_ERROR_INVALID_CONTEXT_ID;
    if (option < RUDP_OPTION_MAX_PAYLOAD || option > RUDP_OPTION_20) return RUDP_ERROR_INVALID_OPTION;
    std::uint32_t result = 0;
    if (len != sizeof(result)) return RUDP_ERROR_INVALID_ARGUMENT;
    if (option == RUDP_OPTION_20) result = static_cast<std::uint32_t>(RUDP_ERROR_NOT_ACCEPTABLE);
    else result = context->second.options[option];
    if (!GuestCopyOut_nid_no_patch(value, &result, sizeof(result))) return RUDP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceRudpInitiate(int ctx_id, const void* to, uint32_t tolen, uint16_t vport) {
    (void)to;
    (void)tolen;
    (void)vport;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (!valid_ctx(ctx_id)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    return RUDP_ERROR_CONN_REFUSED;
}

int APS5_VABI sceRudpGetContextStatus(int ctx_id, void* status, std::size_t size) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctx_id < 0 || status == nullptr || size == 0 || size > RUDP_CONTEXT_STATUS_SIZE) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const auto found = g_ctx.find(ctx_id);
    if (found == g_ctx.end()) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    unsigned char report[RUDP_CONTEXT_STATUS_SIZE] = {};
    std::memset(report + RUDP_CONTEXT_STATUS_PARENT, 0xFF, sizeof(std::int32_t));
    if (found->second.listening) {
        std::memcpy(report + RUDP_CONTEXT_STATUS_STATE, &RUDP_CONTEXT_STATE_LISTENING, sizeof(RUDP_CONTEXT_STATE_LISTENING));
    } else if (found->second.activated) {
        std::memcpy(report + RUDP_CONTEXT_STATUS_STATE, &RUDP_CONTEXT_STATE_ACTIVATED, sizeof(RUDP_CONTEXT_STATE_ACTIVATED));
    }
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(status, report, size);
    errno = savedErrno;
    if (!copied) return RUDP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceRudpGetRemoteInfo(int contextId, void* address, std::uint32_t* addressSize, std::uint16_t* virtualPort) {
    (void)address;
    (void)addressSize;
    (void)virtualPort;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (contextId < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (!valid_ctx(contextId)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    return RUDP_ERROR_NOT_ACCEPTABLE;
}

int APS5_VABI sceRudpGetNumberOfPacketsToRead(int ctx_id) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctx_id < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (!valid_ctx(ctx_id)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    return 0;
}

int APS5_VABI sceRudpGetSizeWritable(int ctx_id) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctx_id < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (!valid_ctx(ctx_id)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    return RUDP_ERROR_NOT_ACCEPTABLE;
}

int APS5_VABI sceRudpGetSizeReadable(int ctx_id) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctx_id < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (!valid_ctx(ctx_id)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    return RUDP_ERROR_NOT_ACCEPTABLE;
}

int APS5_VABI sceRudpWrite(int ctx_id, const void* data, uint32_t len, int flags) {
    (void)flags;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctx_id < 0 || data == nullptr || len == 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (!valid_ctx(ctx_id)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    return RUDP_ERROR_NOT_ACCEPTABLE;
}

int APS5_VABI sceRudpRead(int ctx_id, void* data, uint32_t len, int flags, void* status) {
    (void)len;
    (void)flags;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctx_id < 0 || data == nullptr) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    std::uint8_t statusSize = 0;
    if (status != nullptr) {
        if (!GuestCopyIn_nid_no_patch(&statusSize, status, sizeof(statusSize)) || statusSize > 0x0c) {
            return RUDP_ERROR_INVALID_ARGUMENT;
        }
    }
    if (!valid_ctx(ctx_id)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    if (statusSize != 0) {
        std::uint8_t report[0x0c] = {};
        report[0] = statusSize;
        if (!GuestCopyOut_nid_no_patch(status, report, statusSize)) {
            return RUDP_ERROR_INVALID_ARGUMENT;
        }
    }
    return RUDP_ERROR_NOT_ACCEPTABLE;
}

int APS5_VABI sceRudpNetFlush(void) {
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_inited ? 0 : RUDP_ERROR_NOT_INITIALIZED;
}

int APS5_VABI sceRudpProcessEvents(std::uint64_t timeout) {
    std::unique_lock<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (g_internal_io_thread_enabled) {
        return RUDP_ERROR_INTERNAL_IO_THREAD_ENABLED;
    }
    const auto start = std::chrono::steady_clock::now();
    for (const auto& [socketId, vport] : g_held_bindings) {
        release_binding(socketId, vport);
    }
    g_held_bindings.clear();
    std::vector<int> released;
    for (const int socketId : g_released_sockets) {
        if (!g_sockets.contains(socketId)) released.push_back(socketId);
    }
    g_released_sockets.clear();
    const auto handler = g_handler;
    void* const arg = g_handler_arg;
    const std::uint64_t registration = g_handler_registration;
    for (const int socketId : released) {
        if (handler == nullptr || g_handler_registration != registration) break;
        lk.unlock();
        handler(RUDP_EVENT_SOCKET_RELEASED, socketId, nullptr, 0, nullptr, 0, arg);
        lk.lock();
    }
    if (timeout == 0) {
        return 0;
    }
    for (;;) {
        const auto elapsed = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
        const std::uint64_t counted = timeout <= RUDP_PROCESS_EVENTS_MAX_DEADLINE_USEC
            ? elapsed
            : static_cast<std::uint32_t>(elapsed);
        if (counted + RUDP_PROCESS_EVENTS_SLACK_USEC >= timeout) {
            return 0;
        }
        const std::uint64_t remaining = timeout - counted - RUDP_PROCESS_EVENTS_SLACK_USEC;
        const std::uint64_t sleepUsec = std::min(remaining, RUDP_PROCESS_EVENTS_SLEEP_USEC);
        lk.unlock();
        TimedWait::SleepNanos(sleepUsec * 1000u);
        lk.lock();
    }
}

int APS5_VABI sceRudpNetReceived(int socketId, const void* data, std::size_t dataSize, const void* sourceAddress, std::uint32_t sourceAddressSize) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) return RUDP_ERROR_NOT_INITIALIZED;
    if (socketId < 0) return RUDP_ERROR_INVALID_SOCKET;
    if (!data) return RUDP_ERROR_INVALID_ARGUMENT;
    if (dataSize == 0) return 0;
    if (!sourceAddress) return RUDP_ERROR_INVALID_ARGUMENT;

    std::uint8_t address[0x22];
    const auto family = reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(sourceAddress) + 1);
    const auto length = std::min<std::size_t>(sourceAddressSize, sizeof(address));
    const bool readable = GuestCopyIn_nid_no_patch(&address[1], family, 1) &&
                          GuestCopyIn_nid_no_patch(address, sourceAddress, length);
    if (!readable) return RUDP_ERROR_INVALID_ARGUMENT;
    if (!g_sockets.contains(socketId)) return RUDP_ERROR_INVALID_SOCKET;
    return 0;
}

int APS5_VABI sceRudpGetMaxSegmentSize(uint16_t* size) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (size == nullptr) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const uint16_t maxSegmentSize = RUDP_MAX_SEGMENT_SIZE;
    if (!GuestCopyOut_nid_no_patch(size, &maxSegmentSize, sizeof(maxSegmentSize))) return RUDP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceRudpPollCreate(std::size_t size) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (size == 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (g_next_poll == std::numeric_limits<int>::max()) {
        throw std::runtime_error("sceRudpPollCreate: poll ids exhausted");
    }
    const int id = g_next_poll++;
    g_polls[id] = RudpPoll{size, {}};
    return id;
}

int APS5_VABI sceRudpPollControl(int pollId, int op, int ctxId, uint16_t events) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (pollId < 0 || ctxId < 0 || (op != RUDP_POLL_OP_ADD && op != RUDP_POLL_OP_MODIFY && op != RUDP_POLL_OP_REMOVE)) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const auto poll = g_polls.find(pollId);
    if (poll == g_polls.end()) {
        return RUDP_ERROR_INVALID_POLL_ID;
    }
    if (!valid_ctx(ctxId)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    auto& entries = poll->second.entries;
    const auto entry = entries.find(ctxId);
    if (op == RUDP_POLL_OP_ADD) {
        if (entries.size() >= poll->second.capacity) {
            return RUDP_ERROR_TOO_MANY_CONTEXTS;
        }
        if (entry != entries.end()) {
            return RUDP_ERROR_INVALID_CONTEXT_ID;
        }
        entries.emplace(ctxId, events);
        return 0;
    }
    if (entry == entries.end()) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    if (op == RUDP_POLL_OP_MODIFY) {
        entry->second = events;
    } else {
        entries.erase(entry);
    }
    return 0;
}

int APS5_VABI sceRudpPollWait(int pollId, RudpPollEvent* events, std::size_t eventLen, uint64_t timeout) {
    std::unique_lock<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (pollId < 0 || events == nullptr || eventLen == 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const auto poll = g_polls.find(pollId);
    if (poll == g_polls.end()) {
        return RUDP_ERROR_INVALID_POLL_ID;
    }
    if (poll->second.cancelPending) {
        poll->second.cancelPending = false;
        return RUDP_ERROR_CANCELLED;
    }
    const uint64_t cancels = poll->second.cancels;
    ++poll->second.waiters;
    const RudpPollWaitRegistration registration{pollId, cancels, lk};
    RudpPollWaitExit exitContext{pollId, cancels, &lk};
    TimedWait::ThreadExitCleanup exitCleanup;
    exitCleanup.Register(RetirePollWaitOnThreadExit, &exitContext);
    const auto woken = [pollId, cancels] {
        if (!g_inited) {
            return true;
        }
        const auto current = g_polls.find(pollId);
        return current == g_polls.end() || current->second.cancels != cancels;
    };
    bool signalled = true;
    if (timeout > RUDP_POLL_WAIT_MAX_USEC) {
        g_polls_changed.Wait(lk, woken);
    } else {
        signalled = g_polls_changed.WaitUntil(lk, TimedWait::DeadlineNanos(timeout), woken);
    }
    exitCleanup.Unregister();
    if (!g_inited || g_polls.find(pollId) == g_polls.end()) {
        return RUDP_ERROR_CANCELLED;
    }
    return signalled ? RUDP_ERROR_CANCELLED : 0;
}

int APS5_VABI sceRudpPollDestroy(int pollId) {
    std::unique_lock<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (pollId < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const auto poll = g_polls.find(pollId);
    if (poll == g_polls.end()) {
        return RUDP_ERROR_INVALID_POLL_ID;
    }
    if (const int inside = waiters_inside(poll->second)) g_polls_leaving[pollId] = inside;
    g_polls.erase(poll);
    g_polls_changed.NotifyAll();
    g_polls_changed.Wait(lk, [pollId] { return g_polls_leaving.count(pollId) == 0; });
    return 0;
}

int APS5_VABI sceRudpAccept(int ctxId, GuestRudpEventHandler handler, void* handlerArg, int* newCtxId, void* address, std::uint32_t* addressLength, std::uint16_t* vport) {
    (void)handler;
    (void)handlerArg;
    (void)address;
    (void)addressLength;
    (void)vport;
    std::unique_lock<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId < 0 || newCtxId == nullptr) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const auto found = g_ctx.find(ctxId);
    if (found == g_ctx.end()) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    if (!found->second.listening) {
        return RUDP_ERROR_NOT_ACCEPTABLE;
    }
    if (found->second.options[RUDP_OPTION_NONBLOCK] != 0) {
        return RUDP_ERROR_WOULDBLOCK;
    }
    ++g_accept_waiters;
    const RudpAcceptWaitRegistration registration{lk};
    RudpAcceptWaitExit exitContext{&lk};
    TimedWait::ThreadExitCleanup exitCleanup;
    exitCleanup.Register(RetireAcceptWaitOnThreadExit, &exitContext);
    g_accept_changed.Wait(lk, [ctxId] { return !g_inited || !valid_ctx(ctxId); });
    exitCleanup.Unregister();
    return RUDP_ERROR_CANCELLED;
}

int APS5_VABI sceRudpFlush(int ctxId) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (!valid_ctx(ctxId)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    return RUDP_ERROR_NOT_ACCEPTABLE;
}

int APS5_VABI sceRudpGetLocalInfo(int ctxId, int* socketId, void* addr, std::uint32_t* addrLen, std::uint16_t* vport, std::uint8_t* muxMode) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const auto found = g_ctx.find(ctxId);
    if (found == g_ctx.end()) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    const auto& context = found->second;
    if (!context.bound) {
        return RUDP_ERROR_NOT_BOUND;
    }
    if (socketId && !GuestCopyOut_nid_no_patch(socketId, &context.socketId, sizeof(context.socketId))) return RUDP_ERROR_INVALID_ARGUMENT;
    if (vport && !GuestCopyOut_nid_no_patch(vport, &context.vport, sizeof(context.vport))) return RUDP_ERROR_INVALID_ARGUMENT;
    if (muxMode && !GuestCopyOut_nid_no_patch(muxMode, &context.muxMode, sizeof(context.muxMode))) return RUDP_ERROR_INVALID_ARGUMENT;
    if (!addr || !addrLen) return 0;
    std::uint32_t requested = 0;
    if (!GuestCopyIn_nid_no_patch(&requested, addrLen, sizeof(requested))) return RUDP_ERROR_INVALID_ARGUMENT;
    if (requested == 0) return 0;
    std::uint8_t socketAddress[0x1c]{};
    std::uint32_t socketAddressSize = RUDP_GETSOCKNAME_LENGTH;
    static_cast<void>(sceNetGetsockname(context.socketId, socketAddress, &socketAddressSize));
    const std::uint32_t copied = requested > sizeof(socketAddress) ? static_cast<std::uint32_t>(sizeof(socketAddress)) : requested;
    if (!GuestCopyOut_nid_no_patch(addr, socketAddress, copied)) return RUDP_ERROR_INVALID_ARGUMENT;
    if (!GuestCopyOut_nid_no_patch(addrLen, &copied, sizeof(copied))) return RUDP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceRudpListen(int ctxId, int backlog) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId < 0 || backlog <= 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (g_handler == nullptr) {
        return RUDP_ERROR_NO_EVENT_HANDLER;
    }
    const auto found = g_ctx.find(ctxId);
    if (found == g_ctx.end()) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    auto& context = found->second;
    if (!context.bound || context.muxMode != RUDP_MUXMODE_SERVER) {
        return RUDP_ERROR_NOT_ACCEPTABLE;
    }
    if (context.activated) return RUDP_ERROR_NOT_ACCEPTABLE;
    if (context.listening) {
        return RUDP_ERROR_IN_PROGRESS;
    }
    context.listening = true;
    context.backlog = backlog < RUDP_MAX_BACKLOG ? backlog : RUDP_MAX_BACKLOG;
    return 0;
}

int APS5_VABI sceRudpPollCancel(int pollId) {
    std::unique_lock<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (pollId < 0) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    const auto poll = g_polls.find(pollId);
    if (poll == g_polls.end()) {
        return RUDP_ERROR_INVALID_POLL_ID;
    }
    if (poll->second.waiters == 0 && poll->second.draining == 0) {
        poll->second.cancelPending = true;
        return 0;
    }
    if (poll->second.waiters > 0) {
        ++poll->second.cancels;
        poll->second.draining += poll->second.waiters;
        poll->second.waiters = 0;
        g_polls_changed.NotifyAll();
    }
    g_polls_changed.Wait(lk, [pollId] {
        if (!g_inited) {
            return true;
        }
        const auto current = g_polls.find(pollId);
        return current == g_polls.end() || current->second.draining == 0;
    });
    return 0;
}

int APS5_VABI sceRudpSetMaxSegmentSize(uint16_t mss) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (!g_ctx.empty()) {
        return RUDP_ERROR_NOT_ACCEPTABLE;
    }
    g_max_segment_size = mss;
    return 0;
}

int APS5_VABI sceRudpGetContextBufferStatus(int ctxId, void* status, std::size_t size) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_inited) {
        return RUDP_ERROR_NOT_INITIALIZED;
    }
    if (ctxId < 0 || status == nullptr || size == 0 || size > RUDP_CONTEXT_BUFFER_STATUS_SIZE) {
        return RUDP_ERROR_INVALID_ARGUMENT;
    }
    if (!valid_ctx(ctxId)) {
        return RUDP_ERROR_INVALID_CONTEXT_ID;
    }
    const unsigned char zeros[RUDP_CONTEXT_BUFFER_STATUS_SIZE] = {};
    if (!GuestCopyOut_nid_no_patch(status, zeros, size)) return RUDP_ERROR_INVALID_ARGUMENT;
    return 0;
}

}
