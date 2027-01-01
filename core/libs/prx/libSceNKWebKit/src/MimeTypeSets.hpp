#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <array>
#include <cstddef>
#include <initializer_list>
#include <vector>

namespace NKWebKit::WtfAbi {

struct CaseInsensitiveStringSet {
    StringImpl** table;
};

static_assert(sizeof(CaseInsensitiveStringSet) == 8);
static_assert(alignof(CaseInsensitiveStringSet) == 8);

struct CaseInsensitiveStringSet608 {
    CaseInsensitiveStringSet keys;
    unsigned size;
    unsigned mask;
    unsigned count;
    unsigned deleted;
};

static_assert(sizeof(CaseInsensitiveStringSet608) == 24);
static_assert(offsetof(CaseInsensitiveStringSet608, keys) == 0);
static_assert(offsetof(CaseInsensitiveStringSet608, size) == 8);
static_assert(offsetof(CaseInsensitiveStringSet608, mask) == 12);
static_assert(offsetof(CaseInsensitiveStringSet608, count) == 16);
static_assert(offsetof(CaseInsensitiveStringSet608, deleted) == 20);

}  // namespace NKWebKit::WtfAbi

namespace NKWebKit::WebCoreAbi {

class MimeTypeInput {
public:
    const WtfAbi::StringImpl* Read(const WtfAbi::String& type);
    const WtfAbi::StringImpl* ReadEntry(const WtfAbi::StringImpl* entry, unsigned length);

private:
    WtfAbi::StringImpl m_impl{};
    std::array<char16_t, 64> m_inline;
    std::vector<char16_t> m_overflow;
};

WtfAbi::CaseInsensitiveStringSet608 MakeMimeTypeSet608(std::initializer_list<const char*> names, std::initializer_list<const char*> extraNames = {});
WtfAbi::CaseInsensitiveStringSet MakeMimeTypeSet(std::initializer_list<const char*> names, std::initializer_list<const char*> extraNames = {});
bool ContainsMimeType(const WtfAbi::CaseInsensitiveStringSet& set, const WtfAbi::StringImpl& key);
const WtfAbi::CaseInsensitiveStringSet& PdfMimeTypeSet();
const WtfAbi::CaseInsensitiveStringSet& SupportedImageMimeTypeSet();
const WtfAbi::CaseInsensitiveStringSet& UnsupportedTextMimeTypeSet();

}  // namespace NKWebKit::WebCoreAbi
