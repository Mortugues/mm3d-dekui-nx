// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Experimental: hold A while moving on the ground to move faster, in any form. Runs once
// per game update from the pad hook, before Link's own update, and only raises his own
// movement speed (Player::lin_vel, the decomp's speedXZ; the actor speed at +0x70 is copied
// from it every update). His movement code then steers, slows and collides as usual, and
// letting go of A hands the speed straight back to it.
//
// The speed it multiplies is the current form's own top speed: MM3D's per-form movement
// table (Restoration's FormParam, at 0x7ae9e8) has a walk_speed per form, x100 like the
// decomp's R_RUN_SPEED_LIMIT, which Restoration itself raises to speed Giant Link up. Fixed
// per form, so nothing Link does mid-sprint (a roll, a slope) can feed back into it.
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
// How much faster than his form's top speed while A is held (the QOL slider, x1 to x2).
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
constexpr U32 FormIndexOffset = 0x1f9; // Player::form_param_idx (byte)
constexpr U32 FormParams = 0x7ae9e8;   // FormParam[8]: Restoration's GetFormParam
constexpr U32 FormParamSize = 0x28, WalkSpeedOffset = 0x16;
// A 12-unit run doubled; well past this, thin walls stop being reliably solid.
constexpr float MaximumSpeed = 24.f;
// Player::flags1 states where Link's speed isn't his own to change (Restoration's names,
// matching the decomp's PLAYER_STATE1, a superset of Moon jump's): locked, ledges, talking,
// dead, carrying, charging a spin, Z-targeting, in the air or falling, first person,
// ladders, shielding, riding, Zora fins, taking damage, in water, frozen world or Link.
constexpr U32 BlockedStates = 0x3ffff8c5;

constexpr float MovingSpeed = 0.5f; // slower than this is standing still

// The current form's top speed, from its walk_speed (x100); nothing if it isn't plausible.
template <class M> std::optional<float> TopSpeed(M& m, U32 player) {
    const auto word = m.Read(player + (FormIndexOffset & ~3u));
    if (!word) return std::nullopt;
    const U32 index = ((*word >> ((FormIndexOffset & 3u) * 8u)) & 0xffu) % 8u;
    const auto walk = ClockStops::Half(m, FormParams + index * FormParamSize + WalkSpeedOffset);
    if (!walk) return std::nullopt;
    const float speed = float(*walk) / 100.f;
    if (speed < 0.5f || speed > 20.f) return std::nullopt;
    return speed;
}

template <class M> void Update(M& m, bool moon_jump) {
    if (!enabled.load()) return;
    const auto game = ClockStops::PlayState(m);
    const auto pause = game ? ClockStops::Half(m, *game + PauseOffset) : std::nullopt;
    const auto player = game ? ClockStops::Link(m, *game) : std::nullopt;
    if (!pause || (*pause & 3) || !player) return; // not playing, or paused

    const auto buttons = m.Read(Buttons);
    const auto flags = m.Read(*player + FlagsOffset);
    const auto ground = ClockStops::Half(m, *player + GroundOffset);
    const auto speed_word = m.Read(*player + SpeedOffset);
    if (!buttons || !flags || !ground || !speed_word) return;
    const float speed = std::bit_cast<float>(*speed_word);

    // L + A is Moon jump when that cheat is on.
    const bool a = (*buttons & ButtonA) && !(moon_jump && (*buttons & ButtonL));
    // On the ground, steering, actually moving, and nothing else going on.
    const bool moving = !(*flags & BlockedStates) && (*ground & 1) && (*buttons & CirclePad) &&
                        std::isfinite(speed) && speed >= MovingSpeed;
    if (!a || !moving) return;

    const float factor = ClampBoost(boost.load());
    if (factor <= MinimumBoost) return; // x1: no sprint
    const auto top = TopSpeed(m, *player);
    if (!top) return;
    const float sprint = std::fmin(*top * factor, MaximumSpeed);
    if (speed < sprint) m.Write(*player + SpeedOffset, std::bit_cast<U32>(sprint));
}

} // namespace MM3D::Sprint
