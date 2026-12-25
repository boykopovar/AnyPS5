#include "prx/libSceHttp/include/Http.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

constexpr int NotFound = static_cast<int>(0x80431025u);
constexpr int InvalidId = static_cast<int>(0x80431100u);
constexpr int OutOfSize = static_cast<int>(0x80431104u);
constexpr int InvalidValue = static_cast<int>(0x804311FEu);
constexpr int InvalidDomain = static_cast<int>(0x804321FEu);
constexpr int InvalidUrl = static_cast<int>(0x80433060u);

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "%s\n", what);
    std::abort();
}

int AddResult(int context, const char* url, const char* cookie) {
    return sceHttpAddCookie(context, url, cookie, std::strlen(cookie));
}

void Add(int context, const char* url, const char* cookie) {
    Require(AddResult(context, url, cookie) == 0, cookie);
}

std::string Get(int context, const char* url) {
    std::size_t required = 0;
    Require(sceHttpGetCookie(context, url, nullptr, &required, 0) == 0 && required >= 4, url);
    std::string header(required, 'x');
    std::size_t written = 0;
    Require(sceHttpGetCookie(context, url, header.data(), &written, header.size()) == 0 && written == required, url);
    Require(header.ends_with(std::string("\0 \0", 3)), "the header ends with a terminator, a space and a terminator");
    header.resize(required - 3);
    return header;
}

bool Missing(int context, const char* url) {
    std::size_t required = 7;
    return sceHttpGetCookie(context, url, nullptr, &required, 0) == NotFound && required == 7;
}

HttpCookieStats Stats(int context) {
    HttpCookieStats stats;
    std::memset(&stats, 0xAB, sizeof(stats));
    Require(sceHttpGetCookieStats(context, &stats) == 0 && stats.reserved == 0xABABABABu, "stats are read without touching bytes 12-15");
    return stats;
}

int Init() {
    const int context = sceHttpInit_nid_postfix(0, 0, 0x10000);
    Require(context > 0, "init");
    return context;
}

void CheckErrors() {
    HttpCookieStats stats{};
    std::size_t required = 0;
    Require(sceHttpAddCookie(1, "http://a.test/", "a=1", 3) == InvalidId, "adding before init");
    Require(sceHttpGetCookie(1, "http://a.test/", nullptr, &required, 0) == InvalidId, "reading before init");
    Require(sceHttpSetCookieMaxNum(1, 1) == InvalidId, "a limit before init");
    Require(sceHttpGetCookieStats(1, &stats) == InvalidId, "stats before init");
    Require(sceHttpCookieExport(1, nullptr, 0, &required) == InvalidId, "export before init");
    Require(sceHttpCookieImport(1, nullptr, 0) == InvalidId, "import before init");
    Require(sceHttpCookieFlush(1) == InvalidId && sceHttpCookieFlush(0) == InvalidId, "flushing before init");
    const int context = Init();
    Require(AddResult(context + 1000, "http://a.test/", "a=1") == InvalidId, "an unknown context");
    Require(sceHttpSetCookieMaxNumPerDomain(context + 1000, 1) == InvalidId, "a limit on an unknown context");
    Require(sceHttpAddCookie(context, nullptr, "a=1", 3) == InvalidValue, "a null url");
    Require(sceHttpAddCookie(context, "http://a.test/", nullptr, 0) == InvalidValue, "a null cookie");
    Require(sceHttpAddCookie(context, "http://a.test/", reinterpret_cast<const char*>(0x10), 3) == InvalidValue, "an unmapped cookie");
    Require(AddResult(context, "http://a.test/", "") == InvalidValue, "an empty cookie");
    Require(AddResult(context, "http://[a.test/", "a=1") == InvalidUrl, "a broken host");
    Require(AddResult(context, "http:///x", "a=1") == InvalidDomain, "a url without a host");
    Require(sceHttpGetCookieStats(context, nullptr) == InvalidValue, "null stats");
    Require(Missing(context, "http://a.test/"), "an empty store has no cookie");
    Require(sceHttpGetCookie(context, "http://a.test/", nullptr, nullptr, 0) == NotFound, "no match comes before the missing outputs");
    Add(context, "http://a.test/", "a=1");
    Require(sceHttpGetCookie(context, "http://a.test/", nullptr, nullptr, 0) == InvalidValue, "no output at all");
    Require(sceHttpGetCookie(context, "http://a.test/", nullptr, &required, 0) == 0 && required == 6, "required counts the string and three bytes");
    char small[5] = {'x', 'x', 'x', 'x', 'x'};
    required = 9;
    Require(sceHttpGetCookie(context, "http://a.test/", small, &required, 3) == OutOfSize && required == 9 && small[0] == '\0' && small[1] == 'x', "a short buffer");
    Add(context, "http://a.test/", "b=2");
    char partial[7] = {'x', 'x', 'x', 'x', 'x', 'x', 'x'};
    Require(sceHttpGetCookie(context, "http://a.test/", partial, &required, 6) == OutOfSize && std::strcmp(partial, "b=2") == 0, "the cookies that fit are written");
    Require(sceHttpTerm_nid_postfix(context) == 0, "term");
    Require(sceHttpGetCookieStats(context, &stats) == InvalidId, "stats after term");
    Require(sceHttpCookieFlush(context) == InvalidId, "flushing after term");
}

