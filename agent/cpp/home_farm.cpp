#include "actions.h"
#include <memory>
#include <stdexcept>
#include <utility>

namespace roco
{
namespace
{
constexpr int forward = 'W', left = 'A', back = 'S', right = 'D', interact = 'F';
constexpr auto gameplay = "HomeFarmGameplay";
constexpr auto egg_prompt = "HomeFarmEggPrompt";
constexpr auto collection_reward = "HomeFarmCollectionReward";
constexpr auto inspiration_prompt = "HomeFarmInspirationPrompt";
constexpr auto door_prompt = "HomeFarmDoorPrompt";
constexpr auto door_heading = "HomeFarmDoorHeading";
constexpr auto seed_hud = "HomeFarmSeedHud";
constexpr auto shop_heading = "HomeFarmShopHeading";
constexpr auto harvest_marker = "HomeFarmHarvestMarker";

enum class Plot
{
    outside,
    empty,
    growing
};

class Farm
{
public:
    explicit Farm(MaaContext *context)
        : context_(context), tasker_(MaaContextGetTasker(context)), controller_(MaaTaskerGetController(tasker_))
    {
        if (!controller_ || !image_)
            throw std::runtime_error("Cannot initialize home farm controls");
    }

    void collect_room()
    {
        // Teleport fixes the initial north-facing heading. Sweep across the
        // nest area in both directions so the camera can stay at that heading.
        const std::pair<int, int> route[] = {
            {forward, 720}, {left, 320}, {forward, 390}, {left, 1760}, {forward, 450},
            {right, 1850}, {forward, 430}, {left, 1870}, {back, 780}};
        capture();
        for (auto [key, duration] : route)
        {
            while (duration > 0)
            {
                collect_nearby();
                wait_for_indoor_hud("Indoor gameplay HUD did not return during collection");
                const int step = std::min(210, duration);
                walk(key, step);
                duration -= step;
                capture();
            }
        }
        collect_nearby();

        // Resident pets can wander off the nest route. Approach remaining
        // ready inspiration markers in short steps, with a fixed search budget.
        for (int step = 0; step < 10; ++step)
        {
            auto marker = find("HomeFarmInspirationMarker");
            if (!marker)
                break;
            const int offset = center(*marker).x - width() * 43 / 100;
            if (std::abs(offset) > 120)
                walk(offset < 0 ? left : right, 180);
            else
                walk(forward, 170);
            capture();
            collect_nearby();
        }
        log("HomeFarm", "Indoor patrol collected eggs=" + std::to_string(eggs_) +
                            ", inspiration=" + std::to_string(inspiration_));
    }

    void find_door()
    {
        // Prefer the glowing doorway. The compass points to it even when the
        // camera faces away from the wall or a pet covers the doorway.
        int missing = 0, previous_width = 0, stalled = 0;
        for (int step = 0; step < 52; ++step)
        {
            capture();
            collect_nearby();
            if (find(door_prompt))
                return;
            wait_for_indoor_hud("Indoor gameplay HUD did not return on the way to the garden");
            if (find(door_prompt))
                return;
            if (auto portal = find("HomeFarmDoorGlow");
                portal && portal->y < height() * 43 / 100 && portal->height >= 48 &&
                portal->height * 9 >= portal->width * 4)
            {
                missing = 0;
                const int error = center(*portal).x - width() / 2;
                if (std::abs(error) > 65)
                {
                    look(clamp(error * 2, 390), 0);
                    previous_width = 0;
                }
                else
                {
                    stalled = previous_width > 0 && portal->width <= previous_width + 6 ? stalled + 1 : 0;
                    if (portal->height * 4 < portal->width * 3 || stalled >= 2)
                    {
                        // The furnishings can hide the bottom of the doorway
                        // and block a straight approach. Move beside them.
                        walk(left, 370);
                        previous_width = 0;
                    }
                    else
                    {
                        walk(forward, 290);
                        previous_width = portal->width;
                    }
                }
                continue;
            }
            previous_width = 0;
            auto marker = find(door_heading);
            if (!marker)
            {
                if (++missing > 14)
                    break;
                look(-380, 0);
                continue;
            }
            missing = 0;
            const int error = center(*marker).x - width() * 514 / 1000;
            if (std::abs(error) > 23)
                look(clamp(error * 9, 410), 0);
            else
                walk(forward, 340);
        }
        throw std::runtime_error("Could not reach the garden portal");
    }

