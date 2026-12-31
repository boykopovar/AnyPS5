#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int GlobAppend = 0x0001;
constexpr int GlobDooffs = 0x0002;
constexpr int GlobMark = 0x0008;
constexpr int GlobNocheck = 0x0010;
constexpr int GlobNosort = 0x0020;
constexpr int GlobBrace = 0x0080;
constexpr int GlobNomagic = 0x0200;
constexpr int GlobQuote = 0x0400;
constexpr int GlobTilde = 0x0800;
constexpr int GlobNoescape = 0x2000;
constexpr int GlobNomatch = -3;
constexpr int GlobAborted = -2;

struct TestGlob {
    std::size_t pathc;
    std::size_t matchc;
    std::size_t offs;
    int flags;
    char** pathv;
    void* errfunc;
    void* closedir;
    void* readdir;
    void* opendir;
    void* lstat;
    void* stat;
};
static_assert(sizeof(TestGlob) == 88);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "glob check failed at line %u (guest errno %d)\n", location.line(), *__error_nid_postfix());
        std::abort();
    }
}

std::vector<std::string> Paths(const TestGlob& glob) {
    std::vector<std::string> paths;
    for (std::size_t index = glob.offs; index < glob.offs + glob.pathc; ++index) paths.emplace_back(glob.pathv[index]);
    return paths;
}

void Create(const std::filesystem::path& path) {
    std::ofstream output(path);
    output << "x";
}

void TestWildcardAndSort(const std::filesystem::path& root) {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/*.txt", 0, nullptr, &glob) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test/a1.txt", "/anyps5-glob-test/a2.txt"};
    Require(Paths(glob) == expected);
    Require(glob.pathc == 2 && glob.matchc == 2);
    globfree_nid_postfix(&glob);
    Require(glob.pathc == 0 && glob.pathv == nullptr);
    Require(std::filesystem::exists(root / "a1.txt"));
}

void TestHiddenFilesNeedExplicitDot(const std::filesystem::path&) {
    TestGlob star{};
    Require(glob_nid_postfix("/anyps5-glob-test/*", 0, nullptr, &star) == 0);
    for (const std::string& path : Paths(star)) Require(path.find("/.") == std::string::npos);
    globfree_nid_postfix(&star);

    TestGlob hidden{};
    Require(glob_nid_postfix("/anyps5-glob-test/.h*", 0, nullptr, &hidden) == 0);
    const std::vector<std::string> paths = Paths(hidden);
    Require(std::find(paths.begin(), paths.end(), std::string("/anyps5-glob-test/.hidden")) != paths.end());
    globfree_nid_postfix(&hidden);
}

void TestNestedComponents(const std::filesystem::path&) {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/*/x.txt", 0, nullptr, &glob) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test/dir1/x.txt"};
    Require(Paths(glob) == expected);
    globfree_nid_postfix(&glob);
}

void TestMarkAddsSlashToDirectories(const std::filesystem::path&) {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/dir*", GlobMark, nullptr, &glob) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test/dir1/"};
    Require(Paths(glob) == expected);
    globfree_nid_postfix(&glob);
}

void TestTrailingSlashKeepsSlash(const std::filesystem::path&) {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/dir*/", 0, nullptr, &glob) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test/dir1/"};
    Require(Paths(glob) == expected);
    globfree_nid_postfix(&glob);
}

void TestRepeatedSeparatorsAreKept(const std::filesystem::path&) {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test//dir*/x.txt", 0, nullptr, &glob) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test//dir1/x.txt"};
    Require(Paths(glob) == expected);
    globfree_nid_postfix(&glob);
}

void TestTrailingSlashMatchesDirectoriesOnly(const std::filesystem::path&) {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/a*/", 0, nullptr, &glob) == GlobNomatch);
    Require(glob.pathc == 0);
    globfree_nid_postfix(&glob);
}

