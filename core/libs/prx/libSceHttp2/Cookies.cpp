#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "GuestAccess.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"
#include "SceTypes.hpp"
#include "Cookies.hpp"

namespace {

constexpr int ERROR_NOT_FOUND = static_cast<int>(0x817B1025);
constexpr int ERROR_INVALID_ID = static_cast<int>(0x817B1100);
constexpr int ERROR_OUT_OF_SIZE = static_cast<int>(0x817B1104);
constexpr int ERROR_INVALID_VALUE = static_cast<int>(0x817B11FE);
constexpr int ERROR_REJECTED = static_cast<int>(0x817B1219);
constexpr int ERROR_INVALID_URL = static_cast<int>(0x817B3060);

constexpr std::uint32_t DEFAULT_MAX_SIZE = 4096;
constexpr std::uint32_t DEFAULT_MAX_NUM_PER_DOMAIN = 50;
constexpr std::uint32_t DEFAULT_MAX_NUM = 3000;
constexpr std::size_t EVICTED_OVER_MAX_NUM = 10;
constexpr std::size_t HEADER_SLACK = 3;

constexpr std::int64_t NEVER = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t EARLIEST = std::numeric_limits<std::int64_t>::min();

struct Cookie {
    std::uint64_t keyHash = 0;
    std::string name;
    std::string value;
    std::string domain;
    std::string path;
    std::int64_t expiry;
    bool hasValue;
    bool secure;
};

struct CookieBox {
    std::vector<Cookie> cookies;
    std::unordered_map<std::string, std::size_t> domainCounts;
    std::uint32_t maxNum = DEFAULT_MAX_NUM;
    std::uint32_t maxNumPerDomain = DEFAULT_MAX_NUM_PER_DOMAIN;
    std::uint32_t maxSize = DEFAULT_MAX_SIZE;
    std::size_t currentInuseSize = 0;
    std::int64_t earliestExpiry = NEVER;
    std::size_t maxInuseSize = 0;
    std::uint32_t maxInuseNum = 0;
    std::uint32_t removedNum = 0;
};

std::mutex g_cookiesMutex;
std::unordered_map<int, CookieBox> g_cookieBoxes;

std::int64_t Now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

char Lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

struct UrlView {
    bool secure = false;
    std::array<char, 256> hostStack{};
    std::string hostHeap;
    std::string_view host;
    std::string_view path;
};

std::string LowerCopy(std::string_view text) {
    std::string lowered(text);
    for (char& c : lowered) c = Lower(c);
    return lowered;
}

std::string_view LowerHost(std::string_view authority, std::array<char, 256>& stack, std::string& heap) {
    if (authority.size() <= stack.size()) {
        for (std::size_t i = 0; i < authority.size(); ++i) stack[i] = Lower(authority[i]);
        return std::string_view(stack.data(), authority.size());
    }
    heap = LowerCopy(authority);
    return heap;
}

bool EqualsIgnoreCase(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (Lower(left[i]) != Lower(right[i])) return false;
    }
    return true;
}

std::string_view Trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

bool CopyUrl(const char* url, std::string& text) {
    const int savedErrno = errno;
    const bool copied = CopyGuestString_nid_no_patch(url, 65536, text) == 0;
    errno = savedErrno;
    return copied;
}

int ParseUrlView(std::string_view text, UrlView& url) {
    const std::size_t separator = text.find("://");
    url.secure = separator != std::string_view::npos && EqualsIgnoreCase(text.substr(0, separator), "https");
    std::string_view rest = separator == std::string_view::npos ? text : text.substr(separator + 3);
    const std::size_t authorityEnd = std::min(rest.find_first_of("/?#"), rest.size());
    std::string_view authority = rest.substr(0, authorityEnd);
    if (const std::size_t at = authority.rfind('@'); at != std::string_view::npos) authority.remove_prefix(at + 1);
    if (!authority.empty() && authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) return ERROR_INVALID_URL;
        authority = authority.substr(0, close + 1);
    } else if (const std::size_t colon = authority.find(':'); colon != std::string_view::npos) {
        authority = authority.substr(0, colon);
    }
    if (authority.empty()) return ERROR_REJECTED;
    url.host = LowerHost(authority, url.hostStack, url.hostHeap);
    std::string_view path = rest.substr(authorityEnd);
    path = path.substr(0, std::min(path.find_first_of("?#"), path.size()));
    url.path = path.empty() || path.front() != '/' ? std::string_view("/") : path;
    return 0;
}

std::string_view DefaultPath(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view("/") : path.substr(0, slash + 1);
}

bool IsIpAddress(std::string_view host) {
    return host.front() == '[' || host.find_first_not_of("0123456789.") == std::string_view::npos;
}

bool ValidDomain(std::string_view domain) {
    return !domain.empty() && domain.front() != '.' && domain.back() != '.' && domain.find("..") == std::string_view::npos;
}