    void approach_field()
    {
        capture();
        if (!confirm_harvest_marker())
            throw std::runtime_error("Mature crop marker is no longer visible at the garden entrance");

        int travel = 0;
        int missing = 0;
        bool harvested = false;
        for (int step = 0; step < 26; ++step)
        {
            capture();
            if (!find(seed_hud))
                throw std::runtime_error("Lost garden seed HUD while approaching the field");
            if (travel >= 3250 && !harvested)
            {
                if (!confirm_harvest_marker())
                    throw std::runtime_error("Mature crop marker disappeared before harvest");
                harvest();
                harvested = true;
                continue;
            }
            if (harvested && settled_plot() != Plot::outside)
                return;
            if (find(shop_heading))
                missing = 0;
            else if (++missing > 4 && travel < 2900)
                throw std::runtime_error("Lost the garden shop marker while approaching the field");
            const int step_ms = travel < 2900 ? 520 : 175;
            walk(forward, step_ms);
            travel += step_ms;
        }
        throw std::runtime_error("Could not find a plantable or growing plot in the garden");
    }

    void plant_field()
    {
        capture();
        sweep(left);
        for (int pass = 0; pass < 8; ++pass)
        {
            const int key = pass % 2 == 0 ? right : left;
            sweep(key);
            // Re-entered the bed at its edge. Move inward before advancing
            // so small heading errors do not carry us off the next row.
            walk(opposite(key), 115);
            walk(forward, 330);
            capture();
            if (settled_plot() == Plot::outside)
            {
                if (pass < 2)
                    throw std::runtime_error("Left the field before covering three rows");
                log("HomeFarm", "Garden sweep planted " + std::to_string(planted_) + " plots");
                return;
            }
        }
        throw std::runtime_error("Could not find the far edge of the garden field");
    }

private:
    MaaContext *context_;
    MaaTasker *tasker_;
    MaaController *controller_;
    std::unique_ptr<MaaImageBuffer, decltype(&MaaImageBufferDestroy)> image_{
        MaaImageBufferCreate(), MaaImageBufferDestroy};
    int eggs_ = 0, inspiration_ = 0, planted_ = 0;

    int width() const { return MaaImageBufferWidth(image_.get()); }
    int height() const { return MaaImageBufferHeight(image_.get()); }

    void check_running() const
    {
        if (MaaTaskerStopping(tasker_))
            throw std::runtime_error("Home farm stopped");
    }

    void wait(MaaCtrlId id) const
    {
        if (MaaControllerWait(controller_, id) != MaaStatus_Succeeded)
            throw std::runtime_error("Home farm controller request failed");
    }

    void delay(int ms) const
    {
        for (; ms > 0; ms -= 40)
        {
            check_running();
            sleep(std::min(40, ms));
        }
    }

    void capture()
    {
        check_running();
        wait(MaaControllerPostScreencap(controller_));
        if (!MaaControllerCachedImage(controller_, image_.get()) || width() <= 0 || height() <= 0)
            throw std::runtime_error("Could not capture a home farm frame");
    }

    void wait_for_indoor_hud(const char *timeout_error)
    {
        if (find(gameplay))
            return;

        log("HomeFarm", "Indoor gameplay HUD missing; waiting up to 5 seconds");
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (Clock::now() < deadline)
        {
            delay(250);
            capture();
            if (find(gameplay))
            {
                log("HomeFarm", "Indoor gameplay HUD recovered");
                return;
            }
        }
        throw std::runtime_error(timeout_error);
    }

