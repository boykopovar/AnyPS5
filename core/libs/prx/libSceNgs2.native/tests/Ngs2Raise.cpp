#include "tests/RaiseWhileBlocked.hpp"

#include "Ngs2Test.hpp"

#include <windows.h>

#include <string_view>

static HANDLE finish = nullptr;

static void APS5_VABI WaitingJob(void*, std::uint32_t) {
    Require(WaitForSingleObject(finish, INFINITE) == WAIT_OBJECT_0);
}

static void RaiseInSystemLock() {
    const auto system = CreateSystem();
    Require(sceNgs2SystemLock(system) == SCE_NGS2_OK);
    int locked = -1;
    int unlocked = -1;
    RaiseWhileBlocked::Run(
        [&] {
            locked = sceNgs2SystemLock(system);
            unlocked = sceNgs2SystemUnlock(system);
        },
        [&] { Require(sceNgs2SystemUnlock(system) == SCE_NGS2_OK); });
    Require(locked == SCE_NGS2_OK && unlocked == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void RaiseInRender() {
    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    Require(sceNgs2RackLock(rack) == SCE_NGS2_OK);
    std::vector<std::int16_t> samples(Grain * 2);
    const Ngs2RenderBufferInfo info{samples.data(), samples.size() * sizeof(std::int16_t), SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2};
    int rendered = -1;
    RaiseWhileBlocked::Run([&] { rendered = sceNgs2SystemRender(system, &info, 1); }, [&] { Require(sceNgs2RackUnlock(rack) == SCE_NGS2_OK); });
    Require(rendered == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

static void RaiseInJoin() {
    Ngs2JobSchedulerOption scheduler{};
    Require(sceNgs2JobSchedulerResetOption(&scheduler) == SCE_NGS2_OK);
    Ngs2ContextBufferInfo query{};
    Require(scheduler.query_handler(&scheduler, 0, &query) == SCE_NGS2_OK);
    auto buffer = Buffer(query);
    std::uintptr_t pool = 0;
    Require(scheduler.init_handler(&scheduler, 0, &buffer, &pool) == SCE_NGS2_OK);
    finish = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Require(finish != nullptr);
    Require(scheduler.submit_handler(pool, WaitingJob, nullptr, 1) == SCE_NGS2_OK);
    Require(scheduler.flush_handler(pool) == SCE_NGS2_OK);
    int joined = -1;
    RaiseWhileBlocked::Run([&] { joined = scheduler.join_handler(pool); }, [] { Require(SetEvent(finish) != 0); });
    Require(joined == SCE_NGS2_OK);
    Require(scheduler.destroy_handler(pool) == SCE_NGS2_OK);
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const std::string_view mode = argv[1];
    if (mode == "lock") RaiseInSystemLock();
    else if (mode == "render") RaiseInRender();
    else if (mode == "join") RaiseInJoin();
    else Require(false);
    return 0;
}
