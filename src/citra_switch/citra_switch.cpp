// SPDX-FileCopyrightText: Azahar Emulator Project
// Copyright(c) 2026: PalindromicBreadLoaf (palindromicbreadloaf@tuta.com)
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <chrono>
#include <optional>
#include <cstdio>
#include <string>
#include <utility>
#include <switch.h>

#include "citra_switch/amiibo_session.h"
#include "citra_switch/applets/swkbd.h"
#include "citra_switch/updater.h"
#include "citra_switch/config.h"
#ifdef ENABLE_MM3D_PRESENTATION
#include "citra_switch/dekui.h"
#endif
#include "citra_switch/input.h"
#include "citra_switch/menu.h"
#include "citra_switch/overlay_menu.h"
#include "citra_switch/usb_storage.h"
#include "common/horizon_thread.h"

namespace Common {
void StopAllThreadWorkers();
}

extern "C" {
u32 __nx_applet_type = AppletType_Application;
size_t __nx_heap_size = 0;
}

namespace {

constexpr std::array<std::pair<u64, SwitchFrontend::InputButton>, 16> button_map{{
    {HidNpadButton_A, SwitchFrontend::InputButton::A},
    {HidNpadButton_B, SwitchFrontend::InputButton::B},
    {HidNpadButton_X, SwitchFrontend::InputButton::X},
    {HidNpadButton_Y, SwitchFrontend::InputButton::Y},
    {HidNpadButton_Up, SwitchFrontend::InputButton::Up},
    {HidNpadButton_Down, SwitchFrontend::InputButton::Down},
    {HidNpadButton_Left, SwitchFrontend::InputButton::Left},
    {HidNpadButton_Right, SwitchFrontend::InputButton::Right},
    {HidNpadButton_L, SwitchFrontend::InputButton::L},
    {HidNpadButton_R, SwitchFrontend::InputButton::R},
    {HidNpadButton_Plus, SwitchFrontend::InputButton::Start},
    {HidNpadButton_Minus, SwitchFrontend::InputButton::Select},
    {HidNpadButton_ZL, SwitchFrontend::InputButton::ZL},
    {HidNpadButton_ZR, SwitchFrontend::InputButton::ZR},
    {HidNpadButton_StickL, SwitchFrontend::InputButton::L3},
    {HidNpadButton_StickR, SwitchFrontend::InputButton::R3},
}};

constexpr std::size_t kHandheldSensor = 0;
constexpr std::size_t kFullKeySensor = 1;
constexpr std::size_t kJoyDualLeftSensor = 2;
constexpr std::size_t kJoyDualRightSensor = 3;
constexpr std::size_t kJoyLeftSensor = 4;
constexpr std::size_t kJoyRightSensor = 5;
std::array<HidSixAxisSensorHandle, 6> six_axis_handles{};
bool seven_six_axis_initialized{};
bool seven_six_axis_started{};

void StartSixAxis() {
    hidGetSixAxisSensorHandles(&six_axis_handles[kHandheldSensor], 1, HidNpadIdType_Handheld,
                               HidNpadStyleTag_NpadHandheld);
    hidGetSixAxisSensorHandles(&six_axis_handles[kFullKeySensor], 1, HidNpadIdType_No1,
                               HidNpadStyleTag_NpadFullKey);
    hidGetSixAxisSensorHandles(&six_axis_handles[kJoyDualLeftSensor], 2, HidNpadIdType_No1,
                               HidNpadStyleTag_NpadJoyDual);
    hidGetSixAxisSensorHandles(&six_axis_handles[kJoyLeftSensor], 1, HidNpadIdType_No1,
                               HidNpadStyleTag_NpadJoyLeft);
    hidGetSixAxisSensorHandles(&six_axis_handles[kJoyRightSensor], 1, HidNpadIdType_No1,
                               HidNpadStyleTag_NpadJoyRight);
    for (const HidSixAxisSensorHandle& handle : six_axis_handles) {
        hidStartSixAxisSensor(handle);
    }

    seven_six_axis_initialized = R_SUCCEEDED(hidInitializeSevenSixAxisSensor());
    if (seven_six_axis_initialized) {
        seven_six_axis_started = R_SUCCEEDED(hidStartSevenSixAxisSensor());
    }
}

void StopSixAxis() {
    if (seven_six_axis_started) {
        hidStopSevenSixAxisSensor();
        seven_six_axis_started = false;
    }
    if (seven_six_axis_initialized) {
        hidFinalizeSevenSixAxisSensor();
        seven_six_axis_initialized = false;
    }
    for (const HidSixAxisSensorHandle& handle : six_axis_handles) {
        hidStopSixAxisSensor(handle);
    }
}

SwitchFrontend::MotionState ReadSevenSixAxis() {
    if (!seven_six_axis_started) {
        return {};
    }

    HidSevenSixAxisSensorState sensor{};
    std::size_t count{};
    if (R_FAILED(hidGetSevenSixAxisSensorStates(&sensor, 1, &count)) || count == 0) {
        return {};
    }

    // Un-named libnx values that  map to acceleration, angular velocity, and orientation.
    return {
        .active = true,
        .accel_x = sensor.unk_x18[0],
        .accel_y = sensor.unk_x18[1],
        .accel_z = sensor.unk_x18[2],
        .gyro_x = sensor.unk_x18[3],
        .gyro_y = sensor.unk_x18[4],
        .gyro_z = sensor.unk_x18[5],
    };
}

SwitchFrontend::MotionState PollMotion(PadState& pad) {
    const SwitchFrontend::GyroSource source = SwitchFrontend::GetGyroSource();
    if (source == SwitchFrontend::GyroSource::Console) {
        return ReadSevenSixAxis();
    }

    const u64 style_set = padGetStyleSet(&pad);
    // Some compatible Joy-Cons leave the Handheld motion data empty so give them (and old
    // firmwares), a fallback path.
    if ((style_set & HidNpadStyleTag_NpadHandheld) != 0 &&
        source == SwitchFrontend::GyroSource::Automatic) {
        const SwitchFrontend::MotionState motion = ReadSevenSixAxis();
        if (motion.active) {
            return motion;
        }
    }

    HidSixAxisSensorState sensor{};
    bool read = false;

    if ((style_set & HidNpadStyleTag_NpadHandheld) != 0) {
        read = hidGetSixAxisSensorStates(six_axis_handles[kHandheldSensor], &sensor, 1) > 0;
    } else if ((style_set & HidNpadStyleTag_NpadFullKey) != 0) {
        read = hidGetSixAxisSensorStates(six_axis_handles[kFullKeySensor], &sensor, 1) > 0;
    } else if ((style_set & HidNpadStyleTag_NpadJoyDual) != 0) {
        const u64 attributes = padGetAttributes(&pad);
        const bool left_connected = (attributes & HidNpadAttribute_IsLeftConnected) != 0;
        const bool right_connected = (attributes & HidNpadAttribute_IsRightConnected) != 0;
        if (source != SwitchFrontend::GyroSource::RightController && left_connected) {
            read = hidGetSixAxisSensorStates(six_axis_handles[kJoyDualLeftSensor], &sensor, 1) > 0;
        }
        if (!read && source != SwitchFrontend::GyroSource::LeftController && right_connected) {
            read = hidGetSixAxisSensorStates(six_axis_handles[kJoyDualRightSensor], &sensor, 1) > 0;
        }
    } else if ((style_set & HidNpadStyleTag_NpadJoyLeft) != 0 &&
               source != SwitchFrontend::GyroSource::RightController) {
        read = hidGetSixAxisSensorStates(six_axis_handles[kJoyLeftSensor], &sensor, 1) > 0;
    } else if ((style_set & HidNpadStyleTag_NpadJoyRight) != 0 &&
               source != SwitchFrontend::GyroSource::LeftController) {
        read = hidGetSixAxisSensorStates(six_axis_handles[kJoyRightSensor], &sensor, 1) > 0;
    }

    if (!read) {
        return {};
    }
    return {
        .active = true,
        .accel_x = sensor.acceleration.x,
        .accel_y = sensor.acceleration.y,
        .accel_z = sensor.acceleration.z,
        .gyro_x = sensor.angular_velocity.x,
        .gyro_y = sensor.angular_velocity.y,
        .gyro_z = sensor.angular_velocity.z,
    };
}

// Reads the pad into `state` and returns the raw buttons held mask.
// Forwarding the state to the guest is left to the caller so it can withhold input while the quick menu is up.
u64 PollInput(PadState& pad, SwitchFrontend::InputState& state, int& touch_count) {
    padUpdate(&pad);
    const u64 held = padGetButtons(&pad);
    const HidAnalogStickState left = padGetStickPos(&pad, 0);
    const HidAnalogStickState right = padGetStickPos(&pad, 1);

    state = SwitchFrontend::InputState{
        .left_x = left.x,
        .left_y = left.y,
        .right_x = right.x,
        .right_y = right.y,
        .motion = PollMotion(pad),
    };
    for (const auto& [source, target] : button_map) {
        if ((held & source) != 0) {
            state.buttons |= SwitchFrontend::ButtonMask(target);
        }
    }

    HidTouchScreenState touch{};
    touch_count = 0;
    if (hidGetTouchScreenStates(&touch, 1) != 0 && touch.count > 0) {
        touch_count = static_cast<int>(touch.count);
        state.touch_pressed = true;
        state.touch_x = touch.touches[0].x;
        state.touch_y = touch.touches[0].y;
    }
    return held;
}

// True when the game booted and ran until it was left; false when it couldn't start.
bool RunGame(PadState& pad, const std::string& rom) {
    if (!SwitchFrontend::CreateWindow(nwindowGetDefault())) {
        std::printf("EmuWindow no worky.\n");
        SwitchFrontend::SetMenuNotice("Couldn't create the render window");
        return false;
    }
    bool played = false;

    // Each game always starts with the touch pointer off and the quick menu closed.
    SwitchFrontend::ResetPointer();

    if (SwitchFrontend::BootRom(rom)) {
        u64 prev_held = 0;
        u64 prev_input = 0;
        while (appletMainLoop()) {
            // Blocks
            SwitchFrontend::PumpKeyboard();

            SwitchFrontend::UpdateDisplayMode();

            SwitchFrontend::InputState state;
            int touch_count = 0;
            const u64 held = PollInput(pad, state, touch_count);
            const u64 pressed = held & ~prev_held;
            // Emulator actions are edge-detected in the remappable InputButton space.
            const u64 input_pressed = state.buttons & ~prev_input;

            // The +/- chord toggles the in-game quick menu.
            constexpr u64 chord = HidNpadButton_Plus | HidNpadButton_Minus;
            const bool chord_edge = (held & chord) == chord && (prev_held & chord) != chord;
            bool dekui_chord = false;
#ifdef ENABLE_MM3D_PRESENTATION
            if (SwitchFrontend::Dekui::IsActive()) {
                // In Majora's Mask the chord belongs to DekUI's settings; Dekopon's quick menu
                // is reached from there ("Emulator menu"). Hold back a lone + or - briefly
                // so pressing one a moment before the other doesn't reach the game as
                // Start/Select (Start opens the pause screen).
                using Clock = std::chrono::steady_clock;
                static Clock::time_point solo_deadline;
                const u64 down = held & chord;
                if (down != 0 && down != chord) {
                    if ((prev_held & chord) == 0) {
                        solo_deadline = Clock::now() + std::chrono::milliseconds(80);
                    }
                    if (Clock::now() < solo_deadline) {
                        state.buttons &= ~(SwitchFrontend::ButtonMask(SwitchFrontend::InputButton::Start) |
                                           SwitchFrontend::ButtonMask(SwitchFrontend::InputButton::Select));
                    }
                }
                dekui_chord = chord_edge && !SwitchFrontend::IsQuickMenuOpen();
            }
#endif
            if (dekui_chord) {
#ifdef ENABLE_MM3D_PRESENTATION
                SwitchFrontend::Dekui::ToggleMenu();
#endif
            } else if (chord_edge) {
#ifdef ENABLE_MM3D_PRESENTATION
                SwitchFrontend::Dekui::CloseMenu(); // one menu at a time
#endif
                SwitchFrontend::ToggleQuickMenu();
            }

            const bool menu_open = SwitchFrontend::IsQuickMenuOpen();

            bool dekui_consumed = false;
#ifdef ENABLE_MM3D_PRESENTATION
            // + and - together (or a three-finger tap) open DekUI's settings; while open
            // they take the controls.
            const SwitchFrontend::Dekui::FrameOutcome dekui = SwitchFrontend::Dekui::Update({
                .blocked = menu_open || (chord_edge && !dekui_chord),
                .held = held,
                .buttons =
                    {
                        .confirm = (held & HidNpadButton_A) != 0,
                        .back = (held & HidNpadButton_B) != 0,
                        .up = (held & (HidNpadButton_Up | HidNpadButton_StickLUp)) != 0,
                        .down = (held & (HidNpadButton_Down | HidNpadButton_StickLDown)) != 0,
                        .left = (held & (HidNpadButton_Left | HidNpadButton_StickLLeft)) != 0,
                        .right = (held & (HidNpadButton_Right | HidNpadButton_StickLRight)) != 0,
                        .scroll_up = (held & HidNpadButton_StickRUp) != 0,
                        .scroll_down = (held & HidNpadButton_StickRDown) != 0,
                        .scroll_left = (held & HidNpadButton_StickRLeft) != 0,
                        .scroll_right = (held & HidNpadButton_StickRRight) != 0,
                        .tab_previous = (held & HidNpadButton_L) != 0,
                        .tab_next = (held & HidNpadButton_R) != 0,
                        // + alone doesn't close: it would race the +/- chord that toggles.
                    },
                .touch_count = touch_count,
                .touch_x = static_cast<float>(state.touch_x),
                .touch_y = static_cast<float>(state.touch_y),
            });
            if (dekui.exit_game) {
                break;
            }
            if (dekui.open_quick_menu && !SwitchFrontend::IsQuickMenuOpen()) {
                SwitchFrontend::OpenQuickMenu();
            }
            dekui_consumed = dekui.consumed;
            if (SwitchFrontend::Dekui::IsActive()) {
                // DekUI moves everything to the top screen; the game's touchscreen is unused.
                state.touch_pressed = false;
            }
#endif

            // While a menu is up the guest sees neutral input.
            SwitchFrontend::UpdateInput(menu_open || chord_edge || dekui_consumed
                                            ? SwitchFrontend::InputState{}
                                            : state);

            if (menu_open && !chord_edge) {
                const SwitchFrontend::MenuDirections dpad = SwitchFrontend::RotateMenuDirections({
                    .up = (pressed & HidNpadButton_Up) != 0,
                    .down = (pressed & HidNpadButton_Down) != 0,
                    .left = (pressed & HidNpadButton_Left) != 0,
                    .right = (pressed & HidNpadButton_Right) != 0,
                });
                const SwitchFrontend::MenuDirections stick = SwitchFrontend::RotateMenuDirections({
                    .up = (pressed & HidNpadButton_StickLUp) != 0,
                    .down = (pressed & HidNpadButton_StickLDown) != 0,
                    .left = (pressed & HidNpadButton_StickLLeft) != 0,
                    .right = (pressed & HidNpadButton_StickLRight) != 0,
                });
                const SwitchFrontend::QuickMenuNav nav{
                    .up = dpad.up || stick.up,
                    .down = dpad.down || stick.down,
                    .left = dpad.left,
                    .right = dpad.right,
                    .confirm = (pressed & HidNpadButton_A) != 0,
                    .cancel = (pressed & HidNpadButton_B) != 0,
                    .alt = (pressed & HidNpadButton_X) != 0,
                    .alt2 = (pressed & HidNpadButton_Y) != 0,
                    .tab_prev = (pressed & HidNpadButton_L) != 0,
                    .tab_next = (pressed & HidNpadButton_R) != 0,
                    .page_prev = (pressed & HidNpadButton_ZL) != 0,
                    .page_next = (pressed & HidNpadButton_ZR) != 0,
                };
                const SwitchFrontend::QuickMenuAction action = SwitchFrontend::UpdateQuickMenu(nav);
                if (action == SwitchFrontend::QuickMenuAction::ExitGame) {
                    break;
                }
#ifdef ENABLE_MM3D_PRESENTATION
                if (action == SwitchFrontend::QuickMenuAction::OpenDekuiSettings) {
                    SwitchFrontend::Dekui::OpenMenu();
                }
#endif
            } else if (!menu_open && !dekui_consumed) {
                bool layout_controls = true;
#ifdef ENABLE_MM3D_PRESENTATION
                // DekUI's single-screen presentation needs the top-screen-only layout.
                layout_controls = !SwitchFrontend::Dekui::IsActive();
#endif
                using SwitchFrontend::ButtonMask;
                using SwitchFrontend::GetMapping;
                using SwitchFrontend::MappableControl;
                // The button bound to Cycle Screen Layout (R3 by default) steps the layout.
                if (layout_controls &&
                    (input_pressed & ButtonMask(GetMapping(MappableControl::CycleLayout))) != 0) {
                    SwitchFrontend::CycleScreenLayout();
                }
                // The button bound to Toggle Touch Pointer (L3 by default) toggles pointer mode.
                if (layout_controls &&
                    (input_pressed & ButtonMask(GetMapping(MappableControl::TogglePointer))) != 0) {
                    SwitchFrontend::TogglePointerMode();
                }
                // The button bound to Swap Screens (unbound by default) flips the two screens.
                if (layout_controls &&
                    (input_pressed & ButtonMask(GetMapping(MappableControl::SwapScreens))) != 0) {
                    SwitchFrontend::ToggleSwapScreens();
                }
            }

            SwitchFrontend::UpdateRealAmiibo();

            prev_held = held;
            prev_input = state.buttons;
            if (!SwitchFrontend::IsRunning()) {
                break;
            }
            // The async GPU thread shares core 0 with this loop.
            svcSleepThread(4'000'000);
        }
        SwitchFrontend::EndRealAmiibo();
        SwitchFrontend::StopRom();
        played = !SwitchFrontend::ArticDisconnected() && !SwitchFrontend::LoadFailed();
        if (SwitchFrontend::ArticDisconnected()) {
            SwitchFrontend::SetMenuNotice(
                "Artic connection failed. Please check the address and tool/server version");
        } else if (SwitchFrontend::LoadFailed()) {
            SwitchFrontend::SetMenuNotice("Couldn't launch. Please check keys/ROM");
        } else if (rom.starts_with("articinio://") || rom.starts_with("articinin://")) {
            const auto installed = SwitchFrontend::GetSystemFileSetupState();
            const bool complete =
                rom.starts_with("articinio://") ? installed.old3ds : installed.new3ds;
            SwitchFrontend::SetMenuNotice(
                complete ? "System-file setup completed"
                         : "System-file setup stopped before all files were installed",
                !complete);
        }
    } else
#ifdef ENABLE_MM3D_PRESENTATION
        if (!SwitchFrontend::Dekui::ConsumeBootRefusal()) // keep DekUI's own reason
#endif
    {
        SwitchFrontend::SetMenuNotice("Couldn't launch. ROM not loadable");
    }

    // Make sure a lingering overlay never survives into the next game or the library menu.
    SwitchFrontend::CloseQuickMenu();
    SwitchFrontend::DestroyWindow();
    return played;
}

} // namespace

