#include "network_simulator_panel.h"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <string>
#include <string_view>

#include "panel_widgets.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr ImVec4 ok_color = ImVec4(0.36F, 0.78F, 0.52F, 1.0F);
constexpr float plot_height = 120.0F;
constexpr ImVec4 peer_colors[2] = {ImVec4(0.38F, 0.80F, 0.98F, 1.0F), ImVec4(1.0F, 0.60F, 0.32F, 1.0F)};

ImVec4 failure_color() {
    return theme::severity_color(core::LogSeverity::error);
}

std::string hash_text(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

unsigned long long wide(std::uint64_t value) {
    return static_cast<unsigned long long>(value);
}

bool any_down(std::initializer_list<ImGuiKey> keys) {
    return std::any_of(keys.begin(), keys.end(), [](ImGuiKey key) { return ImGui::IsKeyDown(key); });
}

void label_cell(const char* text) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::muted_text(), "%s", text);
    ImGui::SameLine(96.0F);
}

}

void NetworkSimulatorPanel::draw_session_controls(EditorModel& model) {
    NetworkModel& network = model.network;
    if (ImGui::Button(network.active() ? "Restart" : "Start", ImVec2(84.0F, 0.0F))) {
        start_network_session(model);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!network.active());
    if (ImGui::Button("Stop", ImVec2(70.0F, 0.0F))) {
        stop_network_session(model);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    const sim::SceneDefinition& current = current_scene(model);
    const std::string_view scene_name = network.active() ? network.session()->settings().scene->name
                                        : current.player_inputs != nullptr ? current.name
                                                                           : std::string_view(network_scene_name);
    const std::string scene_text = std::format("scene {}   seed", scene_name);
    ImGui::TextColored(theme::muted_text(), "%s", scene_text.c_str());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0F);
    ImGui::InputScalar("##net_seed", ImGuiDataType_U64, &network.draft.seed, nullptr, nullptr, "%llu",
                       ImGuiInputTextFlags_CharsDecimal);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The seed takes effect at the next start");
    }
}

void NetworkSimulatorPanel::draw_conditions(EditorModel& model) {
    NetworkModel& network = model.network;
    net::NetworkConditions conditions = network.draft.conditions;
    bool changed = false;
    label_cell("latency");
    ImGui::SetNextItemWidth(-1.0F);
    int latency = static_cast<int>(conditions.latency_ms);
    if (ImGui::SliderInt("##net_latency", &latency, 0, static_cast<int>(slider_max_latency_ms), "%d ms")) {
        conditions.latency_ms = static_cast<std::uint32_t>(latency);
        changed = true;
    }
    label_cell("jitter");
    ImGui::SetNextItemWidth(-1.0F);
    int jitter = static_cast<int>(conditions.jitter_ms);
    if (ImGui::SliderInt("##net_jitter", &jitter, 0, static_cast<int>(slider_max_jitter_ms), "%d ms")) {
        conditions.jitter_ms = static_cast<std::uint32_t>(jitter);
        changed = true;
    }
    label_cell("loss");
    ImGui::SetNextItemWidth(-1.0F);
    float loss_percent = static_cast<float>(conditions.loss * 100.0);
    if (ImGui::SliderFloat("##net_loss", &loss_percent, 0.0F, static_cast<float>(slider_max_loss * 100.0), "%.1f %%")) {
        conditions.loss = static_cast<double>(loss_percent) / 100.0;
        changed = true;
    }
    if (changed) {
        network.set_conditions(conditions);
    }
}

void NetworkSimulatorPanel::read_keyboard(NetworkModel& network) {
    KeyboardState keys;
    if (!ImGui::GetIO().WantTextInput) {
        keys.left = any_down({ImGuiKey_LeftArrow, ImGuiKey_A});
        keys.right = any_down({ImGuiKey_RightArrow, ImGuiKey_D});
        keys.up = any_down({ImGuiKey_UpArrow, ImGuiKey_W});
        keys.down = any_down({ImGuiKey_DownArrow, ImGuiKey_S});
        keys.fire = ImGui::IsKeyDown(ImGuiKey_X);
    }
    network.set_keyboard(keys);
}