    std::optional<Box> find(const char *node, std::optional<int> nearest_x = {})
    {
        check_running();
        const auto id = MaaContextRunRecognition(context_, node, "{}", image_.get());
        MaaBool hit = false;
        Box box{};
        std::unique_ptr<MaaStringBuffer, decltype(&MaaStringBufferDestroy)> detail(
            nearest_x ? MaaStringBufferCreate() : nullptr, MaaStringBufferDestroy);
        if (id == MaaInvalidId ||
            !MaaTaskerGetRecognitionDetail(tasker_, id, nullptr, nullptr, &hit, &box, detail.get(), nullptr, nullptr))
            throw std::runtime_error(std::string("Home farm recognition failed: ") + node);
        if (hit && detail)
        {
            const auto result = params(MaaStringBufferGet(detail.get()));
            if (auto matches = result.find<json::array>("filtered"))
                for (const auto &match : *matches)
                    if (auto coords = match.find<std::vector<int>>("box"); coords && coords->size() == 4)
                    {
                        const Box candidate{(*coords)[0], (*coords)[1], (*coords)[2], (*coords)[3]};
                        if (std::abs(center(candidate).x - *nearest_x) < std::abs(center(box).x - *nearest_x))
                            box = candidate;
                    }
        }
        return hit ? std::optional{box} : std::nullopt;
    }

    void tap(int key)
    {
        check_running();
        wait(MaaControllerPostClickKey(controller_, key));
    }

    void walk(int key, int ms)
    {
        check_running();
        try
        {
            wait(MaaControllerPostKeyDown(controller_, key));
            delay(ms);
            wait(MaaControllerPostKeyUp(controller_, key));
        }
        catch (...)
        {
            MaaControllerWait(controller_, MaaControllerPostKeyUp(controller_, key));
            throw;
        }
        delay(115);
    }

    void look(int dx, int dy)
    {
        check_running();
        if (!relative_move(controller_, dx, dy))
            throw std::runtime_error("Home farm view adjustment failed");
        delay(100);
    }

    void dismiss_reward()
    {
        for (int frame = 0; frame < 9; ++frame)
        {
            if (!find(collection_reward))
                return;
            wait(MaaControllerPostClick(controller_, width() / 2, height() * 77 / 100));
            delay(350);
            capture();
        }
        if (find(collection_reward))
            throw std::runtime_error("Collection reward panel did not close");
    }

    bool cancel_recall()
    {
        const auto cancel = find("HomeFarmRecallDialog");
        if (!cancel)
            return false;
        const auto point = center(*cancel);
        wait(MaaControllerPostClick(controller_, point.x, point.y));
        delay(330);
        capture();
        if (find("HomeFarmRecallDialog"))
            throw std::runtime_error("Pet recall dialog did not close");
        return true;
    }

    void collect_nearby()
    {
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            if (cancel_recall())
                return;
            if (find(collection_reward))
                dismiss_reward();
            const bool egg = find(egg_prompt).has_value();
            const char *prompt = egg ? egg_prompt : inspiration_prompt;
            if (!egg && !find(prompt))
                return;
            delay(90);
            capture();
            if (!find(prompt))
                return;
            tap(interact);
            delay(450);
            bool confirmed = false;
            for (int frame = 0; frame < 12; ++frame)
            {
                capture();
                if (cancel_recall())
                    return;
                if (find(collection_reward))
                {
                    dismiss_reward();
                    confirmed = true;
                    break;
                }
                if (!find(prompt))
                {
                    confirmed = true;
                    break;
                }
                delay(95);
            }
            if (!confirmed)
                throw std::runtime_error("An indoor collection prompt did not respond");
            ++(egg ? eggs_ : inspiration_);
        }
    }

    Plot plot()
    {
        if (find("HomeFarmPlantPrompt"))
            return Plot::empty;
        if (find("HomeFarmGrowingTile"))
            return Plot::growing;
        return Plot::outside;
    }

    Plot settled_plot()
    {
        const auto current = plot();
        if (current != Plot::outside)
            return current;
        // The ground highlight appears before the interaction label finishes
        // animating after stepping on a new plot.
        delay(190);
        capture();
        return plot();
    }

