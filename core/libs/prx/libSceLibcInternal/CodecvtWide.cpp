#include "prx/libSceLibcInternal/include/CodecvtWide.hpp"
#include "prx/libc/include/WideCharacterFacets.hpp"
#include <cstddef>

extern "C" {

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE5do_inERS0_PKcS4_RS4_PwS6_RS6__nid_postfix(const void* self, void* state, const char* first1, const char* last1, const char** next1, char16_t* first2, char16_t* last2, char16_t** next2) {
    return LibcWideCodecvtIn_nid_no_patch(self, state, first1, last1, next1, first2, last2, next2);
}

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE6do_outERS0_PKwS4_RS4_PcS6_RS6__nid_postfix(const void* self, void* state, const char16_t* first1, const char16_t* last1, const char16_t** next1, char* first2, char* last2, char** next2) {
    return LibcWideCodecvtOut_nid_no_patch(self, state, first1, last1, next1, first2, last2, next2);
}

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix(const void* self, void* state, char* first2, char* last2, char** next2) {
    return LibcWideCodecvtUnshift_nid_no_patch(self, state, first2, last2, next2);
}

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE9do_lengthERS0_PKcS4_m_nid_postfix(const void* self, void* state, const char* first1, const char* last1, std::size_t count) {
    return LibcWideCodecvtLength_nid_no_patch(self, state, first1, last1, count);
}

}
