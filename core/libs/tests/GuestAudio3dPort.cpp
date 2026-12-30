#include "prx/libSceAudio3d/include/Audio3d.hpp"
#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include "SceTypes.hpp"
#include "ProcessParametersFixture.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int INVALID_PORT = static_cast<int>(0x80EA0002);
constexpr int INVALID_OBJECT = static_cast<int>(0x80EA0003);
constexpr int INVALID_PARAMETER = static_cast<int>(0x80EA0004);
constexpr int OUT_OF_MEMORY = static_cast<int>(0x80EA0005);
constexpr int OUT_OF_RESOURCES = static_cast<int>(0x80EA0006);
constexpr int NOT_READY = static_cast<int>(0x80EA0007);
constexpr int NOT_SUPPORTED = static_cast<int>(0x80EA0008);
constexpr int AUDIO_OUT_INVALID_FORMAT = static_cast<int>(0x80260007);
constexpr int AUDIO_OUT_INVALID_PORT_TYPE = static_cast<int>(0x8026000A);
constexpr int SYSTEM_USER = 0xFF;
constexpr std::uint32_t OBJECT_INVALID = 0xFFFFFFFF;

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

template <typename F>
void RequireThrows(F f, const char* message) {
    bool threw = false;
    try {
        f();
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw, message);
}

Audio3dOpenParameters Defaults() {
    Audio3dOpenParameters parameters{};
    sceAudio3dGetDefaultOpenParameters(&parameters);
    return parameters;
}

int Open(const Audio3dOpenParameters& parameters, std::uint32_t* id) {
    return sceAudio3dPortOpen(SYSTEM_USER, &parameters, id);
}

void RequireLevel(std::uint32_t level, std::uint32_t available, const char* message) {
    std::uint32_t got_level = 99;
    std::uint32_t got_available = 99;
    Require(sceAudio3dPortGetQueueLevel(0, &got_level, &got_available) == 0, message);
    Require(got_level == level && got_available == available, message);
}

void CheckBeforeInitialize() {
    std::uint32_t id = 7;
    Audio3dOpenParameters parameters = Defaults();
    Require(sceAudio3dTerminate() == NOT_READY, "terminate before initialize must be NOT_READY");
    Require(sceAudio3dInitialize(1) == INVALID_PARAMETER, "non-zero reserved must be rejected");
    Require(Open(parameters, &id) == NOT_READY, "open before initialize must be NOT_READY");
    Require(id == 7, "a failed open must not write the port id");
    Require(sceAudio3dPortOpen(1, nullptr, nullptr) == NOT_READY, "NOT_READY is checked before the arguments");
    std::uint32_t level = 0;
    Require(sceAudio3dPortGetQueueLevel(0, &level, nullptr) == INVALID_PORT, "queue level needs an open port");
    std::uint32_t num_attributes = 3;
    std::uint32_t attributes[3]{};
    Require(sceAudio3dPortGetAttributesSupported(0, attributes, &num_attributes) == INVALID_PORT, "supported attributes need an open port");
    Require(sceAudio3dPortClose(0) == INVALID_PORT, "close needs an open port");
    Require(sceAudio3dPortDestroy(0) == INVALID_PORT, "destroy needs an open port");
    std::uint32_t status = 7;
    Require(sceAudio3dPortGetStatus(0, &status, nullptr, 0) == INVALID_PORT && status == 7, "status needs an open port");
    Require(sceAudio3dPortOpenEx(SYSTEM_USER, &parameters, &id) == NOT_READY && id == 7, "open ex before initialize must be NOT_READY");
    Require(sceAudio3dPortCreate(0x100, 0, 0, &id) == NOT_READY && id == 7, "create before initialize must be NOT_READY");
    Require(sceAudio3dPortCreate(0x100, 0, 1, &id) == INVALID_PARAMETER && id == 7, "create checks the reserved argument first");
    Require(sceAudio3dPortCreate(0x100, 0, 0, nullptr) == NOT_READY, "create checks the initialization before the port id");
    auto* const inaccessible = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    Require(Open(parameters, inaccessible) == NOT_READY, "a failed open without report handlers does not read the port id");
    Require(sceAudio3dPortCreate(0x100, 0, 1, inaccessible) == INVALID_PARAMETER, "a failed create without report handlers does not read the port id");
    Require(sceAudio3dPortAdvance(0) == INVALID_PORT, "advance needs an open port");
    Require(sceAudio3dPortPush(0, 0) == INVALID_PORT, "push needs an open port");
    float value = 0.0f;
    Require(sceAudio3dPortSetAttribute(0, 0x10001, &value, sizeof(value)) == INVALID_PORT, "set attribute needs an open port");
    Require(sceAudio3dInitialize(0) == 0, "initialize");
    Require(sceAudio3dInitialize(0) == NOT_READY, "a second initialize returns NOT_READY");
}

void CheckOpenParameters() {
    std::uint32_t id = 7;
    const Audio3dOpenParameters defaults = Defaults();
    Require(sceAudio3dPortOpen(1, &defaults, &id) == INVALID_PARAMETER, "user id must be the system user");
    Require(sceAudio3dPortOpen(SYSTEM_USER, nullptr, &id) == INVALID_PARAMETER, "null parameters");
    Require(sceAudio3dPortOpen(SYSTEM_USER, &defaults, nullptr) == INVALID_PARAMETER, "null port id");
    errno = 71;
    Require(sceAudio3dPortOpen(SYSTEM_USER, reinterpret_cast<const Audio3dOpenParameters*>(std::uintptr_t{0x10}), &id) == INVALID_PARAMETER, "unreadable parameters");
    Require(errno == 71 && id == 7, "parameter copy failure preserves errno and id");
    auto rejects = [&](auto change, const char* message) {
        Audio3dOpenParameters parameters = defaults;
        change(parameters);
        Require(Open(parameters, &id) == INVALID_PARAMETER, message);
        Require(id == 7, "a failed open must not write the port id");
    };
    rejects([](auto& p) { p.size_this = 0x30; }, "unknown parameter size");
    rejects([](auto& p) { p.size_this = 0x21; }, "parameter size is not masked");
    rejects([](auto& p) { p.size_this = 0x100000020ULL; }, "oversized parameter size");
    rejects([](auto& p) { p.rate = 1; }, "only 48 kHz");
    rejects([](auto& p) { p.granularity = 0x80; }, "granularity below 256");
    rejects([](auto& p) { p.granularity = 0x180; }, "granularity not a multiple of 256");
    rejects([](auto& p) { p.max_objects = 0; }, "zero objects");
    rejects([](auto& p) { p.queue_depth = 0; }, "zero queue depth");
    rejects([](auto& p) { p.buffer_mode = 3; }, "buffer mode above 2");
    rejects([](auto& p) { p.buffer_mode = 0; }, "a PS5 process cannot use buffer mode 0");
    rejects([](auto& p) { p.buffer_mode = 1; }, "a PS5 process cannot use buffer mode 1");
    rejects([](auto& p) { p.size_this = 0x10; }, "0x10 parameters select buffer mode 0");
    rejects([](auto& p) { p.size_this = 0x18; }, "0x18 parameters select buffer mode 1");
    for (const std::uint32_t beds : {0u, 1u, 3u, 4u, 0xFFFFFFFFu}) {
        Audio3dOpenParameters parameters = defaults;
        parameters.size_this = 0x28;
        parameters.num_beds = beds;
        id = 7;
        Require(Open(parameters, &id) == 0 && id == 0, "a PS5 process ignores the bed count");
        Require(sceAudio3dPortClose(0) == 0, "close after any bed count");
    }
}

void CheckOpenClose() {
    std::uint32_t id = 7;
    Audio3dOpenParameters parameters = Defaults();
    parameters.size_this = 0x28;
    parameters.num_beds = 2;
    Require(Open(parameters, &id) == 0 && id == 0, "open hands out port 0");
    auto* const badPtr = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    Require(sceAudio3dPortGetAttributesSupported(0, badPtr, nullptr) == INVALID_PARAMETER, "unwritable attributes pointer with null count");
    std::uint32_t numAttributes = 0;
    errno = 71;
    Require(sceAudio3dPortGetAttributesSupported(0, badPtr, &numAttributes) == INVALID_PARAMETER, "unwritable attributes pointer");
    Require(errno == 71 && numAttributes == 3, "attributes copy failure preserves errno and earlier count");
    errno = 71;
    Require(sceAudio3dPortGetAttributesSupported(0, nullptr, badPtr) == INVALID_PARAMETER, "unwritable numAttributes pointer");
    Require(errno == 71, "attribute count copy failure preserves errno");
    std::uint32_t second = 7;
    Require(Open(parameters, &second) == OUT_OF_RESOURCES && second == 7, "only one port");
    std::uint32_t level = 0;
    Require(sceAudio3dPortGetQueueLevel(1, &level, nullptr) == INVALID_PORT, "port 1 does not exist");
    Require(sceAudio3dPortClose(1) == INVALID_PORT, "close of port 1");
    Require(sceAudio3dPortClose(0) == 0, "close");
    Require(sceAudio3dPortClose(0) == INVALID_PORT, "double close");
    Require(sceAudio3dPortGetQueueLevel(0, &level, nullptr) == INVALID_PORT, "closed port");
    errno = 71;
    Require(Open(parameters, badPtr) == INVALID_PARAMETER, "open with unwritable id pointer");
    Require(errno == 71, "port id copy failure preserves errno");
    id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open hands out port 0 after rejected id pointer");
    Require(sceAudio3dPortClose(0) == 0, "close after rejected id pointer");
}

