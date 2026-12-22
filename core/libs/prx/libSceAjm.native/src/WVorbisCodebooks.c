#include <stddef.h>
#include <stdint.h>
#include "vorbis_codebooks_wwise.h"

const uint8_t* AjmWVorbisCodebook_nid_no_patch(uint32_t id, size_t* size) {
    if (id >= (uint32_t)vcb_list_count_aotuv603) return NULL;
    *size = vcb_list_aotuv603[id].size;
    return vcb_list_aotuv603[id].codebooks;
}
