#include "prx/libSceIcu/libSceIcu.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

std::string Context;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s: %s\n", Context.c_str(), what);
    std::abort();
}

void Equal(std::int32_t actual, std::int32_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "%s: %s: got %d, expected %d\n", Context.c_str(), what, actual, expected);
    std::abort();
}

void Append(std::u16string& text, std::uint32_t point) {
    Expect(point <= 0x10ffff, "valid test code point");
    if (point > 0xffff) {
        text += static_cast<char16_t>(0xd800 + ((point - 0x10000) >> 10));
        text += static_cast<char16_t>(0xdc00 + ((point - 0x10000) & 0x3ff));
    } else {
        text += static_cast<char16_t>(point);
    }
}

void Check(void* iterator, const std::u16string& text, const std::vector<std::int32_t>& boundaries,
           const std::vector<std::int32_t>& tags = {}) {
    std::int32_t status = 0;
    ubrk_setText(iterator, text.data(), static_cast<std::int32_t>(text.size()), &status);
    Expect(status <= 0, "setText success");
    Equal(ubrk_first(iterator), 0, "first");
    for (std::size_t index = 0; index < boundaries.size(); ++index) {
        if (index) Equal(ubrk_next(iterator), boundaries[index], "next");
        Equal(ubrk_current(iterator), boundaries[index], "current forward");
        if (!tags.empty()) Equal(ubrk_getRuleStatus(iterator), tags[index], "rule status forward");
    }
    Equal(ubrk_next(iterator), -1, "next DONE");
    Equal(ubrk_current(iterator), static_cast<std::int32_t>(text.size()), "current after DONE");
    Equal(ubrk_last(iterator), static_cast<std::int32_t>(text.size()), "last");
    for (std::size_t index = boundaries.size(); index-- > 0;) {
        if (index + 1 != boundaries.size()) Equal(ubrk_previous(iterator), boundaries[index], "previous");
        Equal(ubrk_current(iterator), boundaries[index], "current reverse");
        if (!tags.empty()) Equal(ubrk_getRuleStatus(iterator), tags[index], "rule status reverse");
    }
    Equal(ubrk_previous(iterator), -1, "previous DONE");
    for (std::int32_t offset = -1; offset <= static_cast<std::int32_t>(text.size()) + 1; ++offset) {
        auto normalized = std::clamp(offset, 0, static_cast<std::int32_t>(text.size()));
        if (normalized > 0 && normalized < static_cast<std::int32_t>(text.size()) &&
            text[normalized] >= 0xdc00 && text[normalized] <= 0xdfff &&
            text[normalized - 1] >= 0xd800 && text[normalized - 1] <= 0xdbff) --normalized;
        const auto after = std::upper_bound(boundaries.begin(), boundaries.end(), normalized);
        Equal(ubrk_following(iterator, offset), offset < 0 ? 0 : after == boundaries.end() ? -1 : *after, "following");
        const auto before = std::lower_bound(boundaries.begin(), boundaries.end(), normalized);
        Equal(ubrk_preceding(iterator, offset), offset > static_cast<std::int32_t>(text.size()) ? boundaries.back() :
              before == boundaries.begin() ? -1 : *std::prev(before), "preceding");
        Equal(ubrk_isBoundary(iterator, offset), std::binary_search(boundaries.begin(), boundaries.end(), offset), "isBoundary");
        if (offset >= 0 && offset <= static_cast<std::int32_t>(text.size())) {
            const auto at = std::lower_bound(boundaries.begin(), boundaries.end(), offset);
            Equal(ubrk_current(iterator), *at, "isBoundary positions at next boundary");
        }
    }
}

