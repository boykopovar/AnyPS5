#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libSceFreeType/include/PostScriptPrivate.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include FT_TYPE1_TABLES_H

#include <algorithm>

using namespace FreeType;

extern "C" int APS5_VABI FT_Get_PS_Font_Private_nid_postfix(GuestFaceRec* face, GuestPSPrivate* output) {
    const GuestFace* owner = FaceOf(face);
    PS_PrivateRec native{};
    const int error = FT_Get_PS_Font_Private(owner ? owner->host : nullptr, output ? &native : nullptr);
    if (error != 0) return error;
    GuestPSPrivate value{};
    GuestArena::HostWrite write(output, sizeof(value));
    if (!write.Open() || !GuestWritable_nid_no_patch(output, sizeof(value))) return FT_Err_Invalid_Argument;
    if (!GuestCopyIn_nid_no_patch(&value, output, sizeof(value))) return FT_Err_Invalid_Argument;
    value.uniqueId = native.unique_id;
    value.lenIV = native.lenIV;
    value.numBlueValues = native.num_blue_values;
    value.numOtherBlues = native.num_other_blues;
    value.numFamilyBlues = native.num_family_blues;
    value.numFamilyOtherBlues = native.num_family_other_blues;
    std::copy_n(native.blue_values, 14, value.blueValues);
    std::copy_n(native.other_blues, 10, value.otherBlues);
    std::copy_n(native.family_blues, 14, value.familyBlues);
    std::copy_n(native.family_other_blues, 10, value.familyOtherBlues);
    value.blueScale = native.blue_scale;
    value.blueShift = native.blue_shift;
    value.blueFuzz = native.blue_fuzz;
    value.standardWidth[0] = native.standard_width[0];
    value.standardHeight[0] = native.standard_height[0];
    value.numSnapWidths = native.num_snap_widths;
    value.numSnapHeights = native.num_snap_heights;
    value.forceBold = native.force_bold;
    value.roundStemUp = native.round_stem_up;
    std::copy_n(native.snap_widths, 13, value.snapWidths);
    std::copy_n(native.snap_heights, 13, value.snapHeights);
    value.expansionFactor = native.expansion_factor;
    value.languageGroup = native.language_group;
    value.password = native.password;
    std::copy_n(native.min_feature, 2, value.minFeature);
    if (!GuestCopyOut_nid_no_patch(output, &value, sizeof(value))) return FT_Err_Invalid_Argument;
    return 0;
}
