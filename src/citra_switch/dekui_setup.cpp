// Copyright 2026 DekUI Switch port contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "citra_switch/dekui_setup.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <system_error>
#include <vector>

#include <json.hpp>

#ifdef __SWITCH__
#include <switch.h> // hardware-accelerated SHA-256
#else
#include "mm3d/qt_compat/qt_compat.h" // portable SHA-256 for host tests
#endif

namespace Dekui {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using Json = nlohmann::json;

constexpr const char* kMarker = ".dekui-switch-setup.json";
constexpr int kMarkerVersion = 1;
constexpr std::uint32_t kNone = 0xFFFFFFFF;
constexpr std::uint64_t kMaxGameFile = 16 * 1024 * 1024;

// Expanded native message storage, as built by desktop setup. Hashes are the verified
// outputs for the supported game (tools/mm3d/upgrade_game_resources.py).
struct MessageFile {
    const char* name;
    std::uint32_t language;
    const char* sha256;
};
constexpr std::array<MessageFile, 3> kMessages{{
    {"use.gmsg", 2, "70bd72f961a6ff168604249b4c76f893f1cad6fbd9da0290e85f49cd319a1314"},
    {"usf.gmsg", 4, "b848188634a5bf6c9f2cd837102420dbe0a3275d7fd17bbe0057e8dcbd173a77"},
    {"uss.gmsg", 8, "3310a03cf6d67a4ce7c054d7fff2b31fd309fcf966e91610f83ffdd92281a688"},
}};
constexpr const char* kMessageDir = "romfs/message/us/";
#ifdef DEKUI_SETUP_TEST
// Host tests use synthetic message files, so they supply their own output hashes.
const char* g_test_message_hashes[3]{};
#endif

std::string Hex(const std::array<std::uint8_t, 32>& digest) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (const auto b : digest) {
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 15]);
    }
    return out;
}

class Sha256 {
public:
#ifdef __SWITCH__
    Sha256() { sha256ContextCreate(&ctx); }
    void Update(const void* data, std::size_t size) { sha256ContextUpdate(&ctx, data, size); }
    std::string HexDigest() {
        std::array<std::uint8_t, 32> out{};
        sha256ContextGetHash(&ctx, out.data());
        return Hex(out);
    }

private:
    Sha256Context ctx{};
#else
    void Update(const void* data, std::size_t size) {
        sha.Add(static_cast<const unsigned char*>(data), size);
    }
    std::string HexDigest() {
        const auto d = sha.Finish();
        std::array<std::uint8_t, 32> out{};
        std::copy(d.begin(), d.end(), out.begin());
        return Hex(out);
    }

private:
    QtCompat::detail::Sha256 sha;
#endif
};

std::string HashOf(const Bytes& data) {
    Sha256 h;
    h.Update(data.data(), data.size());
    return h.HexDigest();
}

class Reader {
public:
    explicit Reader(const std::string& path) : file{std::fopen(path.c_str(), "rb")} {
        if (file && std::fseek(file, 0, SEEK_END) == 0) {
            const long end = std::ftell(file);
            size = end > 0 ? static_cast<std::uint64_t>(end) : 0;
        }
    }
    ~Reader() {
        if (file) std::fclose(file);
    }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    bool Ok() const { return file != nullptr; }
    std::uint64_t Size() const { return size; }
    bool Read(std::uint64_t at, void* out, std::size_t count) {
        if (!file || at > size || count > size - at) return false;
        if (std::fseek(file, static_cast<long>(at), SEEK_SET) != 0) return false;
        return std::fread(out, 1, count, file) == count;
    }
    std::optional<Bytes> Bytes_(std::uint64_t at, std::size_t count) {
        Bytes out(count);
        if (!Read(at, out.data(), count)) return std::nullopt;
        return out;
    }
    std::optional<std::uint32_t> U32(std::uint64_t at) {
        std::uint8_t b[4];
        if (!Read(at, b, 4)) return std::nullopt;
        return std::uint32_t{b[0]} | std::uint32_t{b[1]} << 8 | std::uint32_t{b[2]} << 16 |
               std::uint32_t{b[3]} << 24;
    }
    bool Magic(std::uint64_t at, const char* magic) {
        char b[4];
        return Read(at, b, 4) && std::memcmp(b, magic, 4) == 0;
    }

private:
    std::FILE* file{};
    std::uint64_t size{};
};

