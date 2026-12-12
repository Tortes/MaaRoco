#include "common.h"
#include <iostream>
#include <map>

namespace
{
void clear_launcher_overlay(HWND game, const std::wstring &launcher_process)
{
    RECT game_rect{};
    if (launcher_process.empty() || !GetWindowRect(game, &game_rect))
        return;

    bool minimized = false;
    for (const auto &window : roco::windows())
    {
        if (window.hwnd == game || IsIconic(window.hwnd) ||
            _wcsicmp(roco::wide(window.process).c_str(), launcher_process.c_str()) != 0)
            continue;
        RECT launcher_rect{}, overlap{};
        if (GetWindowRect(window.hwnd, &launcher_rect) && IntersectRect(&overlap, &game_rect, &launcher_rect) &&
            ShowWindowAsync(window.hwnd, SW_MINIMIZE))
            minimized = true;
    }
    if (minimized)
    {
        roco::log("LaunchGameRunner", "minimized WeGame window overlapping the game");
        roco::focus(game, 400);
    }
}
} // namespace

int main(int argc, char **argv)
{
    using namespace roco;
    if (argc == 2 && std::string(argv[1]) == "--check")
    {
        std::cout << "MaaRoco native launch runner; MaaFW " << MaaVersion() << '\n';
        return 0;
    }
    try
    {
        std::map<std::string, std::string> args;
        for (int i = 1; i + 1 < argc; i += 2)
            args[argv[i]] = argv[i + 1];
        if (!args.contains("--hwnd"))
            return 2;
        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(std::stoull(args.at("--hwnd"))));
        auto entry = args.contains("--entry") ? args.at("--entry") : "LaunchGameEnterWorldStart";
        int mouse = args.contains("--mouse-method") ? std::stoi(args.at("--mouse-method")) : 512;
        int keyboard = args.contains("--keyboard-method") ? std::stoi(args.at("--keyboard-method")) : 512;
        const auto launcher_process = args.contains("--launcher-process")
                                          ? std::filesystem::path(wide(args.at("--launcher-process"))).filename().wstring()
                                          : std::wstring{};
        using SetDpi = BOOL(WINAPI *)(HANDLE);
        auto set_dpi =
            reinterpret_cast<SetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
        if (set_dpi)
            set_dpi(reinterpret_cast<HANDLE>(-4));
        if (!IsWindow(hwnd))
            return 2;
        auto resource = MaaResourceCreate();
        struct Cleanup
        {
            MaaResource *r;
            MaaController *c = nullptr;
            MaaTasker *t = nullptr;
            ~Cleanup()
            {
                if (t)
                {
                    if (MaaTaskerRunning(t))
                        MaaTaskerWait(t, MaaTaskerPostStop(t));
                    MaaTaskerDestroy(t);
                }
                if (c)
                    MaaControllerDestroy(c);
                MaaResourceDestroy(r);
            }
        } cleanup{resource};
        if (!resource)
            return 3;
        const char *files[] = {"pipeline/LaunchGame.json",
                               "image/wegame_start_button.png",
                               "image/wegame_source_qq.png",
                               "image/wegame_source_qq_compact.png",
                               "image/wegame_source_wechat.png",
                               "image/wegame_source_wechat_compact.png",
                               "image/wegame_source_menu_wechat.png",
                               "image/wegame_source_menu_wechat_compact.png",
                               "image/game_enter_world_button.png",
                               "image/game_weekly_notice_title.png",
                               "image/game_weekly_notice_close.png",
                               "image/game_activity_notice_button.png",
                               "image/game_activity_notice_close.png",
                               "image/game_monthly_card_title.png",
                               "image/game_world_chat.png",
                               "image/game_world_menu.png"};
        for (const auto *file : files)
        {
            auto path = std::filesystem::path("resource") / file;
            if (!std::filesystem::is_regular_file(path))
            {
                log("LaunchGameRunner", "missing resource: " + path.string());
                return 3;
            }
            auto id = std::string(file).starts_with("pipeline")
                          ? MaaResourcePostPipeline(resource, path.string().c_str())
                          : MaaResourcePostImage(resource, path.string().c_str());
            if (MaaResourceWait(resource, id) != MaaStatus_Succeeded)
                return 3;
        }
        clear_launcher_overlay(hwnd, launcher_process);
        if (!focus(hwnd))
            return 7;
        cleanup.c = MaaWin32ControllerCreate(hwnd, 1 << 5, mouse, keyboard);
        if (!cleanup.c || MaaControllerWait(cleanup.c, MaaControllerPostConnection(cleanup.c)) != MaaStatus_Succeeded)
            return 4;
        if (!focus(hwnd))
            return 7;
        cleanup.t = MaaTaskerCreate();
        if (!cleanup.t || !MaaTaskerBindResource(cleanup.t, resource) ||
            !MaaTaskerBindController(cleanup.t, cleanup.c) || !MaaTaskerInited(cleanup.t))
            return 5;
        std::string logs = "./debug";
        MaaGlobalSetOption(MaaGlobalOption_LogDir, logs.data(), logs.size());
        auto id = MaaTaskerPostTask(cleanup.t, entry.c_str(), "{}");
        if (id == MaaInvalidId)
            return 6;
        log("LaunchGameRunner", "starting entry=" + entry);
        auto input = GetStdHandle(STD_INPUT_HANDLE);
        auto next_overlay_check = Clock::now();
        while (true)
        {
            DWORD available = 0;
            bool closed = !PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr);
            if (closed || available || !IsWindow(hwnd))
            {
                log("LaunchGameRunner", "parent stopped or window closed");
                return 9;
            }
            auto status = MaaTaskerStatus(cleanup.t, id);
            if (status == MaaStatus_Succeeded)
                return 0;
            if (status == MaaStatus_Failed || status == MaaStatus_Invalid)
                return 6;
            if (!launcher_process.empty() && Clock::now() >= next_overlay_check)
            {
                clear_launcher_overlay(hwnd, launcher_process);
                next_overlay_check = Clock::now() + std::chrono::milliseconds(250);
            }
            sleep(100);
        }
    }
    catch (const std::exception &e)
    {
        log("LaunchGameRunner", e.what());
        return 8;
    }
}
