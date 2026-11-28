#pragma once
#include "app/state.h"
#include <filesystem>
#include <string>

struct SDL_Window;

namespace dbar::platform {

// Window, renderer and frame loop. Returns the process exit code.
int run(int argc, char** argv);

// Every runtime path hangs off this, never the working directory, so the
// staged folder works from a shortcut, another drive or a test harness.
std::filesystem::path executable_directory();

std::filesystem::path path_from_utf8(const std::string& text);
std::string path_to_utf8(const std::filesystem::path& path);
bool read_file(const std::filesystem::path& path, std::string& content, std::string& error);
// Writes to a sibling temporary file and renames it over the target, so a
// crash mid-write cannot leave a truncated settings file behind.
bool write_file(const std::filesystem::path& path, const std::string& content, std::string& error);

// Native pieces, implemented per operating system.
namespace host {

enum class Corners { Square, Round, RoundSmall };
// Icon, caption color and corner shape for any top-level window of ours,
// given its native handle. Safe to repeat.
void style_window(void* native_handle, bool dark, Corners corners);

// Where the bar sits. `thickness` is its short side in pixels.
struct Dock {
    app::Edge edge = app::Edge::Bottom;
    int monitor = 0;
    int thickness = 0;
    bool reserve = false;   // claim the strip from the desktop, as the taskbar does
    bool topmost = false;
    bool operator==(const Dock&) const = default;
};
// Moves and sizes the window along its screen edge. Returns the index of the
// monitor actually used (the requested one may have been unplugged).
int dock(SDL_Window* window, const Dock& request);
// Gives any reserved strip back to the desktop. Call before the window dies.
void undock(SDL_Window* window);
// True once after Windows reports that the desktop layout moved under the
// bar (taskbar resized, another docked bar appeared, resolution changed).
bool take_layout_changed();

// False if another DaveBar already holds the desktop: two bars reserving the
// same edge would stack, and both would write the same settings file.
bool claim_single_instance();

// Saves one of our own windows as a BMP, given its native handle. The window
// is asked to draw itself into the picture, so the result holds only this
// application's pixels however the desktop is arranged: never a copy of the
// screen, which could contain anything.
bool save_window(void* native_handle, const std::filesystem::path& file);

}

}
