#include "platform/platform.h"
#include "app_info.h"
#include "app/state.h"
#include "platform/gpu.h"
#include "platform/shell.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/workspace.h"
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include <SDL3/SDL.h>
#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <unordered_map>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>
#include <thread>
#ifdef APP_TESTING
#include "imgui_test_engine/imgui_te_engine.h"
#include "imgui_test_engine/imgui_te_exporters.h"
void register_app_tests(ImGuiTestEngine* engine, dbar::app::AppState& state);
void capture_test_frame();
#endif

namespace dbar::platform {

std::filesystem::path path_from_utf8(const std::string& text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }

std::string path_to_utf8(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return std::string(value.begin(), value.end());
}

bool read_file(const std::filesystem::path& path, std::string& content, std::string& error) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) { error = "Could not open " + path_to_utf8(path.filename()) + "."; return false; }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    content = buffer.str();
    return true;
}

bool write_file(const std::filesystem::path& path, const std::string& content, std::string& error) {
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream.write(content.data(), static_cast<std::streamsize>(content.size()));
        stream.close();
        if (!stream) { error = "Could not write " + path_to_utf8(path.filename()) + ". Check that the folder is writable."; return false; }
    }
    std::error_code failed;
    std::filesystem::rename(temporary, path, failed);
    if (failed) { error = "Could not replace " + path_to_utf8(path.filename()) + ": " + failed.message(); return false; }
    return true;
}

namespace {

using Clock = std::chrono::steady_clock;

constexpr const char* kSettingsFile = "settings.ini";
constexpr const char* kLayoutFile = "layout.ini";

// Fonts are read into memory by stream rather than handed to ImGui as a
// path, so the portable folder may sit under a non-ASCII directory.
ImFont* add_font(const std::filesystem::path& file, float size, bool merge_icons) {
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) return nullptr;
    const auto length = stream.tellg();
    if (length <= 0 || length > 16 * 1024 * 1024) return nullptr;
    void* data = IM_ALLOC(static_cast<size_t>(length));
    stream.seekg(0);
    stream.read(static_cast<char*>(data), length);
    if (!stream) { IM_FREE(data); return nullptr; }
    ImFontConfig config;
    config.MergeMode = merge_icons;
    config.PixelSnapH = true;
    static const ImWchar icon_ranges[] = {0xe000, 0xf8ff, 0};
    // Material glyphs sit high against Open Sans; nudge them onto the text baseline.
    if (merge_icons) { config.GlyphMinAdvanceX = size; config.GlyphOffset.y = size * 0.19f; }
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, static_cast<int>(length), size, &config, merge_icons ? icon_ranges : nullptr);
}

bool load_fonts(const std::filesystem::path& base) {
    const auto dir = base / "assets" / "fonts";
    const auto icons = dir / "MaterialIcons-Regular.ttf";
    ui::Fonts fonts;
    // Icons are merged into every proportional face so any label can carry one.
    fonts.regular = add_font(dir / "OpenSans-Regular.ttf", 16.0f, false);
    if (!fonts.regular || !add_font(icons, 16.0f, true)) return false;
    fonts.bold = add_font(dir / "OpenSans-SemiBold.ttf", 16.0f, false);
    if (!fonts.bold || !add_font(icons, 16.0f, true)) return false;
    fonts.italic = add_font(dir / "OpenSans-Italic.ttf", 16.0f, false);
    fonts.mono = add_font(dir / "FiraCode-Regular.ttf", 16.0f, false);
    if (!fonts.italic || !fonts.mono || !add_font(icons, 16.0f, true)) return false;
    ImGui::GetIO().FontDefault = fonts.regular;
    ui::set_fonts(fonts);
    return true;
}

app::BarItem describe(const std::string& path) {
    shell::Shortcut shortcut;
    shell::describe(path, shortcut);
    app::BarItem item;
    item.name = shortcut.name;
    item.target = shortcut.target;
    item.arguments = shortcut.arguments;
    item.start_in = shortcut.start_in;
    item.icon = shortcut.icon;
    return item;
}

// Answers from the native file dialog and the app-list scan arrive on other
// threads; they wait here until the frame loop collects them.
struct Inbox {
    std::mutex mutex;
    std::vector<std::string> files;
    app::Browse purpose = app::Browse::None;
    bool files_ready = false;
    std::vector<app::InstalledApp> apps;
    bool apps_ready = false;
    std::atomic<bool> dialog_open{false};
    shell::Running running;
    bool running_ready = false;
    // The watcher sleeps on this so shutdown does not have to wait out its nap.
    std::condition_variable wake;
    bool stopping = false;
    std::atomic<bool> watching{true};
};

