#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceHttpCache/include/InventoryExports.hpp"
#include "prx/libSceHttpCache/libSceHttpCache.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libSceRtc/libSceRtc.hpp"
#include "prx/libSceUserService/libSceUserService.hpp"
#include "prx/libc/include/General.hpp"

static_assert(sizeof(HttpCacheHeader) == 16);
static_assert(sizeof(HttpCacheRequest) == 32);
static_assert(offsetof(HttpCacheRequest, url) == 8);
static_assert(offsetof(HttpCacheRequest, headerCount) == 16);
static_assert(offsetof(HttpCacheRequest, headers) == 24);
static_assert(sizeof(HttpCacheResponseHeader) == 24);
static_assert(offsetof(HttpCacheResponseHeader, headerCount) == 8);
static_assert(offsetof(HttpCacheResponseHeader, headers) == 16);
static_assert(sizeof(HttpCacheResponse) == 32);
static_assert(offsetof(HttpCacheResponse, headerCount) == 8);
static_assert(offsetof(HttpCacheResponse, headers) == 16);
static_assert(offsetof(HttpCacheResponse, contentLength) == 24);
static_assert(sizeof(HttpCacheQuotaEntry) == 16);
static_assert(sizeof(HttpCacheQuota) == 16);

namespace {

constexpr int ErrorUnknown = static_cast<int>(0x817a0000);
constexpr int ErrorNoMemory = static_cast<int>(0x817a0001);
constexpr int ErrorTooManyCaches = static_cast<int>(0x817a0002);
constexpr int ErrorNotFound = static_cast<int>(0x817a0011);
constexpr int ErrorInvalidValue = static_cast<int>(0x817a0012);
constexpr int ErrorInvalidUser = static_cast<int>(0x817a0013);
constexpr int ErrorCacheInfoDisabled = static_cast<int>(0x817a0014);
constexpr int UserServiceAlreadyInitialized = static_cast<int>(0x80960003);
constexpr int UserServiceNoMemory = static_cast<int>(0x80960004);
constexpr int UserServiceInvalidArgument = static_cast<int>(0x80960005);
constexpr std::size_t MaxCaches = 127;
constexpr std::uint32_t RequestCounterLimit = 0x1000000;
constexpr std::int32_t SharedUser = 0xfe;
constexpr std::uint64_t HeuristicWarningSeconds = 86400;

constexpr int ResultMiss = 0;
constexpr int ResultHit = 1;
constexpr int ResultRevalidate = 2;

enum class State {
    Idle,
    Miss,
    Hit,
    Revalidate,
    RevalidateWithStale,
    Replacing,
    Validated,
    Dropped,
};

constexpr std::string_view StaleWarning = "110 - \"Response is Stale\"";
constexpr std::string_view HeuristicWarning = "113 - \"Heuristic expiration\"";

constexpr std::array<std::string_view, 13> UnmergedHeaders{
    "allow", "connection", "etag", "keep-alive", "last-modified", "proxy-authenticate", "proxy-connection",
    "trailer", "transfer-encoding", "upgrade", "www-authenticate", "x-frame-options", "x-xss-protection"};
constexpr std::array<std::string_view, 3> UnmergedHeaderNames{"content-", "x-content-", "x-webkit-"};
constexpr std::array<std::string_view, 5> ConditionalHeaders{
    "If-Match", "If-Modified-Since", "If-None-Match", "If-Range", "If-Unmodified-Since"};

struct Header {
    std::string name;
    std::string value;
};

using Headers = std::vector<Header>;

struct CacheControl {
    bool present = false;
    bool maxAge = false;
    std::uint64_t maxAgeTicks = 0;
    bool sMaxage = false;
    std::uint64_t sMaxageTicks = 0;
    bool maxStale = false;
    bool maxStaleLimited = false;
    std::uint64_t maxStaleTicks = 0;
    bool staleWhileRevalidate = false;
    std::uint64_t staleWhileRevalidateTicks = 0;
    bool staleIfError = false;
    std::uint64_t staleIfErrorTicks = 0;
    bool noCache = false;
    bool noStore = false;
    bool mustRevalidate = false;
    bool proxyRevalidate = false;
    bool isPrivate = false;
    bool isPublic = false;
};

struct StoreKey {
    std::int32_t user = 0;
    std::string url;
    std::string userAgent;

    bool operator==(const StoreKey&) const = default;
};

struct StoreKeyView {
    std::int32_t user = 0;
    std::string_view url;
    std::string_view userAgent;
};

struct StoreKeyHash {
    using is_transparent = void;

    std::size_t operator()(const StoreKeyView& key) const noexcept {
        std::size_t h = std::hash<std::int32_t>{}(key.user);
        h ^= std::hash<std::string_view>{}(key.url) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        h ^= std::hash<std::string_view>{}(key.userAgent) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }

    std::size_t operator()(const StoreKey& key) const noexcept {
        return (*this)(StoreKeyView{key.user, key.url, key.userAgent});
    }
};

struct StoreKeyEqual {
    using is_transparent = void;

    static StoreKeyView AsView(const StoreKey& key) noexcept {
        return StoreKeyView{key.user, key.url, key.userAgent};
    }

    static StoreKeyView AsView(const StoreKeyView& key) noexcept {
        return key;
    }

