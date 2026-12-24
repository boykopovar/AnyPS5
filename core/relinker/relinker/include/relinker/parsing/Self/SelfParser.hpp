#pragma once

#include <relinker/parsing/Self/SelfTypes.hpp>

namespace Relinker::Self {

bool IsSelf(Bytes data);
Image ParseSelf(Bytes data);

}