// Dear ImGui creates the secondary windows (settings, menus, tooltips); this
// hook gives each one the app icon, a caption matching the theme and rounded
// corners before it is first shown.
void (*create_platform_window)(ImGuiViewport*) = nullptr;
void style_viewport(ImGuiViewport* viewport) {
    const bool main = viewport == ImGui::GetMainViewport();
    const bool decorated = !(viewport->Flags & ImGuiViewportFlags_NoDecoration);
    const host::Corners corners = main ? host::Corners::Square : decorated ? host::Corners::Round : host::Corners::RoundSmall;
    host::style_window(viewport->PlatformHandleRaw, ui::theme_at(ui::current_theme()).dark, corners);
}
void create_and_style_window(ImGuiViewport* viewport) {
    create_platform_window(viewport);
    style_viewport(viewport);
}

struct Desktop {
    app::AppState state;
    SDL_Window* window = nullptr;
    // Tests and the smoke run must not rearrange the developer's desktop or
    // touch their settings: no reserved strip, no always-on-top, no files, no
    // real launches, no registry.
    bool sandbox = false;
    bool testing = false;
    int smoke_frames = 0;
    int frames = 0;
    int idle_frames = 0;
    int result = 0;
    int styled_theme = -1;
    Clock::time_point start;
    std::filesystem::path base;
    std::string layout_path;

    app::Settings saved_settings;
    std::vector<app::BarItem> saved_items;
    std::vector<app::Favorite> saved_favorites;
    void seed_favorites();
    Clock::time_point last_write{};
    bool startup_applied = false;

    host::Dock docked;
    bool dock_valid = false;
    Clock::time_point dock_wanted_since{};
    host::Dock dock_wanted;

    Inbox inbox;
    std::thread scan;
    // Looks at the desktop's windows every so often, off the frame loop,
    // and speaks up only when the set of open apps has changed, so an idle
    // bar stays asleep.
    std::thread watcher;
    app::RunningSnapshot open_apps;
    std::unordered_map<std::string, std::string> programs; // target -> its program file
    void mark_running();
    const std::string& program_for(const std::string& target);
#ifdef APP_TESTING
    ImGuiTestEngine* engine = nullptr;
#endif

    bool init(int argc, char** argv);
    bool frame();
    void handle(const SDL_Event& event);
    void collect();
    void serve();
    void update_dock();
    void persist(bool force);
    int shutdown();
    void fail(const char* title, const std::string& message);
};

void Desktop::fail(const char* title, const std::string& message) {
    std::fprintf(stderr, "%s: %s\n", title, message.c_str());
    if (!sandbox) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, message.c_str(), window);
}

void SDLCALL files_chosen(void* userdata, const char* const* files, int) {
    Inbox& inbox = *static_cast<Inbox*>(userdata);
    {
        const std::lock_guard lock(inbox.mutex);
        inbox.files.clear();
        for (; files && *files; ++files) inbox.files.emplace_back(*files);
        inbox.files_ready = true;
    }
    inbox.dialog_open = false;
    // The frame loop may be asleep waiting for input; an empty event wakes it.
    SDL_Event wake{};
    wake.type = SDL_EVENT_USER;
    SDL_PushEvent(&wake);
}

bool Desktop::init(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        // A few frames then exit: proves the staged folder starts on a clean machine.
        if (arg == "--smoke") smoke_frames = 10;
    }
#ifdef APP_TESTING
    testing = true;