    template <typename TLeft, typename TRight>
    bool operator()(const TLeft& left, const TRight& right) const noexcept {
        const auto a = AsView(left);
        const auto b = AsView(right);
        return a.user == b.user && a.url == b.url && a.userAgent == b.userAgent;
    }
};

struct Entry {
    std::uint32_t status = 0;
    Headers headers;
    std::uint64_t responseTime = 0;
    std::uint64_t lifetime = 0;
    Headers vary;
    std::string body;
    bool isPublic = false;
    bool pending = false;
    std::size_t readOffset = 0;
    StoreKey key;
    std::string tag;
};

struct RequestData {
    std::uint32_t method = 0;
    std::string url;
    Headers headers;
};

struct ResponseData {
    std::uint32_t status = 0;
    Headers headers;
    std::uint64_t time = 0;
};

struct Request {
    std::int32_t storeUser = -1;
    bool hasStore = false;
    State state = State::Idle;
    int lastResult = ResultMiss;
    std::optional<RequestData> current;
    std::optional<RequestData> next;
    std::shared_ptr<Entry> entry;
    std::deque<std::string> strings;
    std::deque<std::vector<HttpCacheHeader>> headerArrays;
    std::string tag;
};

struct Cache {
    std::uint32_t nextRequest = 1;
    std::unordered_map<std::int32_t, Request> requests;
};

std::mutex Mutex;
std::unordered_map<std::int32_t, Cache> Caches;
std::unordered_map<StoreKey, Entry, StoreKeyHash, StoreKeyEqual> Store;
std::int32_t LastCacheId = 0;
bool UserServiceStarted = false;
std::uint8_t CacheSharing = 1;
bool CacheInfoActive = false;

bool CopySystemPath(const char* path, std::string& destination) {
    return CopyGuestString_nid_no_patch(path, 0x401, destination) == 0 && destination.size() <= 0x400;
}

Cache* FindCache(std::int32_t cacheId) {
    const auto found = Caches.find(cacheId);
    return found == Caches.end() ? nullptr : &found->second;
}

Cache* RequestCache(std::int32_t requestId) {
    return FindCache(static_cast<std::int32_t>(static_cast<std::uint32_t>(requestId) >> 24));
}

Request* FindRequest(std::int32_t requestId) {
    Cache* cache = RequestCache(requestId);
    if (cache == nullptr) return nullptr;
    const auto found = cache->requests.find(requestId);
    return found == cache->requests.end() ? nullptr : &found->second;
}

bool RegisteredUser(std::int32_t userId) {
    if (userId == SharedUser) return true;
    std::int32_t list[20];
    for (auto& entry : list) entry = -1;
    if (sceUserServiceGetRegisteredUserIdList(reinterpret_cast<UserServiceRegisteredUserIdList*>(list)) < 0) return false;
    for (const auto entry : list) {
        if (entry != -1 && entry == userId) return true;
    }
    return false;
}

bool SystemUser(std::int32_t userId) {
    return ((static_cast<std::uint32_t>(userId) + 1) & ~0x100u) == 0;
}

constexpr std::size_t TagCapacity = 32;

int CopyTag(const char* tag, std::string& destination) {
    if (tag == nullptr) return ErrorInvalidValue;
    if (CopyGuestString_nid_no_patch(tag, TagCapacity, destination) != 0 || destination.empty()) return ErrorInvalidValue;
    return 0;
}

int CreateRequest(std::int32_t cacheId, std::int32_t userId, std::string tag) {
    std::lock_guard lock(Mutex);
    Cache* cache = FindCache(cacheId);
    if (cache == nullptr) return ErrorNotFound;
    if (!SystemUser(userId) && !RegisteredUser(userId)) return ErrorInvalidUser;
    const std::uint32_t sequence = cache->nextRequest;
    cache->nextRequest = sequence + 1 < RequestCounterLimit ? sequence + 1 : 1;
    const auto requestId = static_cast<std::int32_t>(static_cast<std::uint32_t>(cacheId) << 24 | sequence);
    Request request;
    request.storeUser = userId;
    request.hasStore = !SystemUser(userId);
    request.tag = std::move(tag);
    cache->requests[requestId] = std::move(request);
    return requestId;
}

std::uint64_t Now() {
    RtcTick tick{};
    sceRtcGetCurrentTick(&tick);
    return tick.tick;
}

std::uint64_t Resolution() {
    return static_cast<std::uint32_t>(sceRtcGetTickResolution());
}

inline char AsciiLower(char value) {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

bool EqualsIgnoreCase(std::string_view first, std::string_view second) {
    if (first.size() != second.size()) return false;
    for (std::size_t i = 0; i < first.size(); ++i) {
        if (AsciiLower(first[i]) != AsciiLower(second[i])) return false;
    }
    return true;
}

bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && EqualsIgnoreCase(text.substr(0, prefix.size()), prefix);
}

Headers::const_iterator Find(const Headers& headers, std::string_view name) {
    for (auto it = headers.begin(); it != headers.end(); ++it) {
        if (EqualsIgnoreCase(it->name, name)) return it;
    }
    return headers.end();
}

bool Has(const Headers& headers, std::string_view name) {
    return Find(headers, name) != headers.end();
}

std::string_view FirstValueView(const Headers& headers, std::string_view name) {
    const auto found = Find(headers, name);
    return found == headers.end() ? std::string_view{} : std::string_view{found->value};
}

std::string FirstValue(const Headers& headers, std::string_view name) {
    return std::string(FirstValueView(headers, name));
}

std::string JoinedValues(const Headers& headers, std::string_view name) {
    std::string result;
    bool first = true;
    for (const auto& header : headers) {
        if (!EqualsIgnoreCase(header.name, name)) continue;
        if (!first) result += ',';
        result += header.value;
        first = false;
    }
    return result;
}

void Append(Headers& headers, std::string_view name, std::string_view value) {
    headers.push_back(Header{std::string(name), std::string(value)});
}

bool SetExisting(Headers& headers, std::string_view name, std::string_view value) {
    for (auto& header : headers) {
        if (EqualsIgnoreCase(header.name, name)) {
            header.value.assign(value);
            return true;
        }
    }
    return false;
}

void SetOrAppend(Headers& headers, std::string_view name, std::string_view value) {
    if (!SetExisting(headers, name, value)) Append(headers, name, value);
}

void SetAgeHeader(Headers& headers, std::uint64_t seconds) {
    std::array<char, 32> buf;
    const auto [ptr, ec] = std::to_chars(buf.data(), buf.data() + buf.size(), seconds);
    static_cast<void>(ec);
    SetOrAppend(headers, "Age", std::string_view(buf.data(), static_cast<std::size_t>(ptr - buf.data())));
}

void AppendUnlessSame(Headers& headers, std::string_view name, std::string_view value) {
    const auto found = Find(headers, name);
    if (found != headers.end() && EqualsIgnoreCase(found->value, value)) return;
    Append(headers, name, value);
}

void RemoveFirst(Headers& headers, std::string_view name) {
    for (auto it = headers.begin(); it != headers.end(); ++it) {
        if (EqualsIgnoreCase(it->name, name)) {
            headers.erase(it);
            return;
        }
    }
}

std::string_view TrimView(std::string_view text) {
    constexpr std::string_view spaces = " \t\v\r\n";
    const auto first = text.find_first_not_of(spaces);
    if (first == std::string_view::npos) return {};
    const auto last = text.find_last_not_of(spaces);
    return text.substr(first, last - first + 1);
}

template <std::size_t StackCap, typename Callback>
auto WithCString(std::string_view text, Callback&& fn) {
    std::array<char, StackCap> stackBuf;
    std::string heapBuf;
    const char* ptr = nullptr;
    if (text.size() < stackBuf.size()) {
        std::memcpy(stackBuf.data(), text.data(), text.size());
        stackBuf[text.size()] = '\0';
        ptr = stackBuf.data();
    } else {
        heapBuf.assign(text);
        ptr = heapBuf.c_str();
    }
    return fn(ptr);
}

std::uint64_t ParseUnsignedView(std::string_view text) {
    return WithCString<64>(text, [](const char* ptr) {
        errno = 0;
        char* end = nullptr;
        const unsigned long long value = std::strtoull(ptr, &end, 10);
        if (end == ptr || errno == ERANGE) NotImplemented_nid_no_patch("sceHttpCache header number that the firmware's stoul rejects");
        return value;
    });
}

std::int64_t ParseSignedView(std::string_view text) {
    return WithCString<64>(text, [](const char* ptr) {
        errno = 0;
        char* end = nullptr;
        const long long value = std::strtoll(ptr, &end, 10);
        if (end == ptr || errno == ERANGE) NotImplemented_nid_no_patch("sceHttpCache header number that the firmware's stol rejects");
        return value;
    });
}

bool ParseDate(std::string_view text, std::uint64_t& tick) {
    if (text.empty()) return false;
    return WithCString<128>(text, [&](const char* ptr) {
        RtcTick parsed{};
        if (sceRtcParseDateTime(&parsed, ptr) != 0) return false;
        tick = parsed.tick;
        return true;
    });
}

CacheControl ParseCacheControl(const Headers& headers) {
    CacheControl control;
    const std::string_view raw = FirstValueView(headers, "Cache-Control");
    if (raw.empty()) return control;
    control.present = true;
    const std::uint64_t resolution = Resolution();
    std::array<char, 256> quoteStack;
    std::string quoteHeap;
    std::size_t start = 0;
    while (start < raw.size()) {
        std::size_t end = raw.find(',', start);
        if (end == std::string_view::npos) end = raw.size();
        std::string_view token = raw.substr(start, end - start);
        start = end == raw.size() ? end : end + 1;
        std::string_view unquotedView = token;
        if (token.find('"') != std::string_view::npos) {
            if (token.size() <= quoteStack.size()) {
                std::size_t len = 0;
                for (const char ch : token) {
                    if (ch != '"') quoteStack[len++] = ch;
                }
                unquotedView = std::string_view(quoteStack.data(), len);
            } else {
                quoteHeap.clear();
                for (const char ch : token) {
                    if (ch != '"') quoteHeap += ch;
                }
                unquotedView = quoteHeap;
            }
        }
        const std::string_view trimmed = TrimView(unquotedView);
        std::string_view name;
        std::string_view value;
        if (!trimmed.empty()) {
            const std::size_t eq = trimmed.find('=');
            if (eq == std::string_view::npos) {
                name = trimmed;
            } else if (eq + 1 == trimmed.size()) {
                name = trimmed.substr(0, eq);
            } else {
                const auto second = trimmed.find('=', eq + 1);
                if (second == std::string_view::npos || second + 1 == trimmed.size()) {
                    name = trimmed.substr(0, eq);
                    value = trimmed.substr(eq + 1, second - eq - 1);
                }
            }
        }
        if (!value.empty()) {
            if (EqualsIgnoreCase(name, "max-age")) {
                if (!control.maxAge) {
                    control.maxAgeTicks = ParseUnsignedView(value) * resolution;
                    control.maxAge = true;
                }
            } else if (EqualsIgnoreCase(name, "s-maxage")) {
                if (!control.sMaxage) {
                    control.sMaxageTicks = ParseUnsignedView(value) * resolution;
                    control.sMaxage = true;
                }
            } else if (EqualsIgnoreCase(name, "max-stale")) {
                if (!control.maxStale) {
                    control.maxStale = true;
                    const std::int64_t seconds = ParseSignedView(value);
                    if (seconds < 0) {
                        control.maxStale = false;
                    } else {
                        control.maxStaleTicks = static_cast<std::uint64_t>(seconds) * resolution;
                        control.maxStaleLimited = true;
                    }
                }
            } else if (EqualsIgnoreCase(name, "stale-while-revalidate")) {
                if (!control.staleWhileRevalidate) {
                    control.staleWhileRevalidateTicks = ParseUnsignedView(value) * resolution;
                    control.staleWhileRevalidate = true;
                }
            } else if (EqualsIgnoreCase(name, "stale-if-error")) {
                if (!control.staleIfError) {
                    control.staleIfErrorTicks = ParseUnsignedView(value) * resolution;
                    control.staleIfError = true;
                }
            }
        } else if (EqualsIgnoreCase(name, "no-cache")) {
            control.noCache = true;
        } else if (EqualsIgnoreCase(name, "no-store")) {
            control.noStore = true;
        } else if (EqualsIgnoreCase(name, "must-revalidate")) {
            control.mustRevalidate = true;
        } else if (EqualsIgnoreCase(name, "proxy-revalidate")) {
            control.proxyRevalidate = true;
        } else if (EqualsIgnoreCase(name, "private")) {
            control.isPrivate = true;
        } else if (EqualsIgnoreCase(name, "public")) {
            control.isPublic = true;
        } else if (EqualsIgnoreCase(name, "max-stale")) {
            control.maxStale = true;
        }
    }
    return control;
}

bool StorableHeaders(const Headers& headers) {
    const CacheControl control = ParseCacheControl(headers);
    if (control.present && control.noStore) return false;
    if (Has(headers, "Expires") || Has(headers, "Last-Modified")) return true;
    return control.present && (control.maxAge || control.sMaxage);
}

bool StorableStatus(std::uint32_t status) {
    return status == 200 || status == 301 || status == 308;
}

bool ServerError(std::uint32_t status) {
    return status == 500 || status == 502 || status == 503 || status == 504;
}

std::uint64_t Lifetime(const ResponseData& response) {
    const CacheControl control = ParseCacheControl(response.headers);
    if (control.present && control.maxAge) return control.maxAgeTicks;
    if (control.present && control.sMaxage) return control.sMaxageTicks;
    std::uint64_t date = response.time;
    ParseDate(FirstValueView(response.headers, "Date"), date);
    std::uint64_t expires = 0;
    if (ParseDate(FirstValueView(response.headers, "Expires"), expires)) return expires - date;
    std::uint64_t lastModified = 0;
    if (ParseDate(FirstValueView(response.headers, "Last-Modified"), lastModified)) return (date - lastModified) / 10;
    return 0;
}

bool Heuristic(const Headers& headers, const CacheControl& control) {
    if (control.present && (control.sMaxage || control.maxAge)) return false;
    return !Has(headers, "Expires");
}

std::uint64_t CurrentAge(const Entry& entry) {
    const std::uint64_t now = Now();
    std::uint64_t date = 0;
    std::uint64_t apparentAge = 0;
    if (ParseDate(FirstValueView(entry.headers, "Date"), date)) apparentAge = entry.responseTime > date ? entry.responseTime - date : 0;
    const std::string_view ageText = FirstValueView(entry.headers, "Age");
    const std::uint64_t ageValue = ageText.empty() ? 0 : ParseUnsignedView(ageText) * Resolution();
    const std::uint64_t correctedAge = apparentAge > ageValue ? apparentAge : ageValue;
    const std::uint64_t residentTime = now > entry.responseTime ? now - entry.responseTime : 0;
    return correctedAge + residentTime;
}

bool VaryMatches(const Headers& vary, const Headers& requestHeaders) {
    for (const auto& header : vary) {
        if (FirstValueView(requestHeaders, header.name) != header.value) return false;
    }
    return true;
}

Headers SelectVary(const Headers& requestHeaders, const Headers& responseHeaders) {
    Headers vary;
    const std::string names = JoinedValues(responseHeaders, "Vary");
    if (names.empty()) return vary;
    std::size_t start = 0;
    const std::string_view namesView(names);
    while (start < namesView.size()) {
        std::size_t end = namesView.find(',', start);
        if (end == std::string_view::npos) end = namesView.size();
        const std::string_view trimmed = TrimView(namesView.substr(start, end - start));
        Append(vary, trimmed, FirstValueView(requestHeaders, trimmed));
        start = end == namesView.size() ? end : end + 1;
    }
    return vary;
}

bool AddValidators(const Headers& entryHeaders, Headers& headers) {
    const std::string_view lastModified = FirstValueView(entryHeaders, "Last-Modified");
    const std::string_view etag = FirstValueView(entryHeaders, "ETag");
    if (!lastModified.empty()) Append(headers, "If-Modified-Since", lastModified);
    if (!etag.empty()) Append(headers, "If-None-Match", etag);
    return !lastModified.empty() || !etag.empty();
}

bool StaleUsable(const Entry* entry) {
    if (entry == nullptr) return false;
    const CacheControl control = ParseCacheControl(entry->headers);
    if (!Has(entry->headers, "Age") || !control.staleWhileRevalidate) return false;
    for (const auto& header : entry->headers) {
        if (EqualsIgnoreCase(header.name, "Warning") && EqualsIgnoreCase(header.value, StaleWarning)) return true;
    }
    return false;
}

struct Decision {
    int result = ResultMiss;
    bool remove = false;
    Headers next;
};

Decision Validate(const Headers& requestHeaders, Entry& entry) {
    Decision decision;
    if (!entry.vary.empty() && !VaryMatches(entry.vary, requestHeaders)) return decision;
    for (const auto name : ConditionalHeaders) {
        if (Has(requestHeaders, name)) return decision;
    }
    const auto revalidate = [&] {
        decision.next = requestHeaders;
        if (AddValidators(entry.headers, decision.next)) {
            decision.result = ResultRevalidate;
        } else {
            decision.remove = true;
        }
        return decision;
    };
    const CacheControl requestControl = ParseCacheControl(requestHeaders);
    if (requestControl.present && requestControl.noCache) return revalidate();
    if (EqualsIgnoreCase(FirstValueView(requestHeaders, "Pragma"), "no-cache")) return revalidate();
    const CacheControl responseControl = ParseCacheControl(entry.headers);
    if (responseControl.present && (responseControl.noCache || responseControl.mustRevalidate || responseControl.proxyRevalidate)) return revalidate();
    const std::uint64_t lifetime = entry.lifetime;
    const std::uint64_t age = CurrentAge(entry);
    if (Heuristic(entry.headers, responseControl) && age >= HeuristicWarningSeconds * Resolution()) Append(entry.headers, "Warning", HeuristicWarning);
    if (age < lifetime) {
        decision.result = ResultHit;
        return decision;
    }
    if (requestControl.maxStale && (!requestControl.maxStaleLimited || age - lifetime < requestControl.maxStaleTicks)) {
        Append(entry.headers, "Warning", StaleWarning);
        decision.result = ResultHit;
        return decision;
    }
    revalidate();
    if (decision.result == ResultRevalidate && responseControl.staleWhileRevalidate && responseControl.staleWhileRevalidateTicks + lifetime > age) {
        AppendUnlessSame(entry.headers, "Warning", StaleWarning);
        SetAgeHeader(entry.headers, age / Resolution());
    }
    return decision;
}

int ConvertHeaders(std::size_t count, const HttpCacheHeader* source, Headers& headers) {
    if (source == nullptr) return count != 0 ? ErrorInvalidValue : 0;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(HttpCacheHeader)) return ErrorInvalidValue;
    const int savedErrno = errno;
    headers.reserve(headers.size() + std::min<std::size_t>(count, 256));
    for (std::size_t i = 0; i < count; ++i) {
        HttpCacheHeader localHeader{};
        if (!GuestCopyIn_nid_no_patch(&localHeader, source + i, sizeof(localHeader)) ||
            localHeader.name == nullptr || localHeader.value == nullptr) {
            errno = savedErrno;
            return ErrorInvalidValue;
        }
        std::string name;
        std::string value;
        if (CopyGuestString_nid_no_patch(localHeader.name, 65536, name) != 0 ||
            CopyGuestString_nid_no_patch(localHeader.value, 65536, value) != 0) {
            errno = savedErrno;
            return ErrorInvalidValue;
        }
        Append(headers, name, value);
    }
    errno = savedErrno;
    return 0;
}