void CheckPortWrappers() {
    Require(std::strcmp(sceAudio3dStrError(INVALID_PORT), "port does not exist") == 0, "invalid port text");
    Require(std::strcmp(sceAudio3dStrError(INVALID_OBJECT), "object does not exist") == 0, "invalid object text");
    Require(std::strcmp(sceAudio3dStrError(INVALID_PARAMETER), "invalid parameter") == 0, "invalid parameter text");
    Require(std::strcmp(sceAudio3dStrError(OUT_OF_MEMORY), "out of memory") == 0, "out of memory text");
    Require(std::strcmp(sceAudio3dStrError(OUT_OF_RESOURCES), "out of resources") == 0, "out of resources text");
    Require(std::strcmp(sceAudio3dStrError(NOT_READY), "not ready") == 0, "not ready text");
    for (const int error : {0, -1, static_cast<int>(0x80EA0001), static_cast<int>(0x80EA0008), static_cast<int>(0x80260002)}) {
        Require(std::strcmp(sceAudio3dStrError(error), "(unknown)") == 0, "other codes are unknown");
    }
    std::uint32_t id = 7;
    std::uint32_t status = 7;
    Require(sceAudio3dPortCreate(0x100, 0, 1, &id) == INVALID_PARAMETER && id == 7, "create needs a zero reserved argument");
    Require(sceAudio3dPortCreate(0x100, 0, 0, &id) == INVALID_PARAMETER && id == 7, "create selects buffer mode 0");
    Require(sceAudio3dPortCreate(0x100, 0, 0, nullptr) == INVALID_PARAMETER, "create without a port id");
    const Audio3dOpenParameters parameters = Defaults();
    Require(sceAudio3dPortOpenEx(1, &parameters, &id) == INVALID_PARAMETER && id == 7, "open ex checks like open");
    Require(sceAudio3dPortOpenEx(SYSTEM_USER, &parameters, &id) == 0 && id == 0, "open ex hands out port 0");
    id = 7;
    Require(Open(parameters, &id) == OUT_OF_RESOURCES && id == 7, "open ex takes the only port");
    Require(sceAudio3dPortCreate(0x100, 0, 0, &id) == INVALID_PARAMETER && id == 7, "create is checked before the port count");
    Require(sceAudio3dPortGetStatus(1, &status, nullptr, 0) == INVALID_PORT && status == 7, "status of port 1");
    errno = 71;
    Require(sceAudio3dPortGetStatus(0, reinterpret_cast<uint32_t*>(0x10), nullptr, 0) == INVALID_PARAMETER, "unwritable status");
    Require(sceAudio3dPortGetStatus(0, nullptr, reinterpret_cast<char*>(0x10), 16) == INVALID_PARAMETER, "unwritable description");
    Require(errno == 71, "errno preserved");
    Require(sceAudio3dPortGetStatus(0, nullptr, nullptr, 0) == 0, "status without outputs");
    char description[32];
    std::memset(description, 'x', sizeof(description));
    Require(sceAudio3dPortGetStatus(0, &status, description, sizeof(description)) == 0, "status");
    Require(status == 1 && std::strcmp(description, "Downmix ()") == 0, "the port reports a downmix");
    std::memset(description, 'x', sizeof(description));
    Require(sceAudio3dPortGetStatus(0, nullptr, description, 4) == 0, "status into a short buffer");
    Require(std::strcmp(description, "Dow") == 0 && description[4] == 'x', "the description is truncated");
    std::memset(description, 'x', sizeof(description));
    Require(sceAudio3dPortGetStatus(0, nullptr, description, 0) == 0 && description[0] == 'x', "a zero size writes nothing");
    std::memset(description, 'x', sizeof(description));
    Require(sceAudio3dPortGetStatus(0, nullptr, description, SIZE_MAX) == 0, "status with an unbounded size");
    Require(std::strcmp(description, "Downmix ()") == 0 && description[11] == 'x', "an unbounded size still writes the description");
    Require(sceAudio3dPortDestroy(1) == INVALID_PORT, "destroy of port 1");
    Require(sceAudio3dPortDestroy(0) == 0, "destroy");
    Require(sceAudio3dPortDestroy(0) == INVALID_PORT, "double destroy");
    Require(sceAudio3dPortClose(0) == INVALID_PORT, "destroy closes the port");
}

void CheckAttributes() {
    float value = 0.5f;
    int flag = 1;
    const void* const unreadable = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    constexpr std::uint32_t supported[]{0x10001, 0x10002, 0x10003};
    std::uint32_t num_attributes = 99;
    Require(sceAudio3dPortGetAttributesSupported(0, nullptr, &num_attributes) == 0 && num_attributes == 3, "null output reports the supported attribute count");
    Require(sceAudio3dPortGetAttributesSupported(1, nullptr, &num_attributes) == INVALID_PORT, "supported attributes reject an invalid port");
    Require(sceAudio3dPortGetAttributesSupported(0, nullptr, nullptr) == INVALID_PARAMETER, "supported attributes require a count pointer");
    Require(sceAudio3dPortGetAttributesSupported(1, nullptr, nullptr) == INVALID_PORT, "port validation precedes count validation");
    num_attributes = 0;
    std::uint32_t output[4]{0, 0, 0, 99};
    Require(sceAudio3dPortGetAttributesSupported(0, output, &num_attributes) == 0 && num_attributes == 3, "the count is output only");
    Require(output[0] == supported[0] && output[1] == supported[1] && output[2] == supported[2] && output[3] == 99, "the complete list is written without touching the following element");
    num_attributes = 3;
    std::uint32_t all[3]{};
    Require(sceAudio3dPortGetAttributesSupported(0, all, &num_attributes) == 0 && num_attributes == 3, "all supported attributes are returned");
    Require(std::equal(std::begin(all), std::end(all), std::begin(supported)), "the reported attributes match the port setter");
    Require(sceAudio3dPortSetAttribute(0, 0x10001, nullptr, 4) == INVALID_PARAMETER, "null attribute");
    Require(sceAudio3dPortSetAttribute(1, 0x10001, &value, 4) == INVALID_PORT, "attribute on port 1");
    Require(sceAudio3dPortSetAttribute(1, 0x10004, &value, 4) == INVALID_PORT, "the port is checked before the attribute id");
    Require(sceAudio3dPortSetAttribute(0, 0x10001, &value, 4) == 0, "late reverb level");
    Require(sceAudio3dPortSetAttribute(0, 0x10002, &value, 4) == 0, "downmix spread radius");
    Require(sceAudio3dPortSetAttribute(0, 0x10003, &flag, 4) == 0, "downmix spread height aware");
    Require(sceAudio3dPortSetAttribute(0, 0x10003, &flag, 8) == 0, "height aware ignores the size");
    Require(sceAudio3dPortSetAttribute(0, 0x10003, &flag, 0) == 0, "height aware accepts a zero size");
    Require(sceAudio3dPortSetAttribute(0, 0x10003, nullptr, 4) == INVALID_PARAMETER, "height aware needs a value");
    Require(sceAudio3dPortSetAttribute(0, 0x10004, &value, 4) == INVALID_PARAMETER, "unknown attribute");
    Require(sceAudio3dPortSetAttribute(0, 0x10001, &value, 8) == INVALID_PARAMETER, "a float attribute is 4 bytes");
    Require(sceAudio3dPortSetAttribute(1, 0x10001, unreadable, 4) == INVALID_PORT, "invalid port precedes the float pointer");
    Require(sceAudio3dPortSetAttribute(0, 0x10004, unreadable, 4) == INVALID_PARAMETER, "unknown attribute precedes the float pointer");
    Require(sceAudio3dPortSetAttribute(0, 0x10001, unreadable, 8) == INVALID_PARAMETER, "float size precedes the pointer read");
    Require(sceAudio3dPortSetAttribute(0, 0x10003, unreadable, 4) == 0, "height aware does not read the value");
    errno = 71;
    Require(sceAudio3dPortSetAttribute(0, 0x10001, unreadable, 4) == INVALID_PARAMETER, "unreadable reverb value");
    Require(sceAudio3dPortSetAttribute(0, 0x10002, unreadable, 4) == INVALID_PARAMETER, "unreadable spread radius");
    Require(errno == 71, "float attribute copy failure preserves errno");
    const auto set_float = [](std::uint32_t attribute_id, float level) {
        return sceAudio3dPortSetAttribute(0, attribute_id, &level, sizeof(level));
    };
    Require(set_float(0x10001, 0.0f) == 0 && set_float(0x10001, 1.0f) == 0, "late reverb level accepts 0 to 1");
    Require(set_float(0x10001, -0.25f) == INVALID_PARAMETER && set_float(0x10001, 1.5f) == INVALID_PARAMETER, "late reverb level outside 0 to 1");
    Require(set_float(0x10001, std::numeric_limits<float>::quiet_NaN()) == INVALID_PARAMETER, "late reverb level must be finite");
    Require(set_float(0x10002, 0.1f) == 0 && set_float(0x10002, 2.0f) == 0, "downmix spread radius accepts 0.1 to 2");
    Require(set_float(0x10002, 0.05f) == INVALID_PARAMETER && set_float(0x10002, 2.5f) == INVALID_PARAMETER, "downmix spread radius outside 0.1 to 2");
    Require(set_float(0x10002, std::numeric_limits<float>::infinity()) == INVALID_PARAMETER, "downmix spread radius must be finite");
}

void CheckObjects() {
    std::uint32_t object = 7;
    Require(sceAudio3dObjectReserve(0, nullptr) == INVALID_PORT, "the port is checked before the object pointer");
    Require(sceAudio3dObjectReserve(0, &object) == INVALID_PORT && object == 7, "reserve needs an open port and leaves the id");
    Require(sceAudio3dObjectUnreserve(0, 1) == INVALID_PORT, "unreserve needs an open port");
    Audio3dOpenParameters parameters = Defaults();
    parameters.max_objects = 2;
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    Require(sceAudio3dObjectReserve(0, nullptr) == INVALID_PARAMETER, "null object id");
    errno = 71;
    Require(sceAudio3dObjectReserve(0, reinterpret_cast<std::uint32_t*>(0x10)) == INVALID_PARAMETER, "unwritable object id");
    Require(errno == 71, "errno preserved");
    Require(sceAudio3dObjectReserve(1, &object) == INVALID_PORT && object == 7, "reserve on port 1");
    Require(sceAudio3dObjectReserve(0, &object) == 0 && object == 1, "first object is 1");
    Require(sceAudio3dObjectReserve(0, &object) == 0 && object == 2, "second object is 2");
    Require(sceAudio3dObjectReserve(0, &object) == OUT_OF_RESOURCES && object == OBJECT_INVALID, "max_objects is the limit");
    Require(sceAudio3dObjectUnreserve(1, 1) == INVALID_PORT, "unreserve on port 1");
    Require(sceAudio3dObjectUnreserve(0, 3) == INVALID_OBJECT, "unreserve of an unknown object");
    Require(sceAudio3dObjectUnreserve(0, OBJECT_INVALID) == INVALID_OBJECT, "unreserve of the invalid object");
    Require(sceAudio3dObjectUnreserve(0, 1) == 0, "unreserve");
    Require(sceAudio3dObjectUnreserve(0, 1) == INVALID_OBJECT, "double unreserve");
    Require(sceAudio3dObjectReserve(0, &object) == 0 && object == 3, "ids are not reused while the port is open");
    Require(sceAudio3dObjectReserve(0, &object) == OUT_OF_RESOURCES, "full again");
    Require(sceAudio3dPortClose(0) == 0, "close");
    Require(Open(parameters, &id) == 0 && id == 0, "reopen");
    Require(sceAudio3dObjectUnreserve(0, 2) == INVALID_OBJECT, "close drops the objects");
    Require(sceAudio3dObjectReserve(0, &object) == 0 && object == 1, "ids restart on a new port");
    Require(sceAudio3dObjectReserve(0, &object) == 0 && object == 2, "a new port has the full limit");
    Require(sceAudio3dPortClose(0) == 0, "close");
}

