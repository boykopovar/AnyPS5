#include "prx/libSceIcu/Configuration.hpp"

extern "C" {

void APS5_VABI uprv_free_nid_postfix(void* buffer) {
    IcuReleaseMemory_nid_no_patch(buffer);
}

}