template <typename Call>
bool Faults(Call call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

void* Open(std::int32_t type, const char* locale = "en") {
    std::int32_t status = 0;
    auto* iterator = ubrk_open(type, locale, nullptr, 0, &status);
    Expect(iterator && status <= 0, "open");
    return iterator;
}

UText PrepareText(const char16_t* data, std::int64_t length) {
    UText text{};
    text.magic = 0x345ad82c;
    text.sizeOfStruct = sizeof(text);
    std::int32_t status = 0;
    Expect(utext_openUChars_nid_postfix(&text, data, length, &status) == &text && status <= 0, "open UText");
    return text;
}

int Clones;
int Closes;
int LiveBlocks;
int Allocations;

void* APS5_VABI CountAllocate(const void*, std::size_t size) {
    auto* block = std::malloc(size);
    if (block) {
        ++Allocations;
        ++LiveBlocks;
    }
    return block;
}

void* APS5_VABI CountReallocate(const void*, void* block, std::size_t size) {
    return std::realloc(block, size);
}

void APS5_VABI CountFree(const void*, void* block) {
    if (block) --LiveBlocks;
    std::free(block);
}

UText* APS5_VABI TextClone(UText* destination, const UText* source, std::int8_t deep, std::int32_t* status) {
    Expect(!deep, "shallow clone");
    if (source->c) {
        if (source->c == 2) {
            destination = utext_setup_nid_postfix(destination, 64, status);
            Expect(destination && destination->pExtra && !destination->pFuncs, "extra space before clone failure");
        }
        *status = 16;
        return nullptr;
    }
    destination = utext_setup_nid_postfix(destination, 0, status);
    if (*status > 0) return destination;
    ++Clones;
    const auto flags = destination->flags;
    *destination = *source;
    destination->flags = flags;
    return destination;
}

void APS5_VABI TextClose(UText*) {
    ++Closes;
}

std::int64_t APS5_VABI TextLength(UText* text) {
    return text->chunkNativeLimit;
}

std::int64_t APS5_VABI TextByteIndex(const UText* text) {
    return 3 * text->chunkOffset;
}

std::int32_t APS5_VABI TextChunkOffset(const UText*, std::int64_t index) {
    return static_cast<std::int32_t>(index / 3);
}

std::int8_t APS5_VABI TextAccess(UText* text, std::int64_t index, std::int8_t forward) {
    text->chunkOffset = TextChunkOffset(text, std::clamp(index, std::int64_t{0}, text->chunkNativeLimit));
    return forward ? index >= 0 && index < text->chunkNativeLimit : index > 0 && index <= text->chunkNativeLimit;
}

std::int64_t APS5_VABI ChunkedLength(UText*) {
    return 9;
}

std::int64_t APS5_VABI ChunkedIndex(const UText* text) {
    if (text->chunkNativeStart == 0) return text->chunkOffset;
    return std::min<std::int64_t>(9, 2 + 3 * text->chunkOffset);
}

std::int32_t APS5_VABI ChunkedOffset(const UText* text, std::int64_t index) {
    if (text->chunkNativeStart == 0) return static_cast<std::int32_t>(index);
    return index == 9 ? 3 : static_cast<std::int32_t>((index - 2) / 3);
}

std::int8_t APS5_VABI ChunkedAccess(UText* text, std::int64_t index, std::int8_t forward) {
    const bool first = index < 2 || (index == 2 && !forward);
    text->chunkNativeStart = first ? 0 : 2;
    text->chunkNativeLimit = first ? 2 : 9;
    text->chunkContents = static_cast<const char16_t*>(text->context) + text->chunkNativeStart;
    text->chunkLength = first ? 2 : 3;
    text->nativeIndexingLimit = first ? 2 : 0;
    text->chunkOffset = ChunkedOffset(text, std::clamp(index, std::int64_t{0}, std::int64_t{9}));
    return forward ? index >= 0 && index < 9 : index > 0 && index <= 9;
}

void ChunkedInput() {
    Context = "two-chunk break input";
    auto* iterator = Open(0);
    auto text = PrepareText(u"ab\u4e00\u4e01c", 5);
    UTextFuncs functions = *text.pFuncs;
    functions.clone = TextClone;
    functions.close = TextClose;
    functions.access = ChunkedAccess;
    functions.nativeLength = ChunkedLength;
    functions.mapOffsetToNative = ChunkedIndex;
    functions.mapNativeIndexToUTF16 = ChunkedOffset;
    text.pFuncs = &functions;
    ChunkedAccess(&text, 0, true);
    std::int32_t status = 0;
    ubrk_setUText(iterator, &text, &status);
    Equal(status, 0, "set chunked input");
    utext_close(&text);
    for (const int index : {1, 2, 5, 8, 9, -1}) Equal(ubrk_next(iterator), index, "forward chunk boundary");
    for (const int index : {8, 5, 2, 1, 0, -1}) Equal(ubrk_previous(iterator), index, "backward chunk boundary");
    Equal(ubrk_following(iterator, 1), 2, "reach chunk end");
    Equal(ubrk_following(iterator, 2), 5, "enter mapped chunk");
    Equal(ubrk_following(iterator, 4), 5, "inside mapped character");
    Equal(ubrk_previous(iterator), 2, "reverse to split");
    Equal(ubrk_previous(iterator), 1, "return to direct mapping");
    ubrk_close(iterator);
}

void UTextInput() {
    Context = "UText break input";
    auto* iterator = Open(0);
    std::int32_t status = 0;
    auto first = PrepareText(u"a\U0001f600b\u0301", -1);
    utext_setNativeIndex_nid_postfix(&first, 3);
    ubrk_setUText(iterator, &first, &status);
    Equal(status, 0, "set status");
    Equal(static_cast<std::int32_t>(utext_getNativeIndex_nid_postfix(&first)), 3, "caller cursor");
    utext_close(&first);
    Equal(ubrk_current(iterator), 0, "set resets position");
    Equal(ubrk_next(iterator), 1, "ASCII");
    Equal(ubrk_next(iterator), 3, "supplementary character");

    std::u16string moved = u"a\U0001f600b\u0301";
    auto second = PrepareText(moved.data(), moved.size());
    ubrk_refreshUText_nid_postfix(iterator, &second, &status);
    Equal(status, 0, "refresh status");
    Equal(ubrk_current(iterator), 3, "refresh retains position");
    Equal(static_cast<std::int32_t>(utext_getNativeIndex_nid_postfix(&second)), 0, "refresh source cursor");
    utext_close(&second);
    Equal(ubrk_next(iterator), 5, "combining mark");
    Equal(ubrk_previous(iterator), 3, "reverse traversal");

    status = 15;
    ubrk_setUText(iterator, nullptr, &status);
    ubrk_refreshUText_nid_postfix(iterator, nullptr, &status);
    Equal(status, 15, "preexisting failure");
    Equal(ubrk_current(iterator), 3, "failure preserves position");
    status = 0;
    ubrk_refreshUText_nid_postfix(iterator, nullptr, &status);
    Equal(status, 1, "null refresh input");
    status = 0;
    Expect(Faults([&] { ubrk_setUText(iterator, nullptr, &status); }), "null set input");
    Expect(Faults([&] { ubrk_setUText(nullptr, nullptr, &status); }), "null set iterator");
    Expect(Faults([&] { ubrk_setUText(iterator, nullptr, nullptr); }), "null set status");
    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(nullptr, nullptr, &status); }), "null refresh iterator");
    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(iterator, nullptr, nullptr); }), "null refresh status");

    auto shorter = PrepareText(u"x", 1);
    ubrk_refreshUText_nid_postfix(iterator, &shorter, &status);
    Equal(status, 1, "refresh cannot restore position");
    utext_close(&shorter);
    status = 0;

    auto custom = PrepareText(u"\u4e00\u4e01\u4e02", 3);
    UTextFuncs functions = *custom.pFuncs;
    functions.clone = TextClone;
    functions.close = TextClose;
    functions.access = TextAccess;
    functions.nativeLength = TextLength;
    functions.mapOffsetToNative = TextByteIndex;
    functions.mapNativeIndexToUTF16 = TextChunkOffset;
    custom.pFuncs = &functions;
    custom.nativeIndexingLimit = 0;
    custom.chunkNativeLimit = 9;
    custom.chunkOffset = 2;
    ubrk_setUText(iterator, &custom, &status);
    Equal(status, 0, "custom status");
    Equal(Clones, 1, "clone count");
    Equal(custom.chunkOffset, 2, "custom source preserved");
    Equal(ubrk_next(iterator), 3, "first byte boundary");
    Equal(ubrk_following(iterator, 4), 6, "inside a multibyte character");
    Equal(ubrk_last(iterator), 9, "byte length");
    Equal(ubrk_previous(iterator), 6, "previous byte boundary");
    custom.c = 1;
    ubrk_refreshUText_nid_postfix(iterator, &custom, &status);
    Equal(status, 16, "clone refusal");
    Equal(Closes, 0, "preserve old provider on clone refusal");
    status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, CountAllocate, CountReallocate, CountFree, &status);
    Equal(status, 0, "track extra storage");
    custom.c = 2;
    for (int attempt = 0; attempt < 3; ++attempt) {
        status = 0;
        ubrk_refreshUText_nid_postfix(iterator, &custom, &status);
        Equal(status, 16, "clone refusal after setup");
        Equal(Allocations, attempt + 1, "allocated extra storage");
        Equal(LiveBlocks, 0, "released failed clone storage");
        Equal(Closes, 0, "preserve original provider");
        Equal(ubrk_current(iterator), 6, "preserve position after setup failure");
    }
    status = 0;
    custom.c = 0;
    ubrk_refreshUText_nid_postfix(iterator, &custom, &status);
    Equal(status, 0, "custom refresh");
    Equal(Clones, 2, "refresh clone");
    Equal(Closes, 1, "replace provider");
    utext_close(&custom);
    Equal(ubrk_current(iterator), 6, "custom position");
    Equal(ubrk_previous(iterator), 3, "seek after caller close");
    ubrk_close(iterator);
    Equal(Closes, 3, "release caller and both clones");
    u_cleanup_nid_postfix();
}

