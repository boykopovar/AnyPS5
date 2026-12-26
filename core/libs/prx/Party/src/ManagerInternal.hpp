#pragma once

#include <memory>
#include <string>
#include <vector>

#include "prx/Party/include/Api.hpp"

struct PartyLocalUser {
    std::string entityId;
    std::string titlePlayerEntityToken;
};

struct PartyManagerState {
    std::string titleId;
    std::vector<std::unique_ptr<PartyLocalUser>> localUsers;
    std::vector<const PartyLocalUser*> localUserHandles;
};
