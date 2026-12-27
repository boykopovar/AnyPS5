#ifndef CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIMESCALECONFIG_HPP
#define CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIMESCALECONFIG_HPP

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <string>

namespace KernelTime {

inline constexpr double DefaultTimeScale = 1.0;
inline constexpr double MinTimeScale = 1.0e-6;
inline constexpr double MaxTimeScale = 1.0e6;

struct TimeScaleConfig {
    double scale = DefaultTimeScale;
    std::string warning;
};

inline TimeScaleConfig ParseTimeScale(const char* value) {
    TimeScaleConfig config;
    if (value == nullptr || *value == '\0') return config;
    const auto reject = [&] {
        config.warning = std::string("APS5_TIME_SCALE: ignoring invalid value '") + value +
                         "' (expected a finite positive number between 1e-6 and 1e6; using 1.0)";
        return config;
    };
    if (std::isspace(static_cast<unsigned char>(*value)) != 0) return reject();
    const int savedErrno = errno;
    errno = 0;
    char* end = nullptr;
    const double parsed = std::strtod(value, &end);
    const int parseErrno = errno;
    errno = savedErrno;
    if (parseErrno == ERANGE || end == value || end == nullptr || *end != '\0' || !std::isfinite(parsed) ||
        parsed < MinTimeScale || parsed > MaxTimeScale) {
        return reject();
    }
    config.scale = parsed;
    return config;
}

}

#endif