void RuleStatusVector() {
    Context = "rule status vector";
    void* iterator = Open(1);
    const std::u16string text = u"ab 12";
    std::int32_t status = 0;
    ubrk_setText(iterator, text.data(), static_cast<std::int32_t>(text.size()), &status);
    for (const std::int32_t expected : {200, 0, 100}) {
        ubrk_next(iterator);
        std::array<std::int32_t, 3> values = {-7, -7, -7};
        status = 0;
        Equal(ubrk_getRuleStatusVec_nid_postfix(iterator, values.data(), 3, &status), 1, "count");
        Equal(status, 0, "status");
        Equal(values[0], expected, "value");
        Equal(values[0], ubrk_getRuleStatus(iterator), "same as the single status");
        Equal(values[1], -7, "past the count");
        status = -124;
        Equal(ubrk_getRuleStatusVec_nid_postfix(iterator, values.data(), 1, &status), 1, "exact capacity");
        Equal(status, -124, "warning kept");
        for (const std::int32_t capacity : {0, -1}) {
            status = 0;
            Equal(ubrk_getRuleStatusVec_nid_postfix(iterator, nullptr, capacity, &status), 1, "preflight count");
            Equal(status, 15, "preflight status");
        }
        status = 7;
        values[0] = -7;
        Equal(ubrk_getRuleStatusVec_nid_postfix(iterator, values.data(), 3, &status), 0, "preexisting failure");
        Equal(status, 7, "failure kept");
        Equal(values[0], -7, "failure writes nothing");
    }
    std::int32_t value = 0;
    Expect(Faults([&] { ubrk_getRuleStatusVec_nid_postfix(nullptr, &value, 1, &status); }), "null iterator");
    Expect(Faults([&] { ubrk_getRuleStatusVec_nid_postfix(iterator, &value, 1, nullptr); }), "null status");
    ubrk_close(iterator);
}

