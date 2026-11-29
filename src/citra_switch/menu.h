// SPDX-FileCopyrightText: Azahar Emulator Project
// Copyright(c) 2026: PalindromicBreadLoaf (palindromicbreadloaf@tuta.com)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <switch.h>

#ifdef ENABLE_MM3D_PRESENTATION
#include "citra_switch/dekui.h"
#endif

// The console UI.
namespace SwitchFrontend {

enum class MenuAction {
    Launch, // MenuResult::path holds the ROM to boot.
    Exit,   // Quit the application.
};

struct MenuResult {
    MenuAction action{MenuAction::Exit};
    std::string path;
};

// Draws the library/settings menu on the default nwindow and blocks until the user
// launches a game or exits.
MenuResult RunMenu(PadState& pad);

// Queues a one-shot notice for the next RunMenu entry.
void SetMenuNotice(const std::string& text, bool error = true);

// Frees the font and shared-font resources cached across RunMenu calls.
void ShutdownMenu();

#ifdef ENABLE_MM3D_PRESENTATION
enum class DekuiScreenChoice {
    Retry,   // A: look for the game again
    Library, // X: open the game library instead
    Exit,    // B: close the app
};

// DekUI's start screen, shown when Majora's Mask 3D can't be started. Blocks until the
// player picks; the window is released again on return. `note` is a small line under the
// message (empty for none).
DekuiScreenChoice RunDekuiScreen(PadState& pad, const Dekui::StartScreen& screen,
                                 const std::string& note);
#endif

} // namespace SwitchFrontend
