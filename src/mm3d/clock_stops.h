// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Optional QOL clock stops: time only moves while Link moves, and/or time stands still in
// dungeons. Decided once per game update from the pad hook, then applied by FastTime's
// clock hook as the game's own frozen rate (see FastTime::Hold).

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

#include "mm3d/fast_time.h"

namespace MM3D::ClockStops {
using U32 = std::uint32_t;

inline std::atomic_bool only_while_moving{false};
inline std::atomic_bool in_dungeons{false};

// The same game-state chain the cheats, owl and minimap code read.
constexpr U32 GameContext = 0x72f5c0;
constexpr U32 GameOffset = 0x16c, StateOffset = 0x13c, SceneOffset = 0x148, PlayerOffset = 0x20dc;
constexpr U32 Gameplay = 0x0402;
// Movement smaller than this per game update (in game units) counts as standing still.
constexpr float StillDistance = 0.05f;

// Scene numbers, shared with the N64 game (they match DekUI's own temple list).
inline bool DungeonScene(U32 scene) {
    switch (scene) {
    // Temples and their boss rooms (Stone Tower both ways up).
    case 0x1b: case 0x1f: // Woodfall Temple, Odolwa
    case 0x21: case 0x44: // Snowhead Temple, Goht
    case 0x49: case 0x5f: // Great Bay Temple, Gyorg
    case 0x16: case 0x18: case 0x36: // Stone Tower Temple, inverted, Twinmold
    // Mini-dungeons.
    case 0x14: case 0x23: case 0x3b: // Pirates' Fortress, interior, exterior
    case 0x4b: // Beneath the Well
    case 0x1d: case 0x56: // Ancient Castle of Ikana, Igos du Ikana's lair
    case 0x60: // Secret Shrine
    case 0x27: case 0x28: // Swamp and Oceanside Spider Houses
    case 0x0c: // Beneath the Graveyard
    // The Moon's trials and Majora's lair.
    case 0x2a: case 0x3f: case 0x47: case 0x66: case 0x0b:
        return true;
    default:
        return false;
    }
}

inline bool ValidPointer(U32 p, U32 size = 4) {
    return p >= 0x100000 && p <= 0x40000000u - size && (p & 3) == 0;
}

template <class M> std::optional<U32> Half(M& m, U32 at) {
    const auto word = m.Read(at & ~3u);
    if (!word) return std::nullopt;
    return (*word >> ((at & 2u) * 8u)) & 0xffffu;
}

// The play state while a game is running, or nothing on the title, file select, etc.
template <class M> std::optional<U32> PlayState(M& m) {
    const auto context = m.Read(GameContext);
    if (!context || !ValidPointer(*context, 0x1000)) return std::nullopt;
    const auto game = m.Read(*context + GameOffset);
    if (!game || !ValidPointer(*game, 0x21000)) return std::nullopt;
    const auto state = m.Read(*game + StateOffset);
    if (!state || (*state & 0xffffu) != Gameplay) return std::nullopt;
    return game;
}

// Link's actor (id 0, category player), when there is one.
template <class M> std::optional<U32> Link(M& m, U32 game) {
    const auto player = m.Read(game + PlayerOffset);
    if (!player || !ValidPointer(*player, 0x12000)) return std::nullopt;
    const auto id = m.Read(*player);
    if (!id || (*id & 0xffffff) != 0x020000) return std::nullopt;
    return player;
}

struct Sample {
    bool valid{};
    U32 player{}, scene{};
    float x{}, z{};
};
inline Sample last; // CPU thread only

template <class M> bool ShouldStop(M& m, bool while_moving, bool dungeons) {
    if (!while_moving && !dungeons) {
        last = {};
        return false;
    }
    const auto game = PlayState(m);
    if (!game) {
        last = {};
        return false;
    }
    const U32 scene = Half(m, *game + SceneOffset).value_or(0xffff);
    if (dungeons && DungeonScene(scene)) {
        last = {};
        return true;
    }
    if (!while_moving) return false;

    const auto player = Link(m, *game);
    const auto px = player ? m.Read(*player + 0x24) : std::nullopt;
    const auto pz = player ? m.Read(*player + 0x2c) : std::nullopt;
    if (!px || !pz) {
        last = {};
        return false;
    }
    const float x = std::bit_cast<float>(*px), z = std::bit_cast<float>(*pz);
    if (!std::isfinite(x) || !std::isfinite(z)) {
        last = {};
        return false;
    }
    const Sample now{true, *player, scene, x, z};
    // A new scene or a respawned Link: start measuring, and let this update's time run.
    const bool comparable = last.valid && last.player == now.player && last.scene == now.scene;
    const float dx = x - last.x, dz = z - last.z;
    last = now;
    if (!comparable) return false;
    return dx * dx + dz * dz < StillDistance * StillDistance;
}

// Once per game update (the pad hook).
template <class M> void Update(M& m) {
    FastTime::stopped.store(ShouldStop(m, only_while_moving.load(), in_dungeons.load()));
}

} // namespace MM3D::ClockStops
