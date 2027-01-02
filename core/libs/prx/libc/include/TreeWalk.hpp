#ifndef CORE_LIBS_PRX_LIBC_TREEWALK_HPP
#define CORE_LIBS_PRX_LIBC_TREEWALK_HPP

#include "prx/libc/include/General.hpp"
#include <utility>

template <typename Call>
auto WalkingTree_nid_no_patch(Call&& call) {
    struct Scope {
        bool previous = SetTreeWalk_nid_no_patch(true);
        ~Scope() { SetTreeWalk_nid_no_patch(previous); }
    } const scope;
    return std::forward<Call>(call)();
}

#endif