void CheckQueue() {
    Audio3dOpenParameters parameters = Defaults();
    parameters.granularity = 0x1800;
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    CheckAttributes();
    Require(sceAudio3dPortGetQueueLevel(0, nullptr, nullptr) == INVALID_PARAMETER, "both outputs null");
    errno = 71;
    Require(sceAudio3dPortGetQueueLevel(0, reinterpret_cast<std::uint32_t*>(0x10), nullptr) == INVALID_PARAMETER, "unwritable level");
    Require(sceAudio3dPortGetQueueLevel(0, nullptr, reinterpret_cast<std::uint32_t*>(0x10)) == INVALID_PARAMETER, "unwritable available");
    Require(errno == 71, "errno preserved");
    std::uint32_t available = 0;
    Require(sceAudio3dPortGetQueueLevel(0, nullptr, &available) == 0 && available == 2, "level pointer is optional");
    std::uint32_t level = 99;
    Require(sceAudio3dPortGetQueueLevel(0, &level, nullptr) == 0 && level == 0, "available pointer is optional");
    RequireLevel(0, 2, "empty queue");
    Require(sceAudio3dPortPush(0, 1) == 0, "push of an empty queue");
    RequireLevel(0, 2, "empty push queues nothing");
    Require(sceAudio3dPortAdvance(0) == 0, "advance 1");
    RequireLevel(1, 1, "one frame queued");
    Require(sceAudio3dPortAdvance(0) == 0, "advance 2");
    RequireLevel(2, 0, "queue full");
    Require(sceAudio3dPortAdvance(0) == NOT_READY, "advance into a full queue must be NOT_READY");
    RequireThrows([] { sceAudio3dPortPush(0, 2); }, "unknown blocking mode must throw");
    Require(sceAudio3dPortPush(0, 1) == 0, "sync push");
    RequireLevel(0, 2, "sync push drains every queued frame");
    Require(sceAudio3dPortAdvance(0) == 0, "advance 3");
    Require(sceAudio3dPortAdvance(0) == 0, "advance 4");
    Require(sceAudio3dPortPush(0, 0) == 0, "async push");
    RequireLevel(1, 1, "async push keeps the queue one below the depth");
    Require(sceAudio3dPortClose(0) == 0, "close");
}

void CheckMixAndPush() {
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    Require(sceAudio3dPortAdvance(0) == 0, "advance mixes an empty bed into silence");
    RequireLevel(1, 1, "the silent frame is queued");
    const std::int16_t samples[8] = {1000, -1000, 2000, -2000, 3000, -3000, 4000, -4000};
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == 0, "bed write");
    Require(sceAudio3dPortAdvance(0) == 0, "advance mixes the bed");
    RequireLevel(2, 0, "the mixed frame is queued");
    Require(sceAudio3dPortAdvance(0) == NOT_READY, "a full queue rejects the mix");
    Require(sceAudio3dPortPush(0, 1) == 0, "sync push");
    RequireLevel(0, 2, "sync push drains every queued frame");
    Require(sceAudio3dPortAdvance(0) == 0, "advance after the sync drain");
    Require(sceAudio3dPortAdvance(0) == 0, "advance fills the queue again");
    Require(sceAudio3dPortPush(0, 0) == 0, "async push");
    RequireLevel(1, 1, "async push leaves the queue one below the depth");
    Require(sceAudio3dPortClose(0) == 0, "close");
}

void CheckPushKeepsRealTime() {
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    const std::int16_t samples[8] = {1000, -1000, 2000, -2000, 3000, -3000, 4000, -4000};
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == 0, "bed write");
    constexpr std::uint32_t frames = 200;
    const std::uint64_t blockUs = 1000000ull * parameters.granularity / 48000ull;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t i = 0; i < frames; i++) {
        Require(sceAudio3dPortAdvance(0) == 0, "advance");
        Require(sceAudio3dPortPush(0, 1) == 0, "sync push");
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    const std::uint64_t expected = frames * blockUs;
    Require(elapsed + 150000 >= static_cast<std::uint64_t>(expected), "a blocking push must run at real time");
    Require(sceAudio3dPortClose(0) == 0, "close");
}

void CheckFlush() {
    Require(sceAudio3dPortFlush(0) == INVALID_PORT, "flush needs an open port");
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    const int nextHandle = sceAudioOutOpen(SYSTEM_USER, 0, 0, parameters.granularity, 48000, 1);
    Require(nextHandle > 0 && sceAudioOutClose(nextHandle) == 0, "identify the next output handle");
    Require(sceAudio3dPortAdvance(0) == 0, "advance");
    RequireLevel(1, 1, "one frame queued");
    Require(sceAudio3dPortFlush(1) == INVALID_PORT, "flush of port 1");
    Require(sceAudio3dPortFlush(0) == 0, "flush");
    RequireLevel(0, 2, "flush drains the queued frames");
    std::uint64_t outputTime = 0;
    Require(sceAudioOutGetLastOutputTime(nextHandle, &outputTime) == 0 && outputTime != 0,
            "flush before the first push opens output and submits the queued frame");
    Require(sceAudio3dPortAdvance(0) == 0 && sceAudio3dPortAdvance(0) == 0, "queue two mixed frames");
    Require(sceAudioOutClose(nextHandle) == 0, "invalidate the mixed output handle");
    const int invalidHandle = sceAudioOutOutput(nextHandle, nullptr);
    Require(invalidHandle < 0, "AudioOut rejects the closed handle");
    Require(sceAudioOutOpen(SYSTEM_USER, 0, 0, parameters.granularity * 2, 48000, 1) == nextHandle,
            "reuse the mixed output handle with a larger block size");
    Require(sceAudio3dPortFlush(0) == invalidHandle, "flush rejects a replacement mixed output");
    RequireLevel(2, 0, "a failed mixed submission retains both queued frames");
    Require(sceAudio3dPortFlush(0) == 0, "retry the mixed flush with a new Audio3d output");
    RequireLevel(0, 2, "the retry drains the retained frames");
    Require(sceAudio3dPortClose(0) == 0, "close");
    Require(sceAudioOutGetLastOutputTime(nextHandle, &outputTime) == 0 && outputTime == 0,
            "the replacement output remains open and received none of the queued frames");
    Require(sceAudioOutClose(nextHandle) == 0, "close the independently opened output");
}

void CheckPushWithConcurrentOutput() {
    auto parameters = Defaults();
    parameters.queue_depth = 2;
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open for concurrent push");
    const int first = sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, parameters.granularity, 48000, 1);
    const int second = sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, parameters.granularity, 48000, 1);
    Require(first > 0 && second > first, "open two associated outputs");
    const std::vector<std::int16_t> block(parameters.granularity * 2, 256);
    for (std::uint32_t i = 0; i < parameters.queue_depth; ++i) {
        Require(sceAudio3dAudioOutOutput(first, block.data()) == 0, "fill first output");
    }
    Require(sceAudio3dAudioOutOutput(second, block.data()) == 0, "queue second output");
    struct Refill {
        int first;
        const void* block;
        unsigned submissions = 0;
    } refill{first, block.data()};
    GuestAudio3dTest::SetSubmissionHook_nid_no_patch([](int handle, void* data) {
        auto& state = *static_cast<Refill*>(data);
        if (handle != state.first) {
            Require(state.submissions >= 2, "refill before the second output");
            return;
        }
        if (++state.submissions != 2) return;
        std::thread producer([&] {
            Require(sceAudio3dAudioOutOutput(state.first, state.block) == 0, "refill during the second submission");
            Require(sceAudio3dAudioOutOutput(state.first, state.block) == NOT_READY, "in-flight block counts toward capacity");
        });
        producer.join();
    }, &refill);
    const int result = sceAudio3dPortPush(0, 1);
    GuestAudio3dTest::SetSubmissionHook_nid_no_patch(nullptr, nullptr);
    Require(result == 0, "push both associated outputs");
    Require(refill.submissions == parameters.queue_depth, "push must leave the refill for the next push");
    std::uint64_t secondTime = 0;
    Require(sceAudioOutGetLastOutputTime(second, &secondTime) == 0 && secondTime != 0, "push reached the second output");
    for (std::uint32_t i = 1; i < parameters.queue_depth; ++i) {
        Require(sceAudio3dAudioOutOutput(first, block.data()) == 0, "fill the remaining queue slots");
    }
    Require(sceAudio3dAudioOutOutput(first, block.data()) == NOT_READY, "refill occupies a queue slot");
    Require(sceAudio3dPortPush(0, 1) == 0, "push the refilled queue");
    Require(sceAudio3dAudioOutOutput(first, block.data()) == 0, "next push freed queue space");
    Require(sceAudio3dAudioOutClose(first) == 0 && sceAudio3dAudioOutClose(second) == 0, "close associated outputs");
    Require(sceAudio3dPortClose(0) == 0, "close port after concurrent push");
}

