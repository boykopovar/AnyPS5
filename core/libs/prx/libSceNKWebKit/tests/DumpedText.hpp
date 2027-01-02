#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cstddef>
#include <string>

template<typename TDump>
std::string DumpedText(TDump dump) {
    using NKWebKit::WtfAbi::TextStream;
    constexpr std::size_t largestStreamSize = 56;
    static_assert(sizeof(TextStream) <= largestStreamSize);
    alignas(TextStream) std::byte storage[largestStreamSize]{};
    auto& stream = reinterpret_cast<TextStream&>(storage);
    dump(stream);
    const NKWebKit::WtfAbi::String text = _ZN3WTF10TextStream7releaseEv(&stream);
    if (!text.impl) return {};
    if (text.impl->hashAndFlags & 4) return {static_cast<const char*>(text.impl->data), text.impl->length};
    const auto* const characters = static_cast<const char16_t*>(text.impl->data);
    return {characters, characters + text.impl->length};
}
