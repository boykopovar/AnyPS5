if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "boot_feature_switches.cmake requires INPUT and OUTPUT")
endif()

file(READ "${INPUT}" text)
string(REGEX MATCHALL "(^|\n)\\|[ \t]*`(APS5|ANYPS5)_[A-Za-z0-9_]+`[ \t]*\\|[^|\n]*\\|" rows "${text}")
set(names)
foreach(row IN LISTS rows)
    string(REGEX REPLACE "^.*`((APS5|ANYPS5)_[A-Za-z0-9_]+)`.*$" "\\1" name "${row}")
    string(REGEX REPLACE "^.*`[ \t]*\\|([^|]*)\\|$" "\\1" kind "${row}")
    string(STRIP "${kind}" kind)
    string(REPLACE "\\" "\\\\" kind "${kind}")
    string(REPLACE "\"" "\\\"" kind "${kind}")
    if(NOT DEFINED kind_${name})
        list(APPEND names ${name})
        set(kind_${name} "${kind}")
    elseif(kind MATCHES "(^|[ ,])(path|identifier)([ ,]|$)")
        set(kind_${name} "${kind}")
    endif()
endforeach()
if(NOT names)
    message(FATAL_ERROR "${INPUT} lists no APS5_ or ANYPS5_ switch")
endif()
list(SORT names)
list(LENGTH names count)
set(entries "")
foreach(name IN LISTS names)
    string(APPEND entries "    {\"${name}\", \"${kind_${name}}\"},\n")
endforeach()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT [=[
#pragma once

#include <array>

#include "prx/libSceAgcDriver/Execution/include/HostReport.hpp"

namespace AgcDriver {

inline constexpr std::array<BootFeatureSwitch, @count@> BootFeatureSwitches{{
@entries@}};

}
]=] @ONLY)