#endif
    sandbox = testing || smoke_frames > 0;
    if (!sandbox && !host::claim_single_instance()) {
        std::fprintf(stderr, "%s is already running.\n", APP_DISPLAY_NAME);
        return false;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) { fail(APP_DISPLAY_NAME, SDL_GetError()); return false; }
    base = executable_directory();

    bool first_run = true;
    if (!sandbox) {
        std::string text, error;
        std::vector<app::BarItem> items;
        if (read_file(base / kSettingsFile, text, error)) {
            first_run = false;
            std::vector<app::Favorite> favorites;
            if (app::parse_config(text, state.settings, items, favorites, error)) {
                app::set_items(state, std::move(items));
                app::set_favorites(state, std::move(favorites));
                // A file from before favorites existed: start the list off
                // the same way a new install does, once.
                if (text.find("show_favorites=") == std::string::npos) seed_favorites();
            } else {
                state.error = error + " Defaults are in use; the file is rewritten when you change something.";
            }
        }
        // The registry is the truth for this one: the user may have removed
        // the entry in Task Manager since the file was written.
        state.settings.run_at_startup = shell::run_at_startup_enabled();
    }
    if (first_run) {
        app::set_items(state, app::default_items(shell::windows_directory()));
        if (!sandbox) seed_favorites();
        // Someone seeing the bar for the first time needs to know it can be changed.
        state.show_settings = !sandbox;
        state.status.clear();
    }
    state.settings.theme = std::clamp(state.settings.theme, 0, ui::theme_count() - 1);
    saved_settings = state.settings;
    saved_items = state.items;
    saved_favorites = state.favorites;
    startup_applied = state.settings.run_at_startup;

    state.dpi_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (state.dpi_scale <= 0) state.dpi_scale = 1;
    const app::BarMetrics metrics = app::bar_metrics(state.settings, state.dpi_scale, 16.0f * state.dpi_scale);
    state.bar_thickness = metrics.thickness;
    // Utility: the bar must not put a button of its own on the Windows taskbar.
    window = SDL_CreateWindow(APP_DISPLAY_NAME, 800, metrics.thickness, SDL_WINDOW_BORDERLESS | SDL_WINDOW_UTILITY | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!window) { fail(APP_DISPLAY_NAME, SDL_GetError()); SDL_Quit(); return false; }
    std::string error;
    if (!gpu::init(window, error)) { fail(APP_DISPLAY_NAME, error); SDL_DestroyWindow(window); SDL_Quit(); return false; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_ViewportsEnable | ImGuiConfigFlags_NavEnableKeyboard;
    // Nothing but the bar fits in the bar's window, so every other window is
    // its own; merging one in when it happens to overlap would only flicker.
    io.ConfigViewportsNoAutoMerge = true;
    // ImGui would otherwise write imgui.ini into the working directory.
    io.IniFilename = nullptr;
    layout_path = path_to_utf8(base / kLayoutFile);
    if (!sandbox) ImGui::LoadIniSettingsFromDisk(layout_path.c_str());
    if (!load_fonts(base)) {
        fail(APP_DISPLAY_NAME, "Fonts are missing from " + path_to_utf8(base / "assets" / "fonts") + ". Keep the assets folder beside the executable.");
        ImGui::DestroyContext(); gpu::shutdown(); SDL_DestroyWindow(window); SDL_Quit();
        return false;
    }
    ui::apply_appearance_now(state.settings.theme, state.settings.ui_scale, state.dpi_scale);
    ImGui_ImplSDL3_InitForD3D(window);
    gpu::imgui_init();
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    create_platform_window = platform_io.Platform_CreateWindow;
    platform_io.Platform_CreateWindow = create_and_style_window;

    update_dock();
    SDL_ShowWindow(window);
    if (!sandbox) {
        watcher = std::thread([this] {
            shell::Running last;
            bool first = true;
            std::unique_lock lock(inbox.mutex);
            while (!inbox.stopping) {
                if (inbox.watching) {
                    lock.unlock();
                    shell::Running now = shell::running_apps();
                    lock.lock();
                    if (first || !(now == last)) {
                        first = false;
                        last = now;
                        inbox.running = std::move(now);
                        inbox.running_ready = true;
                        SDL_Event event{};
                        event.type = SDL_EVENT_USER;
                        SDL_PushEvent(&event);
                    }
                }
                inbox.wake.wait_for(lock, std::chrono::milliseconds(1500), [this] { return inbox.stopping; });
            }
        });
    }

#ifdef APP_TESTING
    engine = ImGuiTestEngine_CreateContext();
    auto& test_io = ImGuiTestEngine_GetIO(engine);
    test_io.ConfigRunSpeed = ImGuiTestRunSpeed_Fast;
    test_io.ConfigVerboseLevel = ImGuiTestVerboseLevel_Info;
    test_io.ConfigVerboseLevelOnError = ImGuiTestVerboseLevel_Debug;
    test_io.ConfigLogToTTY = true;
    test_io.ConfigBreakOnError = false;
    // The software cursor would otherwise appear in every screenshot.
    test_io.ConfigMouseDrawCursor = std::getenv("APP_TEST_SCREENSHOTS") == nullptr;
    static std::string report;
    report = path_to_utf8(base / "ui-test-results.xml");
    test_io.ExportResultsFilename = report.c_str();
    test_io.ExportResultsFormat = ImGuiTestEngineExportFormat_JUnitXml;
    ImGuiTestEngine_Start(engine, ImGui::GetCurrentContext());
    register_app_tests(engine, state);
    ImGuiTestEngine_QueueTests(engine, ImGuiTestGroup_Tests);
#endif
    start = Clock::now();
    return true;
}