void NetworkSimulatorPanel::draw_input_controls(EditorModel& model) {
    NetworkModel& network = model.network;
    label_cell("player one");
    ImGui::SetNextItemWidth(150.0F);
    const bool keyboard = network.draft.input == LocalInput::keyboard;
    if (ImGui::BeginCombo("##net_input", keyboard ? "Keyboard" : "Scripted")) {
        if (ImGui::Selectable("Scripted", !keyboard)) {
            network.draft.input = LocalInput::scripted;
        }
        if (ImGui::Selectable("Keyboard", keyboard)) {
            network.draft.input = LocalInput::keyboard;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const bool second = network.draft.second_player_keys;
    ImGui::TextColored(theme::muted_text(), keyboard  ? "WASD or arrows, X fires; player two is scripted"
                                            : second ? "player two is driven from IJKL when its keys are pressed"
                                                     : "both players are scripted");
    if (keyboard) {
        read_keyboard(network);
    } else {
        network.set_keyboard(KeyboardState{});
    }
    label_cell("fault");
    ImGui::Checkbox("corrupt player two input at tick", &network.draft.corrupt_peer_two);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80.0F);
    ImGui::InputScalar("##net_corrupt_tick", ImGuiDataType_U64, &network.draft.corrupt_tick, nullptr, nullptr, "%llu",
                       ImGuiInputTextFlags_CharsDecimal);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Takes effect at the next start; the desync detector then reports the first differing tick");
    }
}

void NetworkSimulatorPanel::draw_verdict(const NetworkReadout& readout) {
    if (!readout.active) {
        hint_text("No session is running. Start one to run two peers of the arena scene against each other over a "
                  "virtual network; the Viewport then shows peer one's world.");
        return;
    }
    if (readout.desync) {
        ImGui::TextColored(failure_color(), "DESYNC  first differing tick %llu", wide(readout.desync->tick));
        ImGui::TextColored(failure_color(), "peer %u hash %s   peer %u hash %s", readout.desync->detected_by,
                           hash_text(readout.desync->local_hash).c_str(), 1U - readout.desync->detected_by,
                           hash_text(readout.desync->remote_hash).c_str());
    } else {
        ImGui::TextColored(ok_color, "IN SYNC  %llu confirmed hash checks agree",
                           wide(std::min(readout.peers[0].stats.hash_checks, readout.peers[1].stats.hash_checks)));
    }
    if (readout.status == net::SessionStatus::rollback_window_exceeded) {
        ImGui::TextColored(failure_color(), "rollback window exceeded");
    }
}

void NetworkSimulatorPanel::draw_counters(const NetworkReadout& readout) {
    if (!readout.active) {
        return;
    }
    ImGui::TextColored(theme::muted_text(), "rollbacks");
    ImGui::SameLine();
    ImGui::Text("%llu", wide(readout.rollbacks));
    ImGui::SameLine(0.0F, 18.0F);
    ImGui::TextColored(theme::muted_text(), "resimulated mean");
    ImGui::SameLine();
    ImGui::Text("%.2f", readout.mean_resimulated);
    ImGui::SameLine(0.0F, 18.0F);
    ImGui::TextColored(theme::muted_text(), "max");
    ImGui::SameLine();
    ImGui::Text("%llu", wide(readout.max_resimulated));
    ImGui::SameLine(0.0F, 18.0F);
    ImGui::TextColored(theme::muted_text(), "stalls");
    ImGui::SameLine();
    ImGui::Text("%llu", wide(readout.stalls));
    ImGui::TextColored(theme::muted_text(), "packets sent");
    ImGui::SameLine();
    ImGui::Text("%llu", wide(readout.network.sent));
    ImGui::SameLine(0.0F, 18.0F);
    ImGui::TextColored(theme::muted_text(), "lost");
    ImGui::SameLine();
    ImGui::Text("%llu", wide(readout.network.lost));
    ImGui::SameLine(0.0F, 18.0F);
    ImGui::TextColored(theme::muted_text(), "reordered");
    ImGui::SameLine();
    ImGui::Text("%llu", wide(readout.network.reordered));
}