void CheckMatching(int context) {
    Add(context, "http://www.example.com/docs/index.html", "sid=31d4d96e407aad42");
    Add(context, "http://www.example.com/docs/index.html", "lang=en-US; Path=/; Domain=example.com");
    Add(context, "https://www.example.com/", "token=abc; Secure; HttpOnly");
    Add(context, "http://www.example.com/docs/a", "deep=1; Path=/docs/a");
    Require(Get(context, "http://www.example.com/docs/a") == "deep=1; sid=31d4d96e407aad42; lang=en-US", "longer paths come first");
    Require(Get(context, "http://www.example.com/docs") == "lang=en-US", "the default path keeps its slash");
    Require(Get(context, "http://www.example.com/") == "lang=en-US", "secure cookies need an https url");
    Require(Get(context, "https://www.example.com/") == "token=abc; lang=en-US", "an https url gets secure cookies");
    Require(Get(context, "HTTPS://www.example.com/") == "token=abc; lang=en-US", "the scheme compares without case");
    Require(Get(context, "http://example.com/") == "lang=en-US", "domain cookies reach the parent domain");
    Require(Get(context, "http://sub.www.example.com/docs/") == "sid=31d4d96e407aad42; lang=en-US", "cookies without a domain reach subdomains");
    Require(Missing(context, "http://badexample.com/"), "domain matching works on labels");
    Require(Get(context, "http://WWW.Example.COM/docs/a?x=1").starts_with("deep=1"), "hosts compare without case");
    Add(context, "http://p.test/", "px=1; Path=/docs");
    Require(Get(context, "http://p.test/docsx") == "px=1", "a path is a plain prefix");
    Add(context, "ftp://f.test/", "f=1");
    Require(Get(context, "ftp://f.test/") == "f=1", "any scheme stores and reads cookies");
    Add(context, "http://nv.test/", "novalue");
    Add(context, "http://nv.test/", "=1");
    Require(Get(context, "http://nv.test/") == "1; novalue", "a cookie may lack a name or a value");
    Add(context, "http://nv.test/", "novalue=2");
    Require(Stats(context).cookieCount == 8 && Get(context, "http://nv.test/") == "novalue=2; 1", "a value replaces a cookie without one");
    for (const char* cookie : {"x1=1", "x2=1", "x3=1", "x4=1", "x5=1"}) Add(context, "http://o.test/", cookie);
    Require(Get(context, "http://o.test/") == "x2=1; x3=1; x4=1; x5=1; x1=1", "paths of equal length follow the store order");
    Add(context, "http://o.test/", "x2=2");
    Require(Get(context, "http://o.test/") == "x3=1; x4=1; x5=1; x2=2; x1=1", "a replaced cookie moves");
    Add(context, "http://www.example.com/docs/index.html", "sid=gone; Max-Age=0");
    Add(context, "http://www.example.com/", "lang=x; Domain=.Example.com; Expires=Sun, 06 Nov 1994 08:49:37 GMT");
    Require(Get(context, "http://www.example.com/docs/") == "lang=en-US", "Max-Age=0 deletes, another domain spelling does not");
    Add(context, "http://www.example.com/", "lang=x; Domain=example.com; Expires=Sun, 06 Nov 1994 08:49:37 GMT");
    Require(Missing(context, "http://www.example.com/docs/"), "a past date deletes the same spelling");
    Add(context, "http://e.test/", "keep=1; Expires=Wed, 09 Jun 2099 10:18:14 GMT");
    Add(context, "http://e.test/", "rfc850=1; expires=Wednesday, 09-Jun-99 10:18:14 GMT");
    Add(context, "http://e.test/", "asctime=1; Expires=Thu Jan  1 00:00:01 1970");
    Add(context, "http://e.test/", "late=1; Max-Age=86400; Expires=Thu, 01 Jan 1970 00:00:01 GMT");
    Add(context, "http://e.test/", "bad=1; Expires=Feb 31 2099 10:00:00");
    Require(Get(context, "http://e.test/") == "late=1; bad=1; keep=1", "expiry dates and Max-Age");
    Add(context, "http://e.test/", "huge=1; Max-Age=10000000000");
    Add(context, "http://e.test/", "huger=1; Max-Age=99999999999999999999999999");
    Add(context, "http://e.test/", "far=1; Expires=Fri, 31 Dec 9999 23:59:59 GMT");
    Add(context, "http://e.test/", "early=1; Expires=Mon, 01 Jan 1601 00:00:00 GMT");
    Require(Get(context, "http://e.test/") == "late=1; bad=1; huge=1; huger=1; far=1; keep=1", "expiries beyond the clock range saturate");
    Require(sceHttpAddCookie(context, "http://c.test/", "cut=1234; Path=/x", 8) == 0, "the length bounds the cookie");
    Require(Get(context, "http://c.test/") == "cut=1234", "only the given length is parsed");
    Require(sceHttpAddCookie(context, "http://terminator.test/", "short=1", 4096) == 0, "a length past the terminator");
    Require(Get(context, "http://terminator.test/") == "short=1", "the cookie ends at its terminator");
    Require(sceHttpCookieFlush(context) == 0 && Stats(context).cookieCount == 0, "flush empties the store");
}

