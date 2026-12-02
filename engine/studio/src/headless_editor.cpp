#include "headless_editor.h"

#include <SFML/Graphics/RenderTexture.hpp>
#include <SFML/System/Time.hpp>
#include <SFML/Window/Window.hpp>
#include <imgui-SFML.h>
#include <imgui.h>

#include <array>
#include <cstddef>

#include "asset_paths.h"
#include "editor.h"
#include "imgui_setup.h"
#include "strata/render/frame_target.h"

namespace strata::studio {
namespace {

constexpr float frame_seconds = 1.0F / 60.0F;

ImGuiKey imgui_key_of(HookKey key) {
    constexpr std::array<ImGuiKey, hook_key_count> keys = {
        ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Space,
        ImGuiKey_W,         ImGuiKey_A,          ImGuiKey_S,       ImGuiKey_D,         ImGuiKey_Q,
        ImGuiKey_E,         ImGuiKey_F,          ImGuiKey_R,       ImGuiKey_X,         ImGuiKey_Z,
        ImGuiKey_C,         ImGuiKey_H,          ImGuiKey_I,       ImGuiKey_J,         ImGuiKey_K,
        ImGuiKey_L,         ImGuiKey_U,          ImGuiKey_O,       ImGuiKey_G,         ImGuiKey_T,
        ImGuiKey_N,         ImGuiKey_B,          ImGuiKey_V,       ImGuiKey_1,         ImGuiKey_2,
        ImGuiKey_3,         ImGuiKey_4};
    const auto index = static_cast<std::size_t>(key);
    return index < keys.size() ? keys[index] : ImGuiKey_None;
}

}

struct HeadlessEditor::State {
    State(unsigned target_width, unsigned target_height) : screen(target_width, target_height) {}

    render::FrameTarget screen;
    sf::Window detached_window;
    sf::RenderTexture* texture = nullptr;
    std::unique_ptr<Editor> editor;
    std::string error;
    bool platform_ready = false;
    bool ready = false;
};

HeadlessEditor::HeadlessEditor(EditorModel& model, unsigned width, unsigned height)
    : state_(std::make_unique<State>(width, height)) {
    auto native = state_->screen.native_texture();
    if (!native) {
        state_->error = native.error();
        return;
    }
    state_->texture = *native;
    if (!ImGui::SFML::Init(state_->detached_window, *state_->texture, false)) {
        state_->error = "cannot initialise the ImGui platform backend";
        return;
    }
    state_->platform_ready = true;
    if (!configure_imgui(nullptr)) {
        state_->error = "cannot load the bundled editor font from " + font_path();
        return;
    }
    state_->editor = std::make_unique<Editor>(model, true);
    state_->ready = true;
}

HeadlessEditor::~HeadlessEditor() {
    state_->editor.reset();
    if (state_->platform_ready) {
        destroy_plot_context();
        ImGui::SFML::Shutdown();
    }
}

bool HeadlessEditor::ready() const noexcept {
    return state_->ready;
}

const std::string& HeadlessEditor::error() const noexcept {
    return state_->error;
}

unsigned HeadlessEditor::width() const noexcept {
    return state_->screen.width();
}

unsigned HeadlessEditor::height() const noexcept {
    return state_->screen.height();
}

void HeadlessEditor::set_play_mode(bool enabled) {
    state_->editor->set_play_mode(enabled);
}

void HeadlessEditor::move_pointer(float x, float y) {
    ImGui::GetIO().AddMousePosEvent(x, y);
}

void HeadlessEditor::set_primary_button(bool down) {
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
}

void HeadlessEditor::set_key(HookKey key, bool down) {
    ImGui::GetIO().AddKeyEvent(imgui_key_of(key), down);
}

void HeadlessEditor::frame() {
    state_->editor->render_viewport_texture();
    ImGui::SFML::Update(sf::Vector2i(-1, -1),
                        sf::Vector2f(static_cast<float>(width()), static_cast<float>(height())),
                        sf::seconds(frame_seconds));
    state_->editor->draw();
    state_->texture->clear(sf::Color(15, 17, 22, 255));
    ImGui::SFML::Render(*state_->texture);
}

void HeadlessEditor::frames(int count) {
    for (int index = 0; index < count; ++index) {
        frame();
    }
}

render::Camera HeadlessEditor::camera() const {
    return state_->editor->viewport_camera();
}

const HudOutput& HeadlessEditor::hud_output() const {
    return state_->editor->hud_output();
}

}
