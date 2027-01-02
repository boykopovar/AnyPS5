#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::ElementTests;
using Dom::StyleSource;

struct Answers {
    std::string_view webKit610;
    std::string_view webKit613{webKit610};
    std::string_view webKit616{webKit613};

    std::string_view Expected() const {
        const WebKitVersion version = ProgramWebKitVersion();
        return version == WebKitVersion::V610 ? webKit610 : version == WebKitVersion::V613 ? webKit613 : webKit616;
    }
};

struct LinkCase {
    std::u16string_view address;
    std::u16string_view policy;
    std::string_view links;
    Answers answers;
};

struct PageCase {
    std::u16string_view address;
    std::u16string_view policy;
    std::u16string_view reportOnlyPolicy;
    std::u16string_view metaPolicy;
    std::u16string_view page;
    Answers answers;
};

struct BaseCase {
    std::u16string_view address;
    std::u16string_view policy;
    std::u16string_view page;
    Answers answers;
};

struct ScriptCase {
    std::u16string_view policy;
    Answers answers;
};

struct SingleScriptCase {
    std::u16string_view policy;
    std::u16string_view reportOnlyPolicy;
    std::u16string_view page;
    Answers answers;
};

struct EncodingCase {
    std::u16string_view encoding;
    Answers answers;
};

constexpr std::array Programs{0x05000000u, 0x08600000u, 0x09000000u};
constexpr std::u16string_view PageAddress = u"http://own.example/dir/page";
constexpr std::u16string_view FileAddress = u"file:///a/b.html";
constexpr std::u16string_view BlobAddress = u"blob:http://own.example/1";

constexpr std::u16string_view StyleElements = u"<style id=1>b{top:1px}</style><style id=2 nonce=abc>b{top:1px}</style><style id=3>b{top:1px} </style><style id=4></style><svg><style id=5>b{top:1px}</style><style id=6><!--x-->b{top:1px}</style></svg>";
constexpr std::u16string_view StyleAttributes = u"<p id=1 style='top:1px'><p id=2 style='top:1px '><p id=3 style='top:1px' nonce=abc><p id=4 nonce=abc style='top:1px'><p id=5 style=''><svg><g id=6 style='top:1px'/></svg>";
constexpr std::u16string_view Handlers = u"<p id=1 onclick=\"document.documentElement.id='ran'\"><p id=2 onclick=\"document.documentElement.id='ran' \"><p id=3 nonce=abc onclick=\"document.documentElement.id='ran'\">";
constexpr std::u16string_view LinksWithNonces = u"<link id=1 rel=stylesheet href=a><link id=2 rel=stylesheet href=a nonce=abc><link id=3 rel=stylesheet href=a nonce=' abc '><link id=4 rel=stylesheet href=a nonce=ABC><link id=5 rel=stylesheet href=a nonce=abc title='<Script'><link id=6 rel=stylesheet href=a nonce=abc nonce=abc>";
constexpr std::u16string_view ElementsWithNonces = u"<p id=1 nonce=abc><p id=2 nonce=''><p id=3 nonce=abc title='<script'><p id=4 nonce=abc nonce=x><svg><g id=5 nonce=abc /></svg><math id=6 nonce=abc></math><script id=7 nonce=abc type=x></script><script id=8 nonce=abc type=x title='<StYle>'></script><script id=9 nonce=abc type=x x<script=1></script><noscript></noscript>";
constexpr std::u16string_view SandboxedElements = u"<noscript id=1><i id=2></i></noscript><form id=3></form><p id=4 onclick=\"document.documentElement.id='ran'\">";
constexpr std::u16string_view LinksToSelf = u"<link id=1 rel=stylesheet href=a><link id=2 rel=stylesheet href=https://own.example/><link id=3 rel=stylesheet href=data:,x>";
constexpr std::u16string_view LinkMovedWithBase = u"<a><p><link id=1 rel=stylesheet href=a><base href=https://a.example/></a>";

constexpr std::u16string_view Scripts[]{
    u"<script>document.documentElement.id='ran'</script>",
    u"<script nonce=abc>document.documentElement.id='ran'</script>",
    u"<script type=module>document.documentElement.id='ran'</script>",
    u"<script type=module nonce=abc>document.documentElement.id='ran'</script>",
    u"<script src=/a></script>",
    u"<script src=/a nonce=abc></script>",
    u"<script src=/a onerror=\"document.documentElement.id='ran'\"></script>",
    u"<script type=module src=/a onerror=\"document.documentElement.id='ran'\"></script>",
    u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE=\" onerror=\"document.documentElement.id='ran'\"></script>",
    u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE= sha256-ofzkNjhU/4iM/0uOeHXWAMJoI5BBKoz3mzfQsRFIsPo=\" onerror=\"document.documentElement.id='ran'\"></script>",
    u"<svg><script>document.documentElement.id='ran'</script></svg>",
    u"<svg><script href=/a onerror=\"document.documentElement.id='ran'\"></script></svg>",
};