void CheckDomains(int context) {
    Require(AddResult(context, "http://www.example.com/", "x=1; Domain=other.com") == InvalidDomain, "a domain the host does not end with");
    Require(AddResult(context, "http://www.d.com/", "x=1; Domain=sub.www.d.com") == InvalidDomain, "a subdomain of the host");
    Require(AddResult(context, "http://www.d.com/", "x=1; Domain=com") == InvalidValue, "a top-level domain");
    Require(AddResult(context, "http://www.d.com/", "x=1; Domain=.com") == InvalidValue, "a dotted top-level domain");
    Require(AddResult(context, "http://www.d.test/", "x=1; Domain=d.test") == InvalidValue, "two labels outside the generic domains");
    Require(AddResult(context, "http://www.r.test/", "x=1; Domain=.r.test") == InvalidValue, "two dotted labels outside the generic domains");
    Require(AddResult(context, "http://www.d.de/", "x=1; Domain=d.de") == InvalidValue, "two labels under a country domain");
    Require(Stats(context).cookieCount == 0, "refused domains store nothing");
    Add(context, "http://www.d.com/", "a=1; Domain=d.com");
    Add(context, "http://www.e.org/", "b=1; Domain=.e.org");
    Add(context, "http://a.x.d.test/", "c=1; Domain=x.d.test");
    Add(context, "http://www.d.co.uk/", "d=1; Domain=d.co.uk");
    Require(Get(context, "http://d.com/") == "a=1" && Get(context, "http://e.org/") == "b=1", "two labels under a generic domain");
    Require(Get(context, "http://x.d.test/") == "c=1" && Get(context, "http://d.co.uk/") == "d=1", "three labels elsewhere");
    Add(context, "http://x.www.m.com/", "m=1; Domain=m.com");
    Add(context, "http://x.www.m.com/", "host=1");
    Add(context, "http://x.www.m.com/", "w=1; Domain=www.m.com");
    Add(context, "http://x.www.m.com/", "m2=1; Domain=.m.com");
    Require(Get(context, "http://x.www.m.com/") == "host=1; w=1; m2=1; m=1", "the most specific domain comes first");
    Add(context, "http://x.www.m.com/deep/", "deep=1; Domain=m.com");
    Require(Get(context, "http://x.www.m.com/deep/").starts_with("deep=1; host=1"), "a longer path still comes first");
    const std::uint64_t before = Stats(context).usedBytes;
    Add(context, "http://www.z.com/", "a=1; Domain=z.com");
    Add(context, "http://www.z.com/", "b=1");
    Require(Stats(context).usedBytes == before + 13 + 17, "the stats size counts the domain without its dot");
}