StoreKeyView KeyViewFor(const Request& request) {
    return StoreKeyView{request.storeUser, request.current->url, FirstValueView(request.current->headers, "User-Agent")};
}

StoreKey KeyFor(const Request& request) {
    const auto view = KeyViewFor(request);
    return StoreKey{view.user, std::string(view.url), std::string(view.userAgent)};
}

void RejectSharedEntry(std::int32_t storeUser, const StoreKeyView& key) {
    if (storeUser == SharedUser) return;
    if (Store.count(StoreKeyView{SharedUser, key.url, key.userAgent}) != 0) {
        NotImplemented_nid_no_patch("sceHttpCache lookup by a user of an entry kept for all users");
    }
}

void ApplySharing(Request& request, Entry& entry) {
    entry.isPublic = CacheSharing != 0 && ParseCacheControl(entry.headers).isPublic;
    if (!entry.isPublic) return;
    if (request.storeUser != SharedUser) NotImplemented_nid_no_patch("sceHttpCache storing a public response for all users");
}

void RemoveStored(const Request& request) {
    if (request.hasStore && request.current) {
        const auto view = KeyViewFor(request);
        const auto it = Store.find(view);
        if (it != Store.end()) Store.erase(it);
    }
}

void DropEntry(Request& request) {
    RemoveStored(request);
    request.state = State::Dropped;
    request.lastResult = ResultMiss;
    request.next.reset();
    request.entry.reset();
}

