#pragma once

#include "SceTypes.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

GuestLocale::OutputIterator APS5_VABI _ZNKSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_FputES3_RSt8ios_basecPKcmmmm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const char* digits, std::size_t beforePoint, std::size_t afterPoint, std::size_t trailing, std::size_t count);
GuestLocale::OutputIterator APS5_VABI _ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_FputES3_RSt8ios_basewPKcmmmm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, const char* digits, std::size_t beforePoint, std::size_t afterPoint, std::size_t trailing, std::size_t count);

}