void Locales() {
    Context = "locale by type";
    void* iterator = Open(1, "en_US");
    void* japanese = Open(2, "ja_JP");
    std::int32_t status = 0;
    Expect(ubrk_getLocaleByType_nid_postfix(iterator, 0, &status) == std::string("root"), "actual root");
    Expect(ubrk_getLocaleByType_nid_postfix(iterator, 1, &status) == std::string("en_US"), "valid en_US");
    Expect(ubrk_getLocaleByType_nid_postfix(japanese, 0, &status) == std::string("ja"), "actual ja");
    Expect(ubrk_getLocaleByType_nid_postfix(japanese, 1, &status) == std::string("ja"), "valid ja");
    Equal(status, 0, "status");
    for (const std::int32_t type : {-1, 2, 3}) {
        status = 0;
        Expect(!ubrk_getLocaleByType_nid_postfix(iterator, type, &status), "other type");
        Equal(status, 1, "other type status");
    }
    status = 0;
    Expect(!ubrk_getLocaleByType_nid_postfix(nullptr, 0, &status), "null iterator");
    Equal(status, 1, "null iterator status");
    status = 7;
    Expect(!ubrk_getLocaleByType_nid_postfix(iterator, 0, &status), "preexisting failure");
    Expect(!ubrk_getLocaleByType_nid_postfix(nullptr, 0, &status), "null iterator after failure");
    Equal(status, 7, "failure kept");
    Expect(Faults([&] { ubrk_getLocaleByType_nid_postfix(iterator, 0, nullptr); }), "null status");
    ubrk_close(japanese);
    ubrk_close(iterator);
}

