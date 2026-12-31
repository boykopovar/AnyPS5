#pragma once

#include "prx/libSceNKWebKit/src/SessionHistoryEncoding.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include <optional>
#include <string>
#include <utility>

namespace NKWebKit {

class SessionState final : public ObjectOf<ObjectType::SessionState> {
public:
    explicit SessionState(SessionHistory history) : history(std::move(history)) {}

    const SessionHistory history;
};

SessionText SessionTextOfAddress(const std::string& address);
SessionText ParseSessionAddress(const SessionText& address);
std::optional<SessionHistory> ReadSessionState(const Data& data);
Retained<Data> EncodeSessionState(const SessionHistory& history);

}  // namespace NKWebKit
