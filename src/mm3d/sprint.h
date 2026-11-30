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
constexpr U32 HandlerOffset = 0xe14;  // Player::state_handler_fn (DekUI's owl code reads it too)
constexpr float MinimumSpeed = 4.f; // actually running, not shuffling
// A 12-unit run doubled; well past this, thin walls stop being reliably solid.
constexpr float MaximumSpeed = 24.f;
// Player::flags1 states where Link's speed isn't his own to change (Restoration's names,
// matching the decomp's PLAYER_STATE1, a superset of Moon jump's): locked, ledges, talking,
// dead, carrying, charging a spin, Z-targeting, in the air or falling, first person,
// ladders, shielding, riding, Zora fins, taking damage, in water, frozen world or Link.
constexpr U32 BlockedStates = 0x3ffff8c5;

// The sprint starts only from a real roll: A pressed while Link is already running, his
// state handler (Player::state_handler_fn) switching straight away to another one (the
// roll), and after a roll-length stretch handing over to a running state again with A
// still held. Holding A first and then running, or an A action that doesn't change his
// state, never starts it; a bonk (speed reversed), damage or a fall cancels it. Releasing
// A ends it.
enum class Phase : unsigned char { Idle, AwaitRoll, Rolling, Sprinting };
constexpr unsigned RollStartUpdates = 4;     // the roll begins within this many updates of A
constexpr unsigned RollMinimumUpdates = 3;   // shorter than a roll: some other action
constexpr unsigned RollMaximumUpdates = 40;  // longer than a roll: talking, a cutscene...

struct State {
    Phase phase{};
    bool previous_a{};
    U32 run_handler{}, roll_handler{};
    unsigned updates{};
    float base{}; // his speed coming out of the roll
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
    const bool a = buttons && (*buttons & ButtonA) && !(moon_jump && (*buttons & ButtonL));
    const bool pressed = a && !state.previous_a;
    if (!a) {
        state = {};
        return;
    }
    state.previous_a = true;

    const auto game = ClockStops::PlayState(m);
    const auto pause = game ? ClockStops::Half(m, *game + PauseOffset) : std::nullopt;
    const auto player = game ? ClockStops::Link(m, *game) : std::nullopt;
    if (!pause || !player) {
        state.phase = Phase::Idle;
        return;
    }
    if (*pause & 3) return; // paused: Link isn't updating, so neither is the sprint

    const auto form = m.Read(*player + FormOffset);
    const auto flags = m.Read(*player + FlagsOffset);
    const auto ground = ClockStops::Half(m, *player + GroundOffset);
    const auto speed_word = m.Read(*player + SpeedOffset);
    const auto handler = m.Read(*player + HandlerOffset);
    if (!form || !flags || !ground || !speed_word || !handler || !*handler) {
        state.phase = Phase::Idle;
        return;
    }
    const float speed = std::bit_cast<float>(*speed_word);
    // On foot as human or Fierce Deity, nothing else going on, steering, actually running.
    const bool running = SprintForm(*form >> 24) && !(*flags & BlockedStates) && (*ground & 1) &&
                         (*buttons & CirclePad) && std::isfinite(speed) && speed >= MinimumSpeed;

    switch (state.phase) {
    case Phase::Idle:
        if (pressed && running) {
            state.phase = Phase::AwaitRoll;
            state.run_handler = *handler;
            state.updates = 0;
        }
        return;
    case Phase::AwaitRoll:
        if (*handler != state.run_handler) {
            state.phase = Phase::Rolling;
            state.roll_handler = *handler;
            state.updates = 1;
        } else if (++state.updates > RollStartUpdates) {
            state.phase = Phase::Idle; // A did something else (or nothing)
        }
        return;
    case Phase::Rolling:
        if (*handler == state.roll_handler) {
            if (++state.updates > RollMaximumUpdates) state.phase = Phase::Idle;
            return;
        }
        if (state.updates < RollMinimumUpdates || !running) {
            state.phase = Phase::Idle; // bonked, interrupted, or not a roll
            return;
        }
        state.phase = Phase::Sprinting;
        state.base = speed;
        break;
    case Phase::Sprinting:
        break;
    }

    // Sprinting: boost only while running. Jumping off a ledge, stopping or a blocked state
    // pauses it; it carries on from the same speed while A stays held.
    if (!running) return;
    const float factor = ClampBoost(boost.load());
    if (factor <= MinimumBoost) return; // x1: no sprint
    // Fixed from the roll, so the boost can't compound frame after frame.
    const float sprint = std::fmin(std::fmax(state.base, MinimumSpeed) * factor, MaximumSpeed);
    if (speed < sprint) m.Write(*player + SpeedOffset, std::bit_cast<U32>(sprint));
}

} // namespace MM3D::Sprint
