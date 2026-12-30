#pragma once

#include "prx/libSceNKWebKit/src/BlobRegistryAbi.hpp"

#include <cstdint>
#include <functional>

namespace NKWebKit {

std::uint64_t SizeOfProgramBlob(const WtfAbi::URL& url, const char* function);
void VisitBlobData(void* registry, const WtfAbi::URL& url, const std::function<void(const BlobAbi::BlobItem& item, std::int64_t length)>& visit, const char* function);

}  // namespace NKWebKit
