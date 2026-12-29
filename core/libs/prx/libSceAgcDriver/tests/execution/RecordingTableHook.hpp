#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_RECORDINGTABLEHOOK_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_RECORDINGTABLEHOOK_HPP

#include "prx/libSceAgcDriver/Graphics/include/CommandEncoder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <array>
#include <cstddef>
#include <string>
#include <utility>

template<typename TMember>
class RecordingTableHook {
public:
    using Function = decltype(AgcDriver::Graphics::CommandEncoder::Unwrap(std::declval<const TMember&>()));
    using Entry = TMember AgcDriver::Graphics::DeviceFunctions::*;

    RecordingTableHook(const AgcDriver::Graphics::Context& context, Entry entry, const char* name, std::array<Function, 2>& previous, const std::array<Function, 2>& hooks) : entry(entry) {
        const bool dispatched = context.dispatch != nullptr && context.dispatch->patched == context.functions;
        const std::array<AgcDriver::Graphics::DeviceFunctions*, 2> found{const_cast<AgcDriver::Graphics::DeviceFunctions*>(context.functions), dispatched ? &context.dispatch->original : nullptr};
        AgcDriver::Graphics::Require(found[0] != nullptr, std::string("the device table for ") + name + " is unavailable");
        std::array<Function, 2> forwarded{};
        for (std::size_t index = 0; index < found.size(); ++index) {
            if (found[index] == nullptr) continue;
            replaced[index] = AgcDriver::Graphics::CommandEncoder::Unwrap(found[index]->*entry);
            forwarded[index] = replaced[index] != nullptr ? replaced[index] : reinterpret_cast<Function>(context.deviceProc(context.device, name));
            AgcDriver::Graphics::Require(forwarded[index] != nullptr, std::string(name) + " is unavailable");
        }
        previous = forwarded;
        tables = found;
        for (std::size_t index = 0; index < tables.size(); ++index) {
            if (tables[index] != nullptr) tables[index]->*entry = hooks[index];
        }
    }

    RecordingTableHook(const RecordingTableHook&) = delete;
    RecordingTableHook& operator=(const RecordingTableHook&) = delete;

    ~RecordingTableHook() {
        for (std::size_t index = 0; index < tables.size(); ++index) {
            if (tables[index] != nullptr) tables[index]->*entry = replaced[index];
        }
    }

private:
    Entry entry;
    std::array<AgcDriver::Graphics::DeviceFunctions*, 2> tables{};
    std::array<Function, 2> replaced{};
};

#endif