void NetworkSimulatorPanel::draw_peer_table(const NetworkReadout& readout) {
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable("##net_peers", 5, flags)) {
        return;
    }
    ImGui::TableSetupColumn("Peer", ImGuiTableColumnFlags_WidthStretch, 0.6F);
    ImGui::TableSetupColumn("Confirmed", ImGuiTableColumnFlags_WidthStretch, 1.0F);
    ImGui::TableSetupColumn("Predicted", ImGuiTableColumnFlags_WidthStretch, 1.0F);
    ImGui::TableSetupColumn("Rollbacks", ImGuiTableColumnFlags_WidthStretch, 1.0F);
    ImGui::TableSetupColumn("State hash", ImGuiTableColumnFlags_WidthStretch, 2.0F);
    ImGui::TableHeadersRow();
    for (std::uint32_t index = 0; index < net::session_peer_count; ++index) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextColored(peer_colors[index], "%u", index + 1);
        if (!readout.active) {
            for (int column = 1; column < 5; ++column) {
                ImGui::TableSetColumnIndex(column);
                ImGui::TextDisabled("-");
            }
            continue;
        }
        const net::PeerView& peer = readout.peers[index];
        ImGui::TableSetColumnIndex(1);
        ImGui::Text("%llu", wide(peer.confirmed_tick));
        ImGui::TableSetColumnIndex(2);
        ImGui::Text("%llu", wide(peer.predicted_tick));
        ImGui::TableSetColumnIndex(3);
        ImGui::Text("%llu", wide(peer.stats.rollbacks));
        ImGui::TableSetColumnIndex(4);
        ImGui::TextUnformatted(hash_text(peer.current_hash).c_str());
    }
    ImGui::EndTable();
}

void NetworkSimulatorPanel::draw_plots(const EditorModel& model, const NetworkReadout& readout) {
    constexpr ImPlotFlags plot_flags = ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText |
                                       ImPlotFlags_NoInputs;
    const std::vector<net::ResimulationSample>& history = readout.resimulation_history;
    for (auto& series : peer_series_) {
        series.clear();
    }
    frame_axis_.clear();
    for (const net::ResimulationSample& sample : history) {
        frame_axis_.push_back(static_cast<float>(sample.frame));
        for (std::size_t peer = 0; peer < net::session_peer_count; ++peer) {
            peer_series_[peer].push_back(static_cast<float>(sample.resimulated[peer]));
        }
    }
    ImGui::TextColored(theme::muted_text(), "resimulated ticks per frame, newest on the right");
    if (ImPlot::BeginPlot("##net_resim", ImVec2(-1.0F, plot_height), plot_flags | ImPlotFlags_NoLegend)) {
        ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoLabel,
                          ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, 0.0, 1.0e9);
        if (!frame_axis_.empty()) {
            ImPlot::SetupAxisLimits(ImAxis_X1, static_cast<double>(frame_axis_.front()),
                                    static_cast<double>(std::max(frame_axis_.back(), frame_axis_.front() + 1.0F)),
                                    ImPlotCond_Always);
            for (std::size_t peer = 0; peer < net::session_peer_count; ++peer) {
                ImPlotSpec spec;
                spec.LineColor = peer_colors[peer];
                spec.LineWeight = 1.4F;
                ImPlot::PlotLine(peer == 0 ? "peer 1" : "peer 2", frame_axis_.data(), peer_series_[peer].data(),
                                 static_cast<int>(frame_axis_.size()), spec);
            }
        }
        ImPlot::EndPlot();
    }
    ImGui::TextColored(theme::muted_text(), "rollbacks over time (both peers, cumulative)");
    const std::vector<float>& totals = model.network.rollback_series();
    if (ImPlot::BeginPlot("##net_rollbacks", ImVec2(-1.0F, plot_height), plot_flags | ImPlotFlags_NoLegend)) {
        ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoLabel,
                          ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, 0.0, 1.0e9);
        ImPlot::SetupAxisLimits(ImAxis_X1, 0.0, static_cast<double>(std::max<std::size_t>(totals.size(), 2) - 1),
                                ImPlotCond_Always);
        if (!totals.empty()) {
            ImPlotSpec spec;
            spec.LineColor = theme::plot_line_color();
            spec.LineWeight = 1.6F;
            ImPlot::PlotLine("rollbacks", totals.data(), static_cast<int>(totals.size()), 1.0, 0.0, spec);
        }
        ImPlot::EndPlot();
    }
}

void NetworkSimulatorPanel::draw(bool* open, EditorModel& model) {
    if (ImGui::Begin("Network Simulator", open)) {
        const NetworkReadout readout = model.network.readout();
        draw_session_controls(model);
        ImGui::Spacing();
        draw_conditions(model);
        draw_input_controls(model);
        section_heading("Session");
        draw_verdict(readout);
        draw_counters(readout);
        ImGui::Spacing();
        draw_peer_table(readout);
        section_heading("History");
        draw_plots(model, readout);
    }
    ImGui::End();
}

}
