#include "actions.h"
#include <MaaAgentServer/MaaAgentServerAPI.h>
#include <iostream>
#include <limits>
#include <memory>

namespace
{
// Five fresh frames, with 200 ms between capture starts. Fail closed on capture
// or recognition errors; the pipeline routes both a hit and errors to StopTask.
bool shiny_guard(MaaContext *ctx, const char *marker)
{
    auto tasker = MaaContextGetTasker(ctx);
    auto controller = MaaTaskerGetController(tasker);
    std::unique_ptr<MaaImageBuffer, decltype(&MaaImageBufferDestroy)> image(MaaImageBufferCreate(), MaaImageBufferDestroy);
    for (int i = 0; i < 5; ++i)
    {
        const auto start = roco::Clock::now();
        if (MaaTaskerStopping(tasker) ||
            MaaControllerWait(controller, MaaControllerPostScreencap(controller)) != MaaStatus_Succeeded ||
            !MaaControllerCachedImage(controller, image.get()))
            return false;
        auto id = MaaContextRunRecognition(ctx, marker, "{}", image.get());
        MaaBool hit = false;
        if (id == MaaInvalidId || !MaaTaskerGetRecognitionDetail(tasker, id, nullptr, nullptr, &hit,
                                                               nullptr, nullptr, nullptr, nullptr) || hit)
            return false;
        if (i < 4)
            std::this_thread::sleep_until(start + std::chrono::milliseconds(200));
    }
    return true;
}

bool flower_walk_forward(MaaContext *ctx)
{
    constexpr int forward_key = 87;
    constexpr auto search_time = std::chrono::minutes(1);
    constexpr auto scan_interval = std::chrono::milliseconds(200);
    constexpr const char *challenge = "FlowerSeedBattleStep1ChallengePrompt";
    auto tasker = MaaContextGetTasker(ctx);
    auto controller = MaaTaskerGetController(tasker);
    std::unique_ptr<MaaImageBuffer, decltype(&MaaImageBufferDestroy)> image(MaaImageBufferCreate(), MaaImageBufferDestroy);
    if (!image || MaaTaskerStopping(tasker))
        return false;

    const auto wait = [controller](MaaCtrlId id) { return MaaControllerWait(controller, id) == MaaStatus_Succeeded; };
    MaaBool hit = false;
    bool ok = false;
    try
    {
        ok = wait(MaaControllerPostKeyDown(controller, forward_key));
        const auto deadline = roco::Clock::now() + search_time;
        for (auto start = roco::Clock::now(); ok && !hit && start < deadline && !MaaTaskerStopping(tasker);
             start = roco::Clock::now())
        {
            if (wait(MaaControllerPostScreencap(controller)) && MaaControllerCachedImage(controller, image.get()))
            {
                const auto result = MaaContextRunRecognition(ctx, challenge, "{}", image.get());
                ok = result != MaaInvalidId && MaaTaskerGetRecognitionDetail(tasker, result, nullptr, nullptr, &hit,
                                                                            nullptr, nullptr, nullptr, nullptr);
            }
            if (ok && !hit)
                std::this_thread::sleep_until(std::min(deadline, start + scan_interval));
        }
    }
    catch (...)
    {
        wait(MaaControllerPostKeyUp(controller, forward_key));
        throw;
    }
    const bool released = wait(MaaControllerPostKeyUp(controller, forward_key));
    return ok && released && !MaaTaskerStopping(tasker) &&
           MaaContextSetAnchor(ctx, "FlowerSeedBattleWalkResult", hit ? challenge : "FlowerSeedBattleOpenHandbook");
}

MaaBool MAA_CALL action(MaaContext *ctx, MaaTaskId task_id, const char *, const char *name, const char *raw, MaaRecoId,
                        const MaaRect *, void *)
{
    try
    {
        auto p = roco::params(raw);
        std::string op(name);
        if (op == "battle_shiny_guard")
            return shiny_guard(ctx, "BattleHostingShinyMarker");
        if (op == "flower_shiny_guard")
            return shiny_guard(ctx, "FlowerSeedBattleShinyMarker");
        if (op == "flower_walk_forward")
            return flower_walk_forward(ctx);
#ifdef _WIN32
        if (op == "launch_game_find_wegame")
            return roco::prepare_wegame(ctx, p);
#endif
        if (op == "launch_game_wait_and_run")
            return roco::launch(ctx, p);
        if (op == "home_farm")
            return roco::home_farm(ctx, p);
        if (op == "target_pet_explore" || op == "yueya_xuexiong_explore")
            return roco::explore(ctx, task_id, p, op == "yueya_xuexiong_explore");
        if (op == "yueya_xuexiong_aim_and_throw")
            return roco::snow_throw(ctx, p);
        if (op == "battle_focused_key")
        {
            auto controller = MaaTaskerGetController(MaaContextGetTasker(ctx));
            return roco::battle_key(controller, roco::integer(p, "key", 0, 0, 255));
        }
    }
    catch (const std::exception &e)
    {
        roco::log("Agent", e.what());
    }
    return false;
}
MaaBool MAA_CALL recognition(MaaContext *, MaaTaskId, const char *, const char *, const char *raw,
                             const MaaImageBuffer *image, const MaaRect *, void *, MaaRect *box,
                             MaaStringBuffer *detail)
{
    try
    {
        return roco::blue(roco::params(raw), image, box, detail);
    }
    catch (const std::exception &e)
    {
        roco::log("Agent", e.what());
        return false;
    }
}
MaaBool MAA_CALL flower_battle_limit(MaaContext *ctx, MaaTaskId, const char *, const char *, const char *raw,
                                    const MaaImageBuffer *, const MaaRect *, void *, MaaRect *box, MaaStringBuffer *)
{
    const auto limit = roco::integer(roco::params(raw), "limit", 0, 0, std::numeric_limits<int>::max());
    if (limit == 0)
        return false;

    MaaSize completed = 0;
    if (!MaaContextGetHitCount(ctx, "FlowerSeedBattleCompleted", &completed) ||
        completed >= static_cast<MaaSize>(limit))
    {
        *box = MaaRect{0, 0, 1, 1};
        return true;
    }
    return false;
}
void MAA_CALL task_event(void *, const char *message, const char *raw, void *)
{
    try
    {
        std::string name(message);
        if (name == "Tasker.Task.Succeeded" || name == "Tasker.Task.Failed")
        {
            auto p = roco::params(raw);
            auto id = p.find<int64_t>("task_id");
            if (id)
                roco::clear_explore_state(*id);
        }
    }
    catch (...)
    {
    }
}
} // namespace
int main(int argc, char **argv)
{
    if (argc == 2 && std::string(argv[1]) == "--check")
    {
        std::cout << "MaaRoco native Agent: launch, battle, snow bear and target exploration; MaaFW " << MaaVersion()
                  << '\n';
        return 0;
    }
    if (argc != 2)
    {
        std::cerr << "Usage: MaaRocoAgent <socket_id>\n";
        return 2;
    }
    std::string logs = "./debug";
    MaaGlobalSetOption(MaaGlobalOption_LogDir, logs.data(), logs.size());
    for (auto name : {"launch_game_wait_and_run", "battle_focused_key", "target_pet_explore", "yueya_xuexiong_explore",
                      "yueya_xuexiong_aim_and_throw", "battle_shiny_guard", "flower_shiny_guard", "flower_walk_forward",
                      "home_farm"})
        if (!MaaAgentServerRegisterCustomAction(name, action, nullptr))
            return 3;
#ifdef _WIN32
    if (!MaaAgentServerRegisterCustomAction("launch_game_find_wegame", action, nullptr))
        return 3;
#endif
    if (!MaaAgentServerRegisterCustomRecognition("yueya_xuexiong_blue", recognition, nullptr))
        return 3;
    if (!MaaAgentServerRegisterCustomRecognition("flower_battle_limit", flower_battle_limit, nullptr))
        return 3;
    MaaAgentServerAddTaskerSink(task_event, nullptr);
    if (!MaaAgentServerStartUp(argv[1]))
        return 4;
    MaaAgentServerJoin();
    MaaAgentServerShutDown();
    return 0;
}
