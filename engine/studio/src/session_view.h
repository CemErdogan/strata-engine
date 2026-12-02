#pragma once

#include <cstdint>

#include "network_model.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/scene.h"
#include "strata/studio/scene_hooks.h"

namespace strata::studio {

struct TwoViewLayout {
    float view_width = 0.0F;
    float view_height = 0.0F;
    float gap = 0.0F;
    float top_margin = 0.0F;
    float bottom_margin = 0.0F;

    float origin_x(std::uint32_t peer) const noexcept { return peer == 0 ? 0.0F : view_width + gap; }
    float origin_y() const noexcept { return top_margin; }
    float total_width() const noexcept { return view_width * 2.0F + gap; }
    float total_height() const noexcept { return top_margin + view_height + bottom_margin; }
};

inline constexpr float two_view_gap_fraction = 0.08F;
inline constexpr float two_view_top_fraction = 0.40F;
inline constexpr float two_view_bottom_fraction = 0.70F;
inline constexpr std::uint64_t ghost_lifetime_frames = 30;

TwoViewLayout two_view_layout(const sim::WorldExtent& scene_extent) noexcept;
sim::WorldExtent two_view_extent(const TwoViewLayout& layout) noexcept;

void compose_two_peer_list(const NetworkModel& network, const TwoViewLayout& layout, float alpha, sim::DrawList& out);
void compose_local_peer_list(const NetworkModel& network, float alpha, sim::DrawList& out);

SessionHud build_session_hud(const NetworkModel& network, const TwoViewLayout& layout);

}
