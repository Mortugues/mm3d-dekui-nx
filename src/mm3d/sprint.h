// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Experimental: keep holding A after a roll to sprint, like the Ocarina of Time remake.
// Runs once per game update from the pad hook, before Link's own update, and only raises
// his own movement speed (Player::lin_vel, the decomp's speedXZ; the actor speed at +0x70
// is copied from it every update). His movement code then steers, slows toward its own
// target and collides as usual, and letting go of A hands the speed straight back to it.
// Offsets from Restoration's game/actor.h and game/player.h, bundled with DekUI.

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>

#include "mm3d/clock_stops.h"

namespace MM3D::Sprint {
using U32 = std::uint32_t;

inline std::atomic_bool enabled{false};
// How much faster than his speed at the start of the sprint (the QOL slider, x1 to x2).
constexpr float MinimumBoost = 1.f, MaximumBoost = 2.f, DefaultBoost = 1.25f;
inline std::atomic<float> boost{DefaultBoost};
inline float ClampBoost(float value) {
    return std::isfinite(value) ? std::clamp(value, MinimumBoost, MaximumBoost) : DefaultBoost;
}

constexpr U32 Buttons = 0x72a008; // held game buttons, as Moon jump reads them
constexpr U32 ButtonA = 0x1, ButtonL = 0x200;
// The circle pad's direction bits in the same 3DS HID layout: the stick is being pushed.
// Without them the boost would carry Link on after the stick is let go.
constexpr U32 CirclePad = 0xf0000000;
constexpr U32 PauseOffset = 0xaac;
constexpr U32 FormOffset = 0x1fc;      // Player::active_form, top byte
constexpr U32 GroundOffset = 0x94;    // Actor::flags_94, bit 0: grounded
constexpr U32 FlagsOffset = 0x11db0;  // Player::flags1
constexpr U32 SpeedOffset = 0x11e30;  // Player::lin_vel
// A roll plays out in about half a second; A still held after that means "sprint".
constexpr unsigned RollUpdates = 15;
constexpr float MinimumSpeed = 4.f; // actually running, not shuffling
// A 12-unit run doubled; well past this, thin walls stop being reliably solid.
constexpr float MaximumSpeed = 24.f;
// Player::flags1 states where Link's speed isn't his own to change (Restoration's names,
// matching the decomp's PLAYER_STATE1, a superset of Moon jump's): locked, ledges, talking,
// dead, carrying, charging a spin, Z-targeting, in the air or falling, first person,
// ladders, shielding, riding, Zora fins, taking damage, in water, frozen world or Link.
constexpr U32 BlockedStates = 0x3ffff8c5;

struct State {
    unsigned held{};  // game updates A has been held
    float base{};     // running speed when the sprint began
};
inline State state; // CPU thread only

inline bool SprintForm(U32 form) {
    return form == 4 || form == 0; // human, Fierce Deity (Goron uses held A to curl up)
}

template <class M> void Update(M& m, bool moon_jump) {
    if (!enabled.load()) {
        state = {};
        return;
    }
    const auto buttons = m.Read(Buttons);
    // L + A is Moon jump when that cheat is on.
    if (!buttons || !(*buttons & ButtonA) || (moon_jump && (*buttons & ButtonL))) {
        state = {};
        return;
    }
    if (!(*buttons & CirclePad)) { // still holding A, but no longer steering
        state.base = 0;
        if (state.held < RollUpdates) ++state.held;
        return;
    }
    if (state.held < RollUpdates) {
        ++state.held;
        return;
    }
    const auto game = ClockStops::PlayState(m);
    const auto pause = game ? ClockStops::Half(m, *game + PauseOffset) : std::nullopt;
    const auto player = game ? ClockStops::Link(m, *game) : std::nullopt;
    if (!pause || (*pause & 3) || !player) {
        state.base = 0;
        return;
    }
    const auto form = m.Read(*player + FormOffset);
    const auto flags = m.Read(*player + FlagsOffset);
    const auto ground = ClockStops::Half(m, *player + GroundOffset);
    const auto speed_word = m.Read(*player + SpeedOffset);
    if (!form || !SprintForm(*form >> 24) || !flags || (*flags & BlockedStates) || !ground ||
        !(*ground & 1) || !speed_word) {
        state.base = 0;
        return;
    }
    const float speed = std::bit_cast<float>(*speed_word);
    if (!std::isfinite(speed) || speed < MinimumSpeed) {
        state.base = 0;
        return;
    }
    // Fixed from the start of the sprint, so the boost can't compound frame after frame.
    if (state.base == 0) state.base = speed;
    const float factor = ClampBoost(boost.load());
    if (factor <= MinimumBoost) return; // x1: no sprint
    const float sprint = std::fmin(state.base * factor, MaximumSpeed);
    if (speed < sprint) m.Write(*player + SpeedOffset, std::bit_cast<U32>(sprint));
}

} // namespace MM3D::Sprint
