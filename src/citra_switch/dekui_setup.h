// Copyright 2026 DekUI Switch port contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// First-launch preparation of DekUI's game files on the console, from the player's own
// decrypted USA v1.1 game. A C++ port of the Android port's recipe reconstruction
// (DekuiGameSetup.kt) plus the desktop setup's expanded message storage
// (tools/mm3d/classic_owl_text.py, classic_localized_text.py). No game data ships with
// the build: every output is rebuilt from the verified game and checked by SHA-256.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace Dekui {

inline constexpr std::uint64_t kTitleId = 0x0004000000125500ULL;

struct SetupLocations {
    std::string assets;    // supported-rom.json, android-layout-recipe.json, project-restoration/
    std::string mods;      // <user>/load/mods/0004000000125500/
    std::string originals; // <user>/config/mm3d-original/
};

// stage is a short human-readable step; fraction runs 0..1 within the whole setup.
using Progress = std::function<void(const char* stage, double fraction)>;

// Title ID from an NCSD (.3ds/.cci) header, or nullopt when the file is not one.
std::optional<std::uint64_t> ReadCartTitleId(const std::string& path);

enum class GameCheck {
    OtherGame,     // not an NCSD image of Majora's Mask 3D (USA)
    Usable,        // headers match the supported dump; the full hash runs at setup
    Encrypted,     // right game, still encrypted
    WrongRevision, // right title, different main partition (another revision)
    Damaged,       // right title, but the file is cut short or its headers are broken
};

// Header-only look at a cartridge dump: a few small reads, no hashing. `expected_bytes` is
// the supported main partition size from supported-rom.json.
GameCheck QuickCheckGame(const std::string& path, std::uint64_t expected_bytes);

// The supported main partition size from supported-rom.json, or 0 when it can't be read.
std::uint64_t ExpectedPartitionBytes(const SetupLocations& where);

// True when the files were built for this exact game file and are all still present.
bool GameFilesReady(const std::string& rom, const SetupLocations& where);

// Verifies the game, then writes any missing DekUI files. Existing files are kept, so
// layouts the player edited survive. Returns false with a readable reason on failure.
bool EnsureGameFiles(const std::string& rom, const SetupLocations& where, const Progress& progress,
                     std::string& error);

// Copies the shipped default settings into `to`, skipping files that already exist.
bool InstallDefaults(const std::string& from, const std::string& to, std::string& error);

} // namespace Dekui