void Cloning() {
    Context = "safe clone";
    void* iterator = Open(1, "en_US");
    const std::u16string text = u"ab 12 cd";
    std::int32_t status = 0;
    ubrk_setText(iterator, text.data(), static_cast<std::int32_t>(text.size()), &status);
    ubrk_next(iterator);
    void* clone = ubrk_safeClone_nid_postfix(iterator, nullptr, nullptr, &status);
    Expect(clone && clone != iterator, "clone");
    Equal(status, -126, "allocated warning");
    Equal(ubrk_current(clone), 2, "clone position");
    Equal(ubrk_getRuleStatus(clone), 200, "clone rule status");
    Equal(ubrk_next(clone), 3, "clone advances");
    Equal(ubrk_current(iterator), 2, "source stays");
    ubrk_close(iterator);
    Equal(ubrk_next(clone), 5, "clone outlives the source");
    status = 0;
    Expect(ubrk_getLocaleByType_nid_postfix(clone, 1, &status) == std::string("en_US"), "clone locale");

    std::int32_t size = 0;
    char stack[64];
    Expect(!ubrk_safeClone_nid_postfix(clone, stack, &size, &status), "preflight");
    Equal(size, 1, "preflight size");
    Equal(status, 0, "preflight status");
    size = 64;
    void* second = ubrk_safeClone_nid_postfix(clone, stack, &size, &status);
    Expect(second && second != static_cast<void*>(stack), "clone with a buffer");
    Equal(size, 1, "clone size");
    Equal(status, -126, "clone with a buffer status");
    Equal(ubrk_current(second), 5, "second clone position");
    ubrk_close(second);

    size = 64;
    status = 0;
    Expect(!ubrk_safeClone_nid_postfix(nullptr, nullptr, &size, &status), "null iterator");
    Equal(status, 1, "null iterator status");
    status = 7;
    Expect(!ubrk_safeClone_nid_postfix(clone, nullptr, &size, &status), "preexisting failure");
    Equal(status, 7, "failure kept");
    Equal(size, 64, "size kept");
    Expect(!ubrk_safeClone_nid_postfix(clone, nullptr, &size, nullptr), "null status");
    ubrk_close(clone);
}

void Unicode(std::int32_t type) {
    const char* files[] = {"GraphemeBreakTest.txt", "WordBreakTest.txt", "LineBreakTest.txt", "SentenceBreakTest.txt"};
    std::ifstream input(std::string(ANYPS5_ICU_BREAK_TEST_DATA) + "/" + files[type]);
    Expect(input.good(), "open Unicode test data");
    void* iterator = Open(type);
    std::string line;
    int number = 0;
    int count = 0;
    while (std::getline(input, line)) {
        ++number;
        line = line.substr(0, line.find('#'));
        std::istringstream tokens(line);
        std::string token;
        std::u16string text;
        std::vector<std::int32_t> boundaries;
        while (tokens >> token) {
            if (token == "÷") boundaries.push_back(static_cast<std::int32_t>(text.size()));
            else if (token != "×") Append(text, static_cast<std::uint32_t>(std::stoul(token, nullptr, 16)));
        }
        if (text.empty()) continue;
        if (boundaries.empty() || boundaries.front() != 0) boundaries.insert(boundaries.begin(), 0);
        Context = std::string(files[type]) + ":" + std::to_string(number);
        Check(iterator, text, boundaries);
        ++count;
    }
    Expect(count > 400, "complete Unicode test file");
    ubrk_close(iterator);
    std::printf("%s: %d source cases passed\n", files[type], count);
}

