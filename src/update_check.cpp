// "Update available" in the game (issue #129). The check, the note, Help > Update and its
// question are gcn-recomp's (update.h); this file says where this game's releases are, which
// version this folder is, and how Update now starts the update: Play.bat -Update.
//
// The game checks for itself, at startup, because Steam starts build\sfassault.exe directly:
// a player who starts the game from Steam never runs Play.bat, so never sees its check. The
// request is the one Play.bat makes (tools/play.ps1): GitHub's list of this project's
// releases, with no token and nothing from the player's PC.
//
// No check, as with Play.bat:
//   - launcher.txt says check_updates = false (or no, off, 0);
//   - the folder is a Git clone, or has no VERSION.txt (only a release ZIP has one);
//   - the folder is an online test version (VERSION.txt says online-test-<n>). Its tag is not a
//     vX.Y.Z name, so a normal version never sees one. Play.bat looks for a newer test version.
// The player can also turn it off in the menu: Game > Menu > Check for a newer release.
//
// Update now asks first, then starts "Play.bat -Update -WaitPid <this process>" from the
// project folder and quits. Play.bat waits for the game to close, then downloads, checks the
// SHA-256, installs, builds and starts the game again (README, "Update"). Windows only: on
// other systems the menu says to update by hand.
//
// Test hooks (with tools/update_test_server.py): SFASSAULT_UPDATE_API replaces the releases
// list's address, as it does for Play.bat. With it, SFASSAULT_UPDATE_VERSION=vX.Y.Z makes
// any folder count as that release, a Git clone too. GCN_UPDATE_LOG=1 prints what the check
// found; GCN_UPDATE_PRESS=yes presses Update now and answers yes (overlay.h).
#include "update.h"
#include "platform.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

constexpr const char* kReleases = "https://api.github.com/repos/bossman-CT/sfassault-recomp/releases?per_page=20";
constexpr const char* kReleasePage = "https://github.com/bossman-CT/sfassault-recomp/releases";

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string lower(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

// A value from launcher.txt, read as play.ps1 reads it: "key = value", # or ; starts a comment.
std::string launcher_value(const char* key) {
    std::ifstream f("launcher.txt");
    std::string line, found;
    while (std::getline(f, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (lower(trim(line.substr(0, eq))) != key) continue;
        std::string v = line.substr(eq + 1);
        const size_t c = v.find_first_of("#;");
        if (c != std::string::npos) v = v.substr(0, c);
        found = lower(trim(v));
    }
    return found;
}

// "v0.2.0" from VERSION.txt's first line, "sfassault-recomp v0.2.0 (<commit>)".
std::string version_name() {
    std::ifstream f("VERSION.txt");
    std::string line;
    if (!std::getline(f, line)) return "";
    const std::string prefix = "sfassault-recomp ";
    if (line.compare(0, prefix.size(), prefix) != 0) return "";
    std::string v = line.substr(prefix.size());
    return v.substr(0, v.find_first_of(" \t\r"));
}

// A build made after a release ("v0.2.0-3-gabc1234") counts as that release, as in play.ps1.
std::string release_of(const std::string& name) { return name.substr(0, name.find('-')); }

#ifdef _WIN32
// UTF-8 whether u8string() gives std::string (C++17) or std::u8string (C++20).
std::string utf8(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

bool install(bool show_window, std::string& error) {
    std::error_code ec;
    const std::filesystem::path root = std::filesystem::current_path(ec);
    const std::filesystem::path bat = root / "Play.bat";
    if (ec || !std::filesystem::exists(bat, ec)) {
        error = "Play.bat is not in the game's folder. Download the new release from GitHub instead.";
        return false;
    }
    // cmd /s /c drops the outer quotes and keeps the rest as it is, whatever the path holds.
    const std::string cmd = "cmd.exe /d /s /c \"\"" + utf8(bat) + "\" -Update -WaitPid " +
                            std::to_string(plat_process_id()) + "\"";
    if (!plat_spawn(cmd, utf8(root), show_window)) {
        error = "Play.bat did not start. Close the game and run Play.bat -Update.";
        return false;
    }
    return true;
}
#endif

void configure(update::Config& c) {
    c.release_page = kReleasePage;
    const char* test_api = getenv("SFASSAULT_UPDATE_API");
    const char* test_version = getenv("SFASSAULT_UPDATE_VERSION");
    const std::string check = launcher_value("check_updates");
    if (check == "false" || check == "no" || check == "off" || check == "0") {
        c.off_reason = "The update check is off: launcher.txt says check_updates = false.";
        return;
    }
    std::error_code ec;
    const bool clone = std::filesystem::exists(".git", ec) || !std::filesystem::exists("VERSION.txt", ec);
    const std::string name = clone ? "" : version_name();
    std::string version = release_of(name);
    if (test_api && *test_api && test_version && *test_version) version = test_version;
    else if (name.rfind("online-test-", 0) == 0) {
        c.off_reason = "This is " + name + ", an online test version. The game does not look for other versions, "
                       "because you and your friend need the same one. Play.bat says when a newer test version exists. "
                       "For the normal version, download its release ZIP into a new folder.";
        return;
    }
    if (version.empty()) {
        c.off_reason = "This folder is a Git clone or has no VERSION.txt, so the game does not look for new "
                       "releases. Run git pull, or download a release ZIP.";
        return;
    }
    c.version = version;
    c.api = test_api && *test_api ? test_api : kReleases;
#ifdef _WIN32
    c.install = install;
#else
    c.no_install_reason = "Download the new release ZIP from GitHub and build it as before.";
#endif
}

const bool s_installed = [] {
    update::set_config(configure);
    return true;
}();

}  // namespace