void CheckAudioOutPorts() {
    const std::uint32_t granularity = Defaults().granularity;
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, granularity, 48000, 1) == INVALID_PORT, "audio out open needs an open port");
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    Require(sceAudio3dAudioOutOpen(1, SYSTEM_USER, 0, 0, granularity, 48000, 1) == INVALID_PORT, "audio out open on port 1");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, granularity + 0x100, 48000, 1) == INVALID_PARAMETER, "len must equal the granularity");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, -1, 0, granularity, 48000, 1) == INVALID_PARAMETER, "a negative type");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 5, 0, granularity, 48000, 8) == AUDIO_OUT_INVALID_PORT_TYPE, "the type is checked before the format");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 126, 0, granularity, 48000, 1) == AUDIO_OUT_INVALID_PORT_TYPE, "the Audio3d port type is not open to callers");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, granularity, 48000, 8) == AUDIO_OUT_INVALID_FORMAT, "unknown format");
    const int handle = sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, granularity, 48000, 1);
    Require(handle > 0, "audio out open returns a handle");
    const std::vector<std::int16_t> block(static_cast<std::size_t>(granularity) * 2, 256);
    Require(sceAudio3dAudioOutOutput(0x1234, nullptr) == INVALID_PARAMETER, "the block is checked before the handle");
    errno = 71;
    Require(sceAudio3dAudioOutOutput(handle, reinterpret_cast<const void*>(0x10)) == INVALID_PARAMETER, "unreadable output block");
    Require(errno == 71, "errno preserved after an unreadable output block");
    for (std::uint32_t i = 0; i < parameters.queue_depth; ++i) {
        Require(sceAudio3dAudioOutOutput(handle, block.data()) == 0, "audio out output");
    }
    Require(sceAudioOutClose(handle) == 0, "invalidate the associated output handle");
    const int invalidHandle = sceAudioOutOutput(handle, nullptr);
    Require(invalidHandle < 0, "AudioOut rejects the closed associated handle");
    Require(sceAudioOutOpen(SYSTEM_USER, 0, 0, granularity, 48000, 1) == handle,
            "reuse the associated handle with the same format and block size");
    Require(sceAudio3dPortFlush(0) == invalidHandle, "flush rejects a replacement associated output");
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == NOT_READY, "a full pending queue must be NOT_READY");
    Require(sceAudio3dPortPush(0, 1) == invalidHandle, "push also rejects the replacement associated output");
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == NOT_READY, "failed push preserves the pending queue");
    Require(sceAudio3dAudioOutClose(handle) == invalidHandle, "Audio3d close rejects the replacement output");
    std::uint64_t outputTime = 0;
    Require(sceAudioOutGetLastOutputTime(handle, &outputTime) == 0 && outputTime == 0,
            "the replacement output remains open and received no Audio3d data");
    Require(sceAudioOutClose(handle) == 0, "close the independently opened output");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, granularity, 48000, 1) == handle,
            "open a new associated output on the same handle");
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == 0, "queue a block on the new associated output");
    Require(sceAudio3dPortPush(0, 1) == 0, "sync push drains the associated ports");
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == 0, "push drains the pending queue");
    Require(sceAudio3dPortFlush(0) == 0, "flush drains the associated ports");
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == 0, "flush resets the pending queue");
    Require(sceAudio3dAudioOutOutputs(nullptr, 0) == INVALID_PARAMETER, "outputs rejects an empty batch");
    errno = 71;
    Require(sceAudio3dAudioOutOutputs(reinterpret_cast<AudioOutOutputParam*>(0x10), 1) == INVALID_PARAMETER, "unreadable outputs batch");
    Require(errno == 71, "errno preserved after an unreadable outputs batch");
    Require(sceAudio3dPortFlush(0) == 0, "flush before outputs");
    AudioOutOutputParam batch[2] = {{handle, block.data()}, {0x1234, block.data()}};
    Require(sceAudio3dAudioOutOutputs(batch, 1) == 0, "outputs one block");
    Require(sceAudio3dAudioOutOutputs(batch, 2) == INVALID_PORT, "outputs stops at an unknown handle");
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == NOT_READY, "outputs queued both blocks for the known handle");
    Require(sceAudio3dAudioOutClose(handle) == 0, "audio out close");
    Require(sceAudio3dAudioOutClose(handle) == INVALID_PORT, "audio out double close");
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == INVALID_PORT, "output on a closed handle");
    const int open_handle = sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, granularity, 48000, 1);
    Require(open_handle > 0, "audio out reopen");
    Require(sceAudio3dPortClose(0) == 0, "close");
    Require(sceAudio3dAudioOutOutput(open_handle, block.data()) == INVALID_PORT, "port close clears the associated ports");
    Require(sceAudio3dAudioOutClose(open_handle) == 0, "port close leaves the audio out handle open");
    Require(sceAudio3dAudioOutClose(open_handle) == INVALID_PORT, "audio out double close after port close");
}

void CheckRejectedOpenKeepsFrameSize() {
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open for the rejected-open frame size check");
    Audio3dOpenParameters rejected = Defaults();
    rejected.granularity = 0;
    std::uint32_t rejectedId = 7;
    Require(Open(rejected, &rejectedId) == INVALID_PARAMETER, "zero granularity is rejected");
    Require(rejectedId == 7, "the rejected open leaves the port id untouched");
    errno = 71;
    Require(sceAudio3dBedWrite(0, 2, 0, reinterpret_cast<const void*>(std::uintptr_t{0x10}), 1) == INVALID_PARAMETER,
            "a one-sample bed with an unreadable source is rejected after the rejected open");
    Require(errno == 71, "the rejected bed preserves errno");
    Require(sceAudio3dPortAdvance(0) == 0, "the open port still advances after the rejected open");
    RequireLevel(1, 1, "the advance queues one frame");
    const int handle = sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, parameters.granularity, 48000, 1);
    Require(handle > 0, "audio out still opens at the frame size of the successful open");
    Require(sceAudio3dAudioOutClose(handle) == 0, "close the audio out handle");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, 0, 48000, 1) == INVALID_PARAMETER,
            "the rejected granularity is not the frame size");
    Require(sceAudio3dPortPush(0, 1) == 0, "sync push still opens the host output at the frame size");
    RequireLevel(0, 2, "sync push drains the mixed frame");
    Require(sceAudio3dPortClose(0) == 0, "close after the rejected-open frame size check");
}

void CheckObjectAttributes() {
    float value = 0.5f;
    Audio3dAttribute attribute{5, 0, &value, sizeof(value)};
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &attribute) == INVALID_PORT, "attributes need an open port");
    Require(sceAudio3dObjectSetAttributes(0, 1, 0, &attribute) == INVALID_PARAMETER, "the count is checked before the port");
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, nullptr) == INVALID_PARAMETER, "the array is checked before the port");
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    std::uint32_t object = 0;
    Require(sceAudio3dObjectReserve(0, &object) == 0 && object == 1, "reserve");
    Require(sceAudio3dObjectSetAttributes(1, 1, 1, &attribute) == INVALID_PORT, "attributes on port 1");
    Require(sceAudio3dObjectSetAttributes(0, 1, 0, &attribute) == INVALID_PARAMETER, "zero attributes");
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, nullptr) == INVALID_PARAMETER, "null array");
    Require(sceAudio3dObjectSetAttributes(0, 2, 1, &attribute) == INVALID_OBJECT, "unreserved object");
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &attribute) == 0, "set one attribute");
    Require(sceAudio3dObjectSetAttributes(0, 0x80000001, 1, &attribute) == 0, "the top bit of the object id is ignored");
    for (const std::uint32_t attribute_id : {0u, 12u, 0x10001u, 0x20000u}) {
        Audio3dAttribute unknown{attribute_id, 0, &value, sizeof(value)};
        Require(sceAudio3dObjectSetAttributes(0, 1, 1, &unknown) == INVALID_PARAMETER, "object attribute ids are 1 to 11");
        Require(sceAudio3dObjectSetAttributes(0, 2, 1, &unknown) == INVALID_PARAMETER, "the ids are checked before the object");
    }
    Audio3dAttribute reset{7, 0, nullptr, 0};
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &reset) == 0, "reset state takes a null value");
    Audio3dAttribute missing{5, 0, nullptr, 0};
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &missing) == INVALID_PARAMETER, "a value is required");
    Require(sceAudio3dObjectSetAttributes(0, 2, 1, &missing) == INVALID_OBJECT, "the object is checked before the values");
    const std::int16_t samples[4] = {};
    Audio3dPcm pcm{0, samples, 4};
    Audio3dAttribute block{1, 0, &pcm, sizeof(pcm)};
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &block) == 0, "s16 pcm");
    const float floatSamples[4] = {};
    pcm.format = 1;
    pcm.sample_buffer = floatSamples;
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &block) == 0, "float pcm");
    pcm.format = 2;
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &block) == INVALID_PARAMETER, "unknown pcm format");
    pcm = Audio3dPcm{0, samples, 0};
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &block) == INVALID_PARAMETER, "pcm needs samples");
    Require(sceAudio3dObjectSetAttributes(0, 2, 1, &block) == INVALID_PARAMETER, "pcm is checked before the object");
    Audio3dAttribute no_pcm{1, 0, nullptr, 0};
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, &no_pcm) == INVALID_PARAMETER, "pcm needs a block");
    Require(sceAudio3dObjectUnreserve(0, 1) == 0, "unreserve");
    Require(sceAudio3dPortClose(0) == 0, "close");
}

void CheckObjectAttributeGuestMemory() {
#ifdef _WIN32
    SYSTEM_INFO hostInfo{};
    GetSystemInfo(&hostInfo);
    const std::size_t page = hostInfo.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr, "attribute allocation");
    DWORD previous;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0, "attribute guard");
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0, "attribute page size");
    const auto page = static_cast<std::size_t>(pageSize);
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED, "attribute allocation");
    Require(mprotect(memory + page, page, PROT_NONE) == 0, "attribute guard");
#endif
    const auto* inaccessible = reinterpret_cast<const Audio3dAttribute*>(memory + page);
    Require(sceAudio3dObjectSetAttributes(0, 1, 1, inaccessible) == INVALID_PORT, "closed port precedence");
    std::uint32_t port = 7;
    Require(Open(Defaults(), &port) == 0, "attribute memory open");
    std::uint32_t object = 0;
    Require(sceAudio3dObjectReserve(port, &object) == 0, "attribute memory reserve");
    const Audio3dAttribute inaccessiblePosition{3, 0, memory + page, sizeof(float) * 3};
    Require(sceAudio3dObjectSetAttributes(port, object, 1, &inaccessiblePosition) == INVALID_PARAMETER,
            "unreadable position value must fail");
    const Audio3dAttribute reset{7, 0, nullptr, 0};
    for (const auto offset : {page, page - sizeof(Audio3dAttribute) / 2}) {
        errno = EDOM;
        Require(sceAudio3dObjectSetAttributes(port, object, 1, reinterpret_cast<const Audio3dAttribute*>(memory + offset)) == INVALID_PARAMETER, "unreadable attribute array");
        Require(errno == EDOM, "attribute array errno");
        Require(sceAudio3dObjectSetAttributes(port, object, 1, &reset) == 0, "attribute read recovery");
    }
    auto* exact = reinterpret_cast<Audio3dAttribute*>(memory + page - sizeof(reset));
    const Audio3dAttribute pair[2]{reset, reset};
    auto* exactPair = reinterpret_cast<Audio3dAttribute*>(memory + page - sizeof(pair));
    std::memcpy(exactPair, pair, sizeof(pair));
    errno = EDOM;
    Require(sceAudio3dObjectSetAttributes(port, object, 2, exact) == INVALID_PARAMETER && errno == EDOM, "unreadable second attribute");
    Require(sceAudio3dObjectSetAttributes(port, object, UINT64_MAX, exact) == INVALID_PARAMETER, "attribute count overflow");
    Require(sceAudio3dObjectSetAttributes(port + 1, object, UINT64_MAX, exact) == INVALID_PORT, "port before count extent");
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0, "read-only attributes");
#else
    Require(mprotect(memory, page, PROT_READ) == 0, "read-only attributes");
#endif
    errno = EDOM;
    Require(sceAudio3dObjectSetAttributes(port, object, 1, exact) == 0 && errno == EDOM, "exact attribute extent");
    Require(std::memcmp(exact, &reset, sizeof(reset)) == 0, "attribute input changed");
    Require(sceAudio3dObjectSetAttributes(port, object, 2, exactPair) == 0, "exact multi-attribute extent");
    Require(std::memcmp(exactPair, pair, sizeof(pair)) == 0, "multi-attribute input changed");
    for (const auto offset : {page, page - sizeof(Audio3dPcm) / 2}) {
        const Audio3dAttribute pcmAttribute{1, 0, memory + offset, sizeof(Audio3dPcm)};
        errno = EDOM;
        Require(sceAudio3dObjectSetAttributes(port, object, 1, &pcmAttribute) == INVALID_PARAMETER && errno == EDOM, "unreadable PCM descriptor");
        Require(sceAudio3dObjectSetAttributes(port, object + 1, 1, &pcmAttribute) == INVALID_PARAMETER, "PCM read before object check");
    }
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0, "writable PCM storage");
#else
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0, "writable PCM storage");
#endif
    const std::int16_t samples[4]{};
    const Audio3dPcm pcm{0, samples, 4};
    auto* exactPcm = memory + page - sizeof(pcm);
    std::memcpy(exactPcm, &pcm, sizeof(pcm));
    const Audio3dAttribute pcmAttribute{1, 0, exactPcm, sizeof(pcm)};
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0, "read-only PCM storage");
#else
    Require(mprotect(memory, page, PROT_READ) == 0, "read-only PCM storage");