std::u16string Decode(const std::string& input) {
    std::u16string result;
    for (std::size_t i = 0; i < input.size();) {
        auto point = static_cast<unsigned char>(input[i++]);
        std::uint32_t value = point;
        if (point == '\\') {
            Expect(i < input.size(), "test escape");
            const char escaped = input[i++];
            if (escaped == 'u' || escaped == 'U') {
                const auto length = escaped == 'u' ? 4 : 8;
                value = static_cast<std::uint32_t>(std::stoul(input.substr(i, length), nullptr, 16));
                i += length;
            } else if (escaped == 'n') value = '\n';
            else if (escaped == 'r') value = '\r';
            else if (escaped == 't') value = '\t';
            else value = static_cast<unsigned char>(escaped);
        } else if (point >= 0xc0) {
            int extra = point < 0xe0 ? 1 : point < 0xf0 ? 2 : 3;
            value &= (1u << (6 - extra)) - 1;
            while (extra--) value = (value << 6) | (static_cast<unsigned char>(input[i++]) & 0x3f);
        }
        Append(result, value);
    }
    return result;
}

void SourceExamples() {
    std::ifstream input(std::string(ANYPS5_ICU_BREAK_TEST_DATA) + "/rbbitst.txt");
    Expect(input.good(), "open ICU regression data");
    const std::array selected = {94, 95, 668, 669, 677, 788, 791, 795, 796, 1242, 1250, 1255, 1325};
    std::string line;
    std::int32_t type = -1;
    std::string locale = "en";
    int number = 0;
    int count = 0;
    while (std::getline(input, line)) {
        ++number;
        if (line.starts_with("<locale ")) locale = line.substr(8, line.find('>') - 8);
        if (line == "<char>") type = 0;
        if (line == "<word>") type = 1;
        if (line == "<line>") type = 2;
        if (line == "<sent>") type = 3;
        if (std::find(selected.begin(), selected.end(), number) == selected.end()) continue;
        Context = "rbbitst.txt:" + std::to_string(number);
        Expect(line.starts_with("<data>") && line.find("</data>") != std::string::npos, "selected source fixture");
        auto source = Decode(line.substr(6, line.find("</data>") - 6));
        std::u16string text;
        std::vector<std::int32_t> boundaries;
        std::vector<std::int32_t> tags;
        for (std::size_t i = 0; i < source.size(); ++i) {
            if (source[i] == u'•' || source[i] == u'<') {
                int tag = 0;
                if (source[i] == u'<') {
                    while (++i < source.size() && source[i] != u'>') tag = tag * 10 + source[i] - u'0';
                }
                boundaries.push_back(static_cast<std::int32_t>(text.size()));
                tags.push_back(tag);
            } else text += source[i];
        }
        void* iterator = Open(type, locale.c_str());
        Check(iterator, text, boundaries, tags);
        ubrk_close(iterator);
        ++count;
    }
    Equal(count, static_cast<int>(selected.size()), "all ICU fixtures read");
}

