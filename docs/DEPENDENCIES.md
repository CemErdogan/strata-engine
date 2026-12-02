# Dependencies

I resolved all versions with `git ls-remote` on 2026-11-28. CMake FetchContent pins each one by commit hash.

| Name | Repository | Tag | Commit | Used for |
|------|------------|-----|--------|----------|
| SFML | https://github.com/SFML/SFML.git | 3.1.0 | 8835b6b955c96fa1ad1278a8dae6f05c4143effc | window/input/2D render (Graphics, Window, System only) |
| FreeType (fetched by SFML) | https://github.com/freetype/freetype.git | VER-2-14-3 | 0a0221a1347e2f1e07c395263540026e9a0aa7c7 | font rasterisation inside SFML Graphics |
| HarfBuzz (fetched by SFML) | https://github.com/harfbuzz/harfbuzz.git | 14.1.0 | cfb70b0b91af933a08339c7c8eef459df1098d7b | text shaping inside SFML Graphics |
| SheenBidi (fetched by SFML) | https://github.com/Tehreer/SheenBidi.git | v3.0.0 | cfe430e7375a7845b679adae9d51dac6deaa8858 | bidirectional text inside SFML Graphics |
| ImGui-SFML | https://github.com/SFML/imgui-sfml.git | none (master, 2026-08-21) | e8ee3667f1b1f731e5c9c32be4c544915291f987 | ImGui platform and renderer backend |
| Dear ImGui (docking) | https://github.com/ocornut/imgui.git | v1.93.1-docking | 144727fad6ded3055d388dadc4072c9c25ee1891 | editor UI |
| ImPlot | https://github.com/epezent/implot.git | v1.1 | 819f200639455a58b6b3d4156b70e4271aeb2d00 | live charts |
| Catch2 | https://github.com/catchorg/Catch2.git | v3.16.1 | 08092139210881f01a34e60c5f2fd6afa0ea4024 | tests |
| Google Benchmark | https://github.com/google/benchmark.git | v1.10.0 | a6b4a9f00b36c19af9997d68a1cf6e0b5b3d032c | micro-benchmarks |
| EnTT | https://github.com/skypjack/entt.git | v4.0.0 | 85c6bba014049b5de8fad49d25424df2f1f6a8c1 | reference ECS baseline |
| xxHash | https://github.com/Cyan4973/xxHash.git | v0.8.4 | c87183a77d67f7d37e3d2d1b7eaac5e7c695e4f0 | state hashing |
| nlohmann/json | https://github.com/nlohmann/json.git | v3.12.0 | 55f93686c01528224f448c19128836e7df245f72 | scene and config data |
| stb | https://github.com/nothings/stb.git | none (master HEAD) | 6b5799bae8a1fe3792691ef4b72ae26434c3e799 | PNG output |

## C++23 library features

Apple libc++ does not have everything the project uses. A configure-time check and `test_core` gave these results on my machine.

| Feature | Result | What the project does |
|---------|--------|-----------------------|
| std::expected | available | used directly |
| std::span | available | used directly |
| std::jthread | available | used directly |
| std::print | available | used directly |
| std::move_only_function | missing in Apple libc++ | uses its own `strata::core::MoveOnlyFunction` |
| Parallel STL (`std::execution::par`) | does not compile and link | not used; all parallelism goes through the project's job system |

## Machine and tools

| Fact | Value |
|------|-------|
| Performance cores (`hw.perflevel0.physicalcpu`) | 10 |
| Efficiency cores (`hw.perflevel1.physicalcpu`) | 4 |
| Logical CPUs (`hw.ncpu`) | 14 |
| Compiler | Apple clang version 21.0.0 (clang-2100.1.1.101) |
| CMake | 4.5.1 |
| Ninja | 1.13.2 |

## Build notes

- All presets share `build/_deps` for the dependency sources. Each preset builds the dependencies in its own `build/<preset>/_deps/<name>-build`.
- The engine modules `core` to `net` compile with `-fno-exceptions -fno-rtti`.
- SFML 3.1.0 is built static with Graphics, Window and System only. It brings its own FreeType, HarfBuzz and SheenBidi, and the project pins those three at the commits in the table.
- ImGui-SFML has no tag in the table. Its tag `v3.0` does not compile against Dear ImGui `v1.93.1-docking`, so I pinned a commit from its master branch.
- ImGui-SFML is compiled with `NDEBUG`. At the pinned commit one of its assertions does not compile against that Dear ImGui version, and `NDEBUG` removes it.
- Only `render` links SFML Graphics, and only `studio` links Dear ImGui, ImPlot and ImGui-SFML. `scripts/check_layering.py` checks the same rule for includes.

## Bundled assets

| Asset | Path | Licence | Source |
|-------|------|---------|--------|
| Roboto Medium (font of the optional `strata` editor look) | `assets/fonts/Roboto-Medium.ttf` | Apache License 2.0 | Copied from the pinned Dear ImGui tree, `misc/fonts/`; details in `assets/fonts/LICENSE.md` |
| ProggyClean (default editor font) | no file; embedded in the pinned Dear ImGui source and loaded with `ImFontAtlas::AddFontDefaultBitmap` | MIT License | By Tristan Grimmer; author and licence as stated in `docs/FONTS.md` of the pinned Dear ImGui checkout, section "Credits/Licenses For Fonts Included In Repository" |

## Python

The plotting scripts run in a virtual environment, `.venv`. `scripts/setup_venv.sh` creates it from the system `python3`, which is 3.9.6 on my machine. `scripts/requirements.txt` pins every package, the transitive ones too.

| Package | Version | Role |
|---------|---------|------|
| matplotlib | 3.9.4 | Figures (Agg backend, no display) |
| pandas | 2.3.3 | Reading bench CSV files, aggregate CSV |
| numpy | 2.0.2 | Statistics and the seeded bootstrap |
| contourpy, cycler, fonttools, importlib_resources, kiwisolver, packaging, pillow, pyparsing, python-dateutil, pytz, six, tzdata, zipp | see `scripts/requirements.txt` | Transitive |
