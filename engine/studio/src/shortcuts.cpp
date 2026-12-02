#include "shortcuts.h"

#include <array>


namespace strata::studio {
namespace {

constexpr std::array<ShortcutBinding, 15> bindings = {{
    {ShortcutAction::play_pause, ShortcutKey::space, false, false, false, ShortcutGroup::simulation, "Space",
     "Play or pause", "toolbar Play and Pause, Simulation menu"},
    {ShortcutAction::pause, ShortcutKey::p, false, false, false, ShortcutGroup::simulation, "P",
     "Pause", "toolbar Pause"},
    {ShortcutAction::step, ShortcutKey::period, false, false, true, ShortcutGroup::simulation, ".",
     "Single step (pauses first)", "toolbar Step, Simulation menu"},
    {ShortcutAction::restart, ShortcutKey::r, true, false, false, ShortcutGroup::simulation, "Ctrl+R",
     "Restart the scene", "toolbar Restart, Simulation menu"},
    {ShortcutAction::cycle_threads, ShortcutKey::t, true, false, false, ShortcutGroup::simulation, "Ctrl+T",
     "Next thread count", "toolbar Threads, Simulation menu"},
    {ShortcutAction::slower, ShortcutKey::minus, false, false, true, ShortcutGroup::simulation, "-",
     "Slower time scale", "toolbar Speed"},
    {ShortcutAction::faster, ShortcutKey::equal, false, false, true, ShortcutGroup::simulation, "=",
     "Faster time scale", "toolbar Speed"},
    {ShortcutAction::focus_seed, ShortcutKey::e, true, false, false, ShortcutGroup::scene, "Ctrl+E",
     "Edit the seed", "toolbar Seed"},
    {ShortcutAction::previous_scene, ShortcutKey::left_bracket, false, false, false, ShortcutGroup::scene, "[",
     "Previous scene", "toolbar Scene, Simulation menu"},
    {ShortcutAction::next_scene, ShortcutKey::right_bracket, false, false, false, ShortcutGroup::scene, "]",
     "Next scene", "toolbar Scene, Simulation menu"},
    {ShortcutAction::play_mode, ShortcutKey::f, false, false, false, ShortcutGroup::view, "F",
     "Play mode on or off", "toolbar Play mode, Simulation menu"},
    {ShortcutAction::leave_play_mode, ShortcutKey::escape, false, false, false, ShortcutGroup::view, "Esc",
     "Leave play mode", "play mode"},
    {ShortcutAction::restore_default_layout, ShortcutKey::d, true, true, false, ShortcutGroup::view, "Ctrl+Shift+D",
     "Restore the default layout", "Window menu"},
    {ShortcutAction::show_shortcuts, ShortcutKey::slash, true, false, false, ShortcutGroup::application, "Ctrl+/",
     "Keyboard shortcuts window", "Help menu"},
    {ShortcutAction::quit, ShortcutKey::q, true, false, false, ShortcutGroup::application, "Ctrl+Q", "Quit",
     "File menu"},
}};

constexpr std::array<ShortcutAction, 2> scene_actions = {ShortcutAction::previous_scene, ShortcutAction::next_scene};
constexpr std::array<ShortcutAction, 1> play_actions = {ShortcutAction::play_pause};
constexpr std::array<ShortcutAction, 1> pause_actions = {ShortcutAction::pause};
constexpr std::array<ShortcutAction, 1> step_actions = {ShortcutAction::step};
constexpr std::array<ShortcutAction, 1> restart_actions = {ShortcutAction::restart};
constexpr std::array<ShortcutAction, 1> seed_actions = {ShortcutAction::focus_seed};
constexpr std::array<ShortcutAction, 1> thread_actions = {ShortcutAction::cycle_threads};
constexpr std::array<ShortcutAction, 2> speed_actions = {ShortcutAction::slower, ShortcutAction::faster};
constexpr std::array<ShortcutAction, 1> play_mode_actions = {ShortcutAction::play_mode};

constexpr std::array<ToolbarControl, 9> controls = {{
    {"Scene", scene_actions},
    {"Play", play_actions},
    {"Pause", pause_actions},
    {"Step", step_actions},
    {"Restart", restart_actions},
    {"Seed", seed_actions},
    {"Threads", thread_actions},
    {"Speed", speed_actions},
    {"Play mode", play_mode_actions},
}};

}

std::span<const ShortcutBinding> shortcut_bindings() noexcept {
    return bindings;
}

std::span<const ToolbarControl> toolbar_controls() noexcept {
    return controls;
}

const ShortcutBinding* find_binding(ShortcutAction action) noexcept {
    for (const ShortcutBinding& binding : bindings) {
        if (binding.action == action) {
            return &binding;
        }
    }
    return nullptr;
}

std::optional<ShortcutAction> find_action(ShortcutKey key, bool command, bool shift) noexcept {
    for (const ShortcutBinding& binding : bindings) {
        if (binding.key == key && binding.command == command && binding.shift == shift) {
            return binding.action;
        }
    }
    return std::nullopt;
}

std::string_view group_title(ShortcutGroup group) noexcept {
    switch (group) {
    case ShortcutGroup::simulation:
        return "Simulation";
    case ShortcutGroup::scene:
        return "Scene";
    case ShortcutGroup::view:
        return "View";
    case ShortcutGroup::application:
        return "Application";
    }
    return "";
}

bool apply_model_action(EditorModel& model, ShortcutAction action) {
    const std::size_t scene_count = model.catalog->size();
    switch (action) {
    case ShortcutAction::play_pause:
        model.playing = !model.playing;
        return true;
    case ShortcutAction::pause:
        model.playing = false;
        return true;
    case ShortcutAction::step:
        model.playing = false;
        step_tick(model);
        return true;
    case ShortcutAction::restart:
        if (model.network.active()) {
            restart_network_session(model);
        } else {
            restart_scene(model);
        }
        return true;
    case ShortcutAction::cycle_threads:
        cycle_threads(model);
        return true;
    case ShortcutAction::previous_scene:
        select_scene(model, (model.scene_index + scene_count - 1) % scene_count);
        return true;
    case ShortcutAction::next_scene:
        select_scene(model, (model.scene_index + 1) % scene_count);
        return true;
    case ShortcutAction::slower:
        if (model.time_scale_index > 0) {
            --model.time_scale_index;
        }
        return true;
    case ShortcutAction::faster:
        if (model.time_scale_index + 1 < time_scale_options.size()) {
            ++model.time_scale_index;
        }
        return true;
    case ShortcutAction::quit:
        model.quit_requested = true;
        return true;
    case ShortcutAction::focus_seed:
    case ShortcutAction::play_mode:
    case ShortcutAction::leave_play_mode:
    case ShortcutAction::restore_default_layout:
    case ShortcutAction::show_shortcuts:
        return false;
    }
    return false;
}

}