void Api() {
    Context = "API";
    for (int type = 0; type < 4; ++type) {
        void* iterator = Open(type);
        Check(iterator, u"", {0});
        ubrk_close(iterator);
    }
    void* iterator = Open(0);
    Check(iterator, std::u16string(u"a\0b", 3), {0, 1, 2, 3});
    std::int32_t status = 0;
    ubrk_setText(iterator, u"a\0b", -1, &status);
    Equal(ubrk_last(iterator), 1, "terminated text");
    ubrk_setText(iterator, nullptr, 0, &status);
    Equal(ubrk_last(iterator), 0, "null empty text");
    for (auto length : {-2, 1}) {
        status = 0;
        ubrk_setText(iterator, nullptr, length, &status);
        Equal(status, 1, "invalid text");
    }
    status = 15;
    ubrk_setText(iterator, u"new text", -1, &status);
    Equal(status, 15, "input failure preserved");
    Equal(ubrk_last(iterator), 0, "failed setText preserves text");
    status = -128;
    ubrk_setText(iterator, u"xy", -1, &status);
    Equal(status, -128, "input warning preserved");
    Equal(ubrk_last(iterator), 2, "warning allows setText");
    ubrk_close(iterator);
    ubrk_close(nullptr);
    status = 0;
    Expect(!ubrk_open(99, "en", u"a", 1, &status), "invalid iterator type");
    Equal(status, 1, "invalid type error");
    status = 15;
    Expect(!ubrk_open(0, "en", u"a", 1, &status), "input failure prevents open");
    Equal(status, 15, "open preserves failure");
    status = 0;
    iterator = ubrk_open(0, "zz_ZZ", u"a", 1, &status);
    Expect(iterator && status == -127, "unknown locale uses root with default warning");
    Equal(ubrk_last(iterator), 1, "fallback iterator works");
    ubrk_close(iterator);
    status = 0;
    iterator = ubrk_open(0, "en", nullptr, -99, &status);
    Expect(iterator && status <= 0, "null open text ignores length");
    ubrk_close(iterator);
    status = 0;
    iterator = ubrk_open(0, "en", u"a", -2, &status);
    Expect(iterator && status == 1, "invalid open text returns allocated iterator and error");
    ubrk_close(iterator);
    const auto count = ubrk_countAvailable();
    Expect(count > 100, "locale availability");
    for (const auto index : {-1, count}) {
        Expect(Faults([index] { ubrk_getAvailable(index); }), "locale bounds fault where ICU reads outside its array");
    }
    Expect(Faults([] { ubrk_first(nullptr); }), "null iterator faults");
    Expect(Faults([] { ubrk_open(0, "en", nullptr, 0, nullptr); }), "null open status faults");
    Expect(!ubrk_getAvailable(count + 1), "locale index beyond count returns null");
    bool en = false;
    bool th = false;
    for (int i = 0; i < count; ++i) {
        const char* available = ubrk_getAvailable(i);
        Expect(available && *available, "available locale name");
        en |= std::string(available) == "en";
        th |= std::string(available) == "th";
    }
    Expect(en && th, "English and Thai locales available");
    auto worker = [] {
        auto* own = Open(0);
        for (int i = 0; i < 100; ++i) {
            std::int32_t error = 0;
            ubrk_setText(own, u"a\u0301\U0001f600", 4, &error);
            Expect(error <= 0, "concurrent setText");
            Equal(ubrk_first(own), 0, "concurrent first");
            Equal(ubrk_next(own), 2, "concurrent next");
            Equal(ubrk_next(own), 4, "concurrent supplementary");
        }
        ubrk_close(own);
    };
    std::thread first(worker);
    std::thread second(worker);
    first.join();
    second.join();
}

void GuestDefault() {
    Context = "guest default locale";
    std::int32_t status = 0;
    uloc_setDefault_nid_postfix("el", &status);
    Expect(status <= 0, "set Greek guest default");
    const std::u16string greek = u"\u0391\u03b2; \u0393\u03b4.";
    for (const char* locale : {static_cast<const char*>(nullptr), "el"}) {
        void* iterator = Open(3, locale);
        Check(iterator, greek, {0, 4, 7});
        ubrk_close(iterator);
    }
    void* iterator = Open(3, "");
    Check(iterator, greek, {0, 7});
    ubrk_close(iterator);
    status = 0;
    uloc_setDefault_nid_postfix("en_US", &status);
    Expect(status <= 0, "set English guest default");
    for (const char* locale : {static_cast<const char*>(nullptr), "en_US"}) {
        iterator = Open(1, locale);
        Check(iterator, u"a.b", {0, 3});
        ubrk_close(iterator);
    }
    iterator = Open(1, "en_US_POSIX");
    Check(iterator, u"a.b", {0, 1, 2, 3});
    ubrk_close(iterator);
    status = 15;
    Expect(!ubrk_open(3, nullptr, greek.data(), static_cast<std::int32_t>(greek.size()), &status),
           "null locale open preserves failure");
    Equal(status, 15, "null locale failure status");
}

}

int main(int argc, char** argv) {
    if (argc == 2) Unicode(std::stoi(argv[1]));
    else {
        UTextInput();
        ChunkedInput();
        SourceExamples();
        Api();
        RuleStatusVector();
        Locales();
        Cloning();
        GuestDefault();
    }
}
