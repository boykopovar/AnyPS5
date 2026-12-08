#ifndef CORE_LIBS_DECIMALFLOAT_HPP
#define CORE_LIBS_DECIMALFLOAT_HPP

#include <charconv>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

#ifndef _WIN32
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdlib>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#else
#include <memory>
#endif
#endif

namespace DecimalFloat {

namespace Detail {

#ifndef _WIN32

struct NumericEnvironment {
    int savedErrno = errno;
    std::fenv_t saved{};
    bool valid = std::fegetenv(&saved) == 0;

    ~NumericEnvironment() {
        if (valid) std::fesetenv(&saved);
        errno = savedErrno;
    }
};

#ifndef __APPLE__
struct LocaleSetupFailure {};

inline locale_t CLocale() {
    try {
        static const std::unique_ptr<std::remove_pointer_t<locale_t>, decltype(&freelocale)> locale([] {
            const auto created = newlocale(LC_NUMERIC_MASK, "C", nullptr);
            if (!created) throw LocaleSetupFailure{};
            return created;
        }(), freelocale);
        return locale.get();
    } catch (const LocaleSetupFailure&) {
        return nullptr;
    }
}
#endif

template <typename T>
std::errc ParseFallback(std::string_view text, T& value) {
    const NumericEnvironment environment;
    if (!environment.valid) return std::errc::not_supported;
#ifdef __APPLE__
    const auto locale = LC_C_LOCALE;
#else
    const auto locale = CLocale();
    if (!locale) return std::errc::not_supported;
#endif
    if (std::fesetenv(FE_DFL_ENV) != 0) return std::errc::not_supported;

    char* end = nullptr;
    T parsed;
    if constexpr (std::is_same_v<T, float>) {
        parsed = strtof_l(text.data(), &end, locale);
    } else {
        parsed = strtod_l(text.data(), &end, locale);
    }
    if (end != text.data() + text.size()) return std::errc::invalid_argument;
    const auto mantissa = text.substr(0, text.find_first_of("eE"));
    if (!std::isfinite(parsed) || (parsed == 0 && mantissa.find_first_of("123456789") != std::string_view::npos))
        return std::errc::result_out_of_range;
    value = parsed;
    return {};
}
#endif

template <typename T>
requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
std::errc ParseTerminatedView(std::string_view text, T& value) {
    const auto magnitude = text.starts_with('-') ? text.substr(1) : text;
    if (magnitude.empty() || (magnitude.front() != '.' && (magnitude.front() < '0' || magnitude.front() > '9'))
        || magnitude.starts_with("0x") || magnitude.starts_with("0X"))
        return std::errc::invalid_argument;

#ifndef _WIN32
    if constexpr (!requires(T& parsed) { std::from_chars(text.data(), text.data() + text.size(), parsed); }) {
        return ParseFallback(text, value);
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

struct SetupFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline void ThrowIfSetupFailed(std::errc error) {
    if (error == std::errc::not_supported)
        throw SetupFailure("DecimalFloat: could not prepare the C numeric locale and floating-point environment");
}

template <typename T>
requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
std::errc ParseTerminated(const std::string& text, T& value) {
    return Detail::ParseTerminatedView(text, value);
}

template <typename T>
requires (std::is_same_v<T, float> || std::is_same_v<T, double>)
std::errc ParseTerminated(const char* text, T& value) {
    return Detail::ParseTerminatedView(text, value);
}

}

#endif
