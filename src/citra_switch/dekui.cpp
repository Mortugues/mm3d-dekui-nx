// Copyright 2026 DekUI Switch port contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "citra_switch/dekui.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

#include "citra_switch/config.h"
#include "citra_switch/dekui_nx.h"
#include "citra_switch/dekui_setup.h"
#include "citra_switch/emu_window.h"
#include "citra_switch/overlay_menu.h"
#include "common/file_util.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/service/cfg/cfg.h"
#include "mm3d/diagnostics.h"
#include "mm3d/player_settings_bridge.h"

namespace SwitchFrontend {
// From menu.h, which pulls in <switch.h> (see dekui_nx.h for why that is avoided here).
void SetMenuNotice(const std::string& text, bool error);
} // namespace SwitchFrontend

namespace SwitchFrontend::Dekui {
namespace {

using Clock = std::chrono::steady_clock;

// Packed into the .nro's romfs by src/citra_switch/CMakeLists.txt.
constexpr const char* kAssets = "romfs:/dekui/setup";
constexpr const char* kDefaults = "romfs:/dekui/defaults";

constexpr float kTouchWidth = 1280.f;
constexpr float kTouchHeight = 720.f;
// A touch that moves further than this (touchscreen px) scrolls instead of clicking.
constexpr float kTapSlop = 14.f;
// A touch held still this long presses, so sliders can be dragged.
constexpr auto kHoldToPress = std::chrono::milliseconds(220);
// ImGui scrolls about two lines (2 x 22 px handheld) per wheel unit; keep finger and page 1:1.
constexpr float kScrollPixelsPerUnit = 44.f;
// Guest frames before the "how to open settings" hint (past the boot logos).
constexpr std::uint64_t kHintAfterFrames = 300;

std::atomic<bool> s_active{false};
bool s_boot_refused{};
bool s_paused_by_menu{};
bool s_was_open{};
bool s_hint_sent{};
std::uint64_t s_prev_held{};
MenuButtons s_prev_buttons{};
std::uint64_t s_suppress_mask{}; // buttons held when the menu closed, kept from the game
int s_prev_touch_count{};
bool s_language_ready{};          // emulation thread only
std::shared_ptr<Service::CFG::Module> s_cfg; // emulation thread only

enum class TouchMode { Idle, Pending, Pressed, Scrolling, Ignored };
struct TouchState {
    TouchMode mode{TouchMode::Idle};
    float start_x{}, start_y{}, last_x{}, last_y{};
    Clock::time_point start{};
} s_touch;

::Dekui::SetupLocations Locations() {
    return {kAssets,
            FileUtil::GetUserPath(FileUtil::UserPath::LoadDir) + "mods/0004000000125500/",
            FileUtil::GetUserPath(FileUtil::UserPath::ConfigDir) + "mm3d-original/"};
}

void SetPad(MM3D::PadButton button, bool down) { MM3D::PadInput(button, down); }

template <typename F>
void ForEachButton(const MenuButtons& b, F&& f) {
    using P = MM3D::PadButton;
    f(P::Confirm, b.confirm);
    f(P::Back, b.back);
    f(P::Up, b.up);
    f(P::Down, b.down);
    f(P::Left, b.left);
    f(P::Right, b.right);
    f(P::ScrollUp, b.scroll_up);
    f(P::ScrollDown, b.scroll_down);
    f(P::ScrollLeft, b.scroll_left);
    f(P::ScrollRight, b.scroll_right);
    f(P::TabPrevious, b.tab_previous);
    f(P::TabNext, b.tab_next);
    f(P::Close, b.close);
}

void RoutePad(const MenuButtons& now) {
    std::array<bool, 13> before{};
    std::size_t i = 0;
    ForEachButton(s_prev_buttons, [&](MM3D::PadButton, bool down) { before[i++] = down; });
    i = 0;
    ForEachButton(now, [&](MM3D::PadButton button, bool down) {
        if (down != before[i++]) SetPad(button, down);
    });
}

void ReleasePad() {
    ForEachButton(s_prev_buttons, [](MM3D::PadButton button, bool down) {
        if (down) SetPad(button, false);
    });
}

void RouteTouch(const FrameInput& in) {
    float sx = 1.f, sy = 1.f;
    if (const auto* window = ::GetEmuWindow()) {
        const auto& layout = window->GetFramebufferLayout();
        sx = static_cast<float>(layout.width) / kTouchWidth;
        sy = static_cast<float>(layout.height) / kTouchHeight;
    }
    auto& t = s_touch;
    if (t.mode == TouchMode::Ignored) {
        if (in.touch_count == 0) t.mode = TouchMode::Idle;
        return;
    }
    if (in.touch_count >= 2) {
        if (t.mode == TouchMode::Pressed) MM3D::Pointer(t.last_x, t.last_y, 0, false);
        t.mode = TouchMode::Ignored;
        return;
    }
    const bool down = in.touch_count == 1;
    const float x = in.touch_x * sx, y = in.touch_y * sy;
    switch (t.mode) {
    case TouchMode::Idle:
        if (down) {
            t = {TouchMode::Pending, x, y, x, y, Clock::now()};
            MM3D::Pointer(x, y); // hover only; a tap or hold decides what happens
        }
        break;
    case TouchMode::Pending:
        if (!down) {
            // Short tap: click where the finger first landed.
            MM3D::Pointer(t.start_x, t.start_y, 0, true);
            MM3D::Pointer(t.start_x, t.start_y, 0, false);
            t.mode = TouchMode::Idle;
        } else if (std::hypot(x - t.start_x, y - t.start_y) > kTapSlop * sx) {
            t.mode = TouchMode::Scrolling;
            t.last_x = x;
            t.last_y = y;
        } else if (Clock::now() - t.start >= kHoldToPress) {
            MM3D::Pointer(t.start_x, t.start_y, 0, true);
            t.mode = TouchMode::Pressed;
            t.last_x = x;
            t.last_y = y;
        }
        break;
    case TouchMode::Pressed:
        if (down) {
            MM3D::Pointer(x, y);
            t.last_x = x;
            t.last_y = y;
        } else {
            MM3D::Pointer(t.last_x, t.last_y, 0, false);
            t.mode = TouchMode::Idle;
        }
        break;
    case TouchMode::Scrolling:
        if (down) {
            const float unit = kScrollPixelsPerUnit * sy;
            // Content follows the finger: dragging down reveals what is above.
            MM3D::Scroll(x, y, (x - t.last_x) / unit, (y - t.last_y) / unit);
            t.last_x = x;
            t.last_y = y;
        } else {
            t.mode = TouchMode::Idle;
        }
        break;
    case TouchMode::Ignored:
        break;
    }
}

void OnMenuVisibility(bool open, std::uint64_t held) {
    if (open) {
        if (IsPauseInQuickMenu() && !IsEmulationPaused()) {
            SetEmulationPaused(true);
            s_paused_by_menu = true;
        }
        LOG_INFO(Frontend, "DekUI settings opened");
        return;
    }
    if (s_paused_by_menu) {
        SetEmulationPaused(false);
        s_paused_by_menu = false;
    }
    MM3D::Pointer(-1.f, -1.f, 0, false);
    // The B or + that closed the menu is still down; keep it from reaching the game.
    s_suppress_mask = held;
    s_touch.mode = TouchMode::Ignored;
    LOG_INFO(Frontend, "DekUI settings closed");
}

// Applies requests DekUI's menu queued for the frontend (resolution, volume, quit, ...).
void ApplyMenuRequests(FrameOutcome& out) {
    auto& system = Core::System::GetInstance();
    if (!system.IsPoweredOn()) return;
    using namespace MM3D::PlayerSettings;
    bool persist = false;
    ApplyPending(
        Settings::values, [&] { system.ApplySettings(); }, [&] { persist = true; });
    if (persist) SaveConfig();
    if (quit.exchange(false)) out.exit_game = true;
    if (controls.exchange(false) || open_cheats.exchange(false)) {
        // Button mapping and cheats live in Dekopon's quick menu on Switch.
        CloseMenu();
        out.open_quick_menu = true;
    }
    // Desktop-only requests; their buttons are hidden in player builds.
    open_textures.store(false);
    about.store(false);
    fullscreen.store(false);
    fullscreen_shortcut.store(false);
    textures_shortcut.store(false);
}

} // namespace

void Startup() {
    std::string error;
    const std::string settings_dir =
        FileUtil::GetUserPath(FileUtil::UserPath::ConfigDir) + "mm3d-local";
    if (!::Dekui::InstallDefaults(kDefaults, settings_dir, error)) {
        LOG_ERROR(Frontend, "DekUI defaults: {}", error);
        SetMenuNotice("DekUI: " + error, true);
    }
    const void* font = nullptr;
    std::size_t font_size = 0;
    if (DekuiNx::LoadSystemFont(&font, &font_size)) {
        MM3D::SetMenuFont(font, font_size);
    } else {
        LOG_WARNING(Frontend, "DekUI: system font unavailable; the menu uses its built-in font");
    }
}

void Shutdown() {
    DekuiNx::UnloadSystemFont();
}

bool PrepareBeforeLaunch(const std::string& rom) {
    if (rom.empty() || rom.find("://") != std::string::npos) return true;
    const auto title = ::Dekui::ReadCartTitleId(rom);
    if (!title || *title != ::Dekui::kTitleId) return true; // other games, or formats BootRom checks
    const auto where = Locations();
    if (::Dekui::GameFilesReady(rom, where)) return true;

    std::string error;
    bool ok;
    {
        DekuiNx::SetupScreen console;
        ok = ::Dekui::EnsureGameFiles(
            rom, where, [&](const char* stage, double f) { console.Update(stage, f); }, error);
    }
    if (!ok) {
        LOG_ERROR(Frontend, "DekUI setup failed for {}: {}", rom, error);
        SetMenuNotice("DekUI: " + error, true);
        return false;
    }
    LOG_INFO(Frontend, "DekUI files prepared from {}", rom);
    return true;
}

static void RestoreGameOverrides() {
    auto& v = Settings::values;
    v.layout_option.SetGlobal(true);
    v.swap_screen.SetGlobal(true);
    v.upright_screen.SetGlobal(true);
    v.upright_screen_flipped.SetGlobal(true);
    v.async_gpu_emulation.SetGlobal(true);
}

bool OnBoot(std::uint64_t program_id, const std::string& path) {
    s_active = false;
    // A boot that failed after the overrides below must not leak them into this game.
    RestoreGameOverrides();
    if (program_id != ::Dekui::kTitleId) return true;
    if (!::Dekui::GameFilesReady(path, Locations())) {
        SetMenuNotice("DekUI needs Majora's Mask 3D (USA v1.1) as a decrypted .3ds or .cci file", true);
        s_boot_refused = true;
        return false;
    }
    // DekUI draws everything on the top screen (desktop DekUI forces the same). Per-game
    // values, restored in OnStop, so other games keep the player's layout.
    auto& v = Settings::values;
    v.layout_option.SetGlobal(false);
    v.layout_option.SetValue(Settings::LayoutOption::SingleScreen);
    v.swap_screen.SetGlobal(false);
    v.swap_screen.SetValue(false);
    v.upright_screen.SetGlobal(false);
    v.upright_screen.SetValue(false);
    v.upright_screen_flipped.SetGlobal(false);
    v.upright_screen_flipped.SetValue(false);
    // DekUI's hooks read guest state at draw time, which the async GPU thread would race.
    v.async_gpu_emulation.SetGlobal(false);
    v.async_gpu_emulation.SetValue(false);

    MM3D::PlayerSettings::startup_hint_requested.store(false);
    MM3D::overlay_visible.store(false);
    s_hint_sent = false;
    s_was_open = false;
    s_paused_by_menu = false;
    s_prev_held = 0;
    s_prev_buttons = {};
    s_suppress_mask = 0;
    s_prev_touch_count = 0;
    s_touch = {};
    s_active = true;
    LOG_INFO(Frontend, "DekUI active for Majora's Mask 3D");
    return true;
}

void OnStop() {
    if (!s_active) return;
    s_active = false;
    if (s_paused_by_menu) SetEmulationPaused(false);
    s_paused_by_menu = false;
    MM3D::overlay_visible.store(false);
    RestoreGameOverrides();
}

void OnEmuThreadStep() {
    if (!s_active.load(std::memory_order_relaxed)) {
        s_language_ready = false;
        s_cfg.reset();
        return;
    }
    using namespace MM3D::PlayerSettings;
    if (!s_language_ready) {
        s_cfg = Service::CFG::GetModule(Core::System::GetInstance());
        if (!s_cfg) return;
        game_language.store(static_cast<int>(s_cfg->GetSystemLanguage()));
        game_language_status.store(0);
        s_language_ready = true;
    }
    // Same steps as the desktop emulation thread (citra_qt/bootmanager.cpp).
    const int requested = set_game_language.exchange(-1);
    if (!SupportedLanguage(requested)) return;
    const auto old_language = s_cfg->GetSystemLanguage();
    s_cfg->SetSystemLanguage(static_cast<Service::CFG::SystemLanguage>(requested));
    if (static_cast<int>(s_cfg->GetSystemLanguage()) != requested) {
        s_cfg->SetSystemLanguage(old_language);
        game_language_status.store(3);
        game_language.store(static_cast<int>(old_language));
        return;
    }
    const auto result = s_cfg->UpdateConfigNANDSavegame();
    if (!result.IsSuccess()) s_cfg->SetSystemLanguage(old_language);
    game_language_status.store(result.IsSuccess() ? 2 : 3);
    game_language.store(static_cast<int>(s_cfg->GetSystemLanguage()));
}

bool ConsumeBootRefusal() {
    const bool refused = s_boot_refused;
    s_boot_refused = false;
    return refused;
}

bool IsActive() {
    return s_active.load(std::memory_order_relaxed) && MM3D::presentation_available.load();
}

bool IsMenuOpen() {
    return IsActive() && MM3D::overlay_visible.load();
}

void OpenMenu() {
    if (IsActive()) MM3D::overlay_visible.store(true);
}

void CloseMenu() {
    MM3D::overlay_visible.store(false);
}

void ToggleMenu() {
    if (IsMenuOpen()) CloseMenu();
    else OpenMenu();
}

FrameOutcome Update(const FrameInput& in) {
    FrameOutcome out;
    if (!IsActive() || in.blocked) {
        s_prev_held = in.held;
        s_prev_buttons = in.buttons;
        s_prev_touch_count = in.touch_count;
        return out;
    }
    ApplyMenuRequests(out);
    if (!s_hint_sent && MM3D::guest_frames.load() > kHintAfterFrames) {
        MM3D::PlayerSettings::startup_hint_requested.store(true);
        s_hint_sent = true;
    }

    // A three-finger tap toggles the menu.
    if (in.touch_count >= 3 && s_prev_touch_count < 3) {
        if (IsMenuOpen()) CloseMenu();
        else OpenMenu();
        s_touch.mode = TouchMode::Ignored; // the fingers that toggled it must lift first
    }

    const bool open = IsMenuOpen();
    const bool changed = open != s_was_open;
    if (changed) {
        if (!open) ReleasePad();
        OnMenuVisibility(open, in.held);
        s_was_open = open;
    }

    if (open) {
        // Not on the opening frame: the buttons that opened the menu aren't menu input.
        if (!changed) {
            RoutePad(in.buttons);
            RouteTouch(in);
        }
        out.consumed = true;
    } else {
        if (s_suppress_mask && (in.held & s_suppress_mask) != 0) out.consumed = true;
        else s_suppress_mask = 0;
        if (in.touch_count == 0 && s_touch.mode == TouchMode::Ignored) s_touch.mode = TouchMode::Idle;
    }
    s_prev_held = in.held;
    s_prev_buttons = in.buttons;
    s_prev_touch_count = in.touch_count;
    return out;
}

} // namespace SwitchFrontend::Dekui
