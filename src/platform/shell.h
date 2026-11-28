// Everything DaveBar asks of the Windows shell: icons, launching, shortcuts,
// the list of installed apps and the "run at sign-in" switch. No SDL and no
// ImGui here, so a console test can exercise it without a window.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace dbar::platform::shell {

// 8-bit RGBA, top row first, straight (not premultiplied) alpha: the layout
// the renderer's blend state expects.
struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

// `source` is whatever a bar item points at: an executable, a document, a
// folder, a "shell:AppsFolder\<id>" store app, or "file,index" naming one icon
// inside a resource file. Paths may use %ENVIRONMENT% variables.
bool load_icon(const std::string& source, int size, Image& out, std::string& error);

struct Launch {
    std::string target;
    std::string arguments;
    std::string start_in;
    bool elevated = false;
};
bool launch(const Launch& request, std::string& error);
// Opens Explorer with the target selected.
bool reveal(const std::string& target, std::string& error);

struct Shortcut {
    std::string name;
    std::string target;
    std::string arguments;
    std::string start_in;
    std::string icon;
};
// Turns a picked or dropped file into bar-item fields. A .lnk is read through
// to what it points at, because the shell draws a shortcut's own icon with an
// arrow overlay that has no place on a launcher.
void describe(const std::string& path, Shortcut& out);

struct InstalledApp {
    std::string name;
    std::string target;
};
// Everything in the Start menu's "All apps" list, desktop and store apps
// alike, sorted by name. Slow enough (tens to hundreds of milliseconds) that
// callers run it off the frame loop.
std::vector<InstalledApp> installed_apps();

bool run_at_startup_enabled();
bool set_run_at_startup(bool enabled, std::string& error);

std::string windows_directory();

// The program file a bar target stands for, if it can be told: a path is
// made absolute, and a "shell:AppsFolder" entry for a desktop app gives the
// .exe behind it. Empty for Store apps and anything else with no file.
std::string executable_for(const std::string& target);

// What is open right now: for every ordinary top-level window (the ones
// Alt+Tab would show), the program that owns it and its application id if it
// has one. Safe to call from any thread.
struct Running {
    std::vector<std::string> executables;
    std::vector<std::string> app_ids;
    bool operator==(const Running&) const = default;
};
Running running_apps();

}
