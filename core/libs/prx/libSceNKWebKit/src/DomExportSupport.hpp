#pragma once

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cerrno>
#include <stdexcept>
#include <string>

namespace NKWebKit::Dom {

inline void RequireWebKit613(const char* function) {
    if (ProgramWebKitVersion() != WebKitVersion::V613) NotImplemented_nid_no_patch(function);
}

template <typename TObject>
TObject& Readable(TObject* pointer, const char* function) {
    if (!pointer) throw std::invalid_argument(std::string(function) + ": null pointer");
    alignas(TObject) unsigned char copy[sizeof(TObject)];
    const int savedErrno = errno;
    const bool isReadable = GuestCopyIn_nid_no_patch(copy, pointer, sizeof(TObject));
    errno = savedErrno;
    if (!isReadable) throw std::invalid_argument(std::string(function) + ": unreadable pointer");
    return *pointer;
}

template <typename TObject>
TObject& Checked(TObject* pointer, const char* function) {
    RequireWebKit613(function);
    return Readable(pointer, function);
}

inline const WtfAbi::AtomString& NullAtom() {
    static const WtfAbi::AtomString value{WtfAbi::String()};
    return value;
}

inline const WtfAbi::AtomString& EmptyAtom() {
    static const WtfAbi::AtomString value{WtfAbi::String(WtfAbi::EmptyStringImpl())};
    return value;
}

inline const WtfAbi::AtomString& AsAtom(WtfAbi::StringImpl* const& impl) {
    static_assert(sizeof(WtfAbi::AtomString) == sizeof(WtfAbi::StringImpl*));
    return reinterpret_cast<const WtfAbi::AtomString&>(impl);
}

}
