#pragma once

#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <iterator>

namespace NKWebKit {

void CopyInClient(void* destination, const void* source, std::size_t size, const char* function);

template <typename TLatest, typename... TOlder>
TLatest ReadClient(const decltype(TLatest::base)* source, const char* function, std::size_t latestSize = sizeof(TLatest)) {
    const std::size_t sizes[] = {sizeof(TOlder)..., latestSize};
    TLatest client{};
    if (!source) return client;
    decltype(TLatest::base) base{};
    CopyInClient(&base, source, sizeof(base), function);
    if (base.version < 0) GuestFault_nid_no_patch(function);
    if (static_cast<std::size_t>(base.version) < std::size(sizes)) CopyInClient(&client, source, sizes[base.version], function);
    return client;
}

}  // namespace NKWebKit
