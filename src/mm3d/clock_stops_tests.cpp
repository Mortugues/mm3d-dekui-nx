// SPDX-License-Identifier: GPL-2.0-or-later
#include "mm3d/clock_stops.h"
#include "mm3d/sprint.h"

#include <bit>
#include <iostream>
#include <limits>
#include <utility>
#include <stdexcept>
#include <unordered_map>

using MM3D::ClockStops::U32;

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

struct Memory {
    std::unordered_map<U32, U32> words;
    std::optional<U32> Read(U32 at) const {
        const auto it = words.find(at);
        return it == words.end() ? std::nullopt : std::optional<U32>(it->second);
    }
    void Write(U32 at, U32 value) { words[at] = value; }
};

constexpr U32 Context = 0x200000, Game = 0x300000, Player = 0x400000;

struct World {
    Memory m;
    World() {
        m.words[MM3D::ClockStops::GameContext] = Context;
        m.words[Context + 0x16c] = Game;
        m.words[Game + 0x13c] = 0x0402;
        m.words[Game + 0x148] = 0x6c; // South Clock Town
        m.words[Game + 0xaac] = 0;    // not paused
        m.words[Game + 0x20dc] = Player;
        m.words[Player] = 0x020000;           // Link
        m.words[Player + 0x1fc] = 4u << 24;   // human
        m.words[Player + 0x11db0] = 0;        // no blocking states
        m.words[Player + 0x94] = 1;           // on the ground
        m.words[Player + MM3D::Sprint::HandlerOffset] = 0x220000; // running
        Place(0, 0);
        Speed(6.f);
        m.words[MM3D::Sprint::Buttons] = 0;
    }
    void Place(float x, float z) {
        m.words[Player + 0x24] = std::bit_cast<U32>(x);
        m.words[Player + 0x2c] = std::bit_cast<U32>(z);
    }
    void Scene(U32 scene) { m.words[Game + 0x148] = scene; }
    void Speed(float speed) { m.words[Player + MM3D::Sprint::SpeedOffset] = std::bit_cast<U32>(speed); }
    float Speed() const { return std::bit_cast<float>(*m.Read(Player + MM3D::Sprint::SpeedOffset)); }
    void Buttons(U32 held) { m.words[MM3D::Sprint::Buttons] = held; }
};

bool Stops(World& w, bool moving, bool dungeons) {
    return MM3D::ClockStops::ShouldStop(w.m, moving, dungeons);
}

void ClockStopTests() {
    using namespace MM3D::ClockStops;
    World w;
    last = {};
    Require(!Stops(w, false, false), "stops with both options off");

    // Dungeons and mini-dungeons, by scene number.
    for (U32 scene : {0x1bu, 0x1fu, 0x21u, 0x44u, 0x49u, 0x5fu, 0x16u, 0x18u, 0x36u, 0x14u, 0x23u,
                      0x3bu, 0x4bu, 0x1du, 0x56u, 0x60u, 0x27u, 0x28u, 0x0cu, 0x2au, 0x3fu, 0x47u,
                      0x66u, 0x0bu}) {
        w.Scene(scene);
        Require(Stops(w, false, true), "dungeon scene doesn't stop the clock");
        Require(!Stops(w, false, false), "dungeon stop while the option is off");
    }
    for (U32 scene : {0x6cu, 0x2du, 0x45u, 0x13u, 0x58u, 0x07u, 0x67u, 0x22u}) {
        w.Scene(scene);
        Require(!Stops(w, false, true), "field or town scene stops the clock");
    }

    // Only while moving: the first sample measures, then standing still stops the clock.
    w.Scene(0x6c);
    last = {};
    Require(!Stops(w, true, false), "first sample stopped the clock");
    Require(Stops(w, true, false), "standing still didn't stop the clock");
    w.Place(3, 0);
    Require(!Stops(w, true, false), "walking stopped the clock");
    w.Place(3, 2);
    Require(!Stops(w, true, false), "walking sideways stopped the clock");
    w.Place(3.01f, 2.01f);
    Require(Stops(w, true, false), "float noise counted as moving");
    // Both options together: dungeons win even while moving.
    w.Scene(0x1b);
    w.Place(10, 10);
    Require(Stops(w, true, true), "moving in a dungeon ran the clock");
    // A new scene measures afresh, so arriving never freezes time on its first update.
    w.Scene(0x6c);
    Require(!Stops(w, true, true), "arriving in a scene stopped the clock");
    Require(Stops(w, true, true), "standing in the new scene didn't stop the clock");

    // Outside gameplay, or without Link, the clock is left alone.
    w.m.words[Game + 0x13c] = 0x0302;
    Require(!Stops(w, true, true), "stopped outside gameplay");
    w.m.words[Game + 0x13c] = 0x0402;
    w.m.words[Player] = 0x01004d;
    Require(!Stops(w, true, false), "another actor taken for Link");
    w.m.words[Player] = 0x020000;
    w.m.words[Game + 0x20dc] = 0;
    Require(!Stops(w, true, false), "stopped without Link");
    w.m.words[Game + 0x20dc] = Player;
    w.m.words[Player + 0x24] = 0x7fc00000; // NaN
    Require(!Stops(w, true, false), "NaN position stopped the clock");
    w.Place(0, 0);

    // Update publishes the decision for the clock hook.
    only_while_moving = true;
    last = {};
    Update(w.m);
    Update(w.m);
    Require(MM3D::FastTime::stopped.load(), "decision not published");
    only_while_moving = false;
    Update(w.m);
    Require(!MM3D::FastTime::stopped.load(), "stop kept after turning the option off");
}

