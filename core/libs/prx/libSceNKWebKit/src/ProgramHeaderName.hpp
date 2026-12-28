#pragma once

#include "HttpHeaderNames.hpp"

#include <optional>
#include <type_traits>

namespace NKWebKit::HttpAbi {

int HeaderNumberInProgram_nid_no_patch(HTTPHeaderName name);
std::optional<HTTPHeaderName> HeaderNameInProgram_nid_no_patch(int number);

class ProgramHeaderName {
public:
    using enum HTTPHeaderName;

    ProgramHeaderName() = default;
    ProgramHeaderName(HTTPHeaderName name)
        : number(HeaderNumberInProgram_nid_no_patch(name)) {}

    std::optional<HTTPHeaderName> Name() const {
        return HeaderNameInProgram_nid_no_patch(number);
    }

    bool operator==(const ProgramHeaderName&) const = default;

private:
    int number;
};

static_assert(sizeof(ProgramHeaderName) == sizeof(int));
static_assert(std::is_trivially_copyable_v<ProgramHeaderName>);

}  // namespace NKWebKit::HttpAbi
