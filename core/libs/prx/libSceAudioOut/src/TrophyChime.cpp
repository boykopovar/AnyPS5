#include "prx/libSceAgcDriver/Execution/include/TrophyChimePlayer.hpp"
#include "prx/libSceAudioOut/include/TrophyChime.hpp"

namespace {

struct Registration {
    Registration() { AgcDriverSetTrophyChimePlayer_nid_no_patch([] { trophyChime.Play(); }); }
    ~Registration() { AgcDriverSetTrophyChimePlayer_nid_no_patch(nullptr); }
} registration;

}
