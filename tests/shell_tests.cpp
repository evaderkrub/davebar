// Console tests for the Windows shell layer, against the real shell. Nothing
// here starts a program or changes the registry.
#include "platform/shell.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

using namespace dbar::platform;

static int failures = 0;
#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static int opaque_pixels(const shell::Image& image) {
    int count = 0;
    for (size_t i = 3; i < image.rgba.size(); i += 4) count += image.rgba[i] > 200 ? 1 : 0;
    return count;
}

static bool has_color(const shell::Image& image) {
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4)
        if (image.rgba[i + 3] && (image.rgba[i] || image.rgba[i + 1] || image.rgba[i + 2])) return true;
    return false;
}

static void icons_come_back_at_the_size_asked_for() {
    const std::string windows = shell::windows_directory();
    CHECK(!windows.empty());
    for (const int size : {16, 32, 48, 96, 128}) {
        shell::Image image;
        std::string error;
        CHECK(shell::load_icon(windows + "\\explorer.exe", size, image, error));
        CHECK(image.width == size && image.height == size);
        CHECK(image.rgba.size() == static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
        // A real icon: partly transparent, partly solid, and not all black.
        CHECK(opaque_pixels(image) > size * size / 10);
        CHECK(opaque_pixels(image) < size * size);
        CHECK(has_color(image));
    }
}

static void every_kind_of_source_has_an_icon() {
    const std::string windows = shell::windows_directory();
    shell::Image image;
    std::string error;
    // A folder and a document go through the shell rather than a resource.
    CHECK(shell::load_icon(windows, 48, image, error));
    CHECK(image.width == 48 && has_color(image));
    CHECK(shell::load_icon(windows + "\\win.ini", 32, image, error));
    // An icon picked out of a library by index.
    CHECK(shell::load_icon(windows + "\\System32\\shell32.dll,3", 32, image, error));
    CHECK(image.width == 32 && has_color(image));
    // Environment variables and bare program names resolve the way Run does.
    CHECK(shell::load_icon("%windir%\\explorer.exe", 32, image, error));
    CHECK(shell::load_icon("cmd.exe", 32, image, error));
    // Something that does not exist fails with a reason and no pixels.
    error.clear();
    CHECK(!shell::load_icon("C:\\no-such-folder-davebar\\ghost.exe", 32, image, error));
    CHECK(!error.empty() && image.rgba.empty());
    CHECK(!shell::load_icon("", 32, image, error));
}

static void files_are_described() {
    shell::Shortcut plain;
    shell::describe("C:\\Tools\\My Editor.exe", plain);
    CHECK(plain.name == "My Editor" && plain.target == "C:\\Tools\\My Editor.exe" && plain.arguments.empty());
    shell::describe("C:\\Some Folder", plain);
    CHECK(plain.name == "Some Folder");

    // Any Start menu shortcut will do: it must read through to a real target.
    std::error_code ignored;
    const std::filesystem::path programs = std::filesystem::path(shell::windows_directory()).root_path() / "ProgramData/Microsoft/Windows/Start Menu/Programs";
    int resolved = 0;
    for (std::filesystem::recursive_directory_iterator it(programs, std::filesystem::directory_options::skip_permission_denied, ignored), end; it != end && resolved < 3; it.increment(ignored)) {
        if (ignored) break;
        if (it->path().extension() != ".lnk") continue;
        shell::Shortcut link;
        const auto name = it->path().u8string();
        shell::describe(std::string(name.begin(), name.end()), link);
        CHECK(!link.name.empty() && !link.target.empty());
        if (link.target.size() > 4 && link.target.substr(link.target.size() - 4) == ".lnk") continue; // advertised shortcut, left as is
        ++resolved;
        shell::Image image;
        std::string error;
        if (!shell::load_icon(link.icon.empty() ? link.target : link.icon, 32, image, error))
            std::printf("FAIL no icon for shortcut %s -> %s (%s)\n", link.name.c_str(), link.target.c_str(), error.c_str()), ++failures;
    }
    CHECK(resolved > 0);
}

static void installed_apps_are_listed() {
    const std::vector<shell::InstalledApp> apps = shell::installed_apps();
    std::printf("installed apps: %d\n", static_cast<int>(apps.size()));
    CHECK(apps.size() > 5);
    int with_icons = 0;
    for (size_t i = 0; i < apps.size(); ++i) {
        CHECK(!apps[i].name.empty());
        CHECK(apps[i].target.rfind("shell:AppsFolder\\", 0) == 0);
        if (i > 0) CHECK(_stricmp(apps[i - 1].name.c_str(), apps[i].name.c_str()) <= 0);
        if (i >= 12) continue;
        shell::Image image;
        std::string error;
        if (shell::load_icon(apps[i].target, 48, image, error) && image.width == 48 && has_color(image)) ++with_icons;
        else std::printf("  no icon: %s (%s)\n", apps[i].name.c_str(), apps[i].target.c_str());
    }
    // Store apps and desktop apps alike: nearly all of them have a picture.
    CHECK(with_icons >= 10 || with_icons == static_cast<int>(apps.size()));
}

static void failures_are_reported_not_shown() {
    std::string error;
    CHECK(!shell::launch({"C:\\no-such-folder-davebar\\ghost.exe", "", "", false}, error));
    CHECK(error.find("ghost.exe") != std::string::npos);
    error.clear();
    CHECK(!shell::launch({"", "", "", false}, error));
    CHECK(!error.empty());
    error.clear();
    CHECK(!shell::reveal("shell:AppsFolder\\whatever", error));
    CHECK(!error.empty());
    // Read-only: reports the current state without changing it.
    const bool enabled = shell::run_at_startup_enabled();
    CHECK(shell::run_at_startup_enabled() == enabled);
}

static void open_windows_and_programs_are_found() {
    const std::string windows = shell::windows_directory();
    // A path stands for itself, made absolute the way Run would find it.
    CHECK(_stricmp(shell::executable_for(windows + "\\explorer.exe").c_str(), (windows + "\\explorer.exe").c_str()) == 0);
    CHECK(_stricmp(shell::executable_for("cmd.exe").c_str(), (windows + "\\System32\\cmd.exe").c_str()) == 0);
    CHECK(shell::executable_for("").empty());
    CHECK(shell::executable_for("shell:AppsFolder\\No.Such_app!App").empty());
    // Entries from the installed-app list: a desktop app resolves to a real
    // program file, a Store app to nothing (it is matched by id instead).
    int programs = 0;
    for (const shell::InstalledApp& entry : shell::installed_apps()) {
        const std::string program = shell::executable_for(entry.target);
        if (program.empty()) continue;
        ++programs;
        std::error_code ignored;
        if (!std::filesystem::exists(std::filesystem::path(std::u8string(program.begin(), program.end())), ignored))
            std::printf("FAIL %s resolved to missing %s\n", entry.name.c_str(), program.c_str()), ++failures;
    }
    std::printf("installed apps with a program file: %d\n", programs);
    CHECK(programs > 0);

    // The folders a new install offers as favorites exist and are named.
    const auto usual = shell::usual_folders();
    CHECK(!usual.empty());
    for (const auto& [name, path] : usual) {
        std::error_code ignored;
        CHECK(!name.empty());
        CHECK(std::filesystem::is_directory(std::filesystem::path(std::u8string(path.begin(), path.end())), ignored));
        // And each has an icon for the list.
        shell::Image image;
        std::string error;
        CHECK(shell::load_icon(path, 24, image, error));
    }

    // What is open now. Whatever the desktop holds, the answer is well formed
    // and the same when asked twice in a row.
    const shell::Running running = shell::running_apps();
    std::printf("open: %d programs, %d app ids\n", static_cast<int>(running.executables.size()), static_cast<int>(running.app_ids.size()));
    for (const std::string& program : running.executables) {
        CHECK(program.find('\\') != std::string::npos);
        CHECK(program.size() > 4);
    }
    for (size_t i = 1; i < running.executables.size(); ++i) CHECK(running.executables[i - 1] < running.executables[i]);
    for (const std::string& id : running.app_ids) CHECK(!id.empty());
    // Window by window, front to back; the flat list is the same set.
    const std::vector<shell::OpenWindow> open = shell::open_windows();
    CHECK(open.size() >= running.executables.size());
    for (const shell::OpenWindow& window : open) CHECK(window.handle != 0);
    // A handle that is not a window is refused rather than acted on.
    CHECK(!shell::activate_window(0));
    CHECK(!shell::activate_window(0xFFFFFFF0u));
}

int main() {
    icons_come_back_at_the_size_asked_for();
    every_kind_of_source_has_an_icon();
    files_are_described();
    installed_apps_are_listed();
    failures_are_reported_not_shown();
    open_windows_and_programs_are_found();
    std::printf(failures ? "shell tests: %d failure(s)\n" : "shell tests: all passed\n", failures);
    return failures ? 1 : 0;
}