void Desktop::update_dock() {
    host::Dock wanted;
    wanted.edge = state.settings.edge;
    wanted.monitor = state.settings.monitor;
    wanted.thickness = state.bar_thickness;
    wanted.reserve = state.settings.reserve_space && !sandbox;
    wanted.topmost = state.settings.always_on_top && !sandbox;
    const bool moved = host::take_layout_changed();
    if (dock_valid && wanted == docked && !moved) return;
    // Every change to a reserved strip makes Windows re-lay-out all maximized
    // windows. While the size slider is being dragged the thickness changes
    // every frame, so wait for it to settle before telling the system.
    const auto now = Clock::now();
    if (!(wanted == dock_wanted)) { dock_wanted = wanted; dock_wanted_since = now; }
    host::Dock except_thickness = wanted;
    except_thickness.thickness = docked.thickness;
    const bool only_thickness = dock_valid && except_thickness == docked && !moved;
    if (only_thickness && wanted.reserve && now - dock_wanted_since < std::chrono::milliseconds(180)) return;

    const int monitor = host::dock(window, wanted);
    docked = wanted;
    dock_valid = true;
    int count = 0;
    SDL_free(SDL_GetDisplays(&count));
    state.monitor_count = std::max(1, count);
    state.settings.monitor = std::clamp(monitor, 0, state.monitor_count - 1);
    docked.monitor = state.settings.monitor;
    const float scale = SDL_GetWindowDisplayScale(window);
    if (scale > 0) state.dpi_scale = scale;
}

void Desktop::handle(const SDL_Event& event) {
    ImGui_ImplSDL3_ProcessEvent(&event);
    switch (event.type) {
    case SDL_EVENT_QUIT: state.quit_requested = true; break;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        if (event.window.windowID == SDL_GetWindowID(window)) state.quit_requested = true;
        break;
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        if (event.window.windowID == SDL_GetWindowID(window)) state.dpi_scale = SDL_GetWindowDisplayScale(window);
        break;
    case SDL_EVENT_DISPLAY_ADDED:
    case SDL_EVENT_DISPLAY_REMOVED:
    case SDL_EVENT_DISPLAY_MOVED:
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
    case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED:
        dock_valid = false;
        break;
    case SDL_EVENT_DROP_FILE:
        // Dropping onto the bar or the settings window pins the file.
        if (event.drop.data && !sandbox) app::accept_files(state, app::Browse::Drop, {describe(event.drop.data)});
        break;
    default: break;
    }
}

void Desktop::collect() {
    std::vector<std::string> files;
    app::Browse purpose = app::Browse::None;
    {
        const std::lock_guard lock(inbox.mutex);
        if (inbox.files_ready) {
            files = std::move(inbox.files);
            purpose = inbox.purpose;
            inbox.files.clear();
            inbox.files_ready = false;
        }
        if (inbox.apps_ready) {
            state.picker.apps = std::move(inbox.apps);
            state.picker.loading = false;
            state.picker.loaded = true;
            inbox.apps.clear();
            inbox.apps_ready = false;
        }
        if (inbox.running_ready) {
            open_apps.executables = std::move(inbox.running.executables);
            open_apps.app_ids = std::move(inbox.running.app_ids);
            inbox.running = shell::Running{};
            inbox.running_ready = false;
        }
        inbox.watching = state.settings.show_running;
    }
    mark_running();
    if (files.empty()) return;
    std::vector<app::BarItem> described;
    for (const std::string& file : files) described.push_back(describe(file));
    app::accept_files(state, purpose, described);
}