std::shared_ptr<Entry> LookupStored(const Request& request) {
    const auto view = KeyViewFor(request);
    RejectSharedEntry(request.storeUser, view);
    const auto found = Store.find(view);
    if (found == Store.end()) return nullptr;
    auto entry = std::make_shared<Entry>(found->second);
    entry->pending = false;
    entry->readOffset = 0;
    entry->key = found->first;
    return entry;
}

void FillEntry(Request& request, Entry& entry, const ResponseData& response) {
    entry.status = response.status;
    entry.headers = response.headers;
    entry.responseTime = response.time;
    entry.lifetime = Lifetime(response);
    entry.vary = SelectVary(request.current->headers, response.headers);
    entry.tag = request.tag;
    ApplySharing(request, entry);
}

const HttpCacheHeader* ExportHeaders(Request& request, const Headers& headers) {
    if (headers.empty()) NotImplemented_nid_no_patch("sceHttpCache returning an empty header list");
    auto& array = request.headerArrays.emplace_back();
    array.reserve(headers.size());
    for (const auto& header : headers) {
        const char* name = request.strings.emplace_back(header.name).c_str();
        const char* value = request.strings.emplace_back(header.value).c_str();
        array.push_back(HttpCacheHeader{name, value});
    }
    return array.data();
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

bool FillResponse(Request& request, const Entry& entry, HttpCacheResponse* response) {
    HttpCacheResponse localResponse{};
    localResponse.statusCode = entry.status;
    localResponse.headerCount = entry.headers.size();
    localResponse.headers = ExportHeaders(request, entry.headers);
    localResponse.contentLength = entry.pending ? 0 : entry.body.size();
    return GuestCopyOut_nid_no_patch(response, &localResponse, sizeof(localResponse));
}

bool PoolHeadersSize(const Headers& headers, std::size_t& size) {
    if (headers.size() > std::numeric_limits<std::size_t>::max() / sizeof(HttpCacheHeader)) return false;
    size = headers.size() * sizeof(HttpCacheHeader);
    for (const auto& header : headers) {
        if (header.name.size() >= std::numeric_limits<std::size_t>::max() - size) return false;
        size += header.name.size() + 1;
        if (header.value.size() >= std::numeric_limits<std::size_t>::max() - size) return false;
        size += header.value.size() + 1;
    }
    return true;
}

bool PoolResponseSize(const Entry& entry, std::size_t& size) {
    return PoolHeadersSize(entry.headers, size);
}

bool PoolAddress(void* pool, std::size_t offset, void*& address) {
    const auto base = reinterpret_cast<std::uintptr_t>(pool);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
    address = reinterpret_cast<void*>(base + offset);
    return true;
}

bool ClearPoolRegion(void* pool, std::size_t offset, std::size_t size) {
    constexpr std::array<std::uint8_t, 4096> zeroes{};
    while (size != 0) {
        void* destination = nullptr;
        const std::size_t count = std::min(zeroes.size(), size);
        if (!PoolAddress(pool, offset, destination) || !GuestCopyOut_nid_no_patch(destination, zeroes.data(), count)) return false;
        offset += count;
        size -= count;
    }
    return true;
}

bool FillPoolResponse(const Entry& entry, HttpCacheResponse* response, void* pool, std::size_t poolSize, std::size_t poolOffset = 0, bool clearRemainder = true) {
    std::size_t requiredSize = 0;
    if (!PoolResponseSize(entry, requiredSize) || poolOffset > poolSize || requiredSize > poolSize - poolOffset) return false;
    const std::size_t clearSize = clearRemainder ? poolSize - poolOffset : requiredSize;
    void* clearAddress = nullptr;
    if (!PoolAddress(pool, poolOffset, clearAddress) || !GuestWritable_nid_no_patch(clearAddress, clearSize)) return false;
    if (!GuestWritable_nid_no_patch(response, sizeof(*response))) return false;
    if (!ClearPoolRegion(pool, poolOffset, clearSize)) return false;

    std::vector<HttpCacheHeader> headers;
    headers.reserve(entry.headers.size());
    std::size_t stringOffset = poolOffset + entry.headers.size() * sizeof(HttpCacheHeader);
    for (const auto& header : entry.headers) {
        void* nameAddress = nullptr;
        if (!PoolAddress(pool, stringOffset, nameAddress)) return false;
        const char* name = static_cast<const char*>(nameAddress);
        stringOffset += header.name.size() + 1;
        void* valueAddress = nullptr;
        if (!PoolAddress(pool, stringOffset, valueAddress)) return false;
        const char* value = static_cast<const char*>(valueAddress);
        stringOffset += header.value.size() + 1;
        headers.push_back(HttpCacheHeader{name, value});
    }
    void* headerAddress = nullptr;
    if (!headers.empty() && (!PoolAddress(pool, poolOffset, headerAddress) || !GuestCopyOut_nid_no_patch(headerAddress, headers.data(), headers.size() * sizeof(HttpCacheHeader)))) return false;

    stringOffset = poolOffset + entry.headers.size() * sizeof(HttpCacheHeader);
    for (const auto& header : entry.headers) {
        void* destination = nullptr;
        if (!PoolAddress(pool, stringOffset, destination) || !GuestCopyOut_nid_no_patch(destination, header.name.c_str(), header.name.size() + 1)) return false;
        stringOffset += header.name.size() + 1;
        if (!PoolAddress(pool, stringOffset, destination) || !GuestCopyOut_nid_no_patch(destination, header.value.c_str(), header.value.size() + 1)) return false;
        stringOffset += header.value.size() + 1;
    }

    HttpCacheResponse localResponse{};
    localResponse.statusCode = entry.status;
    localResponse.headerCount = entry.headers.size();
    void* responseHeaders = nullptr;
    if (!PoolAddress(pool, poolOffset, responseHeaders)) return false;
    localResponse.headers = static_cast<const HttpCacheHeader*>(responseHeaders);
    localResponse.contentLength = entry.pending ? 0 : entry.body.size();
    return GuestCopyOut_nid_no_patch(response, &localResponse, sizeof(localResponse));
}

bool PoolRequestSize(const RequestData& request, std::size_t& size) {
    if (!PoolHeadersSize(request.headers, size) || request.url.size() >= std::numeric_limits<std::size_t>::max() - size) return false;
    size += request.url.size() + 1;
    return true;
}

bool FillPoolNextRequest(const RequestData& next, HttpCacheRequest* nextRequest, void* pool, std::size_t poolSize, std::size_t size) {
    if (size > poolSize) return false;
    if (!GuestWritable_nid_no_patch(pool, size) || !GuestWritable_nid_no_patch(nextRequest, sizeof(*nextRequest))) return false;
    if (!ClearPoolRegion(pool, 0, size)) return false;
    std::vector<HttpCacheHeader> headers;
    headers.reserve(next.headers.size());
    std::size_t stringOffset = next.headers.size() * sizeof(HttpCacheHeader);
    for (const auto& header : next.headers) {
        void* nameAddress = nullptr;
        if (!PoolAddress(pool, stringOffset, nameAddress)) return false;
        const char* name = static_cast<const char*>(nameAddress);
        stringOffset += header.name.size() + 1;
        void* valueAddress = nullptr;
        if (!PoolAddress(pool, stringOffset, valueAddress)) return false;
        const char* value = static_cast<const char*>(valueAddress);
        stringOffset += header.value.size() + 1;
        headers.push_back(HttpCacheHeader{name, value});
    }
    if (!headers.empty() && !GuestCopyOut_nid_no_patch(pool, headers.data(), headers.size() * sizeof(HttpCacheHeader))) return false;
    stringOffset = next.headers.size() * sizeof(HttpCacheHeader);
    for (const auto& header : next.headers) {
        void* destination = nullptr;
        if (!PoolAddress(pool, stringOffset, destination) || !GuestCopyOut_nid_no_patch(destination, header.name.c_str(), header.name.size() + 1)) return false;
        stringOffset += header.name.size() + 1;
        if (!PoolAddress(pool, stringOffset, destination) || !GuestCopyOut_nid_no_patch(destination, header.value.c_str(), header.value.size() + 1)) return false;
        stringOffset += header.value.size() + 1;
    }
    void* urlAddress = nullptr;
    if (!PoolAddress(pool, stringOffset, urlAddress) || !GuestCopyOut_nid_no_patch(urlAddress, next.url.c_str(), next.url.size() + 1)) return false;
    HttpCacheRequest localNext{};
    localNext.method = next.method;
    localNext.url = static_cast<const char*>(urlAddress);
    localNext.headerCount = next.headers.size();
    localNext.headers = static_cast<const HttpCacheHeader*>(pool);
    return GuestCopyOut_nid_no_patch(nextRequest, &localNext, sizeof(localNext));
}

bool FillNextRequest(Request& request, const RequestData& next, HttpCacheRequest* nextRequest) {
    HttpCacheRequest localNext{};
    localNext.method = next.method;
    localNext.headerCount = next.headers.size();
    localNext.headers = ExportHeaders(request, next.headers);
    localNext.url = request.strings.emplace_back(next.url).c_str();
    return GuestCopyOut_nid_no_patch(nextRequest, &localNext, sizeof(localNext));
}

int RetrieveFor(Request& request, RequestData data, std::shared_ptr<Entry>& found, const RequestData*& next) {
    found = nullptr;
    next = nullptr;
    if (request.entry && request.current && request.current->url == data.url) {
        found = request.entry;
        if (request.lastResult == ResultRevalidate) next = request.next ? &*request.next : nullptr;
        return request.lastResult;
    }
    request.state = State::Idle;
    if (data.method != 0) return ResultMiss;
    request.current = std::move(data);
    if (request.hasStore) request.entry = LookupStored(request);
    if (!request.entry) {
        request.state = State::Miss;
        request.lastResult = ResultMiss;
        return ResultMiss;
    }
    Decision decision = Validate(request.current->headers, *request.entry);
    if (decision.result == ResultHit) {
        request.state = State::Hit;
        found = request.entry;
    } else if (decision.result == ResultRevalidate) {
        request.next = RequestData{request.current->method, request.current->url, std::move(decision.next)};
        next = &*request.next;
        if (StaleUsable(request.entry.get())) {
            found = request.entry;
            request.state = State::RevalidateWithStale;
        } else {
            request.state = State::Revalidate;
        }
    } else {
        if (decision.remove) RemoveStored(request);
        request.state = State::Miss;
    }
    request.lastResult = decision.result;
    return decision.result;
}

bool HeadersUnchanged(const Headers& stored, const Headers& received) {
    if (stored.size() != received.size()) return false;
    for (const auto& header : received) {
        if (!EqualsIgnoreCase(FirstValueView(stored, header.name), header.value)) return false;
    }
    return true;
}

bool MergedHeader(std::string_view name) {
    for (const auto excluded : UnmergedHeaders) {
        if (EqualsIgnoreCase(name, excluded)) return false;
    }
    for (const auto excluded : UnmergedHeaderNames) {
        if (StartsWithIgnoreCase(name, excluded)) return false;
    }
    return true;
}

bool Revalidated(const ResponseData& response, Entry& entry) {
    if (ServerError(response.status)) {
        const CacheControl control = ParseCacheControl(entry.headers);
        if (!control.present || !control.staleIfError) return false;
        const std::uint64_t age = CurrentAge(entry);
        if (control.staleIfErrorTicks + entry.lifetime <= age) return false;
        AppendUnlessSame(entry.headers, "Warning", StaleWarning);
        SetAgeHeader(entry.headers, age / Resolution());
        return true;
    }
    if (response.status != 304) return false;
    Headers merged = entry.headers;
    for (const auto& header : response.headers) {
        if (MergedHeader(header.name)) SetExisting(merged, header.name, header.value);
    }
    RemoveFirst(merged, "Warning");
    RemoveFirst(merged, "Age");
    entry.headers = std::move(merged);
    return true;
}

int Revalidate(Request& request, const ResponseData& response, std::shared_ptr<Entry>& found) {
    found = nullptr;
    if (request.state < State::Revalidate || !request.entry) return ResultMiss;
    const bool serverError = ServerError(response.status);
    if (!serverError && !StorableHeaders(response.headers)) {
        DropEntry(request);
        return ResultMiss;
    }
    Entry& entry = *request.entry;
    const bool unchanged = HeadersUnchanged(entry.headers, response.headers);
    int result = ResultMiss;
    if (Revalidated(response, entry)) {
        if (!serverError && !unchanged) {
            entry.responseTime = Now();
            entry.lifetime = Lifetime(response);
            ApplySharing(request, entry);
            const auto stored = Store.find(entry.key);
            if (!entry.pending && stored != Store.end()) {
                stored->second.status = entry.status;
                stored->second.headers = entry.headers;
                stored->second.responseTime = entry.responseTime;
                stored->second.lifetime = entry.lifetime;
                stored->second.isPublic = entry.isPublic;
            }
        }
        result = ResultHit;
        request.state = State::Validated;
        found = request.entry;
    } else if (StorableStatus(response.status)) {
        FillEntry(request, entry, response);
        entry.body.clear();
        entry.readOffset = 0;
        entry.pending = true;
        entry.key = KeyFor(request);
        request.state = State::Replacing;
    } else {
        DropEntry(request);
    }
    request.lastResult = result;
    return result;
}

int MakeResponse(const HttpCacheResponseHeader* header, ResponseData& response) {
    HttpCacheResponseHeader localHeader{};
    if (!GuestCopyIn_nid_no_patch(&localHeader, header, sizeof(localHeader))) return ErrorInvalidValue;
    response.status = localHeader.statusCode;
    if (const int status = ConvertHeaders(localHeader.headerCount, localHeader.headers, response.headers); status != 0) return status;
    response.time = Now();
    return 0;
}

struct RollbackSnapshot {
    Request* state;
    Request savedState;
    std::optional<Entry> savedEntry;
    std::optional<StoreKey> key;
    std::optional<Entry> savedStored;

    RollbackSnapshot(Request& request, std::optional<StoreKey> storeKey)
        : state(&request), savedState(request), key(std::move(storeKey)) {
        if (request.entry) savedEntry = *request.entry;
        if (key) {
            if (const auto stored = Store.find(*key); stored != Store.end()) savedStored = stored->second;
        }
    }

    int Rollback() {
        *state = savedState;
        if (state->entry && savedEntry) *state->entry = *savedEntry;
        if (key) {
            if (savedStored) Store.insert_or_assign(*key, *savedStored);
            else Store.erase(*key);
        }
        return ErrorInvalidValue;
    }
};

static bool CopyInUrl(const char* src, std::string& out) {
    if (src == nullptr) return false;
    const ErrnoGuard guard;
    return CopyGuestString_nid_no_patch(src, 65536, out) == 0;
}

}

