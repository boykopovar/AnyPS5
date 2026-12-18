#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

extern "C" NKWebKit::WtfAbi::String APS5_VABI _ZN3WTF6String6numberEd(double value) {
    const auto text = NKWebKit::WtfAbi::NumberToString(value);
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}