std::uint32_t LE32(const std::uint8_t* p) {
    return std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 |
           std::uint32_t{p[3]} << 24;
}
std::uint64_t LE64(const std::uint8_t* p) { return LE32(p) | std::uint64_t{LE32(p + 4)} << 32; }
std::uint16_t LE16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
void PutLE32(std::uint8_t* p, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}

std::optional<Bytes> ReadWhole(const fs::path& path) {
    Reader r(path.string());
    if (!r.Ok()) return std::nullopt;
    return r.Bytes_(0, static_cast<std::size_t>(r.Size()));
}

std::optional<Json> ReadJson(const fs::path& path) {
    const auto bytes = ReadWhole(path);
    if (!bytes) return std::nullopt;
    Json j = Json::parse(bytes->begin(), bytes->end(), nullptr, false);
    if (j.is_discarded()) return std::nullopt;
    return j;
}

// create_directories() can try to mkdir a Horizon device root ("sdmc:"); walk it ourselves.
bool MakeDirs(const std::string& path) {
    std::error_code ec;
    if (path.empty() || fs::is_directory(path, ec)) return !path.empty();
    std::string built;
    std::size_t start = 0;
    if (const auto c = path.find(":/"); c != std::string::npos && path.find('/') == c + 1) {
        built = path.substr(0, c + 2);
        start = c + 2;
    } else if (path.front() == '/') {
        built = "/";
        start = 1;
    }
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const auto part = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!part.empty()) {
            if (!built.empty() && built.back() != '/') built += '/';
            built += part;
            if (!fs::is_directory(built, ec)) {
                ec.clear();
                fs::create_directory(built, ec);
                if (ec && !fs::is_directory(built, ec)) return false;
            }
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return fs::is_directory(path, ec);
}

// Writes next to the target and moves it into place, so a crash never leaves a partial file.
bool WriteFile(const fs::path& path, const void* data, std::size_t size, std::string& error) {
    std::error_code ec;
    if (!MakeDirs(path.parent_path().generic_string())) {
        error = "Couldn't create " + path.parent_path().string();
        return false;
    }
    fs::path temp = path;
    temp += ".tmp";
    std::FILE* f = std::fopen(temp.string().c_str(), "wb");
    if (!f) {
        error = "Couldn't write " + path.string() + " (is the SD card full or read-only?)";
        return false;
    }
    const bool wrote = size == 0 || std::fwrite(data, 1, size, f) == size;
    const bool flushed = std::fflush(f) == 0;
    const bool closed = std::fclose(f) == 0;
    if (!wrote || !flushed || !closed) {
        fs::remove(temp, ec);
        error = "Couldn't write " + path.string() + " (is the SD card full?)";
        return false;
    }
    fs::rename(temp, path, ec);
    if (ec) {
        // FAT may refuse to rename over a file.
        fs::remove(path, ec);
        ec.clear();
        fs::rename(temp, path, ec);
    }
    if (ec) {
        fs::remove(temp, ec);
        error = "Couldn't save " + path.string();
        return false;
    }
    return true;
}
bool WriteFile(const fs::path& path, const Bytes& data, std::string& error) {
    return WriteFile(path, data.data(), data.size(), error);
}