#endif
    errno = EDOM;
    Require(sceAudio3dObjectSetAttributes(port, object, 1, &pcmAttribute) == 0 && errno == EDOM, "exact read-only PCM descriptor");
    Require(std::memcmp(exactPcm, &pcm, sizeof(pcm)) == 0, "PCM descriptor changed");
    Require(sceAudio3dObjectUnreserve(port, object) == 0, "attribute memory unreserve");
    Require(sceAudio3dPortClose(port) == 0, "attribute memory close");
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0, "attribute release");
#else
    Require(munmap(memory, page * 2) == 0, "attribute release");
#endif
}

void CheckBed() {
    const std::int16_t samples[8] = {};
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == INVALID_PORT, "bed write needs an open port");
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 0, false) == INVALID_PORT, "bed write2 needs an open port");
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    const auto consume = [] {
        Require(sceAudio3dPortAdvance(0) == 0, "advance after a bed write");
        Require(sceAudio3dPortFlush(0) == 0, "flush the mixed frame after a bed write");
    };
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == 0, "2 channel s16 bed write");
    consume();
    Require(sceAudio3dBedWrite(0, 1, 0, samples, 4) == INVALID_PARAMETER, "1 channel bed write");
    Require(sceAudio3dBedWrite(0, 2, 0, nullptr, 4) == INVALID_PARAMETER, "null bed buffer");
    errno = 71;
    Require(sceAudio3dBedWrite(0, 2, 0, reinterpret_cast<const void*>(0x10), 4) == INVALID_PARAMETER, "unreadable bed buffer");
    Require(sceAudio3dBedWrite2(0, 2, 1, reinterpret_cast<const void*>(0x10), 4, 0, false) == INVALID_PARAMETER, "unreadable float bed buffer");
    Require(errno == 71, "unreadable bed buffer preserves errno");
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 0, false) == 0, "bed write2 route both");
    consume();
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 1, false) == INVALID_PARAMETER, "bed write2 route hmu only is a PS4 route");
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 2, false) == INVALID_PARAMETER, "bed write2 route tv only is a PS4 route");
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 3, false) == INVALID_PARAMETER, "bed write2 unknown route");
    Require(sceAudio3dBedWrite(0, 2, 2, samples, 4) == INVALID_PARAMETER, "unknown bed format");
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 0) == INVALID_PARAMETER, "zero bed samples");
    Require(sceAudio3dBedWrite(0, 2, 0, reinterpret_cast<const char*>(samples) + 1, 4) == INVALID_PARAMETER, "misaligned s16 bed buffer");
    const float floats[8] = {};
    Require(sceAudio3dBedWrite(0, 2, 1, floats, 4) == 0, "float bed write");
    consume();
    const float nonFiniteFloats[8] = {
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        0.25f,
        std::numeric_limits<float>::quiet_NaN(),
        -std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::infinity(),
        -0.25f,
    };
    Require(sceAudio3dBedWrite(0, 2, 1, nonFiniteFloats, 4) == 0, "non-finite float bed write");
    consume();
    const std::uint32_t granularity = parameters.granularity;
    std::vector<std::int16_t> wide(static_cast<std::size_t>(granularity) * 8, 0);
    Require(sceAudio3dBedWrite(0, 4, 0, wide.data(), granularity) == INVALID_PARAMETER, "4 channel bed write");
    Require(sceAudio3dBedWrite(0, 6, 0, wide.data(), granularity) == 0, "6 channel bed write");
    consume();
    Require(sceAudio3dBedWrite(0, 8, 0, wide.data(), granularity) == 0, "8 channel bed write");
    consume();
    std::vector<std::int16_t> wide24(static_cast<std::size_t>(granularity) * 24, 1000);
    Require(sceAudio3dBedWrite(0, 24, 0, wide24.data(), granularity) == 0, "24 channel bed write");
    consume();
    std::vector<float> floatWide24(static_cast<std::size_t>(granularity) * 24, 0.25f);
    Require(sceAudio3dBedWrite2(0, 24, 1, floatWide24.data(), granularity, 0, false) == 0, "24 channel float bed write2");
    consume();
    Require(sceAudio3dPortClose(0) == 0, "close");
}

void CheckBedQueue() {
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open");
    const std::int16_t samples[8] = {1000, -1000, 2000, -2000, 3000, -3000, 4000, -4000};
    for (std::uint32_t i = 0; i < parameters.queue_depth; ++i) {
        Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == 0, "each bed write fills the queue");
    }
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == NOT_READY, "a full bed queue must be NOT_READY");
    Require(sceAudio3dPortFlush(0) == 0, "flush with unadvanced beds");
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == NOT_READY, "flush preserves the unadvanced beds");
    Require(sceAudio3dPortAdvance(0) == 0, "advance consumes one bed");
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == 0, "the consumed bed makes room");
    Require(sceAudio3dPortAdvance(0) == 0, "advance consumes the next bed");
    RequireLevel(2, 0, "two frames are queued from the queued beds");
    Require(sceAudio3dPortFlush(0) == 0, "flush");
    Require(sceAudio3dPortAdvance(0) == 0, "advance consumes the remaining bed after flush");
    RequireLevel(1, 1, "the remaining bed is queued after flush");
    Require(sceAudio3dPortClose(0) == 0, "close");
}

struct ReportCopy {
    Audio3dReport report;
    std::string function;
    std::string argument_types;
    std::vector<std::uint64_t> arguments;
    void* user_data;
};

std::vector<ReportCopy> g_reports;

void APS5_VABI RecordReport(const Audio3dReport* report, void* user_data) {
    ReportCopy copy{*report, report->function, report->argument_types, {}, user_data};
    std::size_t count = 0;
    for (const char* type = report->argument_types; *type != '\0'; ++type) {
        if (*type == '&') continue;
        count += *type == 'A' || *type == 'M' ? 2 : 1;
    }
    const auto* overflow = static_cast<const std::uint64_t*>(report->arguments.overflow_arg_area);
    copy.arguments.assign(overflow, overflow + count);
    g_reports.push_back(std::move(copy));
}

void RequireReport(const ReportCopy& copy, const char* function, const char* types, std::uint32_t port_id, std::uint32_t object_id, int result,
    const std::vector<std::uint64_t>& arguments, const char* message) {
    Require(copy.report.size == 0x40 && copy.report.type == 0, message);
    Require(copy.function == function && copy.argument_types == types, message);
    Require(copy.report.port_id == port_id && copy.report.object_id == object_id && copy.report.result == result, message);
    Require(copy.report.arguments.gp_offset == 0x30 && copy.report.arguments.fp_offset == 0x30 && copy.report.arguments.reg_save_area != nullptr, message);
    Require(copy.arguments == arguments, message);
}

std::uint64_t Address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

