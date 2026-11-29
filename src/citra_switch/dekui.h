// Copyright 2026 DekUI Switch port contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Frontend glue between Dekopon's Switch frontend and DekUI's MM3D layer: first-launch
// setup, boot-time settings, and the settings menu's console controls.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SwitchFrontend::Dekui {

// Installs default settings and hands the system font to the menu. Call once at startup.
void Startup();
void Shutdown();

// --- Start-up: like desktop DekUI, the app goes straight into Majora's Mask 3D ---------

// A message for DekUI's start screen, shown when the game can't be started.
struct StartLine {
    std::string text;
    bool highlight{}; // drawn in the accent colour (paths)
};
struct StartScreen {
    std::string heading;
    std::vector<StartLine> lines;
};

struct GameSearch {
    std::string game;   // a usable dump of Majora's Mask 3D, or empty
    StartScreen screen; // why there is none, when `game` is empty
};

// Looks for the game: the last one used, the configured game folders, then the other usual
// places on the SD card. Reads only file headers.
GameSearch FindGame();

// After a launch from the start screen failed: what to tell the player.
StartScreen LaunchFailedScreen(const std::string& rom);

// Whether the running game was started by DekUI's start-up rather than the game library.
// Leaving such a game closes the app, as quitting desktop DekUI does.
void SetHomeSession(bool home);
bool IsHomeSession();

// Before the game window exists: for Majora's Mask 3D, verifies the game and builds DekUI's
// files on first launch, showing progress on screen. False (with a menu notice) means the
// game can't be used with DekUI.
bool PrepareBeforeLaunch(const std::string& rom);

// From BootRom once the program ID is known. False refuses the boot with a notice.
bool OnBoot(std::uint64_t program_id, const std::string& path);
void OnStop();

// Emulation-thread hook, once per run-loop slice (game-language changes from the menu).
void OnEmuThreadStep();

// True while Majora's Mask 3D runs with DekUI's layer. The frontend then routes the
// +/- chord (and a three-finger tap) to ToggleMenu.
bool IsActive();
bool IsMenuOpen();
void OpenMenu();
void CloseMenu();
void ToggleMenu();

// True once after OnBoot refused a game, so the caller keeps DekUI's notice.
bool ConsumeBootRefusal();

// Physical buttons (before the game's remapping), as filled in by the frontend loop.
struct MenuButtons {
    bool confirm{}, back{};                        // A, B
    bool up{}, down{}, left{}, right{};            // d-pad or left stick
    bool scroll_up{}, scroll_down{}, scroll_left{}, scroll_right{}; // right stick
    bool tab_previous{}, tab_next{};               // L, R
    bool close{};                                  // +
};

struct FrameInput {
    bool blocked{};         // another menu owns input this frame; only track state
    std::uint64_t held{};   // raw button mask, used to keep the closing press from the game
    MenuButtons buttons{};
    int touch_count{};
    float touch_x{};        // first touch, in touchscreen pixels (1280x720)
    float touch_y{};
};
struct FrameOutcome {
    bool consumed{};        // the game should see neutral input this frame
    bool exit_game{};
    bool open_quick_menu{};
};

// Once per frontend frame while a game runs.
FrameOutcome Update(const FrameInput& input);

} // namespace SwitchFrontend::Dekui