constexpr LinkCase LinkCases[]{
    {u"http://own.example/dir/page", u"style-src own.example", "http://own.example/a https://own.example/a http://sub.own.example/ http://own.example:80/ http://own.example:81/ https://own.example:443/ https://own.example:80/ http://own.example:443/ HTTP://OWN.example/ ws://own.example/ data:text/css,b{} /a //own.example/x", {"1101010010011"}},
    {u"https://own.example/dir/page", u"style-src own.example", "http://own.example/a https://own.example/a wss://own.example/ https://own.example:8443/", {"0100"}},
    {u"http://own.example/dir/page", u"style-src *.own.example", "http://own.example/ http://sub.own.example/ http://a.b.own.example/ http://xown.example/ http://.own.example/", {"11101", "01101"}},
    {u"http://own.example/dir/page", u"style-src http://*", "http://a.example/ https://a.example/ http://a.example:81/ ws://a.example/ ftp://a.example/", {"11100", "11100", "11000"}},
    {u"http://own.example/dir/page", u"style-src http://*:80 https://*:*", "http://a.example/ https://a.example/ http://a.example:81/ https://a.example:81/", {"1111", "1111", "1101"}},
    {u"http://own.example/dir/page", u"style-src http:", "http://a.example:81/x https://a.example/ ws://a.example/ data:,x", {"1100"}},
    {u"http://own.example/dir/page", u"style-src ws:", "ws://a.example/ wss://a.example/ http://a.example/ https://a.example/ ftp://a.example/", {"10000", "10000", "11110"}},
    {u"http://own.example/dir/page", u"style-src wss:", "ws://a.example/ wss://a.example/ http://a.example/ https://a.example/", {"0100", "0100", "0101"}},
    {u"http://own.example/dir/page", u"style-src https: data: blob: ftp:", "http://a.example/ https://a.example/ data:,x blob:http://own.example/1 ftp://a.example/ file:///a", {"011110"}},
    {u"http://own.example/dir/page", u"style-src a.example:80 b.example:443 c.example:* d.example:8080 https://e.example http://f.example:443 http://g.example", "http://a.example/ https://a.example/ https://a.example:443/ http://b.example/ http://b.example:443/ https://b.example/ http://c.example:90/ http://d.example/ http://d.example:8080/ https://e.example/ https://e.example:80/ http://f.example/ https://f.example/ https://g.example/ https://g.example:444/", {"111011101100110"}},
    {u"http://own.example/dir/page", u"style-src ws://a.example:80 ws://b.example", "wss://a.example/ http://a.example/ https://a.example/ wss://b.example/ https://b.example/", {"00000", "00000", "11111"}},
    {u"http://own.example/dir/page", u"style-src 'self'", "http://own.example/a https://own.example/ https://own.example:443/ https://own.example:444/ ws://own.example/ wss://own.example/ http://own.example:81/ http://a.example/", {"11100000", "11100000", "11101100"}},
    {u"https://own.example:8443/x", u"style-src 'self'", "https://own.example:8443/ https://own.example/ http://own.example:8443/ wss://own.example:8443/ y", {"10001", "10001", "10011"}},
    {u"own+x://host/p", u"style-src 'self'", "own+x://host/a own+x://other/ https://host/ wss://host/ http://host/", {"10000", "00000", "00110"}},
    {u"about:blank", u"style-src 'self'", "http://own.example/ https://a.example/ data:,x", {"000", "000", "010"}},
    {u"about:blank", u"style-src * own.example", "http://own.example/ https://a.example/ data:,x file:///a", {"1100"}},
    {u"file:///a/b.html", u"style-src *", "file:///c http://a.example/ data:,x ws://a.example/ wss://a.example/ ftp://a.example/ byp:x", {"1101101", "1101101", "1101100"}},
    {u"http://own.example/dir/page", u"style-src *", "file:///c http://a.example/ data:,x blob:http://own.example/1 https://a.example:90/ ftp://a.example/", {"010010"}},
    {u"http://own.example/dir/page", u"style-src own.example/dir/ a.example/x%20y a.example/%C3%A9 a.example/%E9", "dir/a a /dir/a?q#f /dir /dir/ http://a.example/x%20y http://a.example/x http://a.example/x%20y/z http://a.example/%c3%a9 http://a.example/%2578 http://own.example/%64ir/x http://own.example/dir%2Fx", {"111011001011"}},
    {u"http://own.example/dir/page", u"style-src 'none'", "a byp:x BYP://h/ http://a.example/ low:x LOW://h/", {"011011", "011011", "000011"}},
    {u"http://own.example/dir/page", u"style-src", "a byp:x", {"01", "01", "00"}},
    {u"http://own.example/dir/page", u"default-src https:", "a https://a.example/", {"01"}},
    {u"http://own.example/dir/page", u"default-src 'none'; style-src https:", "a https://a.example/", {"01"}},
    {u"http://own.example/dir/page", u"style-src-elem 'none'", "a https://a.example/", {"11"}},
    {u"http://own.example/dir/page", u"style-src https:, style-src http://a.example", "http://a.example/ https://a.example/ https://b.example/", {"010"}},
    {u"http://own.example/dir/page", u"style-src https:; upgrade-insecure-requests", "a http://a.example:80/ http://a.example:81/ ws://a.example/", {"1110"}},
    {u"http://own.example/dir/page", u"style-src http://a.example:81; upgrade-insecure-requests", "http://a.example:81/ https://a.example:81/ http://a.example/", {"110"}},
};