void CheckLimits(int context) {
    Add(context, "http://s.test/", "a=1");
    const HttpCookieStats one = Stats(context);
    Require(one.usedBytes == 14 && one.cookieCount == 1 && one.peakUsedBytes == 14 && one.peakCookieCount == 1 && one.evictedCookieCount == 0, "a cookie counts its domain and path");
    Require(sceHttpSetCookieMaxNum(context, 0) == 0 && Stats(context).cookieCount == 0 && Stats(context).evictedCookieCount == 0, "a setter empties the store without evicting");
    Require(Stats(context).peakUsedBytes == 14 && Stats(context).peakCookieCount == 1, "a setter keeps the peaks");
    Require(sceHttpSetCookieMaxNum(context, 3000) == 0, "the total limit back to its default");
    const std::string fits = "n=" + std::string(4095, 'v');
    const std::string over = "n=" + std::string(4096, 'v');
    Add(context, "http://l.test/", fits.c_str());
    Require(AddResult(context, "http://l.test/", over.c_str()) == OutOfSize, "the default size limit is 4096");
    Require(sceHttpSetCookieMaxSize(context, 0) == 0 && AddResult(context, "http://l.test/", "a=1") == OutOfSize, "a size limit of 0 refuses every cookie");
    Require(sceHttpSetCookieMaxSize(context, 4096) == 0, "the size limit back to its default");
    Require(sceHttpAddCookie(context, "http://h.test/", (fits + "; Path=/" + std::string(504, 'p')).c_str(), fits.size() + 512) == 0, "a stored size of 4612 fits");
    Require(AddResult(context, "http://h.test/", (fits + "; Path=/" + std::string(505, 'p')).c_str()) == OutOfSize, "a stored size over the size limit plus 516");
    Require(sceHttpSetCookieMaxSize(context, 10) == 0 && AddResult(context, "http://h.test/", ("a=; Path=/" + std::string(999, 'p')).c_str()) == OutOfSize, "a long path refuses even an empty cookie");
    Require(sceHttpSetCookieMaxSize(context, 4096) == 0, "the size limit back again");
    for (int index = 0; index < 410; ++index) {
        const std::string host = "http://h" + std::to_string(100 + index / 50) + ".test/";
        const std::string name = "c" + std::to_string(100 + index);
        Add(context, host.c_str(), (name + "=" + std::string(index == 409 ? 101 : 181, 'v')).c_str());
    }
    Require(Stats(context).usedBytes == 81920 && Stats(context).cookieCount == 410 && Stats(context).evictedCookieCount == 0, "81920 bytes fit by default");
    Add(context, "http://h200.test/", "x=1");
    Require(Stats(context).cookieCount == 401 && Stats(context).evictedCookieCount == 10 && Missing(context, "http://h100.test/") == false, "past 81920 bytes the 10 oldest go");
    Require(Get(context, "http://h200.test/") == "x=1" && Get(context, "http://h100.test/").find("c109=") == std::string::npos && Get(context, "http://h100.test/").find("c110=") != std::string::npos, "the new cookie stays");
    Require(sceHttpSetCookieMaxNumPerDomain(context, 50) == 0, "a fresh store");
    for (int index = 0; index <= 50; ++index) Add(context, "http://m.test/", ("c" + std::to_string(index) + "=1").c_str());
    Require(Stats(context).cookieCount == 50 && Stats(context).evictedCookieCount == 11, "the default per-domain limit is 50");
    Require(Get(context, "http://m.test/").find("c0=1") == std::string::npos, "the oldest cookie of the domain goes");
    Require(sceHttpSetCookieMaxNumPerDomain(context, 50) == 0, "the per-domain limit stays at its default");
    for (int host = 0; host < 61; ++host) {
        for (int index = 0; index < 50 && host * 50 + index <= 3000; ++index) Add(context, ("http://h" + std::to_string(host) + ".test/").c_str(), ("c" + std::to_string(index) + "=1").c_str());
    }
    Require(Stats(context).cookieCount == 2991 && Stats(context).evictedCookieCount == 21, "over 3000 cookies the 10 oldest go");
    Require(Get(context, "http://h0.test/").find("c9=1") == std::string::npos && Get(context, "http://h0.test/").find("c10=1") != std::string::npos, "the evicted cookies are the oldest");
    Require(sceHttpSetCookieMaxNumPerDomain(context, 2) == 0, "per-domain limit");
    Add(context, "http://n.test/", "a=1");
    Add(context, "http://n.test/", "b=1");
    Require(Get(context, "http://n.test/") == "b=1; a=1", "two cookies fit");
    Add(context, "http://n.test/", "c=1");
    Require(Get(context, "http://n.test/") == "b=1; c=1", "the oldest cookie goes even after a read");
    Add(context, "http://n.test/", "b=2");
    Add(context, "http://n.test/", "d=1");
    Require(Get(context, "http://n.test/") == "b=2; d=1", "a replaced cookie counts as new");
    Require(sceHttpSetCookieTotalMaxSize(context, 30) == 0, "total size limit");
    const std::uint32_t removed = Stats(context).evictedCookieCount;
    Add(context, "http://t.test/", "a=1");
    Add(context, "http://u.test/", "b=1");
    Add(context, "http://v.test/", "c=1");
    Require(Missing(context, "http://t.test/") && Missing(context, "http://u.test/") && Stats(context).usedBytes == 14 && Stats(context).evictedCookieCount == removed + 2, "fewer than 10 older cookies all go");
    Require(sceHttpSetCookieMaxNumPerDomain(context, 50) == 0 && sceHttpSetCookieTotalMaxSize(context, 100) == 0, "a total size of 100");
    for (int index = 1; index <= 7; ++index) Add(context, "http://t.test/", ("c" + std::to_string(index) + "=1").c_str());
    Require(Get(context, "http://t.test/") == "c7=1" && Stats(context).evictedCookieCount == removed + 8, "the seventh 15-byte cookie removes the six older ones");
    Require(sceHttpCookieFlush(context) == 0 && Stats(context).peakCookieCount == 3000, "flush keeps the peaks");
}

