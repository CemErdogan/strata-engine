#include <benchmark/benchmark.h>
#include <imgui.h>
#include <implot.h>
#include <stb_image_write.h>
#include <xxhash.h>

#include <catch2/catch_test_macros.hpp>
#include <cstdio>
#include <entt/entt.hpp>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string_view>

TEST_CASE("imgui and implot create and destroy a context") {
    ImGuiContext* imgui = ImGui::CreateContext();
    ImPlotContext* implot = ImPlot::CreateContext();
    CHECK(imgui != nullptr);
    CHECK(implot != nullptr);
    ImPlot::DestroyContext(implot);
    ImGui::DestroyContext(imgui);
}

TEST_CASE("EnTT creates and counts entities") {
    entt::registry registry;
    const auto entity = registry.create();
    registry.emplace<int>(entity, 42);
    CHECK(registry.get<int>(entity) == 42);
    CHECK(registry.view<int>().size() == 1);
}

TEST_CASE("xxHash is deterministic") {
    constexpr std::string_view text = "strata";
    CHECK(XXH3_64bits(text.data(), text.size()) == XXH3_64bits(text.data(), text.size()));
    CHECK(XXH3_64bits(text.data(), text.size()) != XXH3_64bits(text.data(), text.size() - 1));
}

TEST_CASE("nlohmann json round-trips") {
    const auto parsed = nlohmann::json::parse(R"({"threads": 8, "name": "w2"})");
    CHECK(parsed["threads"].get<int>() == 8);
    CHECK(nlohmann::json::parse(parsed.dump()) == parsed);
}

TEST_CASE("stb writes a PNG") {
    const auto path = std::filesystem::temp_directory_path() / "strata_stb_probe.png";
    const unsigned char pixels[4 * 4 * 3] = {};
    CHECK(stbi_write_png(path.string().c_str(), 4, 4, 3, pixels, 12) != 0);
    CHECK(std::filesystem::exists(path));
    std::filesystem::remove(path);
}

TEST_CASE("benchmark library is linkable") {
    benchmark::DoNotOptimize(1);
    SUCCEED();
}
