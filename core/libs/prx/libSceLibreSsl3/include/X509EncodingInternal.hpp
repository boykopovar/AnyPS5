#pragma once

#include <span>
#include <vector>

namespace LibreSsl3Internal {

bool ValidAsn1Time_nid_no_patch(std::span<const unsigned char> text, bool generalized);
std::vector<unsigned char> EncodeCertificateInfo_nid_no_patch(const void* guestInfo, std::span<const unsigned char> algorithm);

}