void AppendU32(std::vector<std::uint8_t>& blob, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) blob.push_back(static_cast<std::uint8_t>(value >> shift));
}

void AppendU64(std::vector<std::uint8_t>& blob, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) blob.push_back(static_cast<std::uint8_t>(value >> shift));
}

void AppendString(std::vector<std::uint8_t>& blob, const char* text) {
    AppendU32(blob, static_cast<std::uint32_t>(std::strlen(text)));
    blob.insert(blob.end(), text, text + std::strlen(text));
}

std::vector<std::uint8_t> BlobWithExpiry(std::uint64_t expiry) {
    std::vector<std::uint8_t> blob{'A', 'P', 'S', '5', 'C', 'K', '1', 0};
    blob.reserve(64);
    AppendU32(blob, 1);
    AppendString(blob, "x");
    AppendString(blob, "1");
    AppendString(blob, "a.test");
    AppendString(blob, "a.test");
    AppendString(blob, "/");
    blob.push_back(0);
    blob.push_back(1);
    AppendU64(blob, expiry);
    AppendU64(blob, 1);
    return blob;
}

void CheckExportImport() {
    const int source = Init();
    Add(source, "http://export.example.com/", "a=1; Domain=export.example.com; Path=/");
    Add(source, "https://secure.example.com/x", "b=2; Secure; Max-Age=3600; Path=/x");
    std::size_t required = 0;
    Require(sceHttpCookieExport(source, nullptr, 0, &required) == 0 && required > 12, "the export size");
    std::vector<std::uint8_t> blob(required, 0xAB);
    std::size_t written = 0;
    Require(sceHttpCookieExport(source, blob.data(), blob.size(), &written) == 0 && written == required, "the export");
    const int target = Init();
    Require(sceHttpCookieImport(target, blob.data(), blob.size()) == 0, "the import");
    Require(Get(target, "http://export.example.com/") == Get(source, "http://export.example.com/"), "an imported cookie");
    Require(Get(target, "https://secure.example.com/x") == Get(source, "https://secure.example.com/x"), "an imported secure cookie");
    Require(Stats(target).cookieCount == Stats(source).cookieCount, "the imported count");

    std::vector<std::uint8_t> small(required - 1);
    std::size_t needed = 0;
    Require(sceHttpCookieExport(source, small.data(), small.size(), &needed) == OutOfSize && needed == required, "a short export buffer");
    Require(sceHttpCookieExport(source, blob.data(), blob.size(), nullptr) == InvalidValue, "an export without its required size");
    errno = 71;
    Require(sceHttpCookieExport(source, blob.data(), blob.size(), reinterpret_cast<std::size_t*>(0x10)) == InvalidValue, "an unwritable required size");
    Require(errno == 71, "the export required size preserves errno");
    errno = 71;
    Require(sceHttpCookieExport(source, reinterpret_cast<void*>(0x10), blob.size(), &needed) == InvalidValue, "an unwritable export buffer");
    Require(errno == 71, "the export buffer preserves errno");

    Require(sceHttpCookieImport(target, nullptr, blob.size()) == InvalidValue, "an import without a buffer");
    Require(sceHttpCookieImport(target, blob.data(), blob.size() - 1) == InvalidValue, "a truncated import");
    Require(sceHttpCookieImport(target, blob.data(), std::numeric_limits<std::size_t>::max()) == OutOfSize, "an oversized import length");
    const auto hugeExpiry = BlobWithExpiry(std::numeric_limits<std::uint64_t>::max());
    const int expiryContext = Init();
    Require(sceHttpCookieImport(expiryContext, hugeExpiry.data(), hugeExpiry.size()) == 0, "an import with a huge expiry");
    Require(Get(expiryContext, "http://a.test/") == "x=1", "a huge expiry is clamped instead of overflowing");
    Require(sceHttpTerm_nid_postfix(expiryContext) == 0, "term the expiry context");
    auto corrupted = blob;
    corrupted[0] ^= 0xff;
    const std::string before = Get(target, "http://export.example.com/");
    Require(sceHttpCookieImport(target, corrupted.data(), corrupted.size()) == InvalidValue, "an import with a bad magic");
    Require(Get(target, "http://export.example.com/") == before, "a rejected import leaves the store alone");
    errno = 71;
    Require(sceHttpCookieImport(target, reinterpret_cast<const void*>(0x10), blob.size()) == InvalidValue, "an unreadable import buffer");
    Require(errno == 71, "the import buffer preserves errno");

    const int empty = Init();
    std::size_t emptySize = 0;
    Require(sceHttpCookieExport(empty, nullptr, 0, &emptySize) == 0 && emptySize == 12, "an empty export");
    std::vector<std::uint8_t> emptyBlob(emptySize);
    std::size_t emptyWritten = 0;
    Require(sceHttpCookieExport(empty, emptyBlob.data(), emptyBlob.size(), &emptyWritten) == 0 && emptyWritten == emptySize, "an empty export buffer");
    Require(sceHttpCookieImport(target, emptyBlob.data(), emptyBlob.size()) == 0, "an empty import");
    Require(Missing(target, "http://export.example.com/"), "an empty import clears the store");

    const int limited = Init();
    Require(sceHttpSetCookieMaxSize(limited, 0) == 0, "a zero cookie size limit");
    Require(sceHttpCookieImport(limited, blob.data(), blob.size()) == OutOfSize, "an import above the per-cookie size limit");
    Require(Stats(limited).cookieCount == 0, "a rejected size import leaves the store alone");

    const int same = Init();
    Add(same, "http://same.example.com/", "a=1");
    Add(same, "http://same.example.com/", "b=2");
    std::size_t sameSize = 0;
    Require(sceHttpCookieExport(same, nullptr, 0, &sameSize) == 0, "the same-domain export size");
    std::vector<std::uint8_t> sameBlob(sameSize);
    std::size_t sameWritten = 0;
    Require(sceHttpCookieExport(same, sameBlob.data(), sameBlob.size(), &sameWritten) == 0, "the same-domain export");
    const int perDomain = Init();
    Require(sceHttpSetCookieMaxNumPerDomain(perDomain, 1) == 0, "a one-cookie domain limit");
    Require(sceHttpCookieImport(perDomain, sameBlob.data(), sameBlob.size()) == OutOfSize, "an import above the per-domain limit");
    Require(Stats(perDomain).cookieCount == 0, "a rejected domain import leaves the store alone");

    const int full = Init();
    const int fullTarget = Init();
    for (const int id : {full, fullTarget}) {
        Require(sceHttpSetCookieMaxNum(id, 1) == 0, "a one-cookie limit");
        Require(sceHttpSetCookieTotalMaxSize(id, 26) == 0, "a one-cookie total size limit");
    }
    Add(full, "http://export.example.com/", "a=1; Domain=.export.example.com; Path=/");
    Require(Stats(full).cookieCount == 1 && Stats(full).usedBytes == 26, "a store filled to its limits");
    std::size_t fullSize = 0;
    Require(sceHttpCookieExport(full, nullptr, 0, &fullSize) == 0, "the full export size");
    std::vector<std::uint8_t> fullBlob(fullSize);
    std::size_t fullWritten = 0;
    Require(sceHttpCookieExport(full, fullBlob.data(), fullBlob.size(), &fullWritten) == 0, "the full export");
    Require(sceHttpCookieImport(fullTarget, fullBlob.data(), fullBlob.size()) == 0, "an import of a store filled to its limits");
    Require(Get(fullTarget, "http://export.example.com/") == "a=1", "a cookie imported from a full store");

    const int none = Init();
    Require(sceHttpSetCookieMaxNum(none, 0) == 0 && sceHttpSetCookieTotalMaxSize(none, 0) == 0, "zero store limits");
    Require(sceHttpCookieImport(none, emptyBlob.data(), emptyBlob.size()) == 0, "an empty import under zero limits");

    for (const int id : {source, target, empty, limited, same, perDomain, full, fullTarget, none}) Require(sceHttpTerm_nid_postfix(id) == 0, "term export/import context");
}

}

int main() {
    CheckErrors();
    const int context = Init();
    const int other = Init();
    CheckMatching(context);
    Add(other, "http://a.test/", "only=other");
    Require(Missing(context, "http://a.test/"), "contexts keep separate stores");
    const int domains = Init();
    CheckDomains(domains);
    const int limited = Init();
    CheckLimits(limited);
    CheckExportImport();
    Require(Get(other, "http://a.test/") == "only=other", "the other store is untouched");
    for (const int id : {limited, domains, other, context}) Require(sceHttpTerm_nid_postfix(id) == 0, "term");
    return 0;
}
