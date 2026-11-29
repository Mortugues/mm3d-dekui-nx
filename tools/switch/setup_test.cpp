// Host test for the Switch port's on-console setup, against a synthetic fixture.
#define DEKUI_SETUP_TEST
#include "citra_switch/dekui_setup.cpp"
#include <fstream>
#include <iostream>
#include <iterator>

static int failures = 0;
static void Check(bool ok, const std::string& what) {
    std::cout << (ok ? "  ok   " : "  FAIL ") << what << "\n";
    failures += !ok;
}
static std::string Slurp(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

int main([[maybe_unused]] int argc, char** argv) {
    namespace fs = std::filesystem;
    const fs::path fixture = argv[1], work = argv[2];
    std::ifstream hashes(fixture / "message-hashes.txt");
    static std::string h[3];
    for (auto& line : h) std::getline(hashes, line);
    for (int i = 0; i < 3; ++i) Dekui::g_test_message_hashes[i] = h[i].c_str();

    fs::remove_all(work);
    const Dekui::SetupLocations where{(fixture / "assets").string(), (work / "mods").string(),
                                      (work / "original").string()};
    const std::string rom = (fixture / "game.cci").string();

    Check(Dekui::ReadCartTitleId(rom) == Dekui::kTitleId, "title ID read from NCSD header");
    Check(!Dekui::GameFilesReady(rom, where), "not ready before setup");

    double last = -1;
    bool monotonic = true;
    std::string error;
    const bool ok = Dekui::EnsureGameFiles(rom, where, [&](const char*, double f) {
        monotonic &= f >= last; last = f; }, error);
    Check(ok, "setup succeeds" + (error.empty() ? "" : ": " + error));
    Check(monotonic && last == 1.0, "progress runs 0..1");

    for (fs::recursive_directory_iterator it(fixture / "expected"), end; it != end; ++it) {
        if (!it->is_regular_file()) continue;
        const auto rel = fs::relative(it->path(), fixture / "expected");
        Check(Slurp(it->path()) == Slurp(work / "mods" / rel), "output matches desktop tools: " + rel.string());
    }
    Check(fs::is_regular_file(work / "original/romfs/layout/Joker.gar"), "native layouts kept for the notebook");
    Check(Dekui::GameFilesReady(rom, where), "ready after setup");

    // Player edits survive a re-run; a missing file is rebuilt.
    { std::ofstream(work / "mods/romfs/layout/Joker.gar", std::ios::binary) << "edited"; }
    fs::remove(work / "mods/code.bps");
    Check(!Dekui::GameFilesReady(rom, where), "missing output detected");
    error.clear();
    Check(Dekui::EnsureGameFiles(rom, where, {}, error), "re-run succeeds" + error);
    Check(Slurp(work / "mods/romfs/layout/Joker.gar") == "edited", "edited layout kept");
    Check(Slurp(work / "mods/code.bps") == Slurp(fixture / "expected/code.bps"), "missing file rebuilt");

    // A different or damaged game is refused without writing anything.
    const fs::path bad = work / "bad.cci";
    fs::copy_file(rom, bad);
    { std::fstream f(bad, std::ios::in | std::ios::out | std::ios::binary); f.seekp(0x4000 + 0x300); f.put('X'); }
    const Dekui::SetupLocations other{where.assets, (work / "mods2").string(), (work / "orig2").string()};
    error.clear();
    Check(!Dekui::EnsureGameFiles(bad.string(), other, {}, error) && error.find("Unsupported game") == 0,
          "modified game refused: " + error);
    Check(!fs::exists(work / "mods2"), "nothing written for a refused game");

    { std::fstream f(bad, std::ios::in | std::ios::out | std::ios::binary); f.seekp(0x4000 + 0x18F); f.put('\0'); }
    error.clear();
    Check(!Dekui::EnsureGameFiles(bad.string(), other, {}, error) && error.find("encrypted") != std::string::npos,
          "encrypted game refused: " + error);
    error.clear();
    Check(!Dekui::EnsureGameFiles((fixture / "assets/supported-rom.json").string(), other, {}, error),
          "non-game file refused: " + error);

    // The header-only check the start-up search uses on every candidate file.
    const std::uint64_t bytes = Dekui::ExpectedPartitionBytes(where);
    Check(bytes != 0, "supported partition size read");
    Check(Dekui::QuickCheckGame(rom, bytes) == Dekui::GameCheck::Usable, "quick check: usable dump");
    Check(Dekui::QuickCheckGame(bad.string(), bytes) == Dekui::GameCheck::Encrypted,
          "quick check: encrypted dump");
    Check(Dekui::QuickCheckGame(bad.string(), bytes + 512) == Dekui::GameCheck::WrongRevision,
          "quick check: other revision");
    const fs::path short_copy = work / "short.cci";
    fs::copy_file(rom, short_copy);
    fs::resize_file(short_copy, 0x4000 + 0x200);
    Check(Dekui::QuickCheckGame(short_copy.string(), bytes) == Dekui::GameCheck::Damaged,
          "quick check: cut-short dump");
    const fs::path other_title = work / "other.cci";
    fs::copy_file(rom, other_title);
    { std::fstream f(other_title, std::ios::in | std::ios::out | std::ios::binary); f.seekp(0x108); f.put('\x01'); }
    Check(Dekui::QuickCheckGame(other_title.string(), bytes) == Dekui::GameCheck::OtherGame,
          "quick check: another game");
    Check(Dekui::QuickCheckGame((fixture / "assets/supported-rom.json").string(), bytes) ==
              Dekui::GameCheck::OtherGame,
          "quick check: not a game");

    // Defaults install once and never overwrite.
    const fs::path defaults = work / "defaults", target = work / "config/mm3d-local";
    fs::create_directories(defaults);
    { std::ofstream(defaults / "presentation.json") << "{\"a\":1}"; std::ofstream(defaults / "notebook.json") << "{}"; }
    error.clear();
    Check(Dekui::InstallDefaults(defaults.string(), target.string(), error) &&
          Slurp(target / "presentation.json") == "{\"a\":1}", "defaults installed");
    { std::ofstream(target / "presentation.json") << "{\"mine\":true}"; }
    Check(Dekui::InstallDefaults(defaults.string(), target.string(), error) &&
          Slurp(target / "presentation.json") == "{\"mine\":true}", "existing settings kept");

    std::cout << (failures ? "FAILED\n" : "all setup checks passed\n");
    return failures != 0;
}
