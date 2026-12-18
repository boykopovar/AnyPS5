#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

extern "C" NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(double value, unsigned precision, std::int32_t trailingZerosPolicy) {
    const auto text = NKWebKit::WtfAbi::NumberToFixedPrecisionString(value, precision, trailingZerosPolicy == 1);
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}
