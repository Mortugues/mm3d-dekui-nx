// Copyright 2026 DekUI Switch port contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The libnx-facing half of the DekUI glue. libnx and Azahar's core headers both define
// Service, Result and u128, so nothing here may include core headers (and dekui.cpp,
// which does, must not include <switch.h>).
#pragma once

#include <cstddef>

namespace SwitchFrontend::DekuiNx {

// Maps the system's standard TrueType font. The memory stays valid until UnloadSystemFont.
bool LoadSystemFont(const void** data, std::size_t* size);
void UnloadSystemFont();

// Text progress screen for the one-time setup, shown before the game window exists.
class SetupScreen {
public:
    SetupScreen();
    ~SetupScreen();
    SetupScreen(const SetupScreen&) = delete;
    SetupScreen& operator=(const SetupScreen&) = delete;
    void Update(const char* stage, double fraction);

private:
    int last_percent{-1};
};

} // namespace SwitchFrontend::DekuiNx
