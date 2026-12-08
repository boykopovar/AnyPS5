#ifndef CORE_LIBS_DECIMALFLOAT_HPP
#define CORE_LIBS_DECIMALFLOAT_HPP

#include <charconv>
#include <string_view>
#include <type_traits>

#ifndef _WIN32
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdlib>
#include <locale.h>
#include <memory>
#include <string>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#endif

namespace DecimalFloat {

#ifndef _WIN32
namespace Detail {

struct NumericEnvironment {
    int savedErrno = errno;
    std::fenv_t saved{};
    bool valid = std::fegetenv(&saved) == 0;

    ~NumericEnvironment() {
        if (valid) std::fesetenv(&saved);
        errno = savedErrno;
    }
};

inline locale_t CLocale() {
    static const std::unique_ptr<std::remove_pointer_t<locale_t>, decltype(&freelocale)> locale(
        newlocale(LC_NUMERIC_MASK, "C", nullptr), freelocale);
    return locale.get();
}

template <typename T>
std::errc ParseFallback(std::string_view text, T& value) {
    const NumericEnvironment environment;
    const auto locale = CLocale();
    if (!locale || !environment.valid || std::fesetenv(FE_DFL_ENV) != 0) return std::errc::not_supported;

    const std::string terminated(text);
    char* end = nullptr;
    T parsed;
    if constexpr (std::is_same_v<T, float>) {
        parsed = strtof_l(terminated.c_str(), &end, locale);
    } else {
        parsed = strtod_l(terminated.c_str(), &end, locale);
    }
    if (end != terminated.c_str() + terminated.size()) return std::errc::invalid_argument;
    const auto mantissa = text.substr(0, text.find_first_of("eE"));
    if (!std::isfinite(parsed) || (parsed == 0 && mantissa.find_first_of("123456789") != std::string_view::npos))
        return std::errc::result_out_of_range;
    value = parsed;
    return {};
}

}
#endif

template <typename T>
requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
std::errc Parse(std::string_view text, T& value) {
    const auto magnitude = text.starts_with('-') ? text.substr(1) : text;
    if (magnitude.empty() || (magnitude.front() != '.' && (magnitude.front() < '0' || magnitude.front() > '9'))
        || magnitude.starts_with("0x") || magnitude.starts_with("0X"))
        return std::errc::invalid_argument;

#ifndef _WIN32
    if constexpr (!requires(T& parsed) { std::from_chars(text.data(), text.data() + text.size(), parsed); }) {
        return Detail::ParseFallback(text, value);
    } else
#endif
    {
        T parsed{};
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, parsed);
        if (result.ptr != end) return std::errc::invalid_argument;
        if (result.ec == std::errc{}) value = parsed;
        return result.ec;
    }
}

}

#endif
