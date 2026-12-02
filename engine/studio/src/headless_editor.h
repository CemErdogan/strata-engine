#pragma once

#include <memory>
#include <string>

#include "editor_model.h"
#include "strata/render/camera.h"
#include "strata/studio/scene_hooks.h"

namespace strata::studio {

class HeadlessEditor {
public:
    HeadlessEditor(EditorModel& model, unsigned width, unsigned height);
    ~HeadlessEditor();
    HeadlessEditor(const HeadlessEditor&) = delete;
    HeadlessEditor& operator=(const HeadlessEditor&) = delete;

    bool ready() const noexcept;
    const std::string& error() const noexcept;
    unsigned width() const noexcept;
    unsigned height() const noexcept;
    void set_play_mode(bool enabled);
    void move_pointer(float x, float y);
    void set_primary_button(bool down);
    void set_key(HookKey key, bool down);
    void frame();
    void frames(int count);
    render::Camera camera() const;
    const HudOutput& hud_output() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
