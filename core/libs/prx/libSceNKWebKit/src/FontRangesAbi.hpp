#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace WebCore {

class Font;

}

namespace NKWebKit::WebCoreAbi {

enum class ExternalResourceDownloadPolicy : std::int32_t {
    Forbid = 0,
    Allow = 1,
};

struct FontAccessor {
    const void* const* vtable;
};

struct FontRange {
    std::int32_t from;
    std::int32_t to;
    FontAccessor* fontAccessor;
};

static_assert(std::is_standard_layout_v<FontRange>);
static_assert(sizeof(FontRange) == 16);
static_assert(alignof(FontRange) == 8);
static_assert(offsetof(FontRange, from) == 0);
static_assert(offsetof(FontRange, to) == 4);
static_assert(offsetof(FontRange, fontAccessor) == 8);

struct FontRanges {
    FontRange* buffer;
    std::uint32_t capacity;
    std::uint32_t size;
    alignas(FontRange) unsigned char inlineStorage[sizeof(FontRange)];
};

static_assert(std::is_standard_layout_v<FontRanges>);
static_assert(sizeof(FontRanges) == 32);
static_assert(alignof(FontRanges) == 8);
static_assert(offsetof(FontRanges, buffer) == 0);
static_assert(offsetof(FontRanges, capacity) == 8);
static_assert(offsetof(FontRanges, size) == 12);
static_assert(offsetof(FontRanges, inlineStorage) == 16);

}