    bool confirm_harvest_marker()
    {
        if (find(harvest_marker))
            return true;
        delay(190);
        capture();
        return find(harvest_marker).has_value();
    }

    void harvest()
    {
        tap('1');
        delay(160);
        int yaw = 0, pitch = 0;
        const auto aim_error = [&](const Box &target) {
            const auto p = center(target);
            // The hand floats above the crop. Aim below its center.
            return Point{p.x - width() / 2, p.y + target.height - height() / 2};
        };
        const auto adjust_aim = [&](Point error) {
            const int dx = clamp(error.x * 2, 170), dy = clamp(error.y * 2, 180);
            look(dx, dy);
            yaw += dx;
            pitch += dy;
        };
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            capture();
            auto target = find(harvest_marker, width() / 2);
            if (!target)
                break;
            const auto error = aim_error(*target);
            if (std::abs(error.x) <= 45 && std::abs(error.y) <= 42)
            {
                check_running();
                try
                {
                    wait(MaaControllerPostTouchDown(controller_, 0, width() / 2, height() / 2, 0));
                    delay(200);
                    capture();
                    if (auto aimed_target = find(harvest_marker, width() / 2))
                    {
                        const auto correction = aim_error(*aimed_target);
                        if (std::abs(correction.x) > 45 || std::abs(correction.y) > 42)
                            adjust_aim(correction);
                    }
                    wait(MaaControllerPostTouchUp(controller_, 0));
                }
                catch (...)
                {
                    MaaControllerWait(controller_, MaaControllerPostTouchUp(controller_, 0));
                    throw;
                }
                delay(500);
                if (yaw != 0 || pitch != 0)
                    look(-yaw, -pitch);
                int clear_frames = 0;
                for (int frame = 0; frame < 12; ++frame)
                {
                    capture();
                    clear_frames = find(harvest_marker) ? 0 : clear_frames + 1;
                    if (clear_frames == 2)
                    {
                        log("HomeFarm", "Mature crop markers cleared after the slot 1 throw");
                        return;
                    }
                    delay(220);
                }
                throw std::runtime_error("Mature crops remained after the slot 1 throw");
            }
            adjust_aim(error);
        }
        if (yaw != 0 || pitch != 0)
            look(-yaw, -pitch);
        throw std::runtime_error("Could not aim at the mature crops");
    }

    static int opposite(int key) { return key == left ? right : left; }

    void sow(Plot current)
    {
        if (current != Plot::empty)
            return;
        tap(interact);
        for (int frame = 0; frame < 14; ++frame)
        {
            delay(100);
            capture();
            if (plot() == Plot::growing)
            {
                ++planted_;
                return;
            }
        }
        throw std::runtime_error("Planting did not change the current plot to growing");
    }

    void sweep(int key)
    {
        int misses = 0;
        for (int step = 0; step < 28; ++step)
        {
            if (!find(seed_hud))
                throw std::runtime_error("Lost garden seed HUD during planting");
            const auto current = settled_plot();
            if (current == Plot::outside)
            {
                if (++misses == 2)
                    break;
            }
            else
            {
                misses = 0;
                sow(current);
            }
            walk(key, 125);
            capture();
        }
        if (misses != 2)
            throw std::runtime_error("Did not reach the side of the field during a row sweep");
        for (int step = 0; step < 5; ++step)
        {
            walk(opposite(key), 125);
            capture();
            const auto current = settled_plot();
            if (current != Plot::outside)
            {
                sow(current);
                return;
            }
        }
        throw std::runtime_error("Could not return to the garden field after reaching the side");
    }
};
} // namespace

bool home_farm(MaaContext *context, const json::value &p)
{
    Farm farm(context);
    const auto stage = p.get("stage", std::string{});
    if (stage == "collect")
        farm.collect_room();
    else if (stage == "find_door")
        farm.find_door();
    else if (stage == "approach")
        farm.approach_field();
    else if (stage == "plant")
        farm.plant_field();
    else
        return false;
    return true;
}
} // namespace roco
