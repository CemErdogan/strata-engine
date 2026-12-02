#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include "editor_model.h"

namespace strata::studio {

enum class ShortcutKey {
    space,
    period,
    p,
    r,
    e,
    t,
    q,
    f,
    d,
    slash,
    left_bracket,
    right_bracket,
    minus,
    equal,
    escape
};

enum class ShortcutAction {
    play_pause,
    pause,
    step,
    restart,
    focus_seed,
    cycle_threads,
    previous_scene,
    next_scene,
    slower,
    faster,
    play_mode,
    leave_play_mode,
    restore_default_layout,
    show_shortcuts,
    quit
};

enum class ShortcutGroup { simulation, scene, view, application };

struct ShortcutBinding {
    ShortcutAction action;
    ShortcutKey key;
    bool command;
    bool shift;
    bool repeats;
    ShortcutGroup group;
    std::string_view key_label;
    std::string_view name;
    std::string_view where;
};

struct ToolbarControl {
    std::string_view label;
    std::span<const ShortcutAction> actions;
};

std::span<const ShortcutBinding> shortcut_bindings() noexcept;
std::span<const ToolbarControl> toolbar_controls() noexcept;
const ShortcutBinding* find_binding(ShortcutAction action) noexcept;
std::optional<ShortcutAction> find_action(ShortcutKey key, bool command, bool shift) noexcept;
std::string_view group_title(ShortcutGroup group) noexcept;
bool apply_model_action(EditorModel& model, ShortcutAction action);

}
