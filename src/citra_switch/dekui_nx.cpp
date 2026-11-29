// Copyright 2026 DekUI Switch port contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "citra_switch/dekui_nx.h"

#include <cstdio>
#include <switch.h>

namespace SwitchFrontend::DekuiNx {
namespace {
bool s_pl{};
} // namespace

bool LoadSystemFont(const void** data, std::size_t* size) {
    if (!s_pl) {
        if (R_FAILED(plInitialize(PlServiceType_User))) return false;
        s_pl = true;
    }
    PlFontData font{};
    if (R_FAILED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) return false;
    *data = font.address;
    *size = font.size;
    return true;
}

void UnloadSystemFont() {
    if (s_pl) plExit();
    s_pl = false;
}

SetupScreen::SetupScreen() {
    consoleInit(nullptr);
    std::printf("\x1b[2J");
    std::printf("\x1b[12;8HDekUI: preparing Majora's Mask 3D");
    std::printf("\x1b[14;8HThis happens once and can take a minute. Please wait.");
    consoleUpdate(nullptr);
}

SetupScreen::~SetupScreen() {
    // Releases the framebuffer so the game's renderer can claim the window.
    consoleExit(nullptr);
}

void SetupScreen::Update(const char* stage, double fraction) {
    const int percent = static_cast<int>(fraction * 100.0 + 0.5);
    if (percent == last_percent) return;
    last_percent = percent;
    constexpr int kWidth = 40;
    const int filled = percent * kWidth / 100;
    std::printf("\x1b[17;8H%-28s [", stage);
    for (int i = 0; i < kWidth; ++i) std::printf("%c", i < filled ? '#' : '.');
    std::printf("] %3d%%", percent);
    consoleUpdate(nullptr);
    appletMainLoop(); // keep HOME and system messages serviced during the long hash
}

} // namespace SwitchFrontend::DekuiNx
