/*
 * Copyright (C) 2009 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/bridge/IdentifierRep.cpp
 */

#include "prx/libSceNKWebKit/include/IdentifierRepExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/GuestCString.hpp"

#include <cerrno>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace {

using WebCore::IdentifierRep;

struct Registry {
    std::mutex mutex;
    std::unordered_map<int, IdentifierRep*> numbers;
    std::unordered_map<std::u16string, IdentifierRep*> names;
    std::unordered_set<IdentifierRep*> valid;
};

Registry& Identifiers() {
    static auto* const registry = new Registry;
    return *registry;
}

std::u16string NameKey(const std::string& bytes) {
    if (bytes.empty()) return {};
    const auto string = _ZN3WTF6String26fromUTF8WithLatin1FallbackEPKhm(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    std::u16string key(view.length, 0);
    for (unsigned i = 0; i < view.length; ++i) key[i] = NKWebKit::WtfAbi::CodeUnitAt(view, i);
    return key;
}

}  // namespace

extern "C" {

WebCore::IdentifierRep* APS5_VABI _ZN7WebCore13IdentifierRep3getEPKc(const char* name) {
    if (!name) return nullptr;
    std::string bytes;
    const int savedErrno = errno;
    const bool readable = NKWebKit::CopyGuestCString(name, bytes);
    errno = savedErrno;
    if (!readable) throw std::invalid_argument("unreadable IdentifierRep name");

    auto& registry = Identifiers();
    const std::lock_guard lock(registry.mutex);
    auto& entry = registry.names[NameKey(bytes)];
    if (!entry) {
        auto identifier = std::make_unique<IdentifierRep>();
        std::unique_ptr<char, decltype(&_ZN3WTF8fastFreeEPv)> copy(_ZN3WTF10fastStrDupEPKc(bytes.c_str()), &_ZN3WTF8fastFreeEPv);
        identifier->string = copy.get();
        identifier->isString = true;
        registry.valid.insert(identifier.get());
        copy.release();
        entry = identifier.release();
    }
    return entry;
}

WebCore::IdentifierRep* APS5_VABI _ZN7WebCore13IdentifierRep3getEi(int number) {
    auto& registry = Identifiers();
    const std::lock_guard lock(registry.mutex);
    auto& entry = registry.numbers[number];
    if (!entry) {
        auto identifier = std::make_unique<IdentifierRep>();
        identifier->number = number;
        identifier->isString = false;
        if (number != 0 && number != -1) registry.valid.insert(identifier.get());
        entry = identifier.release();
    }
    return entry;
}

bool APS5_VABI _ZN7WebCore13IdentifierRep7isValidEPS0_(WebCore::IdentifierRep* identifier) {
    auto& registry = Identifiers();
    const std::lock_guard lock(registry.mutex);
    return registry.valid.contains(identifier);
}

}
