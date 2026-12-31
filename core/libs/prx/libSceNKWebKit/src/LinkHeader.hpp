#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit {

struct HeaderLink {
    std::u16string address;
    std::u16string relation;
    std::u16string crossOrigin;
    std::u16string destination;
    std::u16string mimeType;
    std::u16string media;
    std::u16string nonce;
    std::u16string referrerPolicy;
    bool isCrossOrigin{};
    bool hasRelation{};
};

std::vector<HeaderLink> ReadLinkHeader(std::u16string_view header);

}  // namespace NKWebKit
