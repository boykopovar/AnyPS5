#pragma once

#include "prx/libSceLibreSsl/include/Api.hpp"

#include <vector>

namespace LibreSsl {

std::vector<unsigned char> FullCertificateDer(const LibreSslX509* certificate, const char* function);

}