const std::string& Desktop::program_for(const std::string& target) {
    // Asking the shell what a target stands for costs a few milliseconds,
    // so each distinct target is asked about once.
    auto found = programs.find(target);
    if (found == programs.end()) found = programs.emplace(target, shell::executable_for(target)).first;
    return found->second;
}

void Desktop::seed_favorites() {
    for (const auto& [name, path] : shell::usual_folders()) app::add_favorite(state, path, name);
    state.status.clear();
}

void Desktop::mark_running() {
    // Under test the list is whatever the test put there.
    if (sandbox) return;
    state.running.clear();
    if (!state.settings.show_running) return;
    const auto check = [&](const app::BarItem& item) {
        if (item.kind == app::BarItem::Kind::App && app::is_running(item.target, program_for(item.target), open_apps)) state.running.push_back(item.uid);
    };
    for (const app::BarItem& item : state.items) {
        check(item);
        for (const app::BarItem& child : item.children) check(child);
    }
}

void Desktop::serve() {
    for (const app::LaunchRequest& request : state.launches) {
        std::string error;
        if (request.switch_to) {
            // Under test the request is the result: no window is touched.
            bool switched = sandbox;
            if (!sandbox) {
                const std::string program = program_for(request.target);
                // Front to back, so with several windows open the one used
                // most recently is the one that comes forward.
                for (const shell::OpenWindow& open : shell::open_windows()) {
                    app::RunningSnapshot one;
                    one.executables = {open.executable};
                    one.app_ids = open.app_ids;
                    if (!app::is_running(request.target, program, one)) continue;
                    switched = shell::activate_window(open.handle);
                    if (switched) break;
                }
            }
            if (switched) { app::record_switch(state, request); continue; }
            // It closed between the last look and the click: start it.
        }
        // Under test the request is the result: nothing is actually started.
        if (sandbox || shell::launch({request.target, request.arguments, request.start_in, request.elevated}, error)) app::record_launch(state, request);
        else if (!error.empty()) state.error = error;
    }
    state.launches.clear();
    for (const std::string& target : state.reveals) {
        std::string error;
        if (!sandbox && !shell::reveal(target, error)) state.error = error;
    }
    state.reveals.clear();

    if (state.browse != app::Browse::None) {
        const app::Browse purpose = state.browse;
        state.browse = app::Browse::None;
        if (!sandbox && !inbox.dialog_open.exchange(true)) {
            static const SDL_DialogFileFilter apps[] = {{"Apps and shortcuts", "exe;lnk;bat;cmd;com;url;msc"}, {"All files", "*"}};
            static const SDL_DialogFileFilter icons[] = {{"Icons", "ico;exe;dll;lnk"}, {"All files", "*"}};
            { const std::lock_guard lock(inbox.mutex); inbox.purpose = purpose; }
            const bool icon = purpose == app::Browse::EditIcon;
            if (purpose == app::Browse::AddFavorite) SDL_ShowOpenFolderDialog(files_chosen, &inbox, window, nullptr, true);
            else SDL_ShowOpenFileDialog(files_chosen, &inbox, window, icon ? icons : apps, 2, nullptr, purpose == app::Browse::AddApps);
        }
    }

    if (state.picker.refresh_requested) {
        state.picker.refresh_requested = false;
        if (sandbox) {
            // A fixed list keeps the tests independent of what is installed.
            const std::string system = shell::windows_directory() + "\\System32\\";
            state.picker.apps = {{"Character Map", system + "charmap.exe"}, {"Notepad", system + "notepad.exe"}, {"Paint", system + "mspaint.exe"},
                                 {"Registry Editor", shell::windows_directory() + "\\regedit.exe"}};
            state.picker.loaded = true;
        } else if (!state.picker.loading) {
            state.picker.loading = true;
            if (scan.joinable()) scan.join();
            scan = std::thread([this] {
                std::vector<app::InstalledApp> found;
                for (shell::InstalledApp& entry : shell::installed_apps()) found.push_back({std::move(entry.name), std::move(entry.target)});
                {
                    const std::lock_guard lock(inbox.mutex);
                    inbox.apps = std::move(found);
                    inbox.apps_ready = true;
                }
                SDL_Event wake{};
                wake.type = SDL_EVENT_USER;
                SDL_PushEvent(&wake);
            });
        }
    }

    if (!sandbox && state.settings.run_at_startup != startup_applied) {
        std::string error;
        if (!shell::set_run_at_startup(state.settings.run_at_startup, error)) {
            state.error = error;
            state.settings.run_at_startup = startup_applied;
        }
        startup_applied = state.settings.run_at_startup;
    }
}