int main(int argc, char* argv[]) {
    SwitchFrontend::SetUpdaterExecutablePath(argc > 0 && argv[0] != nullptr ? argv[0] : "");
    const bool have_socket = R_SUCCEEDED(socketInitializeDefault());
    if (have_socket) {
        nxlinkStdio();
    }
    // Mount the embedded romfs for deko3D shaders
    const bool have_romfs = R_SUCCEEDED(romfsInit());
    if (!have_romfs) {
        std::printf("Warning: romfsInit() failed.\n");
    }
    if (!Common::Horizon::PinCurrentThread(Common::Horizon::CoreFrontend)) {
        std::printf("Warning: failed to pin frontend thread to core 0.\n");
    }

    if (!SwitchFrontend::InitUsbStorage()) {
        std::printf("Warning: %s\n", SwitchFrontend::UsbStorageError().c_str());
    }

    // Resolve SD-card dirs and create folders/files if not present
    const int launch_count = SwitchFrontend::Bootstrap();
#ifdef ENABLE_MM3D_PRESENTATION
    SwitchFrontend::Dekui::Startup();
#endif
    std::printf("FS & logging up (launch #%d). Logs are located in the log/ folder\n", launch_count);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
    StartSixAxis();

    SwitchFrontend::InitializeInput();

    std::string pending_rom = (argc > 1 && argv[1] != nullptr) ? argv[1] : std::string{};

#ifdef ENABLE_MM3D_PRESENTATION
    // Like desktop DekUI, start straight into Majora's Mask 3D. Holding L while the app
    // starts opens the game library instead.
    padUpdate(&pad);
    bool dekui_home = pending_rom.empty() && (padGetButtons(&pad) & HidNpadButton_L) == 0;
    std::optional<SwitchFrontend::Dekui::StartScreen> dekui_problem;
    std::string dekui_note;
#endif

    while (appletMainLoop()) {
        std::string rom;
        bool home_launch = false;
        if (!pending_rom.empty()) {
            rom = std::move(pending_rom);
            pending_rom.clear();
        }
#ifdef ENABLE_MM3D_PRESENTATION
        else if (dekui_home) {
            SwitchFrontend::Dekui::GameSearch search;
            if (dekui_problem) {
                search.screen = std::move(*dekui_problem);
                dekui_problem.reset();
            } else {
                search = SwitchFrontend::Dekui::FindGame();
            }
            if (search.game.empty()) {
                const auto choice = SwitchFrontend::RunDekuiScreen(pad, search.screen, dekui_note);
                if (choice == SwitchFrontend::DekuiScreenChoice::Exit) {
                    break;
                }
                if (choice == SwitchFrontend::DekuiScreenChoice::Library) {
                    dekui_home = false;
                }
                dekui_note = "Checked the SD card again.";
                continue;
            }
            dekui_note.clear();
            rom = std::move(search.game);
            home_launch = true;
        }
#endif
        else {
            const SwitchFrontend::MenuResult choice = SwitchFrontend::RunMenu(pad);
            if (choice.action == SwitchFrontend::MenuAction::Exit) {
                break;
            }
            rom = choice.path;
        }

        if (!rom.empty()) {
#ifdef ENABLE_MM3D_PRESENTATION
            SwitchFrontend::Dekui::SetHomeSession(home_launch);
            // First launch of Majora's Mask 3D builds DekUI's files from the game.
            if (!SwitchFrontend::Dekui::PrepareBeforeLaunch(rom)) {
                if (home_launch) {
                    dekui_problem = SwitchFrontend::Dekui::LaunchFailedScreen(rom);
                }
                continue;
            }
#endif
            const bool played = RunGame(pad, rom);
#ifdef ENABLE_MM3D_PRESENTATION
            SwitchFrontend::Dekui::SetHomeSession(false);
            if (home_launch) {
                if (played) {
                    break; // Leaving the game closes DekUI, as quitting desktop DekUI does.
                }
                dekui_problem = SwitchFrontend::Dekui::LaunchFailedScreen(rom);
            }
#else
            (void)played;
#endif
        }
    }

#ifdef ENABLE_MM3D_PRESENTATION
    SwitchFrontend::Dekui::Shutdown();
#endif
    SwitchFrontend::ShutdownMenu();
    SwitchFrontend::ShutdownInput();
    StopSixAxis();
    SwitchFrontend::Shutdown();
    Common::StopAllThreadWorkers();
    SwitchFrontend::ShutdownUsbStorage();
    if (have_romfs) {
        romfsExit();
    }
    if (have_socket) {
        socketExit();
    }
    return 0;
}
