// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Experimental: hold A while moving on the ground to move faster, in any form. Runs once
// per game update from the pad hook, before Link's own update, and only raises his own
// movement speed (Player::lin_vel, the decomp's speedXZ; the actor speed at +0x70 is copied
// from it every update). His movement code then steers, slows and collides as usual, and
// letting go of A hands the speed straight back to it.
//
// The speed it multiplies is learned, not guessed: the first steady updates of a hold give
// Link's own pace for this form, stick tilt and ground. That pace is kept, across A releases
// too, until he stops or has run unboosted long enough to be back at his own pace: learning
// it again any sooner would measure the boost itself (a roll mid-sprint keeps most of the
// speed), and each roll would multiply it again.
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
// How much faster than his own pace while A is held (the QOL slider, x1 to x2).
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
constexpr U32 GroundOffset = 0x94;    // Actor::flags_94, bit 0: grounded
constexpr U32 FlagsOffset = 0x11db0;  // Player::flags1
constexpr U32 SpeedOffset = 0x11e30;  // Player::lin_vel
// A 12-unit run doubled; well past this, thin walls stop being reliably solid.
constexpr float MaximumSpeed = 24.f;
// Player::flags1 states where Link's speed isn't his own to change (Restoration's names,
// matching the decomp's PLAYER_STATE1, a superset of Moon jump's): locked, ledges, talking,
// dead, carrying, charging a spin, Z-targeting, in the air or falling, first person,
// ladders, shielding, riding, Zora fins, taking damage, in water, frozen world or Link.
constexpr U32 BlockedStates = 0x3ffff8c5;

constexpr float MovingSpeed = 0.5f;    // slower than this is standing still
constexpr float SteadyChange = 0.05f;  // per-update change that still counts as steady
constexpr unsigned SteadyUpdates = 2;  // steady this long: his own pace
constexpr unsigned LearnUpdates = 10;  // never steady (rough ground): take what he has then
constexpr unsigned RelearnUpdates = 45; // 1.5 s moving without the boost: back to his own pace

struct State {
    unsigned steady{}, learning{};
    unsigned unboosted{}; // moving updates without A since the pace was learned
    float previous{};     // his speed at the last update, held or not
    float natural{};      // his own pace; 0 until learned
};
inline State state; // CPU thread only

template <class M> void Update(M& m, bool moon_jump) {
    if (!enabled.load()) {
        state = {};
        return;
    }
    const auto game = ClockStops::PlayState(m);
    const auto pause = game ? ClockStops::Half(m, *game + PauseOffset) : std::nullopt;
    const auto player = game ? ClockStops::Link(m, *game) : std::nullopt;
    if (!pause || !player) {
        state = {};
        return;
    }
    if (*pause & 3) return; // paused: Link isn't updating, so neither is the sprint

    const auto buttons = m.Read(Buttons);
    const auto flags = m.Read(*player + FlagsOffset);
    const auto ground = ClockStops::Half(m, *player + GroundOffset);
    const auto speed_word = m.Read(*player + SpeedOffset);
    if (!buttons || !flags || !ground || !speed_word) {
        state = {};
        return;
    }
    const float speed = std::bit_cast<float>(*speed_word);
    if (!std::isfinite(speed)) {
        state = {};
        return;
    }
    const float previous = state.previous;
    state.previous = speed;

    // L + A is Moon jump when that cheat is on.
    const bool a = (*buttons & ButtonA) && !(moon_jump && (*buttons & ButtonL));
    // On the ground, steering, actually moving, and nothing else going on.
    const bool moving = !(*flags & BlockedStates) && (*ground & 1) && (*buttons & CirclePad) &&
                        speed >= MovingSpeed;
    if (!moving) {
        state.steady = state.learning = 0;
        if (speed < MovingSpeed) { // stopped: next time may be another tilt or form
            state.natural = 0;
            state.unboosted = 0;
        }
        return; // in the air, a blocked state or no steering: keep the pace for after
    }
    if (!a) {
        state.steady = state.learning = 0;
        if (state.natural > 0 && ++state.unboosted >= RelearnUpdates) {
            state.natural = 0;
            state.unboosted = 0;
        }
        return;
    }
    state.unboosted = 0;

    if (state.natural <= 0) {
        state.steady = std::fabs(speed - previous) <= SteadyChange ? state.steady + 1 : 0;
        ++state.learning;
        if (state.steady < SteadyUpdates && state.learning < LearnUpdates) return;
        state.natural = speed;
    }

    const float factor = ClampBoost(boost.load());
    if (factor <= MinimumBoost) return; // x1: no sprint
    const float sprint = std::fmin(state.natural * factor, MaximumSpeed);
    if (speed < sprint) m.Write(*player + SpeedOffset, std::bit_cast<U32>(sprint));
}

} // namespace MM3D::Sprint
