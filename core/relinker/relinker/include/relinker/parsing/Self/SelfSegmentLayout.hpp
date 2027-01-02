#pragma once

#include <relinker/parsing/Self/SelfTypes.hpp>

namespace Relinker::Self {

void PlaceSelfSegments(Bytes data, Image& image);

}