bool DomainMatchesWithIp(std::string_view host, std::string_view domain, bool hostIsIp) {
    if (host == domain) return true;
    return host.size() > domain.size() && host.compare(host.size() - domain.size(), domain.size(), domain) == 0 && host[host.size() - domain.size() - 1] == '.' && !hostIsIp;
}

bool DomainMatches(std::string_view host, std::string_view domain) {
    return DomainMatchesWithIp(host, domain, IsIpAddress(host));
}

bool PathMatches(std::string_view requestPath, std::string_view cookiePath) {
    return requestPath.size() >= cookiePath.size() && requestPath.compare(0, cookiePath.size(), cookiePath) == 0;
}

bool IsDateDelimiter(char c) {
    const auto u = static_cast<unsigned char>(c);
    return u == 0x09 || (u >= 0x20 && u <= 0x2F) || (u >= 0x3B && u <= 0x40) || (u >= 0x5B && u <= 0x60) || (u >= 0x7B && u <= 0x7E);
}

bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

bool LeadingDigits(std::string_view token, std::size_t minimum, std::size_t maximum, int& value, std::size_t& used) {
    used = 0;
    value = 0;
    while (used < token.size() && IsDigit(token[used])) {
        if (used == maximum) return false;
        value = value * 10 + (token[used++] - '0');
    }
    return used >= minimum && used <= maximum;
}

bool ParseTime(std::string_view token, int& hour, int& minute, int& second) {
    int* fields[3] = {&hour, &minute, &second};
    for (int i = 0; i < 3; ++i) {
        std::size_t used = 0;
        if (!LeadingDigits(token, 1, 2, *fields[i], used)) return false;
        token.remove_prefix(used);
        if (i < 2) {
            if (token.empty() || token.front() != ':') return false;
            token.remove_prefix(1);
        }
    }
    return true;
}

std::int64_t DaysFromCivil(int year, int month, int day) {
    year -= month <= 2;
    const std::int64_t era = (year >= 0 ? year : year - 399) / 400;
    const std::int64_t yearOfEra = year - era * 400;
    const std::int64_t dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const std::int64_t dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + dayOfEra - 719468;
}

int ParseMonthName(std::string_view token) {
    if (token.size() < 3) return 0;
    const char c0 = Lower(token[0]);
    const char c1 = Lower(token[1]);
    const char c2 = Lower(token[2]);
    switch (c0) {
    case 'j':
        if (c1 == 'a' && c2 == 'n') return 1;
        if (c1 == 'u') {
            if (c2 == 'n') return 6;
            if (c2 == 'l') return 7;
        }
        return 0;
    case 'f': return c1 == 'e' && c2 == 'b' ? 2 : 0;
    case 'm':
        if (c1 == 'a') {
            if (c2 == 'r') return 3;
            if (c2 == 'y') return 5;
        }
        return 0;
    case 'a':
        if (c1 == 'p' && c2 == 'r') return 4;
        if (c1 == 'u' && c2 == 'g') return 8;
        return 0;
    case 's': return c1 == 'e' && c2 == 'p' ? 9 : 0;
    case 'o': return c1 == 'c' && c2 == 't' ? 10 : 0;
    case 'n': return c1 == 'o' && c2 == 'v' ? 11 : 0;
    case 'd': return c1 == 'e' && c2 == 'c' ? 12 : 0;
    default: return 0;
    }
}

std::optional<std::int64_t> ParseCookieDate(std::string_view text) {
    bool foundTime = false;
    bool foundDay = false;
    bool foundMonth = false;
    bool foundYear = false;
    int hour = 0, minute = 0, second = 0, day = 0, month = 0, year = 0;
    std::size_t position = 0;
    while (position < text.size()) {
        while (position < text.size() && IsDateDelimiter(text[position])) ++position;
        const std::size_t start = position;
        while (position < text.size() && !IsDateDelimiter(text[position])) ++position;
        const std::string_view token = text.substr(start, position - start);
        if (token.empty()) continue;
        int value = 0;
        std::size_t used = 0;
        if (!foundTime && ParseTime(token, hour, minute, second)) {
            foundTime = true;
        } else if (!foundDay && LeadingDigits(token, 1, 2, value, used) && (used == token.size() || !IsDigit(token[used]))) {
            foundDay = true;
            day = value;
        } else if (const int parsedMonth = !foundMonth ? ParseMonthName(token) : 0; parsedMonth != 0) {
            foundMonth = true;
            month = parsedMonth;
        } else if (!foundYear && LeadingDigits(token, 2, 4, value, used) && (used == token.size() || !IsDigit(token[used]))) {
            foundYear = true;
            year = value;
        }
    }
    if (foundYear && year >= 70 && year <= 99) year += 1900;
    if (foundYear && year >= 0 && year <= 69) year += 2000;
    if (!foundTime || !foundDay || !foundMonth || !foundYear) return std::nullopt;
    if (day < 1 || day > 31 || year < 1601 || hour > 23 || minute > 59 || second > 59) return std::nullopt;
    const std::int64_t monthStart = DaysFromCivil(year, month, 1);
    const std::int64_t nextMonthStart = month < 12 ? DaysFromCivil(year, month + 1, 1) : DaysFromCivil(year + 1, 1, 1);
    if (day > nextMonthStart - monthStart) return std::nullopt;
    return DaysFromCivil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
}

