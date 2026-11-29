// Application state. Plain structs and free functions with no window, ImGui
// or operating-system dependency, so every rule here is testable from a
// console binary.
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace dbar::app {

// User zoom range for the settings window, menus and labels. 70% is the
// smallest size at which the default font stays legible.
constexpr float kMinScale = 0.7f;
constexpr float kMaxScale = 2.0f;
constexpr float kScaleStep = 0.1f;

float clamp_scale(float scale);
// Moves one step up (+1) or down (-1) and snaps to the step grid, so repeated
// zooming never drifts into values like 1.2999999.
float step_scale(float scale, int direction);
int scale_percent(float scale);

// Icon edge length in pixels at 100% display scaling. 16 is the smallest icon
// Windows ships; 128 already makes a bar a tenth of a 1080p screen.
constexpr int kMinIconSize = 16;
constexpr int kMaxIconSize = 128;
constexpr int kIconSizeStep = 4;
constexpr int kDefaultIconSize = 40;
constexpr int kMaxSpacing = 32;

// Height of the app names under the icons, in pixels at 100% display scaling.
// Its own setting rather than a share of the interface scale: someone with
// small icons on a large monitor needs big names, and the reverse.
constexpr int kMinLabelSize = 8;
constexpr int kMaxLabelSize = 32;
constexpr int kDefaultLabelSize = 13;
// "Use the theme's text color": always the most readable choice against the
// bar, and it follows a switch between dark and light themes.
constexpr int kLabelColorAuto = -1;
// Separators: the line's thickness in pixels and its length as a share of
// the bar's thickness, both at 100% display scaling.
constexpr int kMinSeparatorSize = 1;
constexpr int kMaxSeparatorSize = 16;
constexpr int kMinSeparatorLength = 10;
constexpr int kMaxSeparatorLength = 100;
// A name wraps once under its icon, then is cut.
constexpr int kMaxLabelLines = 2;

int clamp_icon_size(int size);
int step_icon_size(int size, int direction);

struct IconPreset {
    const char* name;
    int size;
};
constexpr IconPreset kIconPresets[] = {{"Small", 24}, {"Medium", 32}, {"Large", 48}, {"Extra large", 64}, {"Huge", 96}};

enum class Edge { Bottom, Top, Left, Right };
enum class Align { Start, Center, End };
constexpr const char* kEdgeNames[] = {"Bottom", "Top", "Left", "Right"};
constexpr const char* kAlignNames[] = {"Start", "Center", "End"};
inline bool is_vertical(Edge edge) { return edge == Edge::Left || edge == Edge::Right; }

// Everything that survives a restart, apart from the list of apps. Written
// beside the executable so the staged folder carries its own settings.
struct Settings {
    int theme = 0;
    float ui_scale = 1.0f;
    int icon_size = kDefaultIconSize;
    int spacing = 12;              // distance between neighbouring icons, same units as icon_size; 0 = touching
    bool show_labels = false;
    int label_size = kDefaultLabelSize;
    int label_color = kLabelColorAuto; // kLabelColorAuto or 0xRRGGBB
    // Separators have a spacing of their own: the space on each side of the
    // line, independent of the spacing between icons.
    int separator_spacing = 6;
    int separator_size = 2;            // thickness of the line
    int separator_length = 76;         // percent of the bar's thickness
    int separator_color = kLabelColorAuto; // kLabelColorAuto or 0xRRGGBB
    Edge edge = Edge::Bottom;
    Align align = Align::Center;
    int monitor = 0;               // index into the displays, clamped when one is unplugged
    bool always_on_top = true;
    // Registers the bar with Windows the way the taskbar is, so maximized
    // windows stop at its edge instead of sliding underneath.
    bool reserve_space = true;
    bool run_at_startup = false;
    // Mark the icons of apps that currently have a window open.
    bool show_running = true;
    // The star button at the end of the bar that lists favorite folders.
    bool show_favorites = true;
    // The program favorite folders open in, given the folder as its
    // argument. Empty means File Explorer.
    std::string folder_opener;
    bool operator==(const Settings&) const = default;
};

struct BarItem {
    // A folder holds apps of its own and opens them in a second bar. Folders
    // do not nest: a bar that opens a bar that opens a bar is a menu system,
    // and this is a launcher.
    enum class Kind { App, Separator, Folder };
    Kind kind = Kind::App;
    std::string name;
    std::string target;            // file, folder, shortcut or "shell:AppsFolder\<id>"
    std::string arguments;
    std::string start_in;
    std::string icon;              // optional: another file (or "file,index") to take the icon from
    std::vector<BarItem> children; // the apps in a folder; empty for anything else
    // Identity for the session only: widget ids must survive a reorder, and
    // two items may share a name. Never written to disk.
    int uid = 0;
    bool operator==(const BarItem&) const = default;
    // Where the picture comes from: the override if set, else the target.
    const std::string& icon_source() const { return icon.empty() ? target : icon; }
};

// A folder on disk kept one click away: the star button on the bar lists
// them and opens the chosen one in File Explorer. Nothing to do with the
// folders that group apps on the bar.
struct Favorite {
    std::string name;
    std::string path;
    int uid = 0;                   // identity for the session only, as for bar items
    bool operator==(const Favorite&) const = default;
};

std::string serialize_config(const Settings& settings, const std::vector<BarItem>& items);
std::string serialize_config(const Settings& settings, const std::vector<BarItem>& items, const std::vector<Favorite>& favorites);
// key=value lines; "[app]", "[separator]" and "[folder]" start an item whose
// keys follow, and each "[folder.app]" is an app inside the folder before it.
// Unknown keys are skipped so an older build can read a newer file. A
// malformed value fails the whole parse and leaves both outputs untouched,
// because a half-applied file is harder to diagnose than defaults.
bool parse_config(std::string_view text, Settings& settings, std::vector<BarItem>& items, std::string& error);
// Also reads the "[favorite]" sections (name=, path=).
bool parse_config(std::string_view text, Settings& settings, std::vector<BarItem>& items, std::vector<Favorite>& favorites, std::string& error);

// Pixel geometry of the bar for the current settings. The window is sized
// from this and the drawing code lays out with it, so the two cannot disagree.
struct BarMetrics {
    bool vertical = false;
    bool labels = false;           // names are shown
    int icon = 0;                  // icon edge in pixels
    int pad = 0;                   // room for the hover highlight across the bar
    // The spacing setting, exactly: the distance from one icon to the next.
    // Each cell takes half of it on either side of its icon, so cells tile
    // with no dead strip between them and a spacing of zero makes the icons
    // touch.
    int gap = 0;
    int cell_along = 0;            // one app's cell along the bar, names aside
    int cell_cross = 0;            // and across it
    int label_step = 0;            // height of one line of name
    int label_tail = 0;            // breathing room under the last line
    int margin = 0;                // between the cells and the bar's edges
    int separator = 0;             // length a separator takes along the bar: its line plus the space either side
    int separator_line = 0;        // thickness of the line itself
    int thickness = 0;             // the bar's short side
};
// `label_step` is the height in pixels of one line of name, measured by the
// caller from its font and used only when names are shown. Names never widen
// a cell or spread the icons apart: a name too long for its icon wraps.
//
// Where the names go depends on the bar's direction. Across a horizontal bar
// every cell keeps room for the most lines a name may take, so the bar's
// thickness does not depend on what is pinned. Along a vertical bar each cell
// is only as long as its own name needs, so a one-line name leaves no hole
// before the next icon.
BarMetrics bar_metrics(const Settings& settings, float dpi_scale, float label_step);
// Extent of one item along the bar. `label_lines` is how many lines its name
// takes; it only matters on a vertical bar with names shown.
int item_extent(const BarMetrics& metrics, const BarItem& item, int label_lines);
// Extent of all items laid end to end. `label_lines` holds one count per
// item; missing entries count as zero.
int content_extent(const BarMetrics& metrics, const std::vector<BarItem>& items, const std::vector<int>& label_lines);
// Offset along the bar at which the first item starts. `lead` and `trail` are
// the parts of the bar the items must stay out of (edge margin, the buttons at
// the end). Center means centered on the whole bar, as on screen, pulled in
// only as far as the reserved parts force. Content too long for the space
// starts at `lead` and scrolls.
int content_start(Align align, int length, int lead, int trail, int content);

enum class Command {
    None,
    Quit,
    ShowAbout,
    ShowSettings,
    ToggleSettings,
    ZoomIn,
    ZoomOut,
    ZoomReset,
    IconsLarger,
    IconsSmaller,
};

struct LaunchRequest {
    std::string name;
    std::string target;
    std::string arguments;
    std::string start_in;
    bool elevated = false;
    // Bring the app's open window forward instead of starting it again. If
    // the window has gone by the time this is served, the app is started.
    bool switch_to = false;
};

// What a native file dialog was opened for, so its answer lands in the right place.
// Drop is files dragged onto the bar: like AddApps, but always onto the bar
// itself, whatever folder the picker last had open.
enum class Browse { None, AddApps, Drop, EditTarget, EditIcon, AddFavorite, FolderOpener };

struct InstalledApp {
    std::string name;
    std::string target;
};

// The "Add apps" dialog. The list is filled by the platform layer on request.
struct Picker {
    bool open_requested = false;
    bool refresh_requested = false;
    bool loading = false;
    bool loaded = false;
    std::vector<InstalledApp> apps;
    std::string filter;
    int folder_uid = 0;            // where picks go: a folder, or 0 for the bar
};

// The "Edit app" dialog works on a copy so Cancel has nothing to undo.
struct Editor {
    bool open_requested = false;
    int uid = 0;                   // item being edited
    BarItem draft;
};

enum class Page { Apps, Appearance, Behavior };

struct AppState {
    Settings settings;
    std::vector<BarItem> items;
    int next_uid = 1;

    float dpi_scale = 1.0f;        // monitor content scale, separate from user zoom
    int monitor_count = 1;
    // The bar's short side as the interface last computed it; the platform
    // layer sizes the window to match.
    int bar_thickness = 0;

    bool show_settings = false;
    Page page = Page::Apps;

    // One-shot requests the interface consumes on its next frame.
    bool about_requested = false;
    bool quit_requested = false;

    // Requests for the platform layer, drained every frame.
    std::vector<LaunchRequest> launches;
    std::vector<std::string> reveals;
    Browse browse = Browse::None;

    // What was actually started, newest last. Lets the interface and the
    // tests see a launch without asking the operating system.
    std::vector<LaunchRequest> launched;
    // And which apps were brought forward rather than started.
    std::vector<LaunchRequest> switched;

    // Uids of the items whose app has a window open right now. Kept beside
    // the items rather than in them: it changes by itself all day and must
    // not make the saved list look edited.
    std::vector<int> running;

    // The folder whose second bar is showing, or 0.
    int open_folder = 0;

    std::vector<Favorite> favorites;
    bool favorites_open = false;   // the favorites list is showing
    // Moves between the bar and folders asked for while the list was being
    // drawn; carried out once the frame's drawing is done.
    struct Move {
        int uid = 0;
        int folder = 0;            // a folder's uid, 0 for the bar, kNewFolder for a fresh one
        int index = -1;            // for the bar: where on it, or -1 for just after the folder it leaves
    };
    std::vector<Move> moves;

    Picker picker;
    Editor editor;

    std::string error;             // shown in a modal until dismissed
    std::string status;            // last thing that happened, for the settings footer
};

constexpr size_t kLaunchHistoryLimit = 50;
constexpr int kNewFolder = -1;

void apply(AppState& state, Command command);
void set_theme(AppState& state, int theme, int theme_count);
void set_icon_size(AppState& state, int size);

// Item list editing. Indexes out of range are ignored rather than asserted:
// they come from interface events that can race a removal.
void set_items(AppState& state, std::vector<BarItem> items);  // replaces the list, e.g. after loading
int add_item(AppState& state, BarItem item, int index = -1); // returns the new uid
void add_separator(AppState& state, int index = -1);
void remove_item(AppState& state, int index);
void move_item(AppState& state, int from, int to);
int find_item(const AppState& state, int uid);                // index on the bar itself; -1 if gone or inside a folder
bool has_target(const AppState& state, std::string_view target); // on the bar or in any folder
int app_count(const AppState& state);                         // apps and folders on the bar itself

// The same by identity, reaching inside folders, which is what the interface
// has in hand: an icon knows its uid, not where it currently sits.
BarItem* find_any(AppState& state, int uid);
const BarItem* find_any(const AppState& state, int uid);
int parent_folder(const AppState& state, int uid);            // uid of the folder holding it, 0 if none
int add_folder(AppState& state, std::string name, int index = -1); // returns the new uid
int add_app(AppState& state, BarItem item, int folder_uid);   // into a folder, or onto the bar for 0
// Removing a folder puts its apps back on the bar where it stood: taking a
// folder away should never silently take a dozen apps with it.
void remove_uid(AppState& state, int uid);
// Moves an app into a folder, between folders, or (folder_uid 0) back out
// onto the bar: at `bar_index` if one is given (dropped there by hand), else
// just after the folder it was in. False if nothing moved.
bool move_to_folder(AppState& state, int uid, int folder_uid, int bar_index = -1);
void move_child(AppState& state, int folder_uid, int from, int to);
void apply_moves(AppState& state);
// A folder counts as running when anything in it is.
bool folder_running(const AppState& state, const BarItem& folder);

// Starts the item, always: a second window if it is already open.
void request_launch(AppState& state, int index, bool elevated);
// What a plain click means: switch to the app if it has a window open,
// start it if not.
void open_item(AppState& state, int index);
// By identity: apps inside folders have no index on the bar. Opening a
// folder shows or hides its bar.
void launch_uid(AppState& state, int uid, bool elevated);
void open_uid(AppState& state, int uid);
void record_switch(AppState& state, const LaunchRequest& request);
void record_launch(AppState& state, const LaunchRequest& request);

// Favorite folders. A path already in the list is not added twice; a name
// left empty becomes the folder's own name.
void set_favorites(AppState& state, std::vector<Favorite> favorites);
bool add_favorite(AppState& state, std::string path, std::string name = {});
void remove_favorite(AppState& state, int uid);
void move_favorite(AppState& state, int from, int to);
void open_favorite(AppState& state, int uid);

// Opens the "Add apps" dialog with its picks going into a folder, or onto
// the bar for 0.
void request_picker(AppState& state, int folder_uid);
void begin_edit(AppState& state, int index);
void begin_edit_uid(AppState& state, int uid);
// Copies the draft back. False (with a reason) if the draft cannot be saved.
bool commit_edit(AppState& state, std::string& error);

// Files chosen in a native dialog or dropped on the bar, already described
// by the platform layer.
void accept_files(AppState& state, Browse purpose, const std::vector<BarItem>& files);

// What is open on the desktop, as the platform layer saw it: the program
// file behind every ordinary window, and the application id of each window
// that has one (Store apps are known by id, not by a file).
struct RunningSnapshot {
    std::vector<std::string> executables;
    std::vector<std::string> app_ids;
};
// Whether an item's app is among them. `executable` is the program the
// target resolves to, if the platform layer could tell (a "shell:AppsFolder"
// entry for a desktop app resolves to its .exe); empty otherwise.
//
// A program matches by full path, or failing that by file name alone: on
// current Windows several classic programs in System32 are stubs that start
// a packaged copy living somewhere else under the same name.
bool is_running(std::string_view target, std::string_view executable, const RunningSnapshot& snapshot);
bool item_running(const AppState& state, int uid);

// Case-insensitive "every word of the query appears in the name".
bool matches_filter(std::string_view name, std::string_view query);

// A starter set so the first run is not an empty strip.
std::vector<BarItem> default_items(const std::string& windows_directory);

}
