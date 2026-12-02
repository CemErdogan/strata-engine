#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace strata::studio {

enum class DockArea { center, right, left_top, left_bottom, bottom };

struct DockEntry {
    std::string_view title;
    DockArea area;
};

inline constexpr std::array<DockEntry, 14> default_dock_entries = {{
    {"Viewport", DockArea::center},
    {"Benchmark Runner", DockArea::center},
    {"Schedule Graph", DockArea::center},
    {"Job Timeline", DockArea::center},
    {"Snapshot Inspector", DockArea::bottom},
    {"Statistics", DockArea::bottom},
    {"Replay Scrubber", DockArea::right},
    {"Determinism Monitor", DockArea::right},
    {"Network Simulator", DockArea::right},
    {"Scene Launcher", DockArea::left_top},
    {"Entity Inspector", DockArea::left_bottom},
    {"Archetype Browser", DockArea::bottom},
    {"Console", DockArea::bottom},
    {"Physics Debug", DockArea::bottom},
}};

inline constexpr float left_column_fraction = 0.16F;
inline constexpr float left_bottom_fraction = 0.30F;
inline constexpr std::uint64_t layout_version = 3;
inline constexpr float right_column_fraction = 0.40F;
inline constexpr float bottom_row_fraction = 0.33F;

struct LayoutRecord {
    std::uint64_t signature = 0;
    bool found = false;
};

std::uint64_t layout_signature() noexcept;
bool layout_is_current(const LayoutRecord& record) noexcept;
void register_layout_handler(LayoutRecord* record);

}