std::optional<std::int64_t> ParseMaxAge(std::string_view text, std::int64_t now) {
    const bool negative = !text.empty() && text.front() == '-';
    if (negative) text.remove_prefix(1);
    if (text.empty() || !std::all_of(text.begin(), text.end(), IsDigit)) return std::nullopt;
    if (negative) return EARLIEST;
    std::int64_t seconds = 0;
    for (const char c : text) {
        if (seconds > (NEVER - (c - '0')) / 10) return NEVER;
        seconds = seconds * 10 + (c - '0');
    }
    if (seconds == 0) return EARLIEST;
    return seconds > NEVER - now ? NEVER : now + seconds;
}

std::size_t PairSize(const Cookie& cookie) {
    return cookie.name.size() + cookie.value.size();
}

std::size_t StoredSize(const Cookie& cookie) {
    return PairSize(cookie) + cookie.domain.size() + cookie.path.size() + 5;
}

std::uint64_t CookieKeyHash(std::string_view name, std::string_view domain, std::string_view path) {
    std::uint64_t h = 14695981039346656037ull;
    const auto mix = [&](std::string_view s) {
        for (const unsigned char c : s) {
            h ^= c;
            h *= 1099511628211ull;
        }
        h ^= 0xffu;
        h *= 1099511628211ull;
    };
    mix(name);
    mix(domain);
    mix(path);
    return h;
}

void DecrementDomainCount(CookieBox& box, const std::string& domain) {
    const auto it = box.domainCounts.find(domain);
    if (it == box.domainCounts.end()) return;
    if (it->second <= 1) box.domainCounts.erase(it);
    else --it->second;
}

std::size_t InuseSize(const CookieBox& box) {
    return box.currentInuseSize;
}

void RemoveExpired(CookieBox& box, std::int64_t now) {
    if (box.cookies.empty() || box.earliestExpiry > now) return;
    std::size_t keep = 0;
    std::size_t size = 0;
    std::int64_t earliest = NEVER;
    for (std::size_t i = 0; i < box.cookies.size(); ++i) {
        if (box.cookies[i].expiry <= now) {
            DecrementDomainCount(box, box.cookies[i].domain);
            continue;
        }
        size += StoredSize(box.cookies[i]);
        if (box.cookies[i].expiry < earliest) earliest = box.cookies[i].expiry;
        if (keep != i) {
            box.cookies[keep] = std::move(box.cookies[i]);
        }
        ++keep;
    }
    box.cookies.erase(box.cookies.begin() + static_cast<std::ptrdiff_t>(keep), box.cookies.end());
    box.currentInuseSize = size;
    box.earliestExpiry = earliest;
}

