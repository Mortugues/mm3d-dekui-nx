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

void SprintTests() {
    using namespace MM3D::Sprint;
    constexpr U32 Steering = ButtonA | 0x40000000; // A + circle pad up
    Require(boost.load() == DefaultBoost && DefaultBoost == 1.25f, "sprint speed default");
    Require(ClampBoost(5.f) == 2.f && ClampBoost(0.5f) == 1.f && ClampBoost(1.6f) == 1.6f &&
                ClampBoost(std::numeric_limits<float>::quiet_NaN()) == DefaultBoost,
            "sprint speed clamp");
    boost = 1.5f; // the cases below were written at x1.5
    World w;
    state = {};
    enabled = false;
    w.Buttons(Steering);
    Run(w, 30);
    Require(w.Speed() == 6.f, "sprint while off");

    enabled = true;
    state = {};
    Run(w, RollUpdates);
    Require(w.Speed() == 6.f, "sprint before the roll played out");
    Run(w, 1);
    Require(w.Speed() == 9.f, "no sprint after holding A through the roll");
    // The game slows him toward its own target; the sprint holds the speed it began with.
    w.Speed(8.f);
    Run(w, 1);
    Require(w.Speed() == 9.f, "sprint speed not held");
    w.Speed(10.f);
    Run(w, 1);
    Require(w.Speed() == 10.f, "faster native speed (a slope, a roll) cut back");

    // Letting go of the stick hands the speed back at once.
    w.Speed(7.f);
    w.Buttons(ButtonA);
    Run(w, 1);
    Require(w.Speed() == 7.f, "sprint without steering");
    w.Buttons(Steering);
    Run(w, 1);
    Require(w.Speed() == 10.5f, "sprint didn't restart from the new speed after steering again");

    // Releasing A ends it; a new hold has to last through a roll again.
    w.Speed(6.f);
    w.Buttons(0x40000000);
    Run(w, 1);
    w.Buttons(Steering);
    Run(w, RollUpdates);
    Require(w.Speed() == 6.f, "sprint resumed without a new roll");
    Run(w, 1);
    Require(w.Speed() == 9.f, "sprint didn't start after the second roll");

    const auto blocked = [&](auto change, auto undo, const char* message) {
        state = {};
        w.Speed(6.f);
        change();
        Run(w, RollUpdates + 3);
        Require(w.Speed() == 6.f, message);
        undo();
    };
    blocked([&] { w.m.words[Player + 0x1fc] = 1u << 24; },
            [&] { w.m.words[Player + 0x1fc] = 4u << 24; }, "Goron sprinted");
    blocked([&] { w.m.words[Player + 0x1fc] = 2u << 24; },
            [&] { w.m.words[Player + 0x1fc] = 4u << 24; }, "Zora sprinted");
    blocked([&] { w.m.words[Player + 0x1fc] = 3u << 24; },
            [&] { w.m.words[Player + 0x1fc] = 4u << 24; }, "Deku sprinted");
    blocked([&] { w.m.words[Player + 0x94] = 0; }, [&] { w.m.words[Player + 0x94] = 1; },
            "sprinted in the air");
    for (U32 flag : {0x1u, 0x4u, 0x40u, 0x80u, 0x800u, 0x1000u, 0x2000u, 0x4000u, 0x8000u, 0x20000u,
                     0x40000u, 0x80000u, 0x100000u, 0x200000u, 0x400000u, 0x800000u, 0x4000000u, 0x8000000u,
                     0x10000000u, 0x20000000u}) {
        blocked([&] { w.m.words[Player + 0x11db0] = flag; },
                [&] { w.m.words[Player + 0x11db0] = 0; }, "sprinted in a blocked state");
    }
    blocked([&] { w.m.words[Game + 0xaac] = 1; }, [&] { w.m.words[Game + 0xaac] = 0; },
            "sprinted while paused");
    state = {};
    w.Speed(2.f);
    Run(w, RollUpdates + 3);
    Require(w.Speed() == 2.f, "a shuffle turned into a sprint");
    blocked([&] { w.m.words[Game + 0x13c] = 0x0302; }, [&] { w.m.words[Game + 0x13c] = 0x0402; },
            "sprinted outside gameplay");
    // L + A is Moon jump's chord when that cheat is on.
    state = {};
    w.Speed(6.f);
    w.Buttons(Steering | ButtonL);
    Run(w, RollUpdates + 3, true);
    Require(w.Speed() == 6.f, "sprint fought Moon jump");
    Run(w, RollUpdates + 3, false);
    Require(w.Speed() == 9.f, "L blocked the sprint without Moon jump");

    // The slider: x1 is off, x2 doubles, anything else scales between.
    for (const auto& [factor, expected] : {std::pair{1.f, 6.f}, std::pair{2.f, 12.f}, std::pair{1.25f, 7.5f}}) {
        boost = factor;
        state = {};
        w.Speed(6.f);
        w.Buttons(Steering);
        Run(w, RollUpdates + 1);
        Require(w.Speed() == expected, "sprint speed slider not applied");
    }
    boost = 1.5f;
    // Capped, whatever speed it starts from.
    state = {};
    w.Speed(19.f);
    w.Buttons(Steering);
    Run(w, RollUpdates + 1);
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