constexpr PageCase PageCases[]{
    {PageAddress, u"style-src 'none'", u"", u"", StyleElements, {"O000000"}},
    {PageAddress, u"style-src 'unsafe-inline'", u"", u"", StyleElements, {"O111111"}},
    {PageAddress, u"style-src 'unsafe-inline' 'nonce-abc'", u"", u"", StyleElements, {"O010000"}},
    {PageAddress, u"style-src 'nonce-abc'", u"", u"", StyleElements, {"O010000"}},
    {PageAddress, u"style-src 'sha256-JjUjXiXb0uB4SUklF3hOf3+akC3kPPz9a4ZEgx3AK9A='", u"", u"", StyleElements, {"O110011"}},
    {PageAddress, u"style-src 'sha384-GJbcOD4sEAfPRiYR/41Y5X0Izue9CRZD9c9HcAj0c94Rl1TZ4IkmVxQFbE8LGiQc'", u"", u"", StyleElements, {"O110011"}},
    {PageAddress, u"style-src 'sha512-QCtYKS7jynzfQN55r39HPaRn7i9oQHU+aPXFM82sdYSxFrzV43aCSiTRlDrbcv4N9ZiDPGl+Cm6ve6i0CsBoig=='", u"", u"", StyleElements, {"O110011"}},
    {PageAddress, u"style-src 'sha256-47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU='", u"", u"", StyleElements, {"O000000", "O000100"}},
    {PageAddress, u"style-src 'sha256-JjUjXiXb0uB4SUklF3hOf3+akC3kPPz9a4ZEgx3AK9A=', style-src 'sha512-QCtYKS7jynzfQN55r39HPaRn7i9oQHU+aPXFM82sdYSxFrzV43aCSiTRlDrbcv4N9ZiDPGl+Cm6ve6i0CsBoig=='", u"", u"", StyleElements, {"O000000", "O110011"}},
    {PageAddress, u"style-src 'sha256-JjUjXiXb0uB4SUklF3hOf3+akC3kPPz9a4ZEgx3AK9A=', style-src 'nonce-abc'", u"", u"", StyleElements, {"O000000", "O010000"}},
    {PageAddress, u"style-src 'sha256-JjUjXiXb0uB4SUklF3hOf3+akC3kPPz9a4ZEgx3AK9A=', style-src 'sha256-JjUjXiXb0uB4SUklF3hOf3+akC3kPPz9a4ZEgx3AK9A=' 'sha512-QCtYKS7jynzfQN55r39HPaRn7i9oQHU+aPXFM82sdYSxFrzV43aCSiTRlDrbcv4N9ZiDPGl+Cm6ve6i0CsBoig=='", u"", u"", StyleElements, {"O110011"}},
    {PageAddress, u"style-src 'unsafe-inline', style-src 'nonce-abc'", u"", u"", StyleElements, {"O000000", "O010000"}},
    {PageAddress, u"style-src-elem 'none'; style-src 'unsafe-inline'", u"", u"", StyleElements, {"O111111", "O000000"}},
    {PageAddress, u"style-src 'none'; style-src-elem 'nonce-abc'", u"", u"", StyleElements, {"O000000", "O010000"}},
    {PageAddress, u"style-src 'none'; style-src-elem 'sha256-JjUjXiXb0uB4SUklF3hOf3+akC3kPPz9a4ZEgx3AK9A='", u"", u"", StyleElements, {"O000000", "O110011"}},
    {PageAddress, u"default-src 'none'", u"", u"", StyleElements, {"O000000"}},
    {PageAddress, u"style-src-attr 'none'; default-src 'nonce-abc'", u"", u"", StyleElements, {"O010000"}},
    {PageAddress, u"script-src 'none'", u"", u"", StyleElements, {"O111111"}},
    {PageAddress, u"style-src 'none'", u"", u"", u"<style id=1 type=x>a</style><style id=2>a</style>", {"O00"}},
    {PageAddress, u"style-src 'unsafe-inline' 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"", StyleElements, {"O000000"}},
    {PageAddress, u"", u"style-src 'none'", u"", StyleElements, {"O111111"}},
    {PageAddress, u"style-src 'nonce-abc'", u"", u"", u"<meta http-equiv=content-security-policy content=\"style-src 'none'\"><style id=1 nonce=abc>b{top:1px}</style>", {"O0"}},
    {PageAddress, u"", u"", u"", u"<style id=1>b{top:1px}</style><meta http-equiv=content-security-policy content=\"style-src 'nonce-abc'\"><style id=2>b{top:1px}</style><style id=3 nonce=abc>b{top:1px}</style><link id=4 rel=stylesheet href=a nonce=abc><p id=5 nonce=abc style='top:1px'><p id=6 style='top:1px'><p id=7 style='top:1px' nonce=abc>", {"O1011000", "O1011100"}},
    {PageAddress, u"style-src 'none'", u"", u"", StyleAttributes, {"O000000"}},
    {PageAddress, u"style-src 'unsafe-inline'", u"", u"", StyleAttributes, {"O111111"}},
    {PageAddress, u"style-src 'nonce-abc'", u"", u"", StyleAttributes, {"O000000", "O000100"}},
    {PageAddress, u"style-src 'sha256-MtNX5WoVTp/D5tzemLRaKqY5Fv+pbxaW1oFBkGYHzT8='", u"", u"", StyleAttributes, {"O000000"}},
    {PageAddress, u"style-src 'unsafe-hashes' 'sha256-MtNX5WoVTp/D5tzemLRaKqY5Fv+pbxaW1oFBkGYHzT8='", u"", u"", StyleAttributes, {"O000000", "O101101"}},
    {PageAddress, u"style-src 'unsafe-hashes' 'sha256-47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU='", u"", u"", StyleAttributes, {"O000000", "O000010"}},
    {PageAddress, u"style-src-attr 'none'", u"", u"", StyleAttributes, {"O111111", "O000000"}},
    {PageAddress, u"style-src 'none'; style-src-attr 'unsafe-inline'", u"", u"", StyleAttributes, {"O000000", "O111111"}},
    {PageAddress, u"style-src 'none'; style-src-attr 'unsafe-hashes' 'sha256-MtNX5WoVTp/D5tzemLRaKqY5Fv+pbxaW1oFBkGYHzT8='", u"", u"", StyleAttributes, {"O000000", "O101101"}},
    {PageAddress, u"style-src-elem 'none'", u"", u"", StyleAttributes, {"O111111"}},
    {PageAddress, u"default-src 'none'", u"", u"", StyleAttributes, {"O000000"}},
    {PageAddress, u"script-src 'none'", u"", u"", Handlers, {"O000"}},
    {PageAddress, u"script-src 'unsafe-inline'", u"", u"", Handlers, {"O111"}},
    {PageAddress, u"script-src 'nonce-abc'", u"", u"", Handlers, {"O000"}},
    {PageAddress, u"script-src 'sha256-cOEdeJd8AkI8d/Winr75AZdga9U1ueWE3oSMFVLXeok='", u"", u"", Handlers, {"O000"}},
    {PageAddress, u"script-src 'unsafe-hashes' 'sha256-cOEdeJd8AkI8d/Winr75AZdga9U1ueWE3oSMFVLXeok='", u"", u"", Handlers, {"O000", "O101"}},
    {PageAddress, u"script-src-attr 'none'", u"", u"", Handlers, {"O111", "O000"}},
    {PageAddress, u"script-src 'none'; script-src-attr 'unsafe-hashes' 'sha256-cOEdeJd8AkI8d/Winr75AZdga9U1ueWE3oSMFVLXeok='", u"", u"", Handlers, {"O000", "O101"}},
    {PageAddress, u"script-src 'none'; script-src-attr 'unsafe-inline'", u"", u"", Handlers, {"O000", "O111"}},
    {PageAddress, u"script-src-elem 'none'", u"", u"", Handlers, {"O111"}},
    {PageAddress, u"default-src 'none'", u"", u"", Handlers, {"O000"}},
    {PageAddress, u"script-src 'strict-dynamic' 'unsafe-inline'", u"", u"", Handlers, {"O111", "O000"}},
    {PageAddress, u"style-src 'none'", u"", u"", Handlers, {"O111"}},
    {PageAddress, u"script-src 'unsafe-inline', script-src 'unsafe-hashes' 'sha256-cOEdeJd8AkI8d/Winr75AZdga9U1ueWE3oSMFVLXeok='", u"", u"", Handlers, {"O000", "O101"}},
    {PageAddress, u"style-src 'unsafe-inline' 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"", StyleAttributes, {"O000000"}},
    {PageAddress, u"script-src 'unsafe-inline' 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"", Handlers, {"O000"}},
    {PageAddress, u"style-src a.example", u"", u"", LinkMovedWithBase, {"O1"}},
    {PageAddress, u"style-src own.example a.example", u"", u"", LinkMovedWithBase, {"O1"}},
    {PageAddress, u"style-src 'none'", u"", u"", LinkMovedWithBase, {"O0"}},
    {PageAddress, u"style-src 'nonce-abc'", u"", u"", LinksWithNonces, {"O011011", "O000000", "O011010"}},
    {PageAddress, u"", u"", u"style-src 'nonce-abc'", LinksWithNonces, {"O011011", "O011011", "O011010"}},
    {PageAddress, u"style-src 'none'; style-src-elem 'nonce-abc'", u"", u"", LinksWithNonces, {"O000000", "O000000", "O011010"}},
    {PageAddress, u"", u"", u"style-src 'none'; style-src-elem 'nonce-abc'", LinksWithNonces, {"O000000", "O011011", "O011010"}},
    {PageAddress, u"style-src-elem 'none'; style-src 'nonce-abc'", u"", u"", LinksWithNonces, {"O011011", "O000000", "O011010"}},
    {PageAddress, u"", u"", u"style-src-elem 'none'; style-src 'nonce-abc'", LinksWithNonces, {"O011011", "O011011", "O011010"}},
    {PageAddress, u"default-src 'nonce-abc'", u"", u"", LinksWithNonces, {"O011011", "O000000", "O011010"}},
    {PageAddress, u"", u"", u"default-src 'nonce-abc'", LinksWithNonces, {"O011011", "O011011", "O011010"}},
    {PageAddress, u"sandbox; style-src 'self'", u"", u"", LinksToSelf, {"U110"}},
    {PageAddress, u"style-src 'self'; sandbox", u"", u"", LinksToSelf, {"U110"}},
    {PageAddress, u"style-src 'self', sandbox", u"", u"", LinksToSelf, {"U110"}},
    {PageAddress, u"sandbox, style-src 'self'", u"", u"", LinksToSelf, {"U110", "U000", "U010"}},
    {PageAddress, u"sandbox", u"", u"style-src 'self'", LinksToSelf, {"U000", "U000", "U010"}},
};

constexpr PageCase NonceCases[]{
    {PageAddress, u"x", u"", u"", ElementsWithNonces, {"abc/- /- abc/- abc/- abc/- abc/- abc/- abc/- abc/-", "/abc /- /abc /- /abc abc/- /abc /- /-"}},
    {PageAddress, u",", u"", u"", ElementsWithNonces, {"abc/- /- abc/- abc/- abc/- abc/- abc/- abc/- abc/-", "/abc /- /abc /- /abc abc/- /abc /- /-"}},
    {PageAddress, u"", u"x", u"", ElementsWithNonces, {"abc/- /- abc/- abc/- abc/- abc/- abc/- abc/- abc/-", "/abc /- /abc /- /abc abc/- /abc /- /-"}},
    {PageAddress, u"", u"", u"script-src x", ElementsWithNonces, {"abc/- /- abc/- abc/- abc/- abc/- abc/- abc/- abc/-", "abc/abc /- abc/abc abc/- abc/abc abc/- abc/abc abc/- abc/-"}},
    {PageAddress, u"", u"", u"", ElementsWithNonces, {"abc/- /- abc/- abc/- abc/- abc/- abc/- abc/- abc/-", "abc/abc /- abc/abc abc/- abc/abc abc/- abc/abc abc/- abc/-"}},
};

constexpr PageCase SandboxCases[]{
    {PageAddress, u"sandbox", u"", u"", SandboxedElements, {"Ui"}},
    {FileAddress, u"sandbox", u"", u"", SandboxedElements, {"Ui"}},
    {PageAddress, u"sandbox allow-scripts", u"", u"", SandboxedElements, {"U-"}},
    {FileAddress, u"sandbox allow-scripts", u"", u"", SandboxedElements, {"U-"}},
    {PageAddress, u"sandbox allow-same-origin", u"", u"", SandboxedElements, {"Oi"}},
    {FileAddress, u"sandbox allow-same-origin", u"", u"", SandboxedElements, {"Oi"}},
    {PageAddress, u"sandbox allow-scripts allow-same-origin", u"", u"", SandboxedElements, {"O-"}},
    {FileAddress, u"sandbox allow-scripts allow-same-origin", u"", u"", SandboxedElements, {"O-"}},
    {PageAddress, u"sandbox allow-scripts, sandbox allow-same-origin", u"", u"", SandboxedElements, {"Ui"}},
    {FileAddress, u"sandbox allow-scripts, sandbox allow-same-origin", u"", u"", SandboxedElements, {"Ui"}},
    {PageAddress, u"", u"sandbox", u"", SandboxedElements, {"O-"}},
    {PageAddress, u"", u"", u"sandbox", SandboxedElements, {"O-"}},
};

constexpr BaseCase BaseCases[]{
    {PageAddress, u"base-uri 'none'", u"<base href=\"https://own.example/b/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'none'", u"<base href=\"http://a.example/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'none'", u"<base href=\"byp://h/x/\">", {"byp://h/x/", "byp://h/x/", "http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'none'", u"<base href=\"low://h/x/\">", {"low://h/x/"}},
    {PageAddress, u"base-uri 'none'", u"<base href=\"\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'none'", u"<base href=\"data:,x\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'none'", u"<base href=\"http://own.example/dir/page\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'self'", u"<base href=\"https://own.example/b/\">", {"https://own.example/b/"}},
    {PageAddress, u"base-uri 'self'", u"<base href=\"http://a.example/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'self'", u"<base href=\"byp://h/x/\">", {"byp://h/x/", "byp://h/x/", "http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'self'", u"<base href=\"low://h/x/\">", {"low://h/x/"}},
    {PageAddress, u"base-uri 'self'", u"<base href=\"\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'self'", u"<base href=\"data:,x\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'self'", u"<base href=\"http://own.example/dir/page\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri https://a.example", u"<base href=\"https://own.example/b/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri https://a.example", u"<base href=\"http://a.example/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri https://a.example", u"<base href=\"byp://h/x/\">", {"byp://h/x/", "byp://h/x/", "http://own.example/dir/page"}},
    {PageAddress, u"base-uri https://a.example", u"<base href=\"low://h/x/\">", {"low://h/x/"}},
    {PageAddress, u"base-uri https://a.example", u"<base href=\"\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri https://a.example", u"<base href=\"data:,x\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri https://a.example", u"<base href=\"http://own.example/dir/page\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri", u"<base href=\"https://own.example/b/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri", u"<base href=\"http://a.example/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri", u"<base href=\"byp://h/x/\">", {"byp://h/x/", "byp://h/x/", "http://own.example/dir/page"}},
    {PageAddress, u"base-uri", u"<base href=\"low://h/x/\">", {"low://h/x/"}},
    {PageAddress, u"base-uri", u"<base href=\"\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri", u"<base href=\"data:,x\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri", u"<base href=\"http://own.example/dir/page\">", {"http://own.example/dir/page"}},
    {PageAddress, u"default-src 'none'", u"<base href=\"https://own.example/b/\">", {"https://own.example/b/"}},
    {PageAddress, u"default-src 'none'", u"<base href=\"http://a.example/\">", {"http://a.example/"}},
    {PageAddress, u"default-src 'none'", u"<base href=\"byp://h/x/\">", {"byp://h/x/"}},
    {PageAddress, u"default-src 'none'", u"<base href=\"low://h/x/\">", {"low://h/x/"}},
    {PageAddress, u"default-src 'none'", u"<base href=\"\">", {"http://own.example/dir/page"}},
    {PageAddress, u"default-src 'none'", u"<base href=\"data:,x\">", {"http://own.example/dir/page"}},
    {PageAddress, u"default-src 'none'", u"<base href=\"http://own.example/dir/page\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'unsafe-inline' 'nonce-abc'", u"<base href=\"https://own.example/b/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'unsafe-inline' 'nonce-abc'", u"<base href=\"http://a.example/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'unsafe-inline' 'nonce-abc'", u"<base href=\"byp://h/x/\">", {"byp://h/x/", "byp://h/x/", "http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'unsafe-inline' 'nonce-abc'", u"<base href=\"low://h/x/\">", {"low://h/x/"}},
    {PageAddress, u"base-uri 'unsafe-inline' 'nonce-abc'", u"<base href=\"\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'unsafe-inline' 'nonce-abc'", u"<base href=\"data:,x\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri 'unsafe-inline' 'nonce-abc'", u"<base href=\"http://own.example/dir/page\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri byp:", u"<base href=\"https://own.example/b/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri byp:", u"<base href=\"http://a.example/\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri byp:", u"<base href=\"byp://h/x/\">", {"byp://h/x/"}},
    {PageAddress, u"base-uri byp:", u"<base href=\"low://h/x/\">", {"low://h/x/"}},
    {PageAddress, u"base-uri byp:", u"<base href=\"\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri byp:", u"<base href=\"data:,x\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri byp:", u"<base href=\"http://own.example/dir/page\">", {"http://own.example/dir/page"}},
    {PageAddress, u"base-uri https:", u"<base href=http://a.example/><base href=https://a.example/>", {"http://own.example/dir/page"}},
    {PageAddress, u"", u"<meta http-equiv=content-security-policy content='base-uri https:'><base href=http://a.example/>", {"http://own.example/dir/page"}},
    {PageAddress, u"", u"<meta http-equiv=content-security-policy-report-only content='base-uri https:'><base href=http://a.example/>", {"http://a.example/"}},
    {PageAddress, u"base-uri https:; upgrade-insecure-requests", u"<base href=http://a.example/>", {"http://own.example/dir/page"}},
    {PageAddress, u"sandbox; base-uri 'self'", u"<base href=http://own.example/x/>", {"http://own.example/x/"}},
    {PageAddress, u"base-uri 'self'; sandbox", u"<base href=http://own.example/x/>", {"http://own.example/x/"}},
    {PageAddress, u"base-uri 'self', sandbox", u"<base href=http://own.example/x/>", {"http://own.example/x/"}},
    {PageAddress, u"", u"<template><meta http-equiv=content-security-policy content='base-uri https:'></template><base href=http://a.example/>", {"http://a.example/"}},
    {PageAddress, u"", u"<body><meta http-equiv=content-security-policy content='base-uri https:'><base href=http://a.example/>", {"http://a.example/"}},
    {u"about:blank", u"base-uri 'none'", u"<base href=/dir>", {"about:blank"}},
    {u"about:blank", u"base-uri 'self'", u"<base href=/dir>", {"", "", "about:blank"}},
    {u"about:blank", u"base-uri *", u"<base href=/dir>", {"", "", "about:blank"}},
    {u"about:blank", u"base-uri *:*", u"<base href=/dir>", {"about:blank"}},
    {u"about:blank", u"base-uri own.example", u"<base href=/dir>", {"about:blank"}},
};

constexpr ScriptCase ScriptCases[]{
    {u"script-src 'none'", {"------------"}},
    {u"script-src 'unsafe-inline'", {"RRRR--EEEERE"}},
    {u"script-src 'nonce-abc'", {"-R-R-R------"}},
    {u"script-src 'sha256-cOEdeJd8AkI8d/Winr75AZdga9U1ueWE3oSMFVLXeok='", {"RRRR------R-"}},
    {u"script-src http:", {"----RRRRRR-R"}},
    {u"script-src 'self' 'unsafe-inline'", {"RRRRRRRRRRRR"}},
    {u"script-src 'strict-dynamic'", {"------------", "-------R----"}},
    {u"script-src 'strict-dynamic' 'nonce-abc'", {"-R-R-R------", "-R-R-R-R----"}},
    {u"script-src 'strict-dynamic' 'unsafe-inline'", {"RRRR--EEEERE", "-------R----"}},
    {u"script-src 'strict-dynamic' 'self' 'sha256-cOEdeJd8AkI8d/Winr75AZdga9U1ueWE3oSMFVLXeok='", {"RRRRRRRRRRRR", "RRRR---R--R-"}},
    {u"script-src 'strict-dynamic' 'sha256-47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU='", {"------------", "----RRRRRR-R"}},
    {u"default-src 'strict-dynamic' 'unsafe-inline'", {"RRRR--EEEERE", "RRRR--EEEERE", "-------R----"}},
    {u"default-src 'none'", {"------------"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", {"------------", "--------R---"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE=' 'sha256-ofzkNjhU/4iM/0uOeHXWAMJoI5BBKoz3mzfQsRFIsPo='", {"------------", "--------RR--"}},
    {u"script-src-elem 'none'", {"RRRRRRRRRRRR", "----RRRRRR-R", "------EEEE-E"}},
    {u"script-src-elem 'nonce-abc'; script-src 'none'", {"------------", "-R-R-R------"}},
    {u"script-src-elem http: 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='; script-src 'none'", {"------------", "------------", "----RRRRRR-R"}},
    {u"script-src 'none'; script-src-elem 'unsafe-inline' http:", {"------------", "RRRR------R-", "RRRRRRRRRRRR"}},
    {u"script-src-attr 'unsafe-inline'; script-src 'none'", {"------------", "------EEEE-E"}},
    {u"style-src 'none'", {"RRRRRRRRRRRR"}},
    {u"script-src 'none'; script-src-attr 'unsafe-inline'; script-src-elem 'strict-dynamic'", {"------------", "-------R----"}},
    {u"script-src 'unsafe-inline' http:, script-src 'nonce-abc'", {"------------", "-R-R-R------"}},
    {u"script-src 'unsafe-inline' 'sha256-WU5RmuSZMSspQzt92Kl/8Gje/LqXVbbV0A6ExSTWewY='", {"------------"}},
    {u"script-src http: 'strict-dynamic'", {"----RRRRRR-R", "----RRRRRR-R", "-------R----"}},
    {u"script-src 'strict-dynamic' *", {"----RRRRRR-R", "----RRRRRR-R", "-------R----"}},
    {u"script-src 'unsafe-inline', script-src 'strict-dynamic' 'nonce-abc'", {"------------", "-------R----", "-R-R---R----"}},
};

constexpr SingleScriptCase SingleScriptCases[]{
    {u"", u"script-src 'none'", u"<script src=/a></script>", {"R"}},
    {u"", u"script-src 'strict-dynamic'", u"<script>document.documentElement.id='ran'</script>", {"R"}},
    {u"", u"script-src 'strict-dynamic'", u"<script src=/a onerror=\"document.documentElement.id='ran'\"></script>", {"R"}},
    {u"script-src http:", u"script-src 'strict-dynamic'", u"<script src=/a onerror=\"document.documentElement.id='ran'\"></script>", {"R"}},
    {u"script-src https:", u"script-src 'strict-dynamic'", u"<script src=/a onerror=\"document.documentElement.id='ran'\"></script>", {"-"}},
    {u"script-src https:; upgrade-insecure-requests", u"", u"<script src=/a onerror=\"document.documentElement.id='ran'\"></script>", {"R"}},
    {u"script-src 'strict-dynamic' https:; upgrade-insecure-requests", u"", u"<script src=/a onerror=\"document.documentElement.id='ran'\"></script>", {"R", "-"}},
    {u"script-src http:; upgrade-insecure-requests", u"", u"<script type=module src=/a onerror=\"document.documentElement.id='ran'\"></script>", {"R"}},
    {u"script-src 'none'; script-src-attr 'unsafe-inline'", u"", u"<script src='byp:x' onerror=\"document.documentElement.id='ran'\"></script>", {"R", "R", "E"}},
    {u"script-src 'none'; script-src-attr 'unsafe-inline'", u"", u"<script src='low:x' onerror=\"document.documentElement.id='ran'\"></script>", {"R"}},
    {u"script-src 'none'; script-src-attr 'unsafe-inline'", u"", u"<script src=' ' onerror=\"document.documentElement.id='ran'\"></script>", {"-", "E"}},
    {u"script-src 'none'", u"", u"<script src=' ' onerror=\"document.documentElement.id='ran'\"></script>", {"-"}},
    {u"script-src 'nonce-abc'", u"", u"<script nonce=abc title='<Style'>document.documentElement.id='ran'</script>", {"R", "-"}},
    {u"script-src 'nonce-abc'", u"", u"<script nonce=abc x<SCRIPT=1>document.documentElement.id='ran'</script>", {"R", "-"}},
    {u"script-src 'nonce-abc'", u"", u"<script nonce=abc nonce=abc>document.documentElement.id='ran'</script>", {"R", "-"}},
    {u"script-src 'nonce-abc'", u"", u"<script nonce='\t abc\n'>document.documentElement.id='ran'</script>", {"R"}},
    {u"script-src 'nonce-abc'", u"", u"<script nonce=' '>document.documentElement.id='ran'</script>", {"-"}},
    {u"sandbox", u"", u"<script>document.documentElement.id='ran'</script>", {"-"}},
    {u"sandbox allow-scripts; script-src 'self'", u"", u"<script src=/a onerror=\"document.documentElement.id='ran'\"></script>", {"R"}},
    {u"script-src 'sha256-FwU/XHxPOffOtQ3gDGQk0Bi+2esbmICyE0uJ3VDbY48='", u"", u"<script>/*\u00e9*/document.documentElement.id='ran'</script>", {"-", "R"}},
    {u"script-src 'sha256-ia9K4GHxvoCCLRUndMcSTBPrgAAPMWfKF/zyXL51iI0='", u"", u"<script>/*\u00e9*/document.documentElement.id='ran'</script>", {"R", "-"}},
    {u"script-src 'sha256-FwU/XHxPOffOtQ3gDGQk0Bi+2esbmICyE0uJ3VDbY48='", u"", u"<script>/*e\u0301*/document.documentElement.id='ran'</script>", {"-"}},
    {u"script-src 'sha256-iLkI7J78QLxkU1kYyYA+bP7oGJhrZErb94zs0zFCGbE='", u"", u"<script>/*e\u0301*/document.documentElement.id='ran'</script>", {"-", "R"}},
    {u"script-src 'sha256-ia9K4GHxvoCCLRUndMcSTBPrgAAPMWfKF/zyXL51iI0='", u"", u"<script>/*e\u0301*/document.documentElement.id='ran'</script>", {"R", "-"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE!\" onerror=\"document.documentElement.id='ran'\"></script>", {"-"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE=!\" onerror=\"document.documentElement.id='ran'\"></script>", {"-"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE==?a\" onerror=\"document.documentElement.id='ran'\"></script>", {"-", "R"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE?a\" onerror=\"document.documentElement.id='ran'\"></script>", {"-", "R"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE?a\u00e9\" onerror=\"document.documentElement.id='ran'\"></script>", {"-"}},
    {u"script-src 'sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE='", u"", u"<script src=/a integrity=\"sha256-LXEWQrcmsEQBYnyp+6wy9chTD7GQPMTbAiWHF5IaSIE? !\" onerror=\"document.documentElement.id='ran'\"></script>", {"-", "R"}},
};

constexpr EncodingCase EncodingCases[]{
    {u"UTF-8", {"1000"}},
    {u"UTF-16LE", {"0100", "1000"}},
    {u"UTF-16BE", {"0010", "1000"}},
    {u"windows-1252", {"0001", "1000"}},
};

Dom::ParserEnvironment PageWith(std::u16string_view policy, std::u16string_view reportOnlyPolicy, std::u16string_view encoding = u"windows-1252") {
    Dom::LoadedPage page{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(encoding), {}};
    page.originSettings.isWebSecurityEnabled = true;
    if (!policy.empty()) page.policy = WtfAbi::MakeString(policy);
    if (!reportOnlyPolicy.empty()) page.reportOnlyPolicy = WtfAbi::MakeString(reportOnlyPolicy);
    page.policyBypassingSchemes = {"Byp", "low"};
    return {true, true, "page", page};
}

void Expect(const std::string& found, const Answers& answers, std::u16string_view policy, std::source_location location = std::source_location::current()) {
    if (found == answers.Expected()) return;
    std::fprintf(stderr, "policy \"%s\", line %u: found \"%s\", expected \"%s\"\n", EncodeUtf8(policy).c_str(), static_cast<unsigned>(location.line()), found.c_str(), std::string(answers.Expected()).c_str());
    std::abort();
}

template<typename TFunction>
void ForEachNamed(const Document& document, TFunction function) {
    for (const Dom::Node* node = document.firstChild; node; node = Dom::NextInTree(*node, nullptr)) {
        const auto* const element = Dom::As<Element>(node);
        if (element && Dom::AttributeValue(*element, NodeName::idAttr)) function(*element);
    }
}

const Element& Named(const Document& document, std::u16string_view id) {
    const Element* named = nullptr;
    ForEachNamed(document, [&](const Element& element) {
        if (Dom::UnitsOf(Dom::AttributeValue(element, NodeName::idAttr)) == id) named = &element;
    });
    Require(named);
    return *named;
}

const Dom::Attribute* AttributeStarting(const Element& element, std::u16string_view start) {
    for (const auto& attribute : Dom::AttributesOf(element))
        if (Dom::UnitsOf(attribute.name->m_localName).starts_with(start)) return &attribute;
    return nullptr;
}

std::string StylesAndHandlersOf(const Document& document) {
    std::string answers;
    ForEachNamed(document, [&](const Element& element) {
        const auto name = Dom::ElementNameOf(element);
        const auto* const handler = AttributeStarting(element, u"on");
        if (name == ElementName::HTML_style || name == ElementName::SVG_style || name == ElementName::HTML_link) answers += IsStyleRefused(element, StyleSource::Element) ? '0' : '1';
        else if (AttributeStarting(element, u"style")) answers += IsStyleRefused(element, StyleSource::Attribute) ? '0' : '1';
        else if (handler) answers += Dom::IsAttributeRefused(element, *handler) ? '0' : '1';
    });
    return answers;
}

std::string OriginOf(const Document& document) {
    Require(!Dom::UnsupportedStateOf(document).isOriginUnknown);
    return ViewSecurityOrigin(Dom::SecurityOriginOf(document)).isUnique ? "U" : "O";
}

std::string NoncesOf(const Document& document) {
    std::string nonces;
    ForEachNamed(document, [&](const Element& element) {
        const auto* const attribute = AttributeStarting(element, u"nonce");
        const auto* const own = ProgramWebKitVersion() == WebKitVersion::V610 ? nullptr : Dom::NonceOf(element);
        if (!nonces.empty()) nonces += ' ';
        nonces += (attribute ? EncodeUtf8(Dom::UnitsOf(attribute->value)) : "-") + '/' + (own && own->length ? EncodeUtf8(Dom::UnitsOf(own)) : "-");
    });
    return nonces;
}

char ResultOf(std::u16string_view page, const Dom::ParserEnvironment& environment) {
    try {
        Parse(page, environment, PageAddress);
    } catch (const std::exception& error) {
        const std::string_view reason = error.what();
        if (reason.find("a document with the element script") != std::string_view::npos) return 'R';
        Require(reason.find("onerror") != std::string_view::npos);
        return 'E';
    }
    return '-';
}

std::u16string PageOf(const PageCase& test) {
    if (test.metaPolicy.empty()) return std::u16string(test.page);
    return u"<meta http-equiv=content-security-policy content=\"" + std::u16string(test.metaPolicy) + u"\">" + std::u16string(test.page);
}

void TestLinks() {
    for (const auto& test : LinkCases) {
        std::string page;
        for (std::string_view links = test.links; !links.empty();) {
            const std::string_view link = links.substr(0, links.find(' '));
            page += "<link id=x rel=stylesheet href=\"" + std::string(link) + "\">";
            links.remove_prefix(std::min(links.size(), link.size() + 1));
        }
        Expect(StylesAndHandlersOf(*Parse(std::u16string(page.begin(), page.end()), PageWith(test.policy, {}, u"UTF-8"), test.address)), test.answers, test.policy);
    }
}

void TestStylesAndHandlers() {
    for (const auto& test : PageCases) {
        const auto document = Parse(PageOf(test), PageWith(test.policy, test.reportOnlyPolicy), test.address);
        Expect(OriginOf(*document) + StylesAndHandlersOf(*document), test.answers, test.policy);
    }
}

void TestNonces() {
    for (const auto& test : NonceCases) Expect(NoncesOf(*Parse(PageOf(test), PageWith(test.policy, test.reportOnlyPolicy), test.address)), test.answers, test.policy);

    const auto document = Parse(u"<p id=a nonce=abc><p id=b nonce=abc><p id=c nonce=abc title=x>", PageWith(u"x", {}), PageAddress);
    const bool isHidden = ProgramWebKitVersion() != WebKitVersion::V610;
    Expect(NoncesOf(*document), {"abc/- abc/- abc/-", "/abc /abc /abc"}, u"x");
    Require(!isHidden || Named(*document, u"a").elementData->arraySizeAndFlags & WebCoreAbi::ElementDataFlagIsUnique);

    const auto unusable = Parse(u"<script id=a type=x nonce=abc title='<script'></script>", PageWith(u"x", {}), PageAddress);
    const Element& element = Named(*unusable, u"a");
    WtfAbi::Release(std::exchange(const_cast<Dom::Attribute*>(AttributeStarting(element, u"title"))->value, WtfAbi::EmptyStringImpl()));
    Expect(NoncesOf(*unusable), {"abc/-", "/-"}, u"x");
}

void TestSandbox() {
    for (const auto& test : SandboxCases) {
        const auto document = Parse(PageOf(test), PageWith(test.policy, test.reportOnlyPolicy), test.address);
        bool hasElementInNoscript = false;
        ForEachNamed(*document, [&](const Element& element) { hasElementInNoscript |= Dom::ElementNameOf(element) == ElementName::HTML_i; });
        Require(hasElementInNoscript != Dom::ParserEnvironmentOf(*document).isScriptingEnabled);
        Expect(OriginOf(*document) + (hasElementInNoscript ? 'i' : '-'), test.answers, test.policy);
    }
}

void TestBaseAddresses() {
    for (const auto& test : BaseCases) {
        const auto document = Parse(test.page, PageWith(test.policy, {}), test.address);
        Require(!Dom::UnsupportedStateOf(*document).isBaseUrlUnknown);
        Expect(EncodeUtf8(Dom::UnitsOf(document->baseURL.impl)), test.answers, test.policy);
    }
}

void TestScripts() {
    for (const auto& test : ScriptCases) {
        std::string results;
        for (const auto script : Scripts) results += ResultOf(script, PageWith(test.policy, {}));
        Expect(results, test.answers, test.policy);
    }
    for (const auto& test : SingleScriptCases) Expect(std::string(1, ResultOf(test.page, PageWith(test.policy, test.reportOnlyPolicy))), test.answers, test.policy);
}

void TestEncodedTexts() {
    constexpr std::u16string_view policy = u"style-src 'sha256-Nm8EMmbBefdZ/Pz68UCDJhSgEfkCkeYmvVM0BzPX/Os=' 'sha256-lZ42clotB9SxEAwMfDPdHFZcW0FH9RWlbCcFpB93STg=' 'sha256-H9tKTG54VYzIzdiljvbmy5IAy5Vb5oy8ol7dVbZa3oY=' 'sha256-r95In9uk72MLUBaXG8rUXCnbR5AI+yK+exLlk4Jmn/4='";
    constexpr std::u16string_view page = u"<svg><style id=1>/*1&#19968;&#233;&#128512;*/</style><style id=2>/*2&#19968;&#233;&#128512;*/</style><style id=3>/*3&#19968;&#233;&#128512;*/</style><style id=4>/*4&#19968;&#233;&#128512;*/</style></svg>";
    for (const auto& test : EncodingCases) Expect(StylesAndHandlersOf(*Parse(page, PageWith(policy, {}, test.encoding), PageAddress)), test.answers, test.encoding);
}

void TestSheetAllowedBeforeItMoved() {
    constexpr std::u16string_view policy = u"style-src own.example";
    Expect(StylesAndHandlersOf(*Parse(LinkMovedWithBase, PageWith(policy, {}), PageAddress)), {"1"}, policy);
}

void TestUnknownOrigin() {
    const auto document = [](std::u16string_view policy, std::u16string_view page) { return Parse(page, PageWith(policy, {}), BlobAddress); };
    constexpr std::u16string_view links = u"<link id=a rel=stylesheet href=http://own.example/a><link id=b rel=stylesheet href=ftp://a.example/>";
    Expect(StylesAndHandlersOf(*document(u"style-src 'self'", links)), {"11"}, u"style-src 'self'");
    Expect(StylesAndHandlersOf(*document(u"style-src own.example", links)), {"11"}, u"style-src own.example");
    Expect(StylesAndHandlersOf(*document(u"style-src http:", links)), {"10"}, u"style-src http:");
    Expect(StylesAndHandlersOf(*document(u"style-src 'none'", links)), {"00"}, u"style-src 'none'");
    Expect(StylesAndHandlersOf(*document(u"style-src 'self', style-src 'none'", links)), {"00"}, u"style-src 'self', style-src 'none'");

    constexpr std::u16string_view base = u"<base href=http://a.example/>";
    Require(Dom::UnsupportedStateOf(*document(u"base-uri 'self'", base)).isBaseUrlUnknown);
    Require(!Dom::UnsupportedStateOf(*document(u"base-uri 'none'", base)).isBaseUrlUnknown);
    Expect(EncodeUtf8(Dom::UnitsOf(document(u"base-uri http:", base)->baseURL.impl)), {"http://a.example/"}, u"base-uri http:");
    Expect(StylesAndHandlersOf(*document(u"base-uri 'self'; style-src 'none'", u"<base href=http://a.example/><link id=a rel=stylesheet href=a>")), {"1"}, u"base-uri 'self'; style-src 'none'");

    Require(OriginOf(*document(u"sandbox", u"<p>")) == "U");
    Require(Dom::UnsupportedStateOf(*document(u"sandbox allow-same-origin", u"<p>")).isOriginUnknown);
}

void TestStyleText() {
    const auto text = WtfAbi::MakeString(u"top:1px"), other = WtfAbi::MakeString(u"top:2px");
    const auto free = Parse(u"<p id=a>", PageWith({}, {}), PageAddress);
    Require(IsStyleAllowed(Named(*free, u"a"), StyleSource::Element, nullptr) && IsStyleAllowed(Named(*free, u"a"), StyleSource::Attribute, text.impl));

    const auto document = Parse(u"<p id=a nonce=abc><p id=b>", PageWith(u"style-src 'nonce-abc' 'sha256-MtNX5WoVTp/D5tzemLRaKqY5Fv+pbxaW1oFBkGYHzT8='", {}), PageAddress);
    const auto isAllowed = [&](std::u16string_view id, StyleSource source, const StringImpl* style) { return IsStyleAllowed(Named(*document, id), source, style); };
    Require(isAllowed(u"a", StyleSource::Element, other.impl) && !isAllowed(u"b", StyleSource::Element, other.impl));
    Require(isAllowed(u"b", StyleSource::Element, text.impl));
    Require(!isAllowed(u"b", StyleSource::Attribute, text.impl));
    Require(!isAllowed(u"b", StyleSource::Element, nullptr) && isAllowed(u"a", StyleSource::Element, nullptr));
    Require(!IsStyleRefused(Named(*document, u"b"), StyleSource::Element) && !IsStyleRefused(Named(*document, u"b"), StyleSource::Attribute));
}

void RunAll() {
    for (const std::uint32_t version : Programs) {
        ProgramSdkVersion::Set(version);
        TestLinks();
        TestStylesAndHandlers();
        TestNonces();
        TestSandbox();
        TestBaseAddresses();
        TestScripts();
        TestEncodedTexts();
        TestSheetAllowedBeforeItMoved();
        TestUnknownOrigin();
        TestStyleText();
    }
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    return RunTests(&RunAll);
}