void Desktop::persist(bool force) {
    if (sandbox) return;
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantSaveIniSettings || force) {
        ImGui::SaveIniSettingsToDisk(layout_path.c_str());
        io.WantSaveIniSettings = false;
    }
    if (state.settings == saved_settings && state.items == saved_items && state.favorites == saved_favorites && !force) return;
    // Written soon after a change so a crash does not lose it, but not on
    // every frame of a slider drag.
    const auto now = Clock::now();
    if (!force && now - last_write < std::chrono::milliseconds(400)) return;
    last_write = now;
    std::string error;
    if (!write_file(base / kSettingsFile, app::serialize_config(state.settings, state.items, state.favorites), error) && state.error.empty() && !force) state.error = error;
    saved_settings = state.settings;
    saved_items = state.items;
    saved_favorites = state.favorites;
}

bool Desktop::frame() {
    // An idle bar should cost nothing. After a stretch with no input and
    // nothing pending, block until something happens instead of redrawing an
    // unchanged strip sixty times a second.
    const bool unsaved = !(state.settings == saved_settings && state.items == saved_items && state.favorites == saved_favorites);
    const bool settled = idle_frames > 90 && !sandbox && !ui::icons::pending() && !state.picker.loading && !unsaved && dock_valid && dock_wanted == docked;
    SDL_Event event;
    if (settled && SDL_WaitEventTimeout(&event, 500)) { handle(event); idle_frames = 0; }
    while (SDL_PollEvent(&event)) { handle(event); idle_frames = 0; }
    ++idle_frames;
    collect();

    // Theme and scale changes requested during the last frame land here,
    // between frames, where replacing the style is safe.
    ui::pump_appearance(state.settings.theme, state.settings.ui_scale, state.dpi_scale);
    if (styled_theme != ui::current_theme()) {
        styled_theme = ui::current_theme();
        for (ImGuiViewport* viewport : ImGui::GetPlatformIO().Viewports) style_viewport(viewport);
    }
    gpu::imgui_new_frame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    ui::draw_workspace(state);
    ImGui::Render();
    const ImVec4 clear = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    // Tests run unthrottled; vsync would make the suite take as long as a person.
    gpu::render(ImGui::GetDrawData(), clear.x, clear.y, clear.z, !testing);
    ++frames;
    if (smoke_frames && frames >= smoke_frames) {
        std::printf("%s smoke run: %d frames rendered\n", APP_NAME, frames);
        return false;
    }
#ifdef APP_TESTING
    capture_test_frame();
    ImGuiTestEngine_PostSwap(engine);
    if (frames > 5 && ImGuiTestEngine_IsTestQueueEmpty(engine)) {
        int total = 0, succeeded = 0;
        ImGuiTestEngine_GetResult(engine, total, succeeded);
        result = total > 0 && total == succeeded ? 0 : 1;
        std::printf("%s UI tests: %d/%d passed\n", APP_NAME, succeeded, total);
        return false;
    }
#endif
    if (testing && Clock::now() - start > std::chrono::seconds(150)) {
        std::printf("%s UI tests: timed out\n", APP_NAME);
        result = 2;
        return false;
    }
    serve();
    update_dock();
    persist(false);
    // Under test, Exit is checked through state; the binary ends when the queue drains.
    return testing || !state.quit_requested;
}

int Desktop::shutdown() {
#ifdef APP_TESTING
    ImGuiTestEngine_Stop(engine);
#endif
    if (scan.joinable()) scan.join();
    {
        const std::lock_guard lock(inbox.mutex);
        inbox.stopping = true;
    }
    inbox.wake.notify_all();
    if (watcher.joinable()) watcher.join();
    persist(true);
    host::undock(window);
    ui::icons::clear();
    gpu::imgui_shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
#ifdef APP_TESTING
    ImGuiTestEngine_DestroyContext(engine);
#endif
    gpu::shutdown();
    SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}

} // namespace

int run(int argc, char** argv) {
    SDL_SetMainReady();
    SDL_SetAppMetadata(APP_DISPLAY_NAME, APP_VERSION, nullptr);
    Desktop desktop;
    if (!desktop.init(argc, argv)) return 1;
    while (desktop.frame()) {}
    return desktop.shutdown();
}

}
