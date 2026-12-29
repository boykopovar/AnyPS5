#ifndef CORE_LIBS_PRX_LIBKERNEL_SYSTEM_INCLUDE_HOSTSETTINGS_HPP
#define CORE_LIBS_PRX_LIBKERNEL_SYSTEM_INCLUDE_HOSTSETTINGS_HPP

#include <istream>
#include <string>
#include <utility>
#include <vector>

namespace HostSettings {

using Setting = std::pair<std::string, std::string>;

std::vector<Setting> Parse(std::istream& input, const std::string& source);
bool Apply(const Setting& setting);
void LoadBesideExecutable();

}

#endif