void CheckReportHandlers() {
    std::uint64_t handle = 7;
    Require(sceAudio3dReportRegisterHandler(4, RecordReport, nullptr, &handle) == -4 && handle == 7, "report type 4 is out of range");
    Require(sceAudio3dReportRegisterHandler(0, nullptr, nullptr, &handle) == -2 && handle == 7, "a report handler is required");
    std::uint64_t handles[8];
    for (std::uint64_t& slot : handles) Require(sceAudio3dReportRegisterHandler(3, RecordReport, nullptr, &slot) == 0, "8 handlers fit in a type");
    for (int i = 1; i < 8; ++i) Require(handles[i] == handles[0] + 0x10 * i, "handles are consecutive slots");
    Require(sceAudio3dReportRegisterHandler(3, RecordReport, nullptr, &handle) == -3 && handle == 0xFFFFFFFF, "a full type writes the invalid handle");
    Require(sceAudio3dReportRegisterHandler(3, RecordReport, nullptr, nullptr) == -3, "a full type without a handle pointer");
    for (const std::uint64_t slot : handles) Require(sceAudio3dReportUnregisterHandler(slot) == 0, "unregister");
    Require(sceAudio3dReportUnregisterHandler(handles[0]) == -1, "double unregister");
    Require(sceAudio3dReportUnregisterHandler(0xFFFFFFFF) == -1, "unregister the invalid handle");
    Require(sceAudio3dReportUnregisterHandler(handles[0] + 1) == -1, "unregister an address inside a slot");
    Require(sceAudio3dReportRegisterHandler(3, RecordReport, nullptr, nullptr) == 0, "register without a handle pointer");
    Require(sceAudio3dReportRegisterHandler(3, RecordReport, nullptr, &handle) == 0 && handle == handles[1], "the first free slot is reused");
    Require(sceAudio3dReportUnregisterHandler(handles[0]) == 0 && sceAudio3dReportUnregisterHandler(handles[1]) == 0, "unregister type 3");

    std::uint64_t other = 0;
    Require(sceAudio3dReportRegisterHandler(1, RecordReport, nullptr, &other) == 0, "register a type 1 handler");
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0, "open without a call handler");
    Require(g_reports.empty(), "only type 0 handlers receive call reports");
    Require(sceAudio3dPortClose(0) == 0, "close without a call handler");

    int user = 0;
    Require(sceAudio3dReportRegisterHandler(0, RecordReport, &user, &handle) == 0, "register a call handler");
    Require(sceAudio3dInitialize(1) == INVALID_PARAMETER, "a PS5 repeat checks the reserved argument first");
    Require(sceAudio3dInitialize(0) == NOT_READY, "repeated initialize after audio output");
    Require(g_reports.size() == 2, "both failed initialize calls are reported");
    RequireReport(g_reports[0], "sceAudio3dInitialize", "", 0xFFFFFFFF, OBJECT_INVALID, INVALID_PARAMETER, {}, "invalid reserved report");
    RequireReport(g_reports[1], "sceAudio3dInitialize", "", 0xFFFFFFFF, OBJECT_INVALID, NOT_READY, {}, "repeated initialize report");
    g_reports.clear();
    id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open with a call handler");
    Require(g_reports.size() == 1 && g_reports[0].user_data == &user, "the open is reported with the user data");
    RequireReport(g_reports[0], "sceAudio3dPortOpen", "I&HD", 0, OBJECT_INVALID, 0, {0xFF, Address(&id), Address(&parameters)}, "open report");
    g_reports.clear();
    Require(sceAudio3dPortGetStatus(1, nullptr, nullptr, 0) == INVALID_PORT, "status of port 1");
    RequireReport(g_reports.at(0), "sceAudio3dPortGetStatus", "H", 1, OBJECT_INVALID, INVALID_PORT, {1}, "failed status report");
    g_reports.clear();
    std::uint32_t object = 0;
    Require(sceAudio3dObjectReserve(0, &object) == 0, "reserve");
    RequireReport(g_reports.at(0), "sceAudio3dObjectReserve", "H&O", 0, object, 0, {0, Address(&object)}, "reserve report");
    g_reports.clear();
    const std::int16_t samples[8] = {};
    Require(sceAudio3dBedWrite(0, 2, 0, samples, 4) == 0, "bed write");
    Require(g_reports.size() == 2, "bed write reports itself and bed write2");
    RequireReport(g_reports[0], "sceAudio3dBedWrite2", "HUUPU", 0, OBJECT_INVALID, 0, {0, 2, 1, Address(samples), 4}, "bed write2 reports the AudioOut2 format");
    RequireReport(g_reports[1], "sceAudio3dBedWrite", "HUUPU", 0, OBJECT_INVALID, 0, {0, 2, 0, Address(samples), 4}, "bed write report");
    g_reports.clear();
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 1, false) == INVALID_PARAMETER, "bed write2 with a PS4 route");
    RequireReport(g_reports.at(0), "sceAudio3dBedWrite2", "HUUPU", 0, OBJECT_INVALID, INVALID_PARAMETER, {0, 2, 0, Address(samples), 4}, "a rejected bed keeps its format");
    g_reports.clear();
    Require(sceAudio3dAudioOutOutputs(nullptr, 0) == INVALID_PARAMETER, "outputs without parameters");
    RequireReport(g_reports.at(0), "sceAudio3dAudioOutOutputs", "PU", 0xFFFFFFFF, OBJECT_INVALID, INVALID_PARAMETER, {0, 0}, "outputs without parameters reports a null pointer");
    const int out_handle = sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, parameters.granularity, 48000, 1);
    Require(out_handle > 0, "audio out open with a call handler");
    g_reports.clear();
    const std::vector<std::int16_t> block(static_cast<std::size_t>(parameters.granularity) * 2, 0);
    AudioOutOutputParam batch[2] = {{out_handle, block.data()}, {0x1234, block.data()}};
    Require(sceAudio3dAudioOutOutputs(batch, 2) == INVALID_PORT, "outputs with an unknown second handle");
    Require(g_reports.size() == 3, "outputs reports each output and itself");
    RequireReport(g_reports[0], "sceAudio3dAudioOutOutput", "IP", 0xFFFFFFFF, OBJECT_INVALID, 0, {static_cast<std::uint64_t>(out_handle), Address(block.data())}, "first output report");
    RequireReport(g_reports[1], "sceAudio3dAudioOutOutput", "IP", 0xFFFFFFFF, OBJECT_INVALID, INVALID_PORT, {0x1234, Address(block.data())}, "failed output report");
    RequireReport(g_reports[2], "sceAudio3dAudioOutOutputs", "PU", 0xFFFFFFFF, OBJECT_INVALID, INVALID_PORT, {Address(batch + 1), 2}, "outputs reports the element where it stopped");
    Require(sceAudio3dAudioOutClose(out_handle) == 0, "close the audio out handle");
    g_reports.clear();
    Require(sceAudio3dAudioOutClose(0x1234) == INVALID_PORT && g_reports.empty(), "closing an unknown audio out port is not reported");
    Require(sceAudio3dPortDestroy(0) == 0, "destroy");
    Require(g_reports.size() == 2, "destroy reports itself and the close");
    RequireReport(g_reports[0], "sceAudio3dPortClose", "H", 0, OBJECT_INVALID, 0, {0}, "close report");
    RequireReport(g_reports[1], "sceAudio3dPortDestroy", "H", 0, OBJECT_INVALID, 0, {0}, "destroy report");
    g_reports.clear();
    Require(sceAudio3dPortDestroy(0) == INVALID_PORT && g_reports.size() == 1, "destroying a closed port does not close it again");
    g_reports.clear();
    Require(sceAudio3dReportUnregisterHandler(handle) == 0 && sceAudio3dReportUnregisterHandler(other) == 0, "unregister the handlers");
    Require(sceAudio3dPortGetStatus(0, nullptr, nullptr, 0) == INVALID_PORT && g_reports.empty(), "no reports without a call handler");
}

void CheckTerminate() {
    std::uint32_t id = 7;
    const Audio3dOpenParameters parameters = Defaults();
    Require(Open(parameters, &id) == 0 && id == 0, "open before terminate");
    Require(sceAudio3dTerminate() == NOT_READY, "terminate with an open port must be NOT_READY");
    Require(sceAudio3dPortClose(0) == 0, "close before terminate");
    Require(sceAudio3dTerminate() == 0, "terminate");
    Require(sceAudio3dTerminate() == NOT_READY, "double terminate must be NOT_READY");
    id = 7;
    Require(Open(parameters, &id) == NOT_READY && id == 7, "open after terminate must be NOT_READY");
    Require(sceAudio3dInitialize(0) == 0, "initialize after terminate");
    Require(Open(parameters, &id) == 0 && id == 0, "open after reinitialize");
    Require(sceAudio3dPortClose(0) == 0, "close after reinitialize");
    Require(sceAudio3dTerminate() == 0, "terminate after reinitialize");
}

struct SurroundCase {
    const char* mode;
    bool ps4;
    std::uint32_t sdk;
    bool standardOrder;
};

constexpr SurroundCase surroundCases[] = {
    {"ps4-surround-legacy", true, 0x03ffffff, false},
    {"ps4-surround-standard", true, 0x04000000, true},
    {"ps5-surround", false, 0x03ffffff, true},
};

void SetCaptureFile(const char* path) {
#ifdef _WIN32
    _putenv_s("SDL_DISKAUDIOFILE", path);
#else
    setenv("SDL_DISKAUDIOFILE", path, 1);
#endif
}

template<typename Sample>
void CheckSurroundOutput(std::uint32_t format, std::array<Sample, 8> frame, bool standardOrder) {
    const auto parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open the surround port");
    SetCaptureFile("surround.raw");
    const int handle = sceAudio3dAudioOutOpen(id, SYSTEM_USER, 0, 0, parameters.granularity, 48000, format);
    Require(handle > 0, "open an eight-channel output");
    const std::vector<std::array<Sample, 8>> block(parameters.granularity, frame);
    Require(sceAudio3dAudioOutOutput(handle, block.data()) == 0, "queue the eight-channel block");
    SetCaptureFile("mixer.raw");
    Require(sceAudio3dPortPush(id, 1) == 0, "push the eight-channel block");
    Require(sceAudioOutOutput(handle, nullptr) == static_cast<int>(parameters.granularity), "drain the eight-channel output");
    Require(sceAudio3dAudioOutClose(handle) == 0, "close the eight-channel output");
    Require(sceAudio3dPortClose(id) == 0, "close the surround port");

    if (standardOrder) {
        std::swap(frame[4], frame[6]);
        std::swap(frame[5], frame[7]);
    }
    std::ifstream capture("surround.raw", std::ios::binary);
    std::array<Sample, 8> played{};
    std::size_t frames = 0;
    while (capture.read(reinterpret_cast<char*>(played.data()), sizeof(played))) {
        if (played == std::array<Sample, 8>{}) continue;
        Require(played == frame, "wrong channel order for the process and SDK");
        ++frames;
    }
    Require(capture.eof() && capture.gcount() == 0 && frames == block.size(), "the entire eight-channel block was played once");
}

void CheckSurroundFormats(const SurroundCase& test) {
    Require(ProcessParametersFixture::SetCompiledSdkVersion(test.sdk), "install the compiled SDK version");
#ifdef _WIN32
    _putenv_s("SDL_AUDIODRIVER", "disk");
#else
    setenv("SDL_AUDIODRIVER", "disk", 1);
#endif
    Require(sceAudio3dInitialize(0) == 0, "initialize for surround output");
    CheckSurroundOutput<std::int16_t>(6, {1, 2, 3, 4, 5, 6, 7, 8}, test.standardOrder);
    CheckSurroundOutput<float>(7, {0.125f, 0.25f, 0.375f, 0.5f, -0.125f, -0.25f, -0.375f, -0.5f}, test.standardOrder);
    Require(sceAudio3dTerminate() == 0, "terminate after surround output");
}