void MakeRoom(CookieBox& box, const std::string& domain) {
    const auto domIt = box.domainCounts.find(domain);
    const std::size_t domainCount = domIt != box.domainCounts.end() ? domIt->second : 0;
    if (domainCount > 0 && domainCount >= box.maxNumPerDomain) {
        std::size_t toRemove = box.maxNumPerDomain == 0 ? domainCount : domainCount - (box.maxNumPerDomain - 1);
        box.removedNum += static_cast<std::uint32_t>(toRemove);
        if (toRemove == 1) {
            for (std::size_t i = 0; i < box.cookies.size(); ++i) {
                if (box.cookies[i].domain == domain) {
                    box.currentInuseSize -= StoredSize(box.cookies[i]);
                    DecrementDomainCount(box, domain);
                    box.cookies.erase(box.cookies.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
            }
        } else {
            std::size_t keep = 0;
            for (std::size_t i = 0; i < box.cookies.size(); ++i) {
                if (toRemove > 0 && box.cookies[i].domain == domain) {
                    box.currentInuseSize -= StoredSize(box.cookies[i]);
                    DecrementDomainCount(box, domain);
                    --toRemove;
                    continue;
                }
                if (keep != i) {
                    box.cookies[keep] = std::move(box.cookies[i]);
                }
                ++keep;
            }
            box.cookies.erase(box.cookies.begin() + static_cast<std::ptrdiff_t>(keep), box.cookies.end());
        }
    }
    if (box.cookies.size() >= box.maxNum) {
        const std::size_t evicted = std::min(box.cookies.size(), EVICTED_OVER_MAX_NUM);
        for (std::size_t i = 0; i < evicted; ++i) {
            box.currentInuseSize -= StoredSize(box.cookies[i]);
            DecrementDomainCount(box, box.cookies[i].domain);
        }
        box.cookies.erase(box.cookies.begin(), box.cookies.begin() + static_cast<std::ptrdiff_t>(evicted));
        box.removedNum += static_cast<std::uint32_t>(evicted);
    }
    if (box.cookies.empty()) box.earliestExpiry = NEVER;
}

void RecordUsage(CookieBox& box) {
    box.maxInuseSize = std::max(box.maxInuseSize, InuseSize(box));
    box.maxInuseNum = std::max(box.maxInuseNum, static_cast<std::uint32_t>(box.cookies.size()));
}

int StoreCookie(CookieBox& box, const UrlView& url, std::string_view text, std::int64_t now) {
    if (const std::size_t nul = text.find('\0'); nul != std::string_view::npos) text = text.substr(0, nul);
    const std::size_t pairEnd = std::min(text.find(';'), text.size());
    const std::string_view pair = text.substr(0, pairEnd);
    const std::size_t equals = pair.find('=');
    const std::string_view nameView = Trim(pair.substr(0, equals));
    const bool hasValue = equals != std::string_view::npos;
    const std::string_view valueView = hasValue ? Trim(pair.substr(equals + 1)) : std::string_view{};
    if (nameView.empty() && valueView.empty()) return ERROR_INVALID_VALUE;
    const std::size_t pairSize = nameView.size() + valueView.size();
    if (pairSize > box.maxSize || box.maxSize == 0) return ERROR_OUT_OF_SIZE;
    std::int64_t expiry = NEVER;
    bool secure = false;
    std::optional<std::int64_t> maxAge;
    std::optional<std::int64_t> expires;
    bool hasDomain = false;
    std::array<char, 256> domainStack{};
    std::string domainHeap;
    std::string_view domainView;
    std::optional<std::string_view> pathAttr;
    std::string_view attributes = text.substr(pairEnd);
    while (!attributes.empty()) {
        attributes.remove_prefix(1);
        const std::size_t end = std::min(attributes.find(';'), attributes.size());
        const std::string_view attribute = attributes.substr(0, end);
        attributes.remove_prefix(end);
        const std::size_t split = attribute.find('=');
        const std::string_view key = Trim(attribute.substr(0, split));
        const std::string_view value = split == std::string_view::npos ? std::string_view{} : Trim(attribute.substr(split + 1));
        switch (key.size()) {
        case 4:
            if (EqualsIgnoreCase(key, "path")) pathAttr = !value.empty() && value.front() == '/' ? value : DefaultPath(url.path);
            break;
        case 6:
            if (EqualsIgnoreCase(key, "domain")) {
                if (!value.empty()) {
                    hasDomain = true;
                    domainView = LowerHost(value.front() == '.' ? value.substr(1) : value, domainStack, domainHeap);
                }
            } else if (EqualsIgnoreCase(key, "secure")) {
                secure = true;
            }
            break;
        case 7:
            if (EqualsIgnoreCase(key, "expires")) {
                if (const auto parsed = ParseCookieDate(value)) expires = parsed;
            } else if (EqualsIgnoreCase(key, "max-age")) {
                if (const auto parsed = ParseMaxAge(value, now)) maxAge = parsed;
            }
            break;
        default:
            break;
        }
    }
    if (maxAge) expiry = *maxAge;
    else if (expires) expiry = *expires;
    if (hasDomain && (!ValidDomain(domainView) || !DomainMatches(url.host, domainView))) return ERROR_REJECTED;
    const std::string_view finalDomain = hasDomain ? domainView : url.host;
    const std::string_view finalPath = pathAttr ? *pathAttr : DefaultPath(url.path);
    const std::uint64_t keyHash = CookieKeyHash(nameView, finalDomain, finalPath);
    const auto eraseExisting = [&] {
        for (std::size_t i = 0; i < box.cookies.size(); ++i) {
            if (box.cookies[i].keyHash == keyHash && box.cookies[i].name == nameView &&
                box.cookies[i].domain == finalDomain && box.cookies[i].path == finalPath) {
                box.currentInuseSize -= StoredSize(box.cookies[i]);
                DecrementDomainCount(box, box.cookies[i].domain);
                box.cookies.erase(box.cookies.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
    };
    if (expiry <= now) {
        eraseExisting();
        if (box.cookies.empty()) box.earliestExpiry = NEVER;
        return 0;
    }
    Cookie cookie{};
    cookie.keyHash = keyHash;
    cookie.name.assign(nameView);
    if (hasValue) cookie.value.assign(valueView);
    cookie.domain.assign(finalDomain);
    cookie.path.assign(finalPath);
    cookie.expiry = expiry;
    cookie.hasValue = hasValue;
    cookie.secure = secure;
    eraseExisting();
    RemoveExpired(box, now);
    MakeRoom(box, cookie.domain);
    auto [domain, inserted] = box.domainCounts.try_emplace(cookie.domain, 0);
    try {
        box.cookies.push_back(std::move(cookie));
    } catch (...) {
        if (inserted) box.domainCounts.erase(domain);
        throw;
    }
    ++domain->second;
    box.currentInuseSize += StoredSize(box.cookies.back());
    if (expiry < box.earliestExpiry) box.earliestExpiry = expiry;
    RecordUsage(box);
    return 0;
}

void AppendCookie(std::string& header, const Cookie& cookie) {
    if (!header.empty()) header += "; ";
    if (cookie.name.empty()) {
        header += cookie.value;
        return;
    }
    header += cookie.name;
    if (!cookie.hasValue) return;
    header += '=';
    header += cookie.value;
}

void FillCookieHeader(const std::vector<const Cookie*>& matches, std::string& header, std::size_t extraCapacity) {
    header.clear();
    std::size_t total = (matches.size() - 1) * 2;
    for (const Cookie* match : matches) {
        if (match->name.empty()) {
            total += match->value.size();
        } else {
            total += match->name.size() + (match->hasValue ? 1 + match->value.size() : 0);
        }
    }
    header.reserve(total + extraCapacity);
    for (const Cookie* match : matches) AppendCookie(header, *match);
}

CookieBox* FindBox(int cookieBoxId) {
    const auto box = g_cookieBoxes.find(cookieBoxId);
    return box != g_cookieBoxes.end() ? &box->second : nullptr;
}

void CollectMatches(CookieBox& box, const UrlView& url, std::vector<const Cookie*>& matches) {
    matches.clear();
    RemoveExpired(box, Now());
    const bool hostIsIp = IsIpAddress(url.host);
    for (const Cookie& stored : box.cookies) {
        if (url.host.size() >= stored.domain.size() && url.path.size() >= stored.path.size() &&
            (!stored.secure || url.secure) && DomainMatchesWithIp(url.host, stored.domain, hostIsIp) &&
            PathMatches(url.path, stored.path)) {
            matches.push_back(&stored);
        }
    }
    if (matches.size() <= 1) return;
    std::stable_sort(matches.begin(), matches.end(), [](const Cookie* left, const Cookie* right) { return left->path.size() > right->path.size(); });
    for (auto run = matches.begin(); run != matches.end();) {
        const auto end = std::find_if(run, matches.end(), [&](const Cookie* match) { return match->path.size() != (*run)->path.size(); });
        std::rotate(run, run + 1, end);
        run = end;
    }
}

std::string g_urlScratch;
std::string g_cookieScratch;
std::string g_headerScratch;
std::vector<const Cookie*> g_matchesScratch;

}

std::optional<std::string> Http2CookieHeader(int cookieBoxId, std::string_view url) {
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    UrlView parsed{};
    if (!box || ParseUrlView(url, parsed) != 0) return std::nullopt;
    CollectMatches(*box, parsed, g_matchesScratch);
    if (g_matchesScratch.empty()) return std::nullopt;
    std::string result;
    FillCookieHeader(g_matchesScratch, result, 0);
    return result;
}

void Http2StoreResponseCookie(int cookieBoxId, std::string_view url, std::string_view cookie) {
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    UrlView parsed{};
    if (box && ParseUrlView(url, parsed) == 0) static_cast<void>(StoreCookie(*box, parsed, cookie, Now()));
}

void Http2AddCookieBox(int cookieBoxId) {
    std::lock_guard lock(g_cookiesMutex);
    g_cookieBoxes.try_emplace(cookieBoxId);
}

bool Http2HasCookieBox(int cookieBoxId) {
    std::lock_guard lock(g_cookiesMutex);
    return FindBox(cookieBoxId) != nullptr;
}

void Http2ForgetCookies(int cookieBoxId) {
    std::lock_guard lock(g_cookiesMutex);
    g_cookieBoxes.erase(cookieBoxId);
}

void Http2FlushCookies(int cookieBoxId) {
    std::lock_guard lock(g_cookiesMutex);
    const auto box = g_cookieBoxes.find(cookieBoxId);
    if (box != g_cookieBoxes.end()) {
        box->second.cookies.clear();
        box->second.domainCounts.clear();
        box->second.currentInuseSize = 0;
        box->second.earliestExpiry = NEVER;
    }
}

namespace {

bool ReadCookieTextLoop(const char* cookie, std::size_t length, std::string& host) {
    constexpr std::size_t Page = 4096;
    host.clear();
    for (std::size_t done = 0; done < length;) {
        const std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(cookie) + done;
        const std::size_t step = std::min(Page - (addr & (Page - 1)), length - done);
        host.resize(done + step);
        if (Http2Guest::CopyIn(host.data() + done, cookie + done, step)) {
            if (const void* nul = std::memchr(host.data() + done, '\0', step)) {
                host.resize(static_cast<const char*>(nul) - host.data());
                return true;
            }
            done += step;
            continue;
        }
        if (step == 1) {
            host.clear();
            return false;
        }
        for (std::size_t i = 0; i < step; ++i) {
            char ch = '\0';
            if (!Http2Guest::CopyIn(&ch, cookie + done + i, 1)) {
                host.clear();
                return false;
            }
            if (ch == '\0') {
                host.resize(done + i);
                return true;
            }
            host[done + i] = ch;
        }
        done += step;
    }
    return true;
}

bool ReadCookieText(const char* cookie, std::size_t length, std::string& host) {
    const int savedErrno = errno;
    const bool ok = ReadCookieTextLoop(cookie, length, host);
    errno = savedErrno;
    return ok;
}

}

extern "C" {

int APS5_VABI sceHttp2AddCookie(int cookieBoxId, const char* url, const char* cookie, std::size_t cookieLength) {
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    if (!box) return ERROR_INVALID_ID;
    if (!url || !cookie || cookieLength == 0) return ERROR_INVALID_VALUE;
    if (!CopyUrl(url, g_urlScratch)) return ERROR_INVALID_VALUE;
    UrlView parsed{};
    if (const int result = ParseUrlView(g_urlScratch, parsed); result != 0) return result;
    if (!ReadCookieText(cookie, cookieLength, g_cookieScratch)) return ERROR_INVALID_VALUE;
    return StoreCookie(*box, parsed, g_cookieScratch, Now());
}

int APS5_VABI sceHttp2GetCookie(int cookieBoxId, const char* url, char* cookie, std::size_t* required, std::size_t prepared) {
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    if (!box) return ERROR_INVALID_ID;
    if (!url) return ERROR_INVALID_VALUE;
    if (!CopyUrl(url, g_urlScratch)) return ERROR_INVALID_VALUE;
    UrlView parsed{};
    if (const int result = ParseUrlView(g_urlScratch, parsed); result == ERROR_REJECTED) return ERROR_NOT_FOUND;
    else if (result != 0) return result;
    CollectMatches(*box, parsed, g_matchesScratch);
    if (g_matchesScratch.empty()) return ERROR_NOT_FOUND;
    if (!cookie && !required) return ERROR_INVALID_VALUE;
    FillCookieHeader(g_matchesScratch, g_headerScratch, HEADER_SLACK);
    const std::size_t size = g_headerScratch.size() + HEADER_SLACK;
    if (!cookie) return Http2Guest::Store(required, size) ? 0 : ERROR_INVALID_VALUE;
    if (prepared < size) {
        if (prepared != 0 && !Http2Guest::Store(cookie, '\0')) return ERROR_INVALID_VALUE;
        return ERROR_OUT_OF_SIZE;
    }
    std::size_t previousRequired = 0;
    if (required) {
        if (!Http2Guest::CopyIn(&previousRequired, required, sizeof(previousRequired)) ||
            !Http2Guest::Store(required, previousRequired)) {
            return ERROR_INVALID_VALUE;
        }
    }
    g_headerScratch.append({'\0', ' ', '\0'});
    if (!Http2Guest::CopyOut(cookie, g_headerScratch.data(), size)) return ERROR_INVALID_VALUE;
    if (required && !Http2Guest::Store(required, size)) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttp2GetCookieStats(int cookieBoxId, Http2CookieStats* stats) {
    std::lock_guard lock(g_cookiesMutex);
    if (!stats) return ERROR_INVALID_VALUE;
    Http2CookieStats out{};
    if (!Http2Guest::CopyIn(&out, stats, sizeof(out))) return ERROR_INVALID_VALUE;
    CookieBox* box = FindBox(cookieBoxId);
    if (!box) return ERROR_INVALID_ID;
    RemoveExpired(*box, Now());
    out.currentInuseSize = InuseSize(*box);
    out.currentInuseNum = static_cast<std::uint32_t>(box->cookies.size());
    out.maxInuseSize = box->maxInuseSize;
    out.maxInuseNum = box->maxInuseNum;
    out.removedNum = box->removedNum;
    if (!Http2Guest::CopyOut(stats, &out, sizeof(out))) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttp2SetCookieMaxNum(int cookieBoxId, std::uint32_t num) {
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    if (!box) return ERROR_INVALID_ID;
    box->maxNum = num;
    return 0;
}

int APS5_VABI sceHttp2SetCookieMaxNumPerDomain(int cookieBoxId, std::uint32_t num) {
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    if (!box) return ERROR_INVALID_ID;
    box->maxNumPerDomain = num;
    return 0;
}

int APS5_VABI sceHttp2SetCookieMaxSize(int cookieBoxId, std::uint32_t size) {
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    if (!box) return ERROR_INVALID_ID;
    box->maxSize = size;
    return 0;
}

}

namespace {

constexpr int ERROR_OUT_OF_MEMORY = static_cast<int>(0x817B1022);
constexpr std::size_t MAX_URL_LENGTH = 65536;
constexpr std::array<std::uint8_t, 8> COOKIE_EXPORT_MAGIC{'A', 'P', 'S', '5', 'H', '2', 'C', 1};
constexpr std::size_t COOKIE_EXPORT_HEADER_BYTES = COOKIE_EXPORT_MAGIC.size() + 4;
constexpr std::size_t COOKIE_RECORD_MIN_BYTES = 27;
constexpr std::size_t MAX_IMPORT_BLOB_SIZE = 64u * 1024u * 1024u;

bool ReadGuestBlob(const void* source, std::size_t length, std::vector<std::uint8_t>& host) {
    constexpr std::size_t Chunk = 64 * 1024;
    const auto* bytes = static_cast<const std::uint8_t*>(source);
    host.clear();
    for (std::size_t done = 0; done < length;) {
        const std::size_t step = std::min(Chunk, length - done);
        host.resize(done + step);
        if (!Http2Guest::CopyIn(host.data() + done, bytes + done, step)) return false;
        done += step;
    }
    return true;
}

void AppendU32(std::vector<std::uint8_t>& output, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) output.push_back(static_cast<std::uint8_t>(value >> shift));
}

void AppendU64(std::vector<std::uint8_t>& output, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) output.push_back(static_cast<std::uint8_t>(value >> shift));
}

void AppendString(std::vector<std::uint8_t>& output, const std::string& text) {
    AppendU32(output, static_cast<std::uint32_t>(text.size()));
    output.insert(output.end(), text.begin(), text.end());
}

bool Take(std::vector<std::uint8_t>::const_iterator& cursor, std::vector<std::uint8_t>::const_iterator end, void* destination, std::size_t bytes) {
    if (static_cast<std::size_t>(end - cursor) < bytes) return false;
    std::memcpy(destination, &*cursor, bytes);
    cursor += static_cast<std::ptrdiff_t>(bytes);
    return true;
}

bool TakeU32(std::vector<std::uint8_t>::const_iterator& cursor, std::vector<std::uint8_t>::const_iterator end, std::uint32_t& value) {
    value = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        std::uint8_t byte = 0;
        if (!Take(cursor, end, &byte, 1)) return false;
        value |= static_cast<std::uint32_t>(byte) << shift;
    }
    return true;
}

bool TakeU64(std::vector<std::uint8_t>::const_iterator& cursor, std::vector<std::uint8_t>::const_iterator end, std::uint64_t& value) {
    value = 0;
    for (int shift = 0; shift < 64; shift += 8) {
        std::uint8_t byte = 0;
        if (!Take(cursor, end, &byte, 1)) return false;
        value |= static_cast<std::uint64_t>(byte) << shift;
    }
    return true;
}

bool TakeString(std::vector<std::uint8_t>::const_iterator& cursor, std::vector<std::uint8_t>::const_iterator end, std::string& text) {
    std::uint32_t length = 0;
    if (!TakeU32(cursor, end, length)) return false;
    if (static_cast<std::size_t>(end - cursor) < length) return false;
    if (length == 0) {
        text.clear();
        return true;
    }
    text.assign(reinterpret_cast<const char*>(&*cursor), length);
    cursor += static_cast<std::ptrdiff_t>(length);
    return true;
}

std::vector<std::uint8_t> ExportBlob(const CookieBox& box) {
    std::vector<std::uint8_t> output(COOKIE_EXPORT_MAGIC.begin(), COOKIE_EXPORT_MAGIC.end());
    AppendU32(output, static_cast<std::uint32_t>(box.cookies.size()));
    for (const Cookie& cookie : box.cookies) {
        AppendString(output, cookie.name);
        AppendString(output, cookie.value);
        AppendString(output, cookie.domain);
        AppendString(output, cookie.path);
        output.push_back(cookie.hasValue ? 1 : 0);
        output.push_back(cookie.secure ? 1 : 0);
        const bool hasExpiry = cookie.expiry != NEVER;
        output.push_back(hasExpiry ? 1 : 0);
        const std::uint64_t seconds = hasExpiry && cookie.expiry > 0 ? static_cast<std::uint64_t>(cookie.expiry) : 0;
        AppendU64(output, seconds);
    }
    return output;
}

bool ImportBlob(const std::vector<std::uint8_t>& input, std::vector<Cookie>& cookies) {
    auto cursor = input.begin();
    const auto end = input.end();
    if (static_cast<std::size_t>(end - cursor) < COOKIE_EXPORT_HEADER_BYTES) return false;
    if (!std::equal(COOKIE_EXPORT_MAGIC.begin(), COOKIE_EXPORT_MAGIC.end(), cursor)) return false;
    cursor += static_cast<std::ptrdiff_t>(COOKIE_EXPORT_MAGIC.size());
    std::uint32_t count = 0;
    if (!TakeU32(cursor, end, count)) return false;
    if (count > static_cast<std::size_t>(end - cursor) / COOKIE_RECORD_MIN_BYTES) return false;
    cookies.clear();
    cookies.reserve(count);
    std::set<std::tuple<std::string, std::string, std::string>> seen;
    for (std::uint32_t index = 0; index < count; ++index) {
        Cookie cookie{};
        if (!TakeString(cursor, end, cookie.name) || !TakeString(cursor, end, cookie.value) ||
            !TakeString(cursor, end, cookie.domain) || !TakeString(cursor, end, cookie.path)) {
            return false;
        }
        std::uint8_t hasValue = 0;
        std::uint8_t secure = 0;
        std::uint8_t hasExpiry = 0;
        std::uint64_t seconds = 0;
        if (!Take(cursor, end, &hasValue, 1) || !Take(cursor, end, &secure, 1) || !Take(cursor, end, &hasExpiry, 1) ||
            hasValue > 1 || secure > 1 || hasExpiry > 1 || !TakeU64(cursor, end, seconds)) {
            return false;
        }
        if (hasValue == 0 && !cookie.value.empty()) return false;
        if (cookie.name.empty() && cookie.value.empty()) return false;
        if (cookie.domain.empty() || cookie.domain.size() > MAX_URL_LENGTH) return false;
        if (cookie.path.empty() || cookie.path.front() != '/') return false;
        cookie.domain = LowerCopy(cookie.domain);
        if (!seen.emplace(cookie.name, cookie.domain, cookie.path).second) return false;
        cookie.keyHash = CookieKeyHash(cookie.name, cookie.domain, cookie.path);
        cookie.hasValue = hasValue != 0;
        cookie.secure = secure != 0;
        if (hasExpiry == 0) {
            cookie.expiry = NEVER;
        } else {
            cookie.expiry = seconds > static_cast<std::uint64_t>(NEVER) ? NEVER : static_cast<std::int64_t>(seconds);
        }
        cookies.push_back(std::move(cookie));
    }
    return cursor == end;
}

}

extern "C" {

int APS5_VABI sceHttp2CookieExport(int cookieBoxId, void* buffer, std::size_t size, std::size_t* requiredSize) {
    std::vector<std::uint8_t> blob;
    {
        std::lock_guard lock(g_cookiesMutex);
        CookieBox* box = FindBox(cookieBoxId);
        if (!box) return ERROR_INVALID_ID;
        if (!requiredSize) return ERROR_INVALID_VALUE;
        RemoveExpired(*box, Now());
        try {
            blob = ExportBlob(*box);
        } catch (const std::bad_alloc&) {
            return ERROR_OUT_OF_MEMORY;
        }
    }
    const std::size_t required = blob.size();
    if (!Http2Guest::Store(requiredSize, required)) return ERROR_INVALID_VALUE;
    if (!buffer) return 0;
    if (size < required) return ERROR_OUT_OF_SIZE;
    return Http2Guest::CopyOut(buffer, blob.data(), required) ? 0 : ERROR_INVALID_VALUE;
}

int APS5_VABI sceHttp2CookieImport(int cookieBoxId, const void* buffer, std::size_t size) {
    {
        std::lock_guard lock(g_cookiesMutex);
        if (!FindBox(cookieBoxId)) return ERROR_INVALID_ID;
    }
    if (!buffer || size < COOKIE_EXPORT_HEADER_BYTES) return ERROR_INVALID_VALUE;
    if (size > MAX_IMPORT_BLOB_SIZE) return ERROR_OUT_OF_SIZE;
    std::vector<std::uint8_t> input;
    std::vector<Cookie> cookies;
    try {
        if (!ReadGuestBlob(buffer, size, input)) return ERROR_INVALID_VALUE;
        if (!ImportBlob(input, cookies)) return ERROR_INVALID_VALUE;
    } catch (const std::bad_alloc&) {
        return ERROR_OUT_OF_MEMORY;
    }
    const std::int64_t now = Now();
    cookies.erase(std::remove_if(cookies.begin(), cookies.end(), [&](const Cookie& cookie) { return cookie.expiry <= now; }), cookies.end());
    std::lock_guard lock(g_cookiesMutex);
    CookieBox* box = FindBox(cookieBoxId);
    if (!box) return ERROR_INVALID_ID;
    const std::uint32_t maxNum = std::max<std::uint32_t>(box->maxNum, 1);
    const std::uint32_t maxNumPerDomain = std::max<std::uint32_t>(box->maxNumPerDomain, 1);
    if (cookies.size() > maxNum) return ERROR_OUT_OF_SIZE;
    std::unordered_map<std::string, std::size_t> perDomain;
    std::size_t inuseSize = 0;
    std::int64_t earliestExpiry = NEVER;
    try {
        for (const Cookie& cookie : cookies) {
            if (box->maxSize == 0 || PairSize(cookie) > box->maxSize) return ERROR_OUT_OF_SIZE;
            if (++perDomain[cookie.domain] > maxNumPerDomain) return ERROR_OUT_OF_SIZE;
            inuseSize += StoredSize(cookie);
            if (cookie.expiry < earliestExpiry) earliestExpiry = cookie.expiry;
        }
    } catch (const std::bad_alloc&) {
        return ERROR_OUT_OF_MEMORY;
    }
    box->cookies = std::move(cookies);
    box->domainCounts = std::move(perDomain);
    box->currentInuseSize = inuseSize;
    box->earliestExpiry = earliestExpiry;
    box->removedNum = 0;
    box->maxInuseSize = inuseSize;
    box->maxInuseNum = static_cast<std::uint32_t>(box->cookies.size());
    return 0;
}

}
