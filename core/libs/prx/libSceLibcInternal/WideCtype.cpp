#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/WideCharacterFacets.hpp"
#include "prx/libc/include/general/ExportMacros.hpp"

extern "C" {

bool APS5_VABI sceLibcInternalWideCtypeDoIs_nid_no_patch(const GuestLocale::Facet* self, short mask, char16_t character) {
    return LibcWideCtypeIs_nid_no_patch(self, mask, character);
}
APS5_EXPORT("rh7L-TliPoc", sceLibcInternalWideCtypeDoIs_nid_no_patch);

const char16_t* APS5_VABI sceLibcInternalWideCtypeDoIsRange_nid_no_patch(const GuestLocale::Facet* self, const char16_t* first, const char16_t* last, short* destination) {
    return LibcWideCtypeIsRange_nid_no_patch(self, first, last, destination);
}
APS5_EXPORT("D0lUMKU+ELI", sceLibcInternalWideCtypeDoIsRange_nid_no_patch);

const char16_t* APS5_VABI sceLibcInternalWideCtypeDoScanIs_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last) {
    return LibcWideCtypeScanIs_nid_no_patch(self, mask, first, last);
}
APS5_EXPORT("pSQz254t3ug", sceLibcInternalWideCtypeDoScanIs_nid_no_patch);

const char16_t* APS5_VABI sceLibcInternalWideCtypeDoScanNot_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last) {
    return LibcWideCtypeScanNot_nid_no_patch(self, mask, first, last);
}
APS5_EXPORT("Kbe+LHOer9o", sceLibcInternalWideCtypeDoScanNot_nid_no_patch);

char16_t APS5_VABI sceLibcInternalWideCtypeDoToupper_nid_no_patch(const GuestLocale::Facet* self, char16_t character) {
    return LibcWideCtypeToupper_nid_no_patch(self, character);
}
APS5_EXPORT("JsZjB3TnZ8A", sceLibcInternalWideCtypeDoToupper_nid_no_patch);

const char16_t* APS5_VABI sceLibcInternalWideCtypeDoToupperRange_nid_no_patch(const GuestLocale::Facet* self, char16_t* first, const char16_t* last) {
    return LibcWideCtypeToupperRange_nid_no_patch(self, first, last);
}
APS5_EXPORT("r1W-NtOi6E8", sceLibcInternalWideCtypeDoToupperRange_nid_no_patch);

}