void CheckPs4Process() {
    Require(sceAudio3dInitialize(0) == 0, "initialize in a PS4 process");
    Require(sceAudio3dInitialize(1) == NOT_READY, "a repeated initialize in a PS4 process is NOT_READY before the reserved check");
    Require(sceAudio3dInitialize(0) == NOT_READY, "a repeated initialize in a PS4 process is NOT_READY");
    std::uint32_t badParameterId = 7;
    errno = 71;
    Require(sceAudio3dPortOpen(SYSTEM_USER, reinterpret_cast<const Audio3dOpenParameters*>(std::uintptr_t{0x10}), &badParameterId) == INVALID_PARAMETER, "PS4 unreadable parameters");
    Require(errno == 71 && badParameterId == 7, "PS4 parameter copy failure preserves errno and id");
    const Audio3dOpenParameters defaults = Defaults();
    std::uint32_t id = 7;
    auto open = [&](auto change) {
        Audio3dOpenParameters parameters = defaults;
        change(parameters);
        return Open(parameters, &id);
    };
    RequireThrows([&] { open([](auto& p) { p.size_this = 0x10; }); }, "a PS4 process with 0x10 parameters selects the unsupported buffer mode 0");
    RequireThrows([&] { open([](auto& p) { p.size_this = 0x18; }); }, "a PS4 process with 0x18 parameters selects the unsupported buffer mode 1");
    RequireThrows([&] { open([](auto& p) { p.buffer_mode = 0; }); }, "a PS4 process with buffer mode 0 is unsupported");
    RequireThrows([&] { open([](auto& p) { p.buffer_mode = 1; }); }, "a PS4 process with buffer mode 1 is unsupported");
    RequireThrows([&] { open([](auto& p) { p.size_this = 0x28; p.num_beds = 3; }); }, "a PS4 process with 3 beds is unsupported");
    for (const std::uint32_t beds : {0u, 1u, 4u}) {
        Require(open([&](auto& p) { p.size_this = 0x28; p.num_beds = beds; }) == INVALID_PARAMETER && id == 7, "a PS4 process needs 2 or 3 beds");
    }
    Require(sceAudio3dPortOpenEx(1, &defaults, &id) == INVALID_PARAMETER && id == 7, "open ex in a PS4 process checks like open");
    Require(sceAudio3dPortOpenEx(SYSTEM_USER, &defaults, &id) == 0 && id == 0, "open ex in a PS4 process opens the port");
    id = 7;
    Audio3dOpenParameters changed = defaults;
    changed.granularity = 512;
    changed.buffer_mode = 0;
    Require(sceAudio3dPortOpen(1, &changed, &id) == INVALID_PARAMETER && id == 7,
            "a PS4 process stores the parameter block before validating the user id");
    Require(sceAudio3dPortAdvance(0) == NOT_SUPPORTED,
            "a failed PS4 open updates the buffer mode before validating the user id");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 3, 0, changed.granularity, 48000, 1) == INVALID_PARAMETER,
            "a failed PS4 open does not resize the frame of the open port");

    Audio3dOpenParameters alreadyOpen = defaults;
    alreadyOpen.granularity = changed.granularity;
    Require(Open(alreadyOpen, &id) == OUT_OF_RESOURCES && id == 7,
            "a PS4 process stores valid parameters before checking the open port");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 3, 0, alreadyOpen.granularity, 48000, 1) == INVALID_PARAMETER,
            "an out-of-resources open leaves the active frame size unchanged");
    Require(sceAudio3dPortAdvance(0) == 0,
            "a failed open-port check still updates the buffer mode");

    changed.rate = 1;
    Require(Open(changed, &id) == INVALID_PARAMETER && id == 7,
            "a PS4 process stores the parameter block before validating its values");
    Require(sceAudio3dPortAdvance(0) == NOT_SUPPORTED,
            "an invalid-value PS4 open still updates the buffer mode");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 3, 0, changed.granularity, 48000, 1) == INVALID_PARAMETER,
            "an invalid-value PS4 open does not resize the frame of the open port");

    Require(Open(defaults, &id) == OUT_OF_RESOURCES && id == 7,
            "a PS4 process restores default parameters before checking the open port");
    Require(sceAudio3dPortAdvance(0) == 0,
            "the restored buffer mode is visible after the failed open");
    Require(sceAudio3dPortClose(0) == 0, "close after open ex in a PS4 process");
    Require(sceAudio3dPortCreate(0x100, 0, 1, &id) == INVALID_PARAMETER && id == 7, "create in a PS4 process needs a zero reserved argument");
    RequireThrows([&] { sceAudio3dPortCreate(0x100, 0, 0, &id); }, "create in a PS4 process selects the unsupported buffer mode 0");
    Require(open([](auto& p) { p.size_this = 0x28; p.num_beds = 2; }) == 0 && id == 0, "a PS4 process opens with 2 beds");
    const std::int16_t samples[8] = {};
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 1, false) == INVALID_PARAMETER, "a PS4 process rejects the hmu only route on a 2-bed port");
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 2, false) == 0, "a PS4 process accepts the tv only route");
    Require(sceAudio3dBedWrite2(0, 2, 0, samples, 4, 3, false) == INVALID_PARAMETER, "a PS4 process rejects an unknown route");
    const std::uint32_t granularity = defaults.granularity;
    const std::vector<std::int16_t> wide24(static_cast<std::size_t>(granularity) * 24, 0);
    Require(sceAudio3dBedWrite2(0, 24, 0, wide24.data(), 4, 2, false) == INVALID_PARAMETER, "a PS4 process rejects a 24 channel bed");
    Require(sceAudio3dBedWrite(0, 24, 0, wide24.data(), 4) == INVALID_PARAMETER, "a PS4 process rejects a 24 channel bed write");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 3, 0, granularity, 48000, 1 | (1u << 17)) == AUDIO_OUT_INVALID_FORMAT, "a PS4 process rejects param bit 17 on port type 3");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 5, 0, granularity, 48000, 1) == AUDIO_OUT_INVALID_PORT_TYPE, "a PS4 process checks the port type");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 0, 0, granularity, 48000, 8) == AUDIO_OUT_INVALID_FORMAT, "a PS4 process rejects an unknown format");
    Require(sceAudio3dAudioOutOpen(0, SYSTEM_USER, 3, 0, granularity, 48000, 6 | (1u << 17)) == AUDIO_OUT_INVALID_FORMAT,
            "a PS4 personal port rejects bit 17 even for eight-channel output");
    const int handle = sceAudio3dAudioOutOpen(0, SYSTEM_USER, 3, 0, granularity, 48000, 1);
    Require(handle > 0 && sceAudio3dAudioOutClose(handle) == 0, "a PS4 process opens port type 3 without bit 17");
    Require(sceAudio3dPortClose(0) == 0, "close in a PS4 process");
    Require(sceAudio3dTerminate() == 0, "terminate in a PS4 process");
}

int RunInTestDirectory(const char* program, const char* mode, bool ps4Process) {
    const auto directory = std::filesystem::temp_directory_path() / ("audio3d-port-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(directory);
    if (ps4Process) {
        std::filesystem::create_directories(directory / "app0" / "sce_sys");
        struct Entry { std::uint16_t key, format; std::uint32_t length, maximum, offset; };
        const std::uint32_t header[5] = {0x46535000, 0x0101, 52, 72, 2};
        const Entry entries[2] = {{0, 0x0204, 8, 8, 0}, {6, 0x0204, 10, 12, 8}};
        std::ofstream file(directory / "app0/sce_sys/param.sfo", std::ios::binary);
        file.write(reinterpret_cast<const char*>(header), sizeof(header));
        file.write(reinterpret_cast<const char*>(entries), sizeof(entries));
        file << std::string("TITLE\0TITLE_ID\0\0\0\0\0\0", 20) << std::string("Example\0", 8) << "CUSA00000" << std::string("\0\0\0", 3);
    }
#ifdef _WIN32
    static_cast<void>(program);
    std::wstring executable(32768, L'\0');
    executable.resize(GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size())));
    const std::wstring wideMode(mode, mode + std::strlen(mode));
    const std::wstring command = L"\"cd /d \"" + directory.wstring() + L"\" && \"" + executable
        + L"\" " + wideMode + L"\"";
    const int status = _wsystem(command.c_str());
#else
    const std::string command = "cd \"" + directory.string() + "\" && \"" + std::filesystem::absolute(program).string()
        + "\" " + mode;
    const int status = std::system(command.c_str());
#endif
    std::filesystem::remove_all(directory);
    return status;
}

void CheckObjectSpatializationAndFlush() {
    Require(sceAudio3dInitialize(0) == 0, "initialize for object mixing");
    Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open for object mixing");
    std::uint32_t obj = 0;
    Require(sceAudio3dObjectReserve(0, &obj) == 0 && obj == 1, "reserve object for mixing");
    const std::vector<std::int16_t> bedPcm(parameters.granularity * 2, 1000);
    Require(sceAudio3dBedWrite(0, 2, 0, bedPcm.data(), parameters.granularity) == 0, "queue the bed-only control");
    Require(sceAudio3dPortAdvance(0) == 0, "advance the bed-only control");
    Require(sceAudio3dPortFlush(0) == 0, "submit the bed-only control");

    float pos[3] = {1.0f, 0.0f, 0.0f};
    float gain = 0.75f;
    float spread = 0.25f;
    std::uint32_t priority = 2;
    std::vector<float> objPcm(parameters.granularity, 0.5f);
    Audio3dPcm pcmDesc{1, objPcm.data(), parameters.granularity};
    Audio3dAttribute attrs[5] = {
        {3, 0, pos, sizeof(pos)},
        {5, 0, &gain, sizeof(gain)},
        {4, 0, &spread, sizeof(spread)},
        {2, 0, &priority, sizeof(priority)},
        {1, 0, &pcmDesc, sizeof(pcmDesc)},
    };
    std::vector<float> longPcm(parameters.granularity + 1, 0.5f);
    const Audio3dPcm longPcmDesc{1, longPcm.data(), parameters.granularity + 1};
    const Audio3dAttribute longPcmAttr{1, 0, &longPcmDesc, sizeof(longPcmDesc)};
    Require(sceAudio3dObjectSetAttributes(0, obj, 1, &longPcmAttr) == INVALID_PARAMETER,
            "object PCM longer than the port granularity must fail");
    Require(sceAudio3dObjectSetAttributes(0, obj, 5, attrs) == 0, "set spatial attributes and float pcm");

    const std::vector<Audio3dAttribute> excessiveAttrs(1025, Audio3dAttribute{7, 0, nullptr, 0});
    Require(sceAudio3dObjectSetAttributes(1, obj, excessiveAttrs.size(), excessiveAttrs.data()) == INVALID_PORT,
            "invalid port precedes excessive attribute count");
    Require(sceAudio3dObjectSetAttributes(0, obj, excessiveAttrs.size(), excessiveAttrs.data()) == INVALID_PARAMETER,
            "excessive attribute count must be rejected");
    Require(sceAudio3dObjectSetAttributes(0, obj, 1024, excessiveAttrs.data()) == 0,
            "maximum attribute count is accepted");
    Require(sceAudio3dObjectSetAttributes(0, obj, 5, attrs) == 0, "restore spatial attributes and float pcm");
    const Audio3dAttribute partialFail[2] = {
        {7, 0, nullptr, 0},
        {3, 0, reinterpret_cast<const void*>(std::uintptr_t{0x10}), sizeof(float) * 3},
    };
    Require(sceAudio3dObjectSetAttributes(0, obj, 2, partialFail) == INVALID_PARAMETER,
            "unreadable attribute after reset must fail");

    Require(sceAudio3dBedWrite(0, 2, 0, bedPcm.data(), parameters.granularity) == 0, "queue bed with object");
    Require(sceAudio3dPortAdvance(0) == 0, "advance mixes bed and object");
    RequireLevel(1, 1, "one mixed frame queued");

    Audio3dAttribute resetAttr{7, 0, nullptr, 0};
    Require(sceAudio3dObjectSetAttributes(0, obj, 1, &resetAttr) == 0, "reset object state");
    Require(sceAudio3dPortFlush(0) == 0, "flush drains queued frame");
    RequireLevel(0, 2, "queue empty after flush");

    Require(sceAudio3dObjectUnreserve(0, obj) == 0, "unreserve object");
    Require(sceAudio3dPortClose(0) == 0, "close port");
    Require(sceAudio3dTerminate() == 0, "terminate after object mixing");

    std::ifstream capture("audio3d-mix.raw", std::ios::binary);
    Require(capture.is_open(), "the SDL disk driver captured the mixed output");
    std::vector<std::int16_t> nonzero;
    std::int16_t sample = 0;
    while (capture.read(reinterpret_cast<char*>(&sample), sizeof(sample))) {
        if (sample != 0) nonzero.push_back(sample);
    }
    Require(nonzero.size() == bedPcm.size() * 2, "the capture contains both complete frames");
    Require(nonzero[bedPcm.size() + 1] > nonzero[1],
            "the failed reset preserves the queued object PCM in the right channel");
}

