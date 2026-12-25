#ifndef CORE_LIBS_PRX_LIBKERNEL_SYSTEM_INCLUDE_HOSTSETTINGS_HPP
#define CORE_LIBS_PRX_LIBKERNEL_SYSTEM_INCLUDE_HOSTSETTINGS_HPP

#include <cstddef>
#include <istream>
#include <string>
#include <utility>
#include <vector>

namespace HostSettings {

using Setting = std::pair<std::string, std::string>;

std::vector<Setting> Parse(std::istream& input, const std::string& source);
std::size_t Apply(const std::vector<Setting>& settings);
void LoadBesideExecutable();

}

#endif
