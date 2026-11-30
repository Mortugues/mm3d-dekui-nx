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

constexpr U32 Steer = 0x40000000;                       // circle pad up
constexpr U32 Steering = MM3D::Sprint::ButtonA | Steer; // A held while steering

// One game update: the game leaves Link at `speed`, then the hook runs. Returns what the
// hook left him at.
float Step(World& w, float speed, bool moon_jump = false) {
    w.Speed(speed);
    MM3D::Sprint::Update(w.m, moon_jump);
    return w.Speed();
}

// MM3D's per-form table: walk_speed x100 for each FormParamIndex.
void FormTable(World& w, U32 index, U32 walk_speed) {
    using namespace MM3D::Sprint;
    const U32 at = FormParams + index * FormParamSize + WalkSpeedOffset; // upper half of a word
    w.m.words[at & ~3u] = (walk_speed << 16) | 0x1234;
}
void Form(World& w, U32 index) { // Player::form_param_idx, byte 1 of +0x1f8
    w.m.words[Player + 0x1f8] = 0xaa0000cc | (index << 8);
}

void SprintTests() {
    using namespace MM3D::Sprint;
    Require(boost.load() == DefaultBoost && DefaultBoost == 1.25f, "sprint speed default");
    Require(ClampBoost(5.f) == 2.f && ClampBoost(0.5f) == 1.f && ClampBoost(1.6f) == 1.6f &&
                ClampBoost(std::numeric_limits<float>::quiet_NaN()) == DefaultBoost,
            "sprint speed clamp");
    boost = 1.5f; // the cases below were written at x1.5
    World w;
    // FierceDeity, Human, Giant, Deku, Zora, ZoraDiving, Goron, Unknown.
    const U32 walk[8] = {900, 600, 350, 500, 700, 800, 400, 600};
    for (U32 i = 0; i < 8; ++i) FormTable(w, i, walk[i]);
    Form(w, 1); // human
    w.Buttons(Steering);

    enabled = false;
    Require(Step(w, 5.f) == 5.f, "sprint while off");
    enabled = true;

    // Holding A while moving: the form's top speed, times the slider, straight away.
    Require(Step(w, 5.f) == 9.f, "holding A while running didn't sprint");
    Require(Step(w, 1.f) == 9.f, "holding A while walking didn't sprint");
    Require(Step(w, 8.f) == 9.f, "sprint speed not held");
    Require(Step(w, 10.f) == 10.f, "faster native speed (a slope, a roll) cut back");
    // Rolling mid-sprint (A let go, pressed again, the roll keeping its speed) can't stack.
    float rolled = 9.f;
    for (int roll = 0; roll < 6; ++roll) {
        w.Buttons(Steer);
        rolled = Step(w, rolled - 0.04f);
        w.Buttons(Steering);
        for (int i = 0; i < 12; ++i) rolled = Step(w, rolled - 0.04f);
        Require(rolled <= 9.f, "rolling mid-sprint raised the sprint speed");
    }
    Require(rolled == 9.f, "sprint speed not held through the rolls");

    // Every form, from its own top speed.
    for (U32 index : {0u, 2u, 3u, 4u, 6u}) {
        Form(w, index);
        Require(Step(w, 1.f) == float(walk[index]) / 100.f * 1.5f, "a form's top speed not used");
    }
    Form(w, 9); // out of range wraps like the game's own lookup (index % 8)
    Require(Step(w, 1.f) == 9.f, "form index not wrapped");
    Form(w, 1);
    // A table entry that isn't a plausible speed leaves him alone.
    FormTable(w, 7, 0);
    Form(w, 7);
    Require(Step(w, 3.f) == 3.f, "sprinted from a zero top speed");
    FormTable(w, 7, 50000);
    Require(Step(w, 3.f) == 3.f, "sprinted from a nonsense top speed");
    Form(w, 1);

    // Letting go of A or the stick, or standing still: untouched.
    w.Buttons(Steer);
    Require(Step(w, 5.f) == 5.f, "sprint with A released");
    w.Buttons(ButtonA);
    Require(Step(w, 5.f) == 5.f, "sprint without steering");
    w.Buttons(Steering);
    Require(Step(w, 0.f) == 0.f, "sprint standing still");

    // Blocked states: none of these are touched.
    for (U32 flag : {0x1u, 0x4u, 0x40u, 0x80u, 0x800u, 0x1000u, 0x2000u, 0x4000u, 0x8000u, 0x20000u,
                     0x40000u, 0x80000u, 0x100000u, 0x200000u, 0x400000u, 0x800000u, 0x4000000u,
                     0x8000000u, 0x10000000u, 0x20000000u}) {
        w.m.words[Player + 0x11db0] = flag;
        Require(Step(w, 5.f) == 5.f, "sped up in a blocked state");
    }
    w.m.words[Player + 0x11db0] = 0;
    w.m.words[Player + 0x94] = 0;
    Require(Step(w, 5.f) == 5.f, "sped up in the air");
    w.m.words[Player + 0x94] = 1;
    w.m.words[Game + 0xaac] = 1;
    Require(Step(w, 5.f) == 5.f, "sped up while paused");
    w.m.words[Game + 0xaac] = 0;
    w.m.words[Game + 0x13c] = 0x0302;
    Require(Step(w, 5.f) == 5.f, "sped up outside gameplay");
    w.m.words[Game + 0x13c] = 0x0402;
    // L + A is Moon jump's chord when that cheat is on; without it, L doesn't matter.
    w.Buttons(Steering | ButtonL);
    Require(Step(w, 5.f, true) == 5.f, "sprint fought Moon jump");
    Require(Step(w, 5.f, false) == 9.f, "L blocked the sprint without Moon jump");
    w.Buttons(Steering);

    // The slider: x1 is off, x2 doubles, anything else scales between.
    for (const auto& [factor, expected] : {std::pair{1.f, 5.f}, std::pair{2.f, 12.f}, std::pair{1.25f, 7.5f}}) {
        boost = factor;
        Require(Step(w, 5.f) == expected, "sprint speed slider not applied");
    }
    boost = 2.f;
    FormTable(w, 1, 1500);
    Require(Step(w, 5.f) == MaximumSpeed && MaximumSpeed == 24.f, "sprint not capped");
    enabled = false;
    boost = DefaultBoost;
}
} // namespace

int main() try {
    ClockStopTests();
    SprintTests();
    std::cout << "PASS clock stops and sprint: scenes, stillness, publishing, form top speeds, steering, "
                 "forms, states, Moon jump, cap\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL clock stops and sprint: " << e.what() << '\n';
    return 1;
}