void CheckFlushRetainsConcurrentObjectPcm() {
    Require(sceAudio3dInitialize(0) == 0, "initialize for concurrent flush");
    Audio3dOpenParameters parameters = Defaults();
    parameters.granularity = 0x1800;
    parameters.queue_depth = 3;
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open for concurrent flush");
    std::uint32_t obj = 0;
    Require(sceAudio3dObjectReserve(0, &obj) == 0 && obj == 1, "reserve object for concurrent flush");

    const int audioOutHandle = sceAudioOutOpen(SYSTEM_USER, 0, 0, parameters.granularity, 48000, 1);
    Require(audioOutHandle > 0 && sceAudioOutClose(audioOutHandle) == 0,
            "identify the audio out handle for concurrent flush");

    Require(sceAudio3dPortAdvance(0) == 0, "advance warmup frame");
    Require(sceAudio3dPortFlush(0) == 0, "flush warmup frame");

    std::uint64_t beforeTime = 0;
    Require(sceAudioOutGetLastOutputTime(audioOutHandle, &beforeTime) == 0 && beforeTime != 0,
            "read output time after warmup flush");

    for (std::uint32_t i = 0; i < parameters.queue_depth; ++i) {
        Require(sceAudio3dPortAdvance(0) == 0, "advance silent frame before concurrent flush");
    }

    const std::vector<float> preFlushPcm(parameters.granularity, -0.5f);
    const Audio3dPcm preDesc{1, preFlushPcm.data(), parameters.granularity};
    const Audio3dAttribute preAttr{1, 0, &preDesc, sizeof(preDesc)};
    Require(sceAudio3dObjectSetAttributes(0, obj, 1, &preAttr) == 0, "queue pre-flush object pcm");

    const std::vector<float> postFlushPcm(parameters.granularity, 0.5f);
    const Audio3dPcm postDesc{1, postFlushPcm.data(), parameters.granularity};
    const Audio3dAttribute postAttr{1, 0, &postDesc, sizeof(postDesc)};

    std::atomic<bool> flushFinished{false};
    int flushResult = -1;
    std::thread flushThread([&] {
        flushResult = sceAudio3dPortFlush(0);
        flushFinished.store(true, std::memory_order_release);
    });

    std::uint64_t currentTime = beforeTime;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (currentTime == beforeTime && std::chrono::steady_clock::now() < deadline) {
        Require(sceAudioOutGetLastOutputTime(audioOutHandle, &currentTime) == 0,
                "poll output time during concurrent flush");
        if (currentTime == beforeTime) {
            std::this_thread::yield();
        }
    }
    Require(currentTime != beforeTime, "concurrent flush must enter AudioOut submission");

    Require(sceAudio3dObjectSetAttributes(0, obj, 1, &postAttr) == 0, "queue object pcm during flush submission");
    Require(!flushFinished.load(std::memory_order_acquire),
            "post-flush object pcm must be enqueued before flush finishes");
    std::uint32_t level = 0;
    Require(sceAudio3dPortGetQueueLevel(0, &level, nullptr) == 0 && level == parameters.queue_depth,
            "flush must still be in flight after concurrent object pcm enqueue");

    flushThread.join();
    Require(flushResult == 0, "concurrent flush must succeed");

    Require(sceAudio3dPortAdvance(0) == 0, "advance mixes concurrently queued object pcm");
    Require(sceAudio3dPortFlush(0) == 0, "flush submits concurrently queued object pcm");

    Require(sceAudio3dObjectUnreserve(0, obj) == 0, "unreserve object after concurrent flush");
    Require(sceAudio3dPortClose(0) == 0, "close port after concurrent flush");
    Require(sceAudio3dTerminate() == 0, "terminate after concurrent flush");

    std::ifstream capture("audio3d-flush-race.raw", std::ios::binary);
    Require(capture.is_open(), "the SDL disk driver captured the concurrent flush output");
    std::vector<std::int16_t> nonzero;
    std::int16_t sample = 0;
    while (capture.read(reinterpret_cast<char*>(&sample), sizeof(sample))) {
        if (sample != 0) nonzero.push_back(sample);
    }
    Require(nonzero.size() == static_cast<std::size_t>(parameters.granularity) * 2,
            "the capture contains only the post-flush object frame");
    Require(nonzero.front() > 0,
            "flush cleared pre-flush object pcm and retained concurrently queued object pcm");
}

}

void CheckObjectRouting() {
    Require(sceAudio3dInitialize(0) == 0, "initialize for object routing");
    const Audio3dOpenParameters parameters = Defaults();
    std::uint32_t id = 7;
    Require(Open(parameters, &id) == 0 && id == 0, "open for object routing");
    std::uint32_t object = 0;
    Require(sceAudio3dObjectReserve(0, &object) == 0, "reserve object for routing");

    constexpr std::uint32_t passthroughNone = 0;
    constexpr std::uint32_t passthroughLeft = 1;
    constexpr std::uint32_t passthroughRight = 2;
    constexpr std::uint32_t ambisonicsNone = 0xFFFFFFFF;
    constexpr std::uint32_t ambisonicsSide = 65;
    struct Case {
        float x;
        std::uint32_t passthrough;
        std::uint32_t ambisonics;
        float left;
        float right;
        const char* message;
    };
    const Case cases[] = {
        {1.0f, passthroughNone, ambisonicsNone, 0.0f, 0.5f, "an object to the right plays on the right only"},
        {-1.0f, passthroughNone, ambisonicsNone, 0.5f, 0.0f, "an object to the left plays on the left only"},
        {1.0f, passthroughLeft, ambisonicsNone, 0.5f, 0.0f, "left passthrough ignores the position"},
        {-1.0f, passthroughRight, ambisonicsNone, 0.0f, 0.5f, "right passthrough ignores the position"},
        {0.0f, passthroughNone, ambisonicsNone, 0.35355339f, 0.35355339f, "an object ahead plays with equal power"},
        {1.0f, passthroughNone, ambisonicsSide, 0.34865269f, -0.34865269f, "the ambisonic side channel is inverted on the right"},
    };
    const std::vector<float> samples(parameters.granularity, 0.5f);
    const Audio3dPcm pcm{1, samples.data(), parameters.granularity};
    const std::uint8_t restricted = 1;
    for (const auto& entry : cases) {
        const float position[3] = {entry.x, 0.0f, 0.0f};
        const Audio3dAttribute attributes[] = {
            {3, 0, position, sizeof(position)},
            {6, 0, &entry.passthrough, sizeof(entry.passthrough)},
            {9, 0, &entry.ambisonics, sizeof(entry.ambisonics)},
            {10, 0, &restricted, sizeof(restricted)},
            {1, 0, &pcm, sizeof(pcm)},
        };
        Require(sceAudio3dObjectSetAttributes(0, object, std::size(attributes), attributes) == 0, "set routing attributes");
        Require(sceAudio3dPortAdvance(0) == 0, "advance the routed object");
        Require(sceAudio3dPortFlush(0) == 0, "submit the routed object");
    }
    Require(sceAudio3dObjectUnreserve(0, object) == 0, "unreserve the routed object");
    Require(sceAudio3dPortClose(0) == 0, "close after object routing");
    Require(sceAudio3dTerminate() == 0, "terminate after object routing");

    std::ifstream capture("audio3d-routing.raw", std::ios::binary);
    Require(capture.is_open(), "the SDL disk driver captured the routed output");
    std::vector<std::array<std::int16_t, 2>> frames;
    std::array<std::int16_t, 2> frame{};
    while (capture.read(reinterpret_cast<char*>(frame.data()), sizeof(frame))) {
        if (frame[0] != 0 || frame[1] != 0) frames.push_back(frame);
    }
    Require(frames.size() == std::size(cases) * parameters.granularity, "the capture contains every routed frame");
    constexpr float scale = 32767.0f;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        const auto& entry = cases[index / parameters.granularity];
        Require(std::fabs(frames[index][0] - entry.left * scale) <= 2.0f && std::fabs(frames[index][1] - entry.right * scale) <= 2.0f, entry.message);
    }
}

int main(int argc, char** argv) {
    for (const auto& test : surroundCases) {
        if (argc == 2 && std::string_view(argv[1]) == test.mode) {
            CheckSurroundFormats(test);
            return 0;
        }
    }
    if (argc == 2 && std::string_view(argv[1]) == "capture-mix") {
#ifdef _WIN32
        _putenv_s("SDL_AUDIODRIVER", "disk");
        _putenv_s("SDL_DISKAUDIOFILE", "audio3d-mix.raw");
#else
        setenv("SDL_AUDIODRIVER", "disk", 1);
        setenv("SDL_DISKAUDIOFILE", "audio3d-mix.raw", 1);
#endif
        CheckObjectSpatializationAndFlush();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "capture-flush-race") {
#ifdef _WIN32
        _putenv_s("SDL_AUDIODRIVER", "disk");
        _putenv_s("SDL_DISKAUDIOFILE", "audio3d-flush-race.raw");
#else
        setenv("SDL_AUDIODRIVER", "disk", 1);
        setenv("SDL_DISKAUDIOFILE", "audio3d-flush-race.raw", 1);
#endif
        CheckFlushRetainsConcurrentObjectPcm();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "capture-routing") {
#ifdef _WIN32
        _putenv_s("SDL_AUDIODRIVER", "disk");
        _putenv_s("SDL_DISKAUDIOFILE", "audio3d-routing.raw");
#else
        setenv("SDL_AUDIODRIVER", "disk", 1);
        setenv("SDL_DISKAUDIOFILE", "audio3d-routing.raw", 1);
#endif
        CheckObjectRouting();
        return 0;
    }
#ifdef _WIN32
    _putenv_s("SDL_AUDIODRIVER", "dummy");
#else
    setenv("SDL_AUDIODRIVER", "dummy", 1);
#endif
    if (argc == 2 && std::string_view(argv[1]) == "ps4-process") {
        CheckPs4Process();
        return 0;
    }
    CheckBeforeInitialize();
    CheckOpenParameters();
    CheckOpenClose();
    CheckPortWrappers();
    CheckObjects();
    CheckQueue();
    CheckMixAndPush();
    CheckPushKeepsRealTime();
    CheckFlush();
    CheckAudioOutPorts();
    CheckPushWithConcurrentOutput();
    CheckRejectedOpenKeepsFrameSize();
    CheckObjectAttributes();
    CheckObjectAttributeGuestMemory();
    CheckBed();
    CheckBedQueue();
    CheckReportHandlers();
    CheckTerminate();
    for (const auto& test : surroundCases) {
        Require(RunInTestDirectory(argv[0], test.mode, test.ps4) == 0, test.mode);
    }
    Require(RunInTestDirectory(argv[0], "ps4-process", true) == 0, "the PS4 process checks must pass");
    Require(RunInTestDirectory(argv[0], "capture-mix", false) == 0, "the object PCM capture checks must pass");
    Require(RunInTestDirectory(argv[0], "capture-flush-race", false) == 0, "the concurrent flush object PCM checks must pass");
    Require(RunInTestDirectory(argv[0], "capture-routing", false) == 0, "the object routing checks must pass");
}
