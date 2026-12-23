#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "LibcInternal empty facet members: %s\n", message);
        std::abort();
    }
}

}

int main() {
    unsigned char object[0x80];
    unsigned char locinfo[0x80];
    std::memset(object, 0xa5, sizeof(object));
    std::memset(locinfo, 0x5a, sizeof(locinfo));
    unsigned char untouchedObject[sizeof(object)];
    unsigned char untouchedLocinfo[sizeof(locinfo)];
    std::memcpy(untouchedObject, object, sizeof(object));
    std::memcpy(untouchedLocinfo, locinfo, sizeof(locinfo));
    libSceLibcInternalInventory_021_nid_no_patch(object);
    libSceLibcInternalInventory_022_nid_no_patch(object);
    libSceLibcInternalInventory_091_nid_no_patch(object);
    libSceLibcInternalInventory_097_nid_no_patch(object);
    libSceLibcInternalInventory_098_nid_no_patch(object);
    libSceLibcInternalInventory_102_nid_no_patch(object);
    libSceLibcInternalInventory_103_nid_no_patch(object);
    libSceLibcInternalInventory_111_nid_no_patch(object);
    libSceLibcInternalInventory_112_nid_no_patch(object);
    libSceLibcInternalInventory_117_nid_no_patch(object);
    libSceLibcInternalInventory_118_nid_no_patch(object);
    libSceLibcInternalInventory_119_nid_no_patch(object, locinfo);
    libSceLibcInternalInventory_125_nid_no_patch(object);
    libSceLibcInternalInventory_126_nid_no_patch(object);
    libSceLibcInternalInventory_127_nid_no_patch(object, locinfo);
    libSceLibcInternalInventory_132_nid_no_patch(object);
    libSceLibcInternalInventory_137_nid_no_patch(object);
    libSceLibcInternalInventory_138_nid_no_patch(object);
    libSceLibcInternalInventory_149_nid_no_patch(object, locinfo);
    libSceLibcInternalInventory_153_nid_no_patch(object);
    libSceLibcInternalInventory_154_nid_no_patch(object);
    libSceLibcInternalInventory_159_nid_no_patch(object);
    libSceLibcInternalInventory_160_nid_no_patch(object);
    libSceLibcInternalInventory_162_nid_no_patch(object);
    libSceLibcInternalInventory_168_nid_no_patch(object);
    libSceLibcInternalInventory_178_nid_no_patch(object);
    libSceLibcInternalInventory_185_nid_no_patch(object);
    libSceLibcInternalInventory_202_nid_no_patch(object, locinfo);
    libSceLibcInternalInventory_209_nid_no_patch(object);
    libSceLibcInternalInventory_210_nid_no_patch(object, locinfo);
    libSceLibcInternalInventory_213_nid_no_patch(object);
    libSceLibcInternalInventory_214_nid_no_patch(object);
    libSceLibcInternalInventory_217_nid_no_patch(object, locinfo);
    libSceLibcInternalInventory_224_nid_no_patch(object);
    libSceLibcInternalInventory_225_nid_no_patch(object);
    libSceLibcInternalInventory_227_nid_no_patch(object, locinfo);
    libSceLibcInternalInventory_231_nid_no_patch(object);
    libSceLibcInternalInventory_233_nid_no_patch(object);
    libSceLibcInternalInventory_234_nid_no_patch(object);
    _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_postfix(object, locinfo);
    _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_postfix(object);
    _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix(object);
    _ZNSt8messagesIwE5_InitERKSt8_Locinfo_nid_postfix(object, locinfo);
    _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix(object);
    _ZNSt7codecvtIcc9_MbstatetED2Ev_nid_postfix(object);
    _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_postfix(object);
    _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_postfix(object);
    _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_postfix(object);
    _ZNSt7codecvtIDsc9_MbstatetED1Ev_nid_postfix(object);
    _ZNSt7codecvtIcc9_MbstatetE5_InitERKSt8_Locinfo_nid_postfix(object, locinfo);
    _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_postfix(object);
    _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_postfix(object, locinfo);
    Require(std::memcmp(object, untouchedObject, sizeof(object)) == 0, "an empty member wrote the object");
    Require(std::memcmp(locinfo, untouchedLocinfo, sizeof(locinfo)) == 0, "an _Init member wrote the _Locinfo");
    return 0;
}