void Run(World& w, unsigned updates, bool moon_jump = false) {
    for (unsigned i = 0; i < updates; ++i) MM3D::Sprint::Update(w.m, moon_jump);
}

constexpr U32 RunHandler = 0x220000, RollHandler = 0x221000, OtherHandler = 0x222000;
constexpr U32 Steer = 0x40000000;                       // circle pad up
constexpr U32 Steering = MM3D::Sprint::ButtonA | Steer; // A held while steering

void Handler(World& w, U32 handler) {
    w.m.words[Player + MM3D::Sprint::HandlerOffset] = handler;
}

// Run, press A (the game starts a roll on its next update), roll for `roll` updates, then
// hand back to running with A still held.
void Roll(World& w, unsigned roll = 12, U32 after = RunHandler, bool moon_jump = false) {
    Handler(w, RunHandler);
    w.Buttons(Steer);
    Run(w, 2, moon_jump);
    w.Buttons(Steering | (moon_jump ? MM3D::Sprint::ButtonL : 0));
    Run(w, 1, moon_jump); // the press, seen while running
    Handler(w, RollHandler);
    Run(w, roll, moon_jump);
    Handler(w, after);
    Run(w, 1, moon_jump);
}

void SprintTests() {
    using namespace MM3D::Sprint;
    Require(boost.load() == DefaultBoost && DefaultBoost == 1.25f, "sprint speed default");
    Require(ClampBoost(5.f) == 2.f && ClampBoost(0.5f) == 1.f && ClampBoost(1.6f) == 1.6f &&
                ClampBoost(std::numeric_limits<float>::quiet_NaN()) == DefaultBoost,
            "sprint speed clamp");
    boost = 1.5f; // the cases below were written at x1.5
    World w;
    Handler(w, RunHandler);

    // Off: a roll changes nothing.
    state = {};
    enabled = false;
    Roll(w);
    Require(w.Speed() == 6.f, "sprint while off");

    enabled = true;
    state = {};
    Roll(w);
    Require(w.Speed() == 9.f, "no sprint after a roll with A held");
    // The game slows him toward its own target; the sprint holds the speed it began with.
    w.Speed(8.f);
    Run(w, 1);
    Require(w.Speed() == 9.f, "sprint speed not held");
    w.Speed(10.f);
    Run(w, 1);
    Require(w.Speed() == 10.f, "faster native speed (a slope) cut back");
    // Stopping and starting again while A stays held carries on from the roll's speed.
    w.Speed(0.f);
    w.Buttons(ButtonA);
    Run(w, 3);
    Require(w.Speed() == 0.f, "sprint without steering");
    w.Speed(5.f);
    w.Buttons(Steering);
    Run(w, 1);
    Require(w.Speed() == 9.f, "sprint didn't carry on after steering again");
    // A jump off a ledge pauses it; landing with A held carries on.
    w.m.words[Player + 0x11db0] = 0x40000; // in the air
    w.Speed(7.f);
    Run(w, 2);
    Require(w.Speed() == 7.f, "sprinted in the air");
    w.m.words[Player + 0x11db0] = 0;
    Run(w, 1);
    Require(w.Speed() == 9.f, "sprint lost after landing");
    // Releasing A ends it.
    w.Buttons(Steer);
    w.Speed(6.f);
    Run(w, 1);
    w.Buttons(Steering);
    Run(w, 20);
    Require(w.Speed() == 6.f, "sprint resumed without a new roll");

    // Holding A first and then running never sprints.
    state = {};
    w.Speed(0.f);
    w.Buttons(ButtonA);
    Run(w, 5);
    w.Speed(6.f);
    w.Buttons(Steering);
    Run(w, 30);
    Require(w.Speed() == 6.f, "holding A before running sprinted");
    // A press that doesn't change his state (nothing happened) never sprints.
    state = {};
    w.Buttons(Steer);
    Run(w, 1);
    w.Buttons(Steering);
    Run(w, 30);
    Require(w.Speed() == 6.f, "A without a roll sprinted");
    // A press while standing still doesn't arm it, even if he runs off afterwards.
    state = {};
    w.Speed(0.f);
    w.Buttons(ButtonA);
    Run(w, 1);
    Handler(w, OtherHandler);
    Run(w, 10);
    Handler(w, RunHandler);
    w.Speed(6.f);
    w.Buttons(Steering);
    Run(w, 20);
    Require(w.Speed() == 6.f, "A pressed standing still sprinted");
    // Too short or too long to be a roll.
    state = {};
    Roll(w, 1);
    Run(w, 5);
    Require(w.Speed() == 6.f, "a blip sprinted");
    state = {};
    Roll(w, 60);
    Run(w, 5);
    Require(w.Speed() == 6.f, "a long action (talking) sprinted");
    // A bonk reverses his speed: no sprint.
    state = {};
    Handler(w, RunHandler);
    w.Buttons(Steer);
    Run(w, 2);
    w.Buttons(Steering);
    Run(w, 1);
    Handler(w, RollHandler);
    Run(w, 6);
    w.Speed(-6.f);
    Handler(w, OtherHandler);
    Run(w, 1);
    w.Speed(6.f);
    Handler(w, RunHandler);
    Run(w, 20);
    Require(w.Speed() == 6.f, "a bonk sprinted");
    // Returning to a different running state (sword drawn or sheathed) still counts.
    state = {};
    w.Speed(6.f);
    Roll(w, 12, OtherHandler);
    Require(w.Speed() == 9.f, "roll into another running state didn't sprint");

    // Only human and Fierce Deity Link; Goron, Zora and Deku moves are their own.
    for (U32 form : {1u, 2u, 3u}) {
        state = {};
        w.Speed(6.f);
        w.m.words[Player + 0x1fc] = form << 24;
        Roll(w);
        Run(w, 5);
        Require(w.Speed() == 6.f, "a transformation sprinted");
    }
    w.m.words[Player + 0x1fc] = 0u << 24; // Fierce Deity
    state = {};
    w.Speed(6.f);
    Roll(w);
    Require(w.Speed() == 9.f, "Fierce Deity didn't sprint");
    w.m.words[Player + 0x1fc] = 4u << 24;

    // Blocked states at the press never arm it.
    for (U32 flag : {0x1u, 0x4u, 0x40u, 0x80u, 0x800u, 0x1000u, 0x2000u, 0x4000u, 0x8000u, 0x20000u,
                     0x40000u, 0x80000u, 0x100000u, 0x200000u, 0x400000u, 0x800000u, 0x4000000u,
                     0x8000000u, 0x10000000u, 0x20000000u}) {
        state = {};
        w.Speed(6.f);
        w.m.words[Player + 0x11db0] = flag;
        Roll(w);
        w.m.words[Player + 0x11db0] = 0;
        Run(w, 3);
        Require(w.Speed() == 6.f, "a blocked state armed the sprint");
    }
    // Not on the ground, outside gameplay, a shuffle: no sprint.
    state = {};
    w.m.words[Player + 0x94] = 0;
    Roll(w);
    w.m.words[Player + 0x94] = 1;
    Run(w, 3);
    Require(w.Speed() == 6.f, "armed in the air");
    state = {};
    w.Speed(2.f);
    Roll(w);
    Run(w, 3);
    Require(w.Speed() == 2.f, "a shuffle turned into a sprint");
    state = {};
    w.Speed(6.f);
    w.m.words[Game + 0x13c] = 0x0302;
    Roll(w);
    w.m.words[Game + 0x13c] = 0x0402;
    Run(w, 3);
    Require(w.Speed() == 6.f, "sprinted outside gameplay");
    // Paused mid-sprint: nothing changes until the game runs again.
    state = {};
    Roll(w);
    w.m.words[Game + 0xaac] = 1;
    w.Speed(7.f);
    Run(w, 3);
    Require(w.Speed() == 7.f, "sprinted while paused");
    w.m.words[Game + 0xaac] = 0;
    Run(w, 1);
    Require(w.Speed() == 9.f, "sprint lost across a pause");
    // L + A is Moon jump's chord when that cheat is on.
    state = {};
    w.Speed(6.f);
    Roll(w, 12, RunHandler, true);
    Run(w, 3, true);
    Require(w.Speed() == 6.f, "sprint fought Moon jump");

    // The slider: x1 is off, x2 doubles, anything else scales between.
    for (const auto& [factor, expected] : {std::pair{1.f, 6.f}, std::pair{2.f, 12.f}, std::pair{1.25f, 7.5f}}) {
        boost = factor;
        state = {};
        w.Speed(6.f);
        Roll(w);
        Require(w.Speed() == expected, "sprint speed slider not applied");
    }
    boost = 1.5f;
    // Capped, whatever speed it starts from.
    state = {};
    w.Speed(19.f);
    Roll(w);
    Require(w.Speed() == MaximumSpeed && MaximumSpeed == 24.f, "sprint not capped");
    enabled = false;
    state = {};
    boost = DefaultBoost;
}
} // namespace

int main() try {
    ClockStopTests();
    SprintTests();
    std::cout << "PASS clock stops and sprint: scenes, stillness, publishing, roll timing, steering, "
                 "forms, states, Moon jump, cap\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL clock stops and sprint: " << e.what() << '\n';
    return 1;
}