// Rejects absolute paths and parent references in names that come from asset manifests.
bool SafeRelative(const std::string& rel) {
    if (rel.empty() || rel.front() == '/' || rel.find(':') != std::string::npos) return false;
    std::size_t start = 0;
    while (start <= rel.size()) {
        const auto end = rel.find('/', start);
        const auto part = rel.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

std::string Utf16ToUtf8(const std::uint8_t* p, std::size_t bytes) {
    std::string out;
    for (std::size_t i = 0; i + 1 < bytes; i += 2) {
        const std::uint32_t c = LE16(p + i);
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (c < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (c >> 12)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    return out;
}

// --- Verified game reading (port of DekuiGameSetup.kt) ---------------------------------

bool ReadGame(const std::string& rom, const Json& expected, const std::set<std::string>& wanted,
              const Progress& progress, std::map<std::string, Bytes>& out, std::string& error) {
    Reader r(rom);
    if (!r.Ok()) {
        error = "Couldn't open the game file.";
        return false;
    }
    if (!r.Magic(0x100, "NCSD")) {
        error = "DekUI needs a decrypted .3ds or .cci game file.";
        return false;
    }
    const auto base_units = r.U32(0x120), length_units = r.U32(0x124);
    if (!base_units || !length_units) {
        error = "The game file is truncated.";
        return false;
    }
    const std::uint64_t base = std::uint64_t{*base_units} * 512;
    const std::uint64_t length = std::uint64_t{*length_units} * 512;
    if (base < 512 || length != expected.value("main_partition_bytes", std::uint64_t{0})) {
        error = "Unsupported game revision. DekUI needs Majora's Mask 3D, USA version 1.1.";
        return false;
    }
    if (!r.Magic(base + 0x100, "NCCH")) {
        error = "The game file's main partition is invalid.";
        return false;
    }
    std::uint8_t flags = 0;
    if (!r.Read(base + 0x18F, &flags, 1) || (flags & 4) == 0) {
        error = "The game file is encrypted. DekUI needs a decrypted .3ds or .cci.";
        return false;
    }

    {
        Sha256 hash;
        std::vector<std::uint8_t> chunk(4 * 1024 * 1024);
        for (std::uint64_t done = 0; done < length;) {
            const auto n = static_cast<std::size_t>(std::min<std::uint64_t>(chunk.size(), length - done));
            if (!r.Read(base + done, chunk.data(), n)) {
                error = "The game file is truncated.";
                return false;
            }
            hash.Update(chunk.data(), n);
            done += n;
            if (progress) progress("Checking your game", 0.85 * static_cast<double>(done) / length);
        }
        if (hash.HexDigest() != expected.value("main_partition_sha256", std::string{})) {
            error = "Unsupported game. DekUI needs a clean decrypted Majora's Mask 3D, USA version "
                    "1.1 (.3ds or .cci).";
            return false;
        }
    }
    if (progress) progress("Reading game files", 0.87);

    const auto romfs_units = r.U32(base + 0x1B0), romfs_size_units = r.U32(base + 0x1B4);
    if (!romfs_units || !romfs_size_units || std::uint64_t{*romfs_size_units} * 512 < 0x1000) {
        error = "The game's file system is invalid.";
        return false;
    }
    const std::uint64_t start = base + std::uint64_t{*romfs_units} * 512 + 0x1000;
    const std::uint64_t romfs_length = std::uint64_t{*romfs_size_units} * 512 - 0x1000;
    const auto rr = [&](std::uint64_t at, std::size_t count) -> std::optional<Bytes> {
        if (at > romfs_length || count > romfs_length - at) return std::nullopt;
        return r.Bytes_(start + at, count);
    };
    const auto header = rr(0, 40);
    if (!header || LE32(header->data()) != 40) {
        error = "Unsupported game file system.";
        return false;
    }
    const std::uint64_t dt = LE32(header->data() + 12);
    const std::uint64_t ft = LE32(header->data() + 28);
    const std::uint64_t payload = LE32(header->data() + 36);

    std::set<std::uint64_t> visited;
    bool bad = false;
    // Returns the directory's next sibling, or kNone.
    std::function<std::uint32_t(std::uint32_t, const std::string&, int)> directory =
        [&](std::uint32_t at, const std::string& parent, int depth) -> std::uint32_t {
        if (bad || depth > 32 || !visited.insert(at).second) {
            bad = true;
            return kNone;
        }
        const auto entry = rr(dt + at, 24);
        if (!entry) { bad = true; return kNone; }
        const std::uint32_t sibling = LE32(entry->data() + 4);
        std::uint32_t child = LE32(entry->data() + 8);
        std::uint32_t file = LE32(entry->data() + 12);
        const std::uint32_t name_size = LE32(entry->data() + 20);
        if (name_size > 1024) { bad = true; return kNone; }
        const auto name = rr(dt + at + 24, name_size);
        if (!name) { bad = true; return kNone; }
        const std::string dir_name = Utf16ToUtf8(name->data(), name->size());
        const std::string path = parent + (dir_name.empty() ? "" : dir_name + "/");
        std::set<std::uint32_t> seen;
        while (file != kNone) {
            if (!seen.insert(file).second) { bad = true; return kNone; }
            const auto f = rr(ft + file, 32);
            if (!f) { bad = true; return kNone; }
            const std::uint64_t offset = LE64(f->data() + 8);
            const std::uint64_t size = LE64(f->data() + 16);
            const std::uint32_t file_name_size = LE32(f->data() + 28);
            if (file_name_size > 1024) { bad = true; return kNone; }
            const auto file_name = rr(ft + file + 32, file_name_size);
            if (!file_name) { bad = true; return kNone; }
            const std::string key =
                "original/romfs/" + path + Utf16ToUtf8(file_name->data(), file_name->size());
            if (wanted.count(key)) {
                if (size > kMaxGameFile || out.count(key)) { bad = true; return kNone; }
                auto data = rr(payload + offset, static_cast<std::size_t>(size));
                if (!data) { bad = true; return kNone; }
                out[key] = std::move(*data);
            }
            file = LE32(f->data() + 4);
        }
        while (child != kNone && !bad) child = directory(child, path, depth + 1);
        return sibling;
    };
    directory(0, "", 0);
    if (bad) {
        error = "The game's file system is damaged.";
        return false;
    }
    for (const auto& key : wanted) {
        if (!out.count(key)) {
            error = "The game is missing files DekUI needs (" + key + ").";
            return false;
        }
    }
    return true;
}

// --- Expanded message storage (port of classic_owl_text.py / classic_localized_text.py) ---

struct GmsgEntry {
    std::size_t at;
    std::uint32_t offset;
    std::uint32_t size;
};

bool ParseGmsg(const Bytes& d, std::uint32_t language, std::map<std::uint16_t, GmsgEntry>& out) {
    static constexpr std::uint8_t magic[8] = {'G', 'M', 'S', 'G', 1, 0, 0, 0};
    if (d.size() < 16 || std::memcmp(d.data(), magic, 8) != 0) return false;
    const std::uint32_t count = LE32(d.data() + 8);
    if (LE32(d.data() + 12) != language || count > 20000 || 16 + std::uint64_t{count} * 20 > d.size())
        return false;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t at = 16 + std::size_t{i} * 20;
        const std::uint16_t id = LE16(d.data() + at);
        const std::uint32_t offset = LE32(d.data() + at + 12), size = LE32(d.data() + at + 16);
        if (offset < 16 + std::uint64_t{count} * 20 || std::uint64_t{offset} + size > d.size() ||
            (offset & 1) || out.count(id))
            return false;
        out[id] = {at, offset, size};
    }
    return true;
}

// Appends each listed entry's payload, zero-padded to its capacity, and repoints the entry.
// The emulator swaps in the longer wording only while the matching option is enabled.
bool ExpandMessages(Bytes& data, std::uint32_t language,
                    const std::vector<std::pair<std::uint16_t, std::size_t>>& growth,
                    bool record_padded_size) {
    std::map<std::uint16_t, GmsgEntry> table;
    if (!ParseGmsg(data, language, table)) return false;
    for (const auto& [id, capacity] : growth) {
        const auto it = table.find(id);
        if (it == table.end()) return false;
        Bytes payload(data.begin() + it->second.offset,
                      data.begin() + it->second.offset + it->second.size);
        if (payload.size() < capacity) payload.resize(capacity, 0);
        if (data.size() & 1) data.push_back(0);
        const auto offset = static_cast<std::uint32_t>(data.size());
        PutLE32(data.data() + it->second.at + 12, offset);
        PutLE32(data.data() + it->second.at + 16,
                static_cast<std::uint32_t>(record_padded_size ? capacity : payload.size()));
        data.insert(data.end(), payload.begin(), payload.end());
    }
    return true;
}

bool BuildMessages(std::map<std::string, Bytes>& sources, std::map<std::string, Bytes>& outputs,
                   std::string& error) {
    for (const auto& m : kMessages) {
        Bytes data = sources.at(std::string("original/romfs/message/us/") + m.name);
        bool ok;
        if (m.language == 2) {
            // English: owl prompt 0x0C01 grows to 1024 bytes (classic_owl_text.py).
            ok = ExpandMessages(data, 2, {{0x0C01, 1024}}, true);
        } else {
            // French/Spanish: owl prompt to 1536 and the Song of Time question to 128 bytes.
            std::map<std::uint16_t, GmsgEntry> table;
            ok = ParseGmsg(data, m.language, table) && table.count(0x0C01) && table.count(0x1B8A) &&
                 LE32(data.data() + table[0x0C01].at + 8) == 0xff0001 &&
                 LE32(data.data() + table[0x1B8A].at + 4) == 0x3fffffff &&
                 ExpandMessages(data, m.language, {{0x0C01, 1536}, {0x1B8A, 128}}, false);
        }
        const char* expected_hash = m.sha256;
#ifdef DEKUI_SETUP_TEST
        if (const char* h = g_test_message_hashes[&m - kMessages.data()]) expected_hash = h;
#endif
        if (!ok || HashOf(data) != expected_hash) {
            error = std::string("Couldn't rebuild the game's text (") + m.name + ").";
            return false;
        }
        outputs[std::string(kMessageDir) + m.name] = std::move(data);
    }
    return true;
}

// --- Recipe reconstruction (port of DekuiGameSetup.kt) -------------------------------

bool ApplyRecipe(const Json& recipe, std::map<std::string, Bytes>& sources,
                 std::map<std::string, Bytes>& outputs, std::string& error) {
    for (const auto& item : recipe.at("files")) {
        const std::string output = item.at("output").get<std::string>();
        const std::string base = item.at("base").get<std::string>();
        const auto size = item.at("size").get<std::uint64_t>();
        if (!SafeRelative(output) || size > kMaxGameFile || !sources.count(base)) {
            error = "DekUI's setup data is damaged; reinstall dekui.nro.";
            return false;
        }
        Bytes data = sources.at(base);
        data.resize(static_cast<std::size_t>(size), 0);
        for (const auto& op : item.at("ops")) {
            const auto at = op.at("at").get<std::uint64_t>();
            if (op.contains("byte")) {
                if (at >= data.size()) { error = "DekUI's setup data is damaged."; return false; }
                data[at] = static_cast<std::uint8_t>(op.at("byte").get<int>());
            } else {
                const auto& from = sources.find(op.at("copy").get<std::string>());
                const auto offset = op.at("offset").get<std::uint64_t>();
                const auto length = op.at("length").get<std::uint64_t>();
                if (from == sources.end() || offset > from->second.size() ||
                    length > from->second.size() - offset || at > data.size() ||
                    length > data.size() - at) {
                    error = "DekUI's setup data is damaged.";
                    return false;
                }
                std::copy_n(from->second.begin() + offset, length, data.begin() + at);
            }
        }
        if (HashOf(data) != item.at("sha256").get<std::string>()) {
            error = "Couldn't rebuild " + output + " from your game.";
            return false;
        }
        outputs[output] = std::move(data);
    }
    return true;
}

std::vector<std::string> ExpectedOutputs(const Json& recipe) {
    std::vector<std::string> out;
    for (const auto& item : recipe.at("files")) out.push_back(item.at("output").get<std::string>());
    for (const auto& m : kMessages) out.push_back(std::string(kMessageDir) + m.name);
    return out;
}

Json MarkerFor(const std::string& rom) {
    std::error_code ec;
    const auto size = fs::file_size(rom, ec);
    const auto time = fs::last_write_time(rom, ec);
    return Json{{"version", kMarkerVersion},
                {"rom", rom},
                {"size", ec ? 0 : static_cast<std::uint64_t>(size)},
                {"mtime", static_cast<std::int64_t>(time.time_since_epoch().count())}};
}

} // namespace

std::optional<std::uint64_t> ReadCartTitleId(const std::string& path) {
    Reader r(path);
    std::uint8_t id[8];
    if (!r.Ok() || !r.Magic(0x100, "NCSD") || !r.Read(0x108, id, 8)) return std::nullopt;
    return LE64(id);
}

GameCheck QuickCheckGame(const std::string& path, std::uint64_t expected_bytes) {
    Reader r(path);
    std::uint8_t id[8];
    if (!r.Ok() || !r.Magic(0x100, "NCSD") || !r.Read(0x108, id, 8) || LE64(id) != kTitleId)
        return GameCheck::OtherGame;
    const auto base_units = r.U32(0x120), length_units = r.U32(0x124);
    if (!base_units || !length_units) return GameCheck::Damaged;
    const std::uint64_t base = std::uint64_t{*base_units} * 512;
    const std::uint64_t length = std::uint64_t{*length_units} * 512;
    if (base < 512 || !r.Magic(base + 0x100, "NCCH")) return GameCheck::Damaged;
    if (expected_bytes != 0 && length != expected_bytes) return GameCheck::WrongRevision;
    std::uint8_t flags = 0;
    if (!r.Read(base + 0x18F, &flags, 1)) return GameCheck::Damaged;
    if ((flags & 4) == 0) return GameCheck::Encrypted;
    if (r.Size() < base + length) return GameCheck::Damaged;
    return GameCheck::Usable;
}

std::uint64_t ExpectedPartitionBytes(const SetupLocations& where) {
    const auto expected = ReadJson(fs::path(where.assets) / "supported-rom.json");
    return expected ? expected->value("main_partition_bytes", std::uint64_t{0}) : 0;
}

bool GameFilesReady(const std::string& rom, const SetupLocations& where) {
    const auto marker = ReadJson(fs::path(where.mods) / kMarker);
    const auto recipe = ReadJson(fs::path(where.assets) / "android-layout-recipe.json");
    if (!marker || !recipe || *marker != MarkerFor(rom)) return false;
    std::error_code ec;
    for (const auto& rel : ExpectedOutputs(*recipe))
        if (!fs::is_regular_file(fs::path(where.mods) / rel, ec)) return false;
    return true;
}

bool EnsureGameFiles(const std::string& rom, const SetupLocations& where, const Progress& progress,
                     std::string& error) {
    if (GameFilesReady(rom, where)) return true;
    try {
        const auto expected = ReadJson(fs::path(where.assets) / "supported-rom.json");
        const auto recipe = ReadJson(fs::path(where.assets) / "android-layout-recipe.json");
        if (!expected || !recipe || !recipe->contains("inputs") || !recipe->contains("files")) {
            error = "DekUI's setup data is missing; reinstall dekui.nro.";
            return false;
        }

        std::set<std::string> wanted;
        for (const auto& [key, _] : recipe->at("inputs").items())
            if (key.rfind("original/", 0) == 0) wanted.insert(key);
        for (const auto& m : kMessages) wanted.insert(std::string("original/romfs/message/us/") + m.name);

        std::map<std::string, Bytes> sources;
        if (!ReadGame(rom, *expected, wanted, progress, sources, error)) return false;

        if (progress) progress("Building DekUI files", 0.9);
        for (const auto& [key, sha] : recipe->at("inputs").items()) {
            if (key.rfind("restoration/", 0) == 0) {
                const std::string rel = key.substr(std::strlen("restoration/"));
                const auto data = SafeRelative(rel)
                                      ? ReadWhole(fs::path(where.assets) / "project-restoration" / rel)
                                      : std::nullopt;
                if (!data) {
                    error = "DekUI's Project Restoration files are missing; reinstall dekui.nro.";
                    return false;
                }
                sources[key] = *data;
            }
            const auto it = sources.find(key);
            if (it == sources.end() || HashOf(it->second) != sha.get<std::string>()) {
                error = "Unexpected game or setup file: " + key;
                return false;
            }
        }

        std::map<std::string, Bytes> outputs;
        if (!ApplyRecipe(*recipe, sources, outputs, error)) return false;
        if (!BuildMessages(sources, outputs, error)) return false;

        if (progress) progress("Saving", 0.97);
        std::error_code ec;
        for (const auto& [rel, data] : outputs) {
            const fs::path target = fs::path(where.mods) / rel;
            if (fs::exists(target, ec)) continue; // keep player edits and earlier installs
            if (!WriteFile(target, data, error)) return false;
        }
        // The notebook editor reads the native layouts from here, like the Android port.
        for (const auto& [key, data] : sources) {
            if (key.rfind("original/romfs/layout/", 0) != 0) continue;
            const fs::path target = fs::path(where.originals) / key.substr(std::strlen("original/"));
            if (fs::exists(target, ec)) continue;
            if (!WriteFile(target, data, error)) return false;
        }
        const std::string marker = MarkerFor(rom).dump(2) + "\n";
        if (!WriteFile(fs::path(where.mods) / kMarker, marker.data(), marker.size(), error)) return false;
        if (progress) progress("Done", 1.0);
        return true;
    } catch (const std::exception& e) {
        error = std::string("DekUI setup failed: ") + e.what();
        return false;
    }
}

bool InstallDefaults(const std::string& from, const std::string& to, std::string& error) {
    std::error_code ec;
    if (!fs::is_directory(from, ec)) {
        error = "DekUI's default settings are missing; reinstall dekui.nro.";
        return false;
    }
    for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        // Prefix stripping rather than fs::relative, which canonicalizes device paths.
        std::string rel_text = it->path().generic_string();
        const std::string root = fs::path(from).generic_string();
        if (rel_text.rfind(root, 0) == 0) rel_text.erase(0, root.size());
        while (!rel_text.empty() && rel_text.front() == '/') rel_text.erase(0, 1);
        const fs::path rel = rel_text;
        const fs::path target = fs::path(to) / rel;
        if (fs::exists(target, ec)) continue; // settings the player changed are kept
        const auto data = ReadWhole(it->path());
        if (!data) {
            error = "Couldn't read " + it->path().string();
            return false;
        }
        if (rel.extension() == ".json" &&
            Json::parse(data->begin(), data->end(), nullptr, false).is_discarded()) {
            error = "Damaged default settings file " + rel.string();
            return false;
        }
        if (!WriteFile(target, *data, error)) return false;
    }
    return true;
}

} // namespace Dekui