void TestNoMatchAndNocheck() {
    TestGlob none{};
    Require(glob_nid_postfix("/anyps5-glob-test/*.none", 0, nullptr, &none) == GlobNomatch);
    Require(none.pathc == 0);
    globfree_nid_postfix(&none);

    TestGlob check{};
    Require(glob_nid_postfix("/anyps5-glob-test/*.none", GlobNocheck, nullptr, &check) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test/*.none"};
    Require(Paths(check) == expected);
    globfree_nid_postfix(&check);
}

void TestAppendAndDooffs() {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/a*.txt", 0, nullptr, &glob) == 0);
    Require(glob_nid_postfix("/anyps5-glob-test/b*.log", GlobAppend, nullptr, &glob) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test/a1.txt", "/anyps5-glob-test/a2.txt", "/anyps5-glob-test/b.log"};
    Require(Paths(glob) == expected);
    globfree_nid_postfix(&glob);

    TestGlob offset{};
    offset.offs = 2;
    Require(glob_nid_postfix("/anyps5-glob-test/a1.txt", GlobDooffs, nullptr, &offset) == 0);
    Require(offset.pathv[0] == nullptr && offset.pathv[1] == nullptr);
    Require(std::strcmp(offset.pathv[2], "/anyps5-glob-test/a1.txt") == 0);
    globfree_nid_postfix(&offset);

    TestGlob appendOffset{};
    appendOffset.offs = 2;
    Require(glob_nid_postfix("/anyps5-glob-test/a*.txt", GlobDooffs, nullptr, &appendOffset) == 0);
    Require(glob_nid_postfix("/anyps5-glob-test/b*.log", GlobAppend, nullptr, &appendOffset) == 0);
    Require(appendOffset.offs == 2 && appendOffset.pathc == 3);
    Require(appendOffset.pathv[0] == nullptr && appendOffset.pathv[1] == nullptr);
    const std::vector<std::string> appendOffsetExpected = {"/anyps5-glob-test/a1.txt", "/anyps5-glob-test/a2.txt", "/anyps5-glob-test/b.log"};
    Require(Paths(appendOffset) == appendOffsetExpected);
    globfree_nid_postfix(&appendOffset);
}

void TestFailedPublishKeepsPreviousResults() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* page = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* mapped = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    auto* page = mapped == MAP_FAILED ? nullptr : static_cast<char*>(mapped);
#endif
    Require(page != nullptr);
    auto* glob = reinterpret_cast<TestGlob*>(page);
    *glob = TestGlob{};
    Require(glob_nid_postfix("/anyps5-glob-test/a*.txt", 0, nullptr, glob) == 0);
    const std::vector<std::string> before = Paths(*glob);
    const std::size_t count = glob->pathc;
    char** array = glob->pathv;
#ifdef _WIN32
    DWORD previousProtection = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &previousProtection) != 0);
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0);
#endif
    Require(glob_nid_postfix("/anyps5-glob-test/b*.log", GlobAppend, nullptr, glob) == GlobAborted);
    Require(glob->pathc == count && glob->pathv == array && Paths(*glob) == before);
#ifdef _WIN32
    Require(VirtualProtect(page, pageSize, PAGE_READWRITE, &previousProtection) != 0);
#else
    Require(mprotect(page, pageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    globfree_nid_postfix(glob);
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, pageSize);
#endif
}

void TestNosortKeepsAllMatches() {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/*.txt", GlobNosort, nullptr, &glob) == 0);
    Require(glob.pathc == 2);
    globfree_nid_postfix(&glob);
}

void RequireBrace(const std::string& pattern, int flags, const std::vector<std::string>& names, std::source_location location = std::source_location::current()) {
    const std::string root = "/anyps5-glob-test/";
    std::vector<std::string> expected;
    for (const std::string& name : names) expected.push_back(root + name);
    TestGlob glob{};
    Require(glob_nid_postfix((root + pattern).c_str(), GlobBrace | flags, nullptr, &glob) == (names.empty() ? GlobNomatch : 0), location);
    Require(Paths(glob) == expected && glob.matchc == names.size(), location);
    globfree_nid_postfix(&glob);
}

void TestBraceChoices() {
    RequireBrace("{a1,a2}.txt", 0, {"a1.txt", "a2.txt"});
    RequireBrace("{a1}.txt", 0, {"a1.txt"});
    RequireBrace("a{1,2}.{txt,log}", 0, {"a1.txt", "a2.txt"});
    RequireBrace("{b.log,a{1,2}.txt}", 0, {"a1.txt", "a2.txt", "b.log"});
    RequireBrace("{dir1/x,a1}.txt", 0, {"a1.txt", "dir1/x.txt"});
    RequireBrace("{b*,a?.txt}", 0, {"a1.txt", "a2.txt", "b.log"});
    RequireBrace("a1.txt{,.bak}", 0, {"a1.txt"});
    RequireBrace("{a1.txt,dir1/}", 0, {"a1.txt", "dir1/"});
    RequireBrace("a1.txt", 0, {"a1.txt"});
}

void TestBraceOrder() {
    RequireBrace("{b.log,a2.txt,a1.txt}", 0, {"a1.txt", "a2.txt", "b.log"});
    RequireBrace("{b.log,a2.txt,a1.txt}", GlobNosort, {"b.log", "a2.txt", "a1.txt"});
    RequireBrace("{a1,a1}.txt", 0, {"a1.txt", "a1.txt"});
}

void TestBraceLiterals() {
    RequireBrace("\\{a1,a2\\}.md", 0, {"{a1,a2}.md"});
    RequireBrace("{a1\\,a2,b}.log", 0, {"b.log"});
    RequireBrace("{a1,a2.txt", 0, {});
    RequireBrace("{open", 0, {"{open"});
    RequireBrace("a}b", GlobNocheck, {"a}b"});
    RequireBrace("x,y}", GlobNocheck, {"x,y}"});
    RequireBrace("{a[1,2].txt,b.log}", 0, {"a1.txt", "a2.txt", "b.log"});
    RequireBrace("{a1\\,b}.txt", GlobNoescape, {});

    TestGlob empty{};
    Require(glob_nid_postfix("{}", GlobBrace | GlobNocheck, nullptr, &empty) == 0);
    Require(Paths(empty) == std::vector<std::string>{"{}"});
    globfree_nid_postfix(&empty);
}

void TestBraceNoMatch() {
    RequireBrace("{x,y}.none", 0, {});
    RequireBrace("{x,y}.none", GlobNocheck, {"{x,y}.none"});
    RequireBrace("{x,a1}.txt", GlobNocheck, {"a1.txt"});
    RequireBrace("{x,y}.none", GlobNomagic, {"{x,y}.none"});
    RequireBrace("{x*,y}.none", GlobNomagic, {});
    RequireBrace("{missing[,other}.none", GlobNomagic, {"{missing[,other}.none"});
    RequireBrace("{missing[1],other}.none", GlobNomagic, {});
}

void TestBraceAppend() {
    TestGlob glob{};
    Require(glob_nid_postfix("/anyps5-glob-test/b.log", 0, nullptr, &glob) == 0);
    Require(glob_nid_postfix("/anyps5-glob-test/{a2,a1}.txt", GlobBrace | GlobAppend, nullptr, &glob) == 0);
    const std::vector<std::string> expected = {"/anyps5-glob-test/b.log", "/anyps5-glob-test/a1.txt", "/anyps5-glob-test/a2.txt"};
    Require(Paths(glob) == expected && glob.matchc == 2);
    globfree_nid_postfix(&glob);
}

void TestQuote() {
    TestGlob glob{};
    const char* pattern = "/anyps5-glob-test/a\\1.txt";
    Require(glob_nid_postfix(pattern, GlobQuote, nullptr, &glob) == 0);
    Require(Paths(glob) == std::vector<std::string>{"/anyps5-glob-test/a1.txt"});
    Require((glob.flags & GlobQuote) != 0);
    globfree_nid_postfix(&glob);

    Require(glob_nid_postfix("/anyps5-glob-test/a\\*.txt", GlobQuote, nullptr, &glob) == GlobNomatch);
    globfree_nid_postfix(&glob);
    Require(glob_nid_postfix(pattern, GlobQuote | GlobNoescape, nullptr, &glob) == GlobNomatch);
    globfree_nid_postfix(&glob);
}

void TestUnsupportedFlagThrows() {
    TestGlob glob{};
    bool thrown = false;
    try {
        glob_nid_postfix("/anyps5-glob-test/a1.txt", GlobTilde, nullptr, &glob);
    } catch (const std::exception&) {
        thrown = true;
    }
    Require(thrown);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    std::random_device random;
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-glob-test-" + std::to_string(random()) + "-" + std::to_string(random()));
    Require(std::filesystem::create_directory(root));
    Create(root / "a1.txt");
    Create(root / "a2.txt");
    Create(root / "b.log");
    Create(root / ".hidden");
    Create(root / "{a1,a2}.md");
    Create(root / "{open");
    Require(std::filesystem::create_directory(root / "dir1"));
    Create(root / "dir1" / "x.txt");
    AddPathAlias_nid_no_patch("/anyps5-glob-test", root.string().c_str());

    TestWildcardAndSort(root);
    TestHiddenFilesNeedExplicitDot(root);
    TestNestedComponents(root);
    TestMarkAddsSlashToDirectories(root);
    TestTrailingSlashKeepsSlash(root);
    TestRepeatedSeparatorsAreKept(root);
    TestTrailingSlashMatchesDirectoriesOnly(root);
    TestNoMatchAndNocheck();
    TestAppendAndDooffs();
    TestFailedPublishKeepsPreviousResults();
    TestNosortKeepsAllMatches();
    TestBraceChoices();
    TestBraceOrder();
    TestBraceLiterals();
    TestBraceNoMatch();
    TestBraceAppend();
    TestQuote();
    TestUnsupportedFlagThrows();

    RemovePathAlias_nid_no_patch("/anyps5-glob-test");
    Require(std::filesystem::remove_all(root) > 0);
    return 0;
}