extern "C" {

int APS5_VABI sceHttpCacheEnableCacheInfo(bool enable) {
    std::lock_guard lock(Mutex);
    CacheInfoActive = enable;
    return 0;
}

int APS5_VABI sceHttpCacheUnregisterCacheInfoUrl(const char* url) {
    if (url == nullptr) return ErrorInvalidValue;
    std::lock_guard lock(Mutex);
    if (!CacheInfoActive) return ErrorCacheInfoDisabled;
    return 0;
}


int APS5_VABI sceHttpCacheClear(std::int32_t cacheId, std::int32_t userId, const char* tag) {
    std::string copiedTag;
    if (const int status = CopyTag(tag, copiedTag); status != 0) return status;
    std::lock_guard lock(Mutex);
    if (FindCache(cacheId) == nullptr) return ErrorNotFound;
    if (SystemUser(userId) || !RegisteredUser(userId)) return 0;
    for (auto it = Store.begin(); it != Store.end();) {
        const bool matched = it->first.user == userId && it->second.tag == copiedTag;
        it = matched ? Store.erase(it) : std::next(it);
    }
    return 0;
}

int APS5_VABI sceHttpCacheClearAll(std::int32_t cacheId, std::int32_t userId) {
    std::lock_guard lock(Mutex);
    if (FindCache(cacheId) == nullptr) return ErrorNotFound;
    if (SystemUser(userId) || !RegisteredUser(userId)) return 0;
    for (const auto& stored : Store) {
        if (stored.first.user == SharedUser && userId != SharedUser) {
            NotImplemented_nid_no_patch("sceHttpCacheClearAll for a user while entries kept for all users exist");
        }
    }
    for (auto it = Store.begin(); it != Store.end();) {
        it = it->first.user == userId ? Store.erase(it) : std::next(it);
    }
    return 0;
}

int APS5_VABI sceHttpCacheCompleteRequest(std::int32_t requestId) {
    std::lock_guard lock(Mutex);
    Request* request = FindRequest(requestId);
    if (request == nullptr) return ErrorNotFound;
    if (request->hasStore && request->entry && request->entry->pending) {
        Entry stored = *request->entry;
        stored.pending = false;
        stored.readOffset = 0;
        Store[stored.key] = std::move(stored);
        request->entry->pending = false;
    }
    return 0;
}

int APS5_VABI sceHttpCacheCreateRequest(std::int32_t cacheId, std::int32_t userId) {
    return CreateRequest(cacheId, userId, std::string{});
}

int APS5_VABI sceHttpCacheCreateRequestWithTag(std::int32_t cacheId, std::int32_t userId, const char* tag) {
    std::string copiedTag;
    if (const int status = CopyTag(tag, copiedTag); status != 0) return status;
    return CreateRequest(cacheId, userId, std::move(copiedTag));
}

int APS5_VABI sceHttpCacheDeleteRequest(std::int32_t requestId) {
    std::lock_guard lock(Mutex);
    Cache* cache = RequestCache(requestId);
    if (cache == nullptr) return ErrorNotFound;
    cache->requests.erase(requestId);
    return 0;
}

int APS5_VABI sceHttpCacheInit(std::size_t poolSize) {
    std::lock_guard lock(Mutex);
    if (!UserServiceStarted) {
        const int status = sceUserServiceInitialize(nullptr);
        if (status < 0 && status != UserServiceAlreadyInitialized) {
            if (status == UserServiceNoMemory) return ErrorNoMemory;
            if (status == UserServiceInvalidArgument) return ErrorInvalidValue;
            return ErrorUnknown;
        }
        UserServiceStarted = true;
    }
    if (Caches.size() >= MaxCaches) return ErrorTooManyCaches;
    (void)poolSize;
    std::int32_t cacheId = LastCacheId;
    do {
        cacheId = cacheId % static_cast<std::int32_t>(MaxCaches) + 1;
    } while (Caches.count(cacheId) != 0);
    LastCacheId = cacheId;
    Caches[cacheId] = Cache{};
    return cacheId;
}

static int ConvertRequest(const HttpCacheRequest& request, RequestData& data, const char* what, bool nullUrlFaults) {
    if (const int status = ConvertHeaders(request.headerCount, request.headers, data.headers); status != 0) return status;
    if (request.url == nullptr) {
        if (nullUrlFaults) GuestFault_nid_no_patch(what);
        NotImplemented_nid_no_patch(what);
    }
    if (!CopyInUrl(request.url, data.url)) return ErrorInvalidValue;
    data.method = request.method;
    return 0;
}

int APS5_VABI sceHttpCacheReadData(std::int32_t requestId, std::size_t size, void* data) {
    if (data == nullptr && size != 0) return ErrorInvalidValue;
    std::lock_guard lock(Mutex);
    Request* request = FindRequest(requestId);
    if (request == nullptr) return ErrorNotFound;
    if (request->state != State::Hit && request->state != State::RevalidateWithStale && request->state != State::Validated) return 0;
    Entry& entry = *request->entry;
    if (entry.pending) return 0;
    const std::size_t remaining = entry.body.size() - entry.readOffset;
    const std::size_t count = std::min({size, remaining, static_cast<std::size_t>(std::numeric_limits<int>::max())});
    if (count != 0 && !GuestCopyOut_nid_no_patch(data, entry.body.data() + entry.readOffset, count)) return ErrorInvalidValue;
    entry.readOffset += count;
    return static_cast<int>(count);
}

int APS5_VABI sceHttpCacheRetrieve(std::int32_t requestId, const HttpCacheRequest* request, HttpCacheResponse* response, HttpCacheRequest* nextRequest, std::int32_t* result) {
    if (request == nullptr || result == nullptr) return ErrorInvalidValue;
    HttpCacheRequest localRequest{};
    if (!GuestCopyIn_nid_no_patch(&localRequest, request, sizeof(localRequest))) return ErrorInvalidValue;
    std::lock_guard lock(Mutex);
    Request* state = FindRequest(requestId);
    if (state == nullptr) return ErrorNotFound;
    RequestData data;
    if (const int status = ConvertRequest(localRequest, data, "sceHttpCacheRetrieve", true); status != 0) return status;
    std::optional<StoreKey> storeKey;
    if (state->hasStore) storeKey.emplace(state->storeUser, data.url, FirstValue(data.headers, "User-Agent"));
    RollbackSnapshot snapshot(*state, std::move(storeKey));
    std::shared_ptr<Entry> found;
    const RequestData* next = nullptr;
    const std::int32_t retrieveResult = RetrieveFor(*state, std::move(data), found, next);
    if (!GuestCopyOut_nid_no_patch(result, &retrieveResult, sizeof(retrieveResult))) return snapshot.Rollback();
    if (retrieveResult == ResultHit) {
        if (response == nullptr || !FillResponse(*state, *found, response)) return snapshot.Rollback();
        return 0;
    }
    if (retrieveResult != ResultRevalidate) return 0;
    if (nextRequest == nullptr || next == nullptr) {
        if (nextRequest == nullptr) return snapshot.Rollback();
        NotImplemented_nid_no_patch("sceHttpCacheRetrieve revalidation without a next request");
    }
    if (!FillNextRequest(*state, *next, nextRequest)) return snapshot.Rollback();
    if (!StaleUsable(found.get())) return 0;
    if (response == nullptr || !FillResponse(*state, *found, response)) return snapshot.Rollback();
    return 0;
}

int APS5_VABI sceHttpCacheRetrieveWithMemoryPool(std::int32_t requestId, const HttpCacheRequest* request, HttpCacheResponse* response, HttpCacheRequest* nextRequest, std::int32_t* result, void* pool, std::size_t* requiredSize, std::size_t poolSize) {
    const ErrnoGuard guard;
    std::lock_guard lock(Mutex);
    Request* state = FindRequest(requestId);
    if (state == nullptr) return ErrorNotFound;
    if (pool == nullptr && requiredSize == nullptr) return ErrorInvalidValue;
    if (request == nullptr) {
        if (result == nullptr) return ErrorInvalidValue;
        NotImplemented_nid_no_patch("sceHttpCacheRetrieveWithMemoryPool without a request");
    }
    HttpCacheRequest localRequest{};
    if (!GuestCopyIn_nid_no_patch(&localRequest, request, sizeof(localRequest))) return ErrorInvalidValue;
    RequestData data;
    if (const int status = ConvertRequest(localRequest, data, "sceHttpCacheRetrieveWithMemoryPool with a null URL", false); status != 0) return status;
    if (result == nullptr) return ErrorInvalidValue;
    std::optional<StoreKey> storeKey;
    if (state->hasStore) storeKey.emplace(state->storeUser, data.url, FirstValue(data.headers, "User-Agent"));
    RollbackSnapshot snapshot(*state, std::move(storeKey));
    std::shared_ptr<Entry> found;
    const RequestData* next = nullptr;
    const std::int32_t retrieveResult = RetrieveFor(*state, std::move(data), found, next);
    if (!GuestCopyOut_nid_no_patch(result, &retrieveResult, sizeof(retrieveResult))) return snapshot.Rollback();
    if (retrieveResult != ResultHit && retrieveResult != ResultRevalidate) return 0;
    if (retrieveResult == ResultHit) {
        if (!found) return ErrorInvalidValue;
        std::size_t size = 0;
        if (!PoolResponseSize(*found, size)) return ErrorInvalidValue;
        if (pool == nullptr) return GuestCopyOut_nid_no_patch(requiredSize, &size, sizeof(size)) ? 0 : snapshot.Rollback();
        if (response == nullptr || poolSize < size) return ErrorInvalidValue;
        return FillPoolResponse(*found, response, pool, poolSize) ? 0 : snapshot.Rollback();
    }

    if (next == nullptr) return ErrorInvalidValue;
    std::size_t requestSize = 0;
    if (!PoolRequestSize(*next, requestSize)) return ErrorInvalidValue;
    const bool includeResponse = found && StaleUsable(found.get());
    std::size_t responseSize = 0;
    std::size_t totalSize = requestSize;
    if (includeResponse) {
        if (!PoolResponseSize(*found, responseSize) || responseSize > std::numeric_limits<std::size_t>::max() - requestSize) return ErrorInvalidValue;
        totalSize += responseSize;
    }
    if (pool == nullptr) {
        return GuestCopyOut_nid_no_patch(requiredSize, &totalSize, sizeof(totalSize)) ? 0 : snapshot.Rollback();
    }
    if (nextRequest == nullptr || (includeResponse && response == nullptr)) return ErrorInvalidValue;
    if (poolSize < totalSize) return ErrorInvalidValue;
    if (!GuestWritable_nid_no_patch(pool, totalSize) || !GuestWritable_nid_no_patch(nextRequest, sizeof(*nextRequest))) return snapshot.Rollback();
    if (includeResponse && !GuestWritable_nid_no_patch(response, sizeof(*response))) return snapshot.Rollback();
    if (!FillPoolNextRequest(*next, nextRequest, pool, poolSize, requestSize)) return snapshot.Rollback();
    if (!includeResponse) return 0;
    return FillPoolResponse(*found, response, pool, poolSize, requestSize, false) ? 0 : snapshot.Rollback();
}

int APS5_VABI sceHttpCacheRevalidate(std::int32_t requestId, const HttpCacheResponseHeader* header, HttpCacheResponse* response, std::int32_t* result) {
    const ErrnoGuard guard;
    if (header == nullptr || result == nullptr) return ErrorInvalidValue;
    std::lock_guard lock(Mutex);
    Request* state = FindRequest(requestId);
    if (state == nullptr) return ErrorNotFound;
    ResponseData received;
    if (const int status = MakeResponse(header, received); status != 0) return status;
    std::optional<StoreKey> storeKey;
    if (state->hasStore && state->current) storeKey = KeyFor(*state);
    RollbackSnapshot snapshot(*state, std::move(storeKey));
    std::shared_ptr<Entry> found;
    const std::int32_t revalidateResult = Revalidate(*state, received, found);
    if (!GuestCopyOut_nid_no_patch(result, &revalidateResult, sizeof(revalidateResult))) return snapshot.Rollback();
    if (!found) return 0;
    if (response == nullptr || !FillResponse(*state, *found, response)) return snapshot.Rollback();
    return 0;
}

int APS5_VABI sceHttpCacheRevalidateWithMemoryPool(std::int32_t requestId, const HttpCacheResponseHeader* header, HttpCacheResponse* response, std::int32_t* result, void* pool, std::size_t* requiredSize, std::size_t poolSize) {
    const ErrnoGuard guard;
    std::lock_guard lock(Mutex);
    Request* state = FindRequest(requestId);
    if (state == nullptr) return ErrorNotFound;
    if (pool == nullptr && requiredSize == nullptr) return ErrorInvalidValue;
    if (header == nullptr) {
        if (result == nullptr) return ErrorInvalidValue;
    }
    ResponseData received;
    if (header != nullptr) {
        if (const int status = MakeResponse(header, received); status != 0) return status;
    }
    if (result == nullptr) return ErrorInvalidValue;
    std::optional<StoreKey> storeKey;
    if (state->hasStore && state->current) storeKey = KeyFor(*state);
    RollbackSnapshot snapshot(*state, std::move(storeKey));
    std::shared_ptr<Entry> found;
    const std::int32_t revalidateResult = Revalidate(*state, received, found);
    if (!GuestCopyOut_nid_no_patch(result, &revalidateResult, sizeof(revalidateResult))) return snapshot.Rollback();
    if (!found) return 0;
    std::size_t size = 0;
    if (!PoolResponseSize(*found, size)) return ErrorInvalidValue;
    if (pool == nullptr) return GuestCopyOut_nid_no_patch(requiredSize, &size, sizeof(size)) ? 0 : snapshot.Rollback();
    if (response == nullptr || poolSize < size) return ErrorInvalidValue;
    return FillPoolResponse(*found, response, pool, poolSize) ? 0 : snapshot.Rollback();
}

int APS5_VABI sceHttpCacheSetCacheSharing(std::uint8_t enabled) {
    std::lock_guard lock(Mutex);
    CacheSharing = enabled;
    return 0;
}

int APS5_VABI sceHttpCacheSetData(std::int32_t requestId, const void* data, std::size_t size) {
    if (data == nullptr) return ErrorInvalidValue;
    std::lock_guard lock(Mutex);
    Request* request = FindRequest(requestId);
    if (request == nullptr) return ErrorNotFound;
    if ((request->state != State::Miss && request->state != State::Replacing) || !request->entry || !request->entry->pending) {
        return 0;
    }
    constexpr std::size_t MaxDataChunkSize = 64 * 1024 * 1024;
    if (size > MaxDataChunkSize) return ErrorInvalidValue;
    if (size != 0) {
        std::string& body = request->entry->body;
        const std::size_t oldSize = body.size();
        body.resize(oldSize + size);
        if (!GuestCopyIn_nid_no_patch(body.data() + oldSize, data, size)) {
            body.resize(oldSize);
            return ErrorInvalidValue;
        }
    }
    return 0;
}

int APS5_VABI sceHttpCacheSetQuota(std::int32_t cacheId, const HttpCacheQuota* quota) {
    {
        std::lock_guard lock(Mutex);
        if (FindCache(cacheId) == nullptr) return ErrorNotFound;
    }
    if (quota == nullptr) return ErrorInvalidValue;
    HttpCacheQuota localQuota{};
    if (!GuestCopyIn_nid_no_patch(&localQuota, quota, sizeof(localQuota))) return ErrorInvalidValue;
    if (localQuota.count != 0) {
        constexpr std::size_t MaxQuotaEntries = 4096;
        if (localQuota.entries == nullptr || localQuota.count > MaxQuotaEntries) return ErrorInvalidValue;
        std::vector<HttpCacheQuotaEntry> entries(localQuota.count);
        if (!GuestCopyIn_nid_no_patch(entries.data(), localQuota.entries, entries.size() * sizeof(HttpCacheQuotaEntry))) return ErrorInvalidValue;
        for (const auto& entry : entries) {
            char first = 0;
            if (entry.name == nullptr || !GuestCopyIn_nid_no_patch(&first, entry.name, 1) || first == '\0') return ErrorInvalidValue;
        }
    }
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpCacheSetResponseHeader(std::int32_t requestId, const HttpCacheResponseHeader* header) {
    if (header == nullptr) return ErrorInvalidValue;
    std::lock_guard lock(Mutex);
    Request* request = FindRequest(requestId);
    if (request == nullptr) return ErrorNotFound;
    ResponseData received;
    if (const int status = MakeResponse(header, received); status != 0) return status;
    if (request->state == State::Idle || !request->hasStore || !request->current) return 0;
    if (!StorableStatus(received.status) || !StorableHeaders(received.headers)) {
        DropEntry(*request);
        return 0;
    }
    auto entry = std::make_shared<Entry>();
    FillEntry(*request, *entry, received);
    entry->pending = true;
    entry->key = KeyFor(*request);
    request->entry = std::move(entry);
    if (request->state != State::Replacing) request->state = State::Miss;
    request->lastResult = ResultMiss;
    request->next.reset();
    return 0;
}

int APS5_VABI sceHttpCacheSystemClearAll(const char* path) {
    std::string copiedPath;
    if (!CopySystemPath(path, copiedPath)) return ErrorInvalidValue;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceHttpCacheSystemInit(const char* path) {
    std::string copiedPath;
    if (!CopySystemPath(path, copiedPath)) return ErrorInvalidValue;
    return 0;
}

int APS5_VABI sceHttpCacheSystemSendStatistics() {
    return 0;
}

int APS5_VABI sceHttpCacheSystemShutdown() {
    return 0;
}

int APS5_VABI sceHttpCacheSystemTerm() {
    return 0;
}

int APS5_VABI sceHttpCacheTerm(std::int32_t cacheId) {
    std::lock_guard lock(Mutex);
    if (Caches.erase(cacheId) == 0) return ErrorNotFound;
    if (Caches.empty() && UserServiceStarted) {
        sceUserServiceTerminate();
        UserServiceStarted = false;
    }
    return 0;
}


int APS5_VABI sceHttpCacheClearAllUserTags(std::int32_t cacheId, const std::int32_t* userIds, std::size_t count) {
    if (count > 20 || (userIds == nullptr && count != 0)) return ErrorInvalidValue;
    std::array<std::int32_t, 20> users{};
    if (count != 0) {
        const bool copied = GuestCopyIn_nid_no_patch(users.data(), userIds, count * sizeof(std::int32_t));
        if (!copied) return ErrorInvalidValue;
    }
    std::lock_guard lock(Mutex);
    if (FindCache(cacheId) == nullptr) return ErrorNotFound;
    const auto listed = [&](std::int32_t userId) {
        return std::find(users.begin(), users.begin() + static_cast<std::ptrdiff_t>(count), userId) != users.begin() + static_cast<std::ptrdiff_t>(count);
    };
    for (auto it = Store.begin(); it != Store.end();) {
        const bool matched = listed(it->first.user) && !it->second.tag.empty();
        it = matched ? Store.erase(it) : std::next(it);
    }
    return 0;
}

int APS5_VABI sceHttpCacheClearCacheInfo(std::int32_t userId) {
    std::lock_guard lock(Mutex);
    if (!CacheInfoActive) return ErrorCacheInfoDisabled;
    if (userId != SharedUser && !RegisteredUser(userId)) return ErrorInvalidUser;
    return 0;
}

int APS5_VABI sceHttpCacheDebugSetUrl() {
    return 0;
}

int APS5_VABI sceHttpCacheRegisterCacheInfoUrl(const void* info) {
    if (info == nullptr) return ErrorInvalidValue;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpCacheRemoveTag(std::int32_t cacheId, std::int32_t userId, const char* tag, const void* target) {
    std::lock_guard lock(Mutex);
    if (FindCache(cacheId) == nullptr) return ErrorNotFound;
    if (tag == nullptr || target == nullptr) return ErrorNotFound;
    std::string copiedTag;
    if (CopyTag(tag, copiedTag) != 0) return ErrorInvalidValue;
    const char* urlPointer = nullptr;
    if (!GuestCopyIn_nid_no_patch(&urlPointer, static_cast<const std::byte*>(target) + offsetof(HttpCacheRequest, url), sizeof(urlPointer))) return ErrorInvalidValue;
    if (urlPointer == nullptr) return ErrorInvalidValue;
    std::string copiedUrl;
    if (!CopyInUrl(urlPointer, copiedUrl)) return ErrorInvalidValue;
    for (auto& [key, entry] : Store) {
        if (key.user == userId && key.url == copiedUrl && entry.tag == copiedTag) entry.tag.clear();
    }
    return 0;
}

int APS5_VABI libSceHttpCacheUnknown_Y3bCbdeHzNg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Y3bCbdeHzNg", libSceHttpCacheUnknown_Y3bCbdeHzNg_nid_no_patch);

}
