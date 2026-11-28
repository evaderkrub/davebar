// Console tests for application state: no window, no ImGui, no Windows.
#include "app/state.h"
#include <cmath>
#include <cstdio>
#include <string>

using namespace dbar::app;

static int failures = 0;
#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static bool close_to(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static BarItem app_item(const char* name, const char* target) {
    BarItem item;
    item.name = name;
    item.target = target;
    return item;
}

static std::string order(const AppState& state) {
    std::string out;
    for (const BarItem& item : state.items) out += item.kind == BarItem::Kind::Separator ? "|" : item.name;
    return out;
}

static void scale_rules() {
    CHECK(close_to(clamp_scale(1.0f), 1.0f));
    CHECK(close_to(clamp_scale(0.1f), kMinScale));
    CHECK(close_to(clamp_scale(9.0f), kMaxScale));
    CHECK(close_to(clamp_scale(NAN), 1.0f));
    CHECK(close_to(clamp_scale(-2.0f), 1.0f));
    CHECK(close_to(step_scale(1.0f, +1), 1.1f));
    CHECK(close_to(step_scale(kMaxScale, +1), kMaxScale));
    // Off-grid values snap onto the step grid instead of drifting.
    CHECK(close_to(step_scale(1.23f, +1), 1.3f));
    float scale = 1.0f;
    for (int i = 0; i < 7; ++i) scale = step_scale(scale, +1);
    for (int i = 0; i < 7; ++i) scale = step_scale(scale, -1);
    CHECK(scale_percent(scale) == 100);
}

static void icon_size_rules() {
    CHECK(clamp_icon_size(4) == kMinIconSize);
    CHECK(clamp_icon_size(4000) == kMaxIconSize);
    CHECK(clamp_icon_size(48) == 48);
    CHECK(step_icon_size(40, +1) == 44);
    CHECK(step_icon_size(40, -1) == 36);
    // A slider can leave any value; stepping returns to the 4-pixel grid.
    CHECK(step_icon_size(41, +1) == 44);
    CHECK(step_icon_size(41, -1) == 40);
    CHECK(step_icon_size(kMaxIconSize, +1) == kMaxIconSize);
    CHECK(step_icon_size(kMinIconSize, -1) == kMinIconSize);
    AppState state;
    set_icon_size(state, 500);
    CHECK(state.settings.icon_size == kMaxIconSize);
    apply(state, Command::IconsSmaller);
    CHECK(state.settings.icon_size == kMaxIconSize - kIconSizeStep);
    CHECK(state.status == "Icon size 124 px");
    for (const IconPreset& preset : kIconPresets) CHECK(clamp_icon_size(preset.size) == preset.size);
}

static void config_round_trip() {
    Settings original;
    original.theme = 3;
    original.ui_scale = 1.5f;
    original.icon_size = 72;
    original.spacing = 11;
    original.show_labels = true;
    original.label_size = 22;
    original.label_color = 0xFFCC00;
    original.separator_spacing = 17;
    original.separator_size = 5;
    original.separator_length = 40;
    original.separator_color = 0x3366FF;
    original.edge = Edge::Left;
    original.align = Align::End;
    original.monitor = 1;
    original.always_on_top = false;
    original.reserve_space = false;
    original.run_at_startup = true;
    std::vector<BarItem> items;
    items.push_back(app_item("Editor", "C:\\Program Files\\Editor\\editor.exe"));
    items.back().arguments = "--new-window \"C:\\My Notes\"";
    items.back().start_in = "C:\\My Notes";
    items.back().icon = "C:\\Windows\\System32\\shell32.dll,-152";
    items.emplace_back();
    items.back().kind = BarItem::Kind::Separator;
    items.push_back(app_item("Calculator", "shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"));

    Settings loaded;
    std::vector<BarItem> loaded_items;
    std::string error;
    CHECK(parse_config(serialize_config(original, items), loaded, loaded_items, error));
    CHECK(error.empty());
    CHECK(loaded == original);
    CHECK(loaded_items == items);
}

static void config_tolerates_comments_unknown_keys_and_crlf() {
    Settings loaded;
    std::vector<BarItem> items;
    std::string error;
    const char* text = "# saved by a newer build\r\nicon_size = 64\r\nfuture_option=7\r\nedge=TOP\r\n\r\n"
                       "[app]\r\nname=Notes\r\ntarget=C:\\notes.exe\r\nfuture_field=x\r\n"
                       "[plugin]\r\nname=ignored\r\n"
                       "[separator]\r\n[app]\r\ntarget=C:\\b.exe\r\nname=B\r\n";
    CHECK(parse_config(text, loaded, items, error));
    CHECK(loaded.icon_size == 64 && loaded.edge == Edge::Top);
    CHECK(items.size() == 3);
    CHECK(items[0].name == "Notes" && items[0].target == "C:\\notes.exe");
    CHECK(items[1].kind == BarItem::Kind::Separator);
    CHECK(items[2].name == "B");
}

static void config_rejects_bad_values_without_partial_apply() {
    Settings loaded;
    loaded.icon_size = 24;
    std::vector<BarItem> items{app_item("Keep", "keep.exe")};
    std::string error;
    CHECK(!parse_config("icon_size=64\nui_scale_percent=big\n[app]\nname=New\ntarget=new.exe\n", loaded, items, error));
    // Neither the good first line nor the item list may have been applied.
    CHECK(loaded.icon_size == 24);
    CHECK(items.size() == 1 && items[0].name == "Keep");
    CHECK(error.find("line 2") != std::string::npos);
    CHECK(!parse_config("edge=diagonal\n", loaded, items, error));
    CHECK(!parse_config("no equals sign\n", loaded, items, error));
    CHECK(!parse_config("show_labels=maybe\n", loaded, items, error));
    // Out-of-range numbers are clamped, not rejected: they are valid numbers.
    CHECK(parse_config("icon_size=900\nspacing=-5\nui_scale_percent=900\n", loaded, items, error));
    CHECK(loaded.icon_size == kMaxIconSize && loaded.spacing == 0 && close_to(loaded.ui_scale, kMaxScale));
    CHECK(items.empty()); // a file without items means an empty bar
    // Name size clamps like the others; name color is "auto" or #RRGGBB.
    CHECK(parse_config("label_size=500\nlabel_color=#12ab9F\n", loaded, items, error));
    CHECK(loaded.label_size == kMaxLabelSize && loaded.label_color == 0x12AB9F);
    CHECK(parse_config("label_size=1\nlabel_color=AUTO\n", loaded, items, error));
    CHECK(loaded.label_size == kMinLabelSize && loaded.label_color == kLabelColorAuto);
    CHECK(!parse_config("label_color=red\n", loaded, items, error));
    CHECK(!parse_config("label_color=#12345\n", loaded, items, error));
    CHECK(!parse_config("label_color=#12345G\n", loaded, items, error));
    CHECK(!parse_config("label_size=large\n", loaded, items, error));
    CHECK(Settings{}.label_color == kLabelColorAuto && Settings{}.label_size == kDefaultLabelSize);
    CHECK(serialize_config(Settings{}, {}).find("label_color=auto\n") != std::string::npos);
    // Separator settings follow the same rules.
    CHECK(parse_config("separator_spacing=999\nseparator_size=0\nseparator_length=5\nseparator_color=#0a0B0c\n", loaded, items, error));
    CHECK(loaded.separator_spacing == kMaxSpacing && loaded.separator_size == kMinSeparatorSize);
    CHECK(loaded.separator_length == kMinSeparatorLength && loaded.separator_color == 0x0A0B0C);
    CHECK(parse_config("separator_size=99\nseparator_length=400\nseparator_color=auto\n", loaded, items, error));
    CHECK(loaded.separator_size == kMaxSeparatorSize && loaded.separator_length == kMaxSeparatorLength && loaded.separator_color == kLabelColorAuto);
    CHECK(!parse_config("separator_color=blue\n", loaded, items, error));
    CHECK(!parse_config("separator_spacing=wide\n", loaded, items, error));
    CHECK(serialize_config(Settings{}, {}).find("separator_color=auto\n") != std::string::npos);
}

static void bar_geometry() {
    Settings s;
    s.icon_size = 32;
    s.spacing = 6;
    BarMetrics m = bar_metrics(s, 1.0f, 0.0f);
    CHECK(!m.vertical && m.icon == 32 && m.gap == 6);
    // Spacing is the distance from one icon to the next, nothing added: a
    // cell is its icon plus the spacing, and cells sit edge to edge.
    CHECK(m.cell_along == 32 + 6);
    CHECK(m.cell_cross == 32 + 2 * m.pad);
    CHECK(m.thickness == m.cell_cross + 2 * m.margin);
    std::vector<BarItem> pair{app_item("A", "a"), app_item("B", "b")};
    CHECK(content_extent(m, pair, {}) == 2 * 32 + 2 * 6);
    // Zero means zero: the icons touch.
    Settings tight = s;
    tight.spacing = 0;
    const BarMetrics touching = bar_metrics(tight, 1.0f, 0.0f);
    CHECK(touching.cell_along == 32 && content_extent(touching, pair, {}) == 64);
    CHECK(touching.thickness == m.thickness); // spacing never changes the bar's thickness
    // Bigger icons make a thicker bar; that is the whole point of the setting.
    Settings big = s;
    big.icon_size = 96;
    CHECK(bar_metrics(big, 1.0f, 0.0f).thickness > m.thickness + 60);
    // Display scaling multiplies everything.
    const BarMetrics hi = bar_metrics(s, 2.0f, 0.0f);
    CHECK(hi.icon == 64 && hi.gap == 12 && hi.thickness > m.thickness * 2 - 4);

    // Names on a horizontal bar: room for two lines across the bar under
    // every icon, and nothing along it, so the icons stay where they were.
    s.show_labels = true;
    const BarMetrics labelled = bar_metrics(s, 1.0f, 15.0f);
    CHECK(labelled.label_step == 15 && labelled.label_tail == 3);
    CHECK(labelled.cell_cross == m.cell_cross + 2 * 15 + 3 && labelled.cell_along == m.cell_along);
    CHECK(labelled.thickness == labelled.cell_cross + 2 * labelled.margin);
    CHECK(item_extent(labelled, pair[0], 1) == m.cell_along && item_extent(labelled, pair[0], 2) == m.cell_along);
    CHECK(content_extent(labelled, pair, {1, 2}) == content_extent(m, pair, {}));

    // Names on a vertical bar: the bar stays as wide as without them, and
    // each item is only as long as its own name needs, so a short name
    // leaves no hole before the next icon.
    s.edge = Edge::Right;
    const BarMetrics side = bar_metrics(s, 1.0f, 15.0f);
    CHECK(side.vertical && side.cell_cross == m.cell_cross && side.thickness == m.thickness);
    CHECK(item_extent(side, pair[0], 1) == m.cell_along + 15 + 3);
    CHECK(item_extent(side, pair[0], 2) == m.cell_along + 30 + 3);
    CHECK(item_extent(side, pair[0], 9) == m.cell_along + 30 + 3); // never more than two lines
    CHECK(item_extent(side, pair[0], 0) == m.cell_along);
    CHECK(content_extent(side, pair, {1, 2}) == 2 * m.cell_along + 45 + 6);
    Settings tight_side = s;
    tight_side.spacing = 0;
    CHECK(item_extent(bar_metrics(tight_side, 1.0f, 15.0f), pair[0], 1) == 32 + 15 + 3);
    // With names off, a vertical bar ignores line counts altogether.
    s.show_labels = false;
    CHECK(item_extent(bar_metrics(s, 1.0f, 15.0f), pair[0], 2) == m.cell_along);
    // A nonsense scale must not produce a zero-size window.
    CHECK(bar_metrics(s, 0.0f, 0.0f).icon == 32);

    std::vector<BarItem> items{app_item("A", "a"), BarItem{}, app_item("B", "b")};
    items[1].kind = BarItem::Kind::Separator;
    CHECK(content_extent(m, items, {}) == 2 * m.cell_along + m.separator);
    // A separator takes its line plus its own spacing on each side, and the
    // spacing between icons has no say in it.
    Settings sep;
    sep.spacing = 0;
    sep.separator_size = 3;
    sep.separator_spacing = 10;
    const BarMetrics divided = bar_metrics(sep, 1.0f, 0.0f);
    CHECK(divided.separator_line == 3 && divided.separator == 23);
    sep.spacing = 30;
    CHECK(bar_metrics(sep, 1.0f, 0.0f).separator == 23);
    sep.separator_spacing = 0;
    sep.separator_size = 1;
    CHECK(bar_metrics(sep, 1.0f, 0.0f).separator == 1);
    CHECK(bar_metrics(sep, 2.0f, 0.0f).separator == 2);
    sep.separator_size = 500;
    CHECK(bar_metrics(sep, 1.0f, 0.0f).separator_line == kMaxSeparatorSize);
    CHECK(content_extent(m, {}, {}) == 0);
    CHECK(item_extent(side, items[1], 2) == side.separator);

    CHECK(content_start(Align::Start, 1000, 10, 100, 200) == 10);
    CHECK(content_start(Align::Center, 1000, 10, 100, 200) == 400);
    CHECK(content_start(Align::End, 1000, 10, 100, 200) == 700);
    // Centered on the whole bar until the end buttons get in the way.
    CHECK(content_start(Align::Center, 1000, 10, 100, 860) == 40);
    // Too long to fit: starts at the lead margin and scrolls from there.
    CHECK(content_start(Align::Center, 1000, 10, 100, 2000) == 10);
    CHECK(content_start(Align::End, 1000, 10, 100, 2000) == 10);
}

static void item_editing() {
    AppState state;
    const int a = add_item(state, app_item("A", "a.exe"));
    const int b = add_item(state, app_item("B", "b.exe"));
    const int c = add_item(state, app_item("C", "c.exe"));
    CHECK(a != b && b != c && order(state) == "ABC");
    CHECK(state.status == "Added C");
    add_item(state, app_item("X", "x.exe"), 1);
    CHECK(order(state) == "AXBC");
    add_separator(state, 2);
    CHECK(order(state) == "AX|BC" && app_count(state) == 4);

    // Dragging one icon past several keeps everyone else in order.
    move_item(state, 0, 4);
    CHECK(order(state) == "X|BCA");
    move_item(state, 4, 1);
    CHECK(order(state) == "XA|BC");
    move_item(state, 2, 2);
    move_item(state, -1, 2);
    move_item(state, 2, 99);
    CHECK(order(state) == "XA|BC");

    CHECK(find_item(state, b) == 3 && find_item(state, 9999) == -1);
    CHECK(has_target(state, "B.EXE") && !has_target(state, "nope.exe"));
    remove_item(state, 2);
    CHECK(order(state) == "XABC" && state.status == "Removed a separator");
    remove_item(state, 0);
    CHECK(order(state) == "ABC" && state.status == "Removed X");
    remove_item(state, 42);
    CHECK(order(state) == "ABC");

    // Loading replaces the list and hands out fresh, distinct identities.
    set_items(state, {app_item("P", "p"), app_item("Q", "q")});
    CHECK(order(state) == "PQ" && state.items[0].uid != state.items[1].uid && state.items[0].uid != 0);
    CHECK(find_item(state, a) == -1);
}

static void launching() {
    AppState state;
    add_item(state, app_item("Editor", "editor.exe"));
    state.items[0].arguments = "--fast";
    state.items[0].start_in = "C:\\work";
    add_separator(state);
    request_launch(state, 0, false);
    request_launch(state, 0, true);
    request_launch(state, 1, false); // a separator opens nothing
    request_launch(state, 7, false);
    CHECK(state.launches.size() == 2);
    CHECK(state.launches[0].target == "editor.exe" && state.launches[0].arguments == "--fast" && state.launches[0].start_in == "C:\\work");
    CHECK(!state.launches[0].elevated && state.launches[1].elevated);
    for (size_t i = 0; i < kLaunchHistoryLimit + 5; ++i) record_launch(state, state.launches[0]);
    CHECK(state.launched.size() == kLaunchHistoryLimit);
    CHECK(state.status == "Opened Editor");

    // A plain click: start the app if it has no window, switch to it if it
    // has one. Asking for a launch outright always starts another.
    state.launches.clear();
    open_item(state, 0);
    CHECK(state.launches.size() == 1 && !state.launches[0].switch_to && state.launches[0].arguments == "--fast");
    state.running = {state.items[0].uid};
    open_item(state, 0);
    CHECK(state.launches.size() == 2 && state.launches[1].switch_to && !state.launches[1].elevated);
    CHECK(state.launches[1].target == "editor.exe");
    request_launch(state, 0, false);
    CHECK(state.launches.size() == 3 && !state.launches[2].switch_to);
    open_item(state, 1); // a separator
    open_item(state, 9);
    CHECK(state.launches.size() == 3);
    record_switch(state, state.launches[1]);
    CHECK(state.switched.size() == 1 && state.status == "Switched to Editor");
    CHECK(state.launched.size() == kLaunchHistoryLimit); // a switch is not a launch
    for (size_t i = 0; i < kLaunchHistoryLimit + 5; ++i) record_switch(state, state.launches[1]);
    CHECK(state.switched.size() == kLaunchHistoryLimit);
}

static void edit_dialog() {
    AppState state;
    const int uid = add_item(state, app_item("Old", "old.exe"));
    add_item(state, app_item("Other", "other.exe"));
    begin_edit(state, 0);
    CHECK(state.editor.open_requested && state.editor.uid == uid && state.editor.draft.name == "Old");
    std::string error;
    state.editor.draft.name = "   ";
    CHECK(!commit_edit(state, error) && !error.empty());
    CHECK(state.items[0].name == "Old"); // a refused save changes nothing
    state.editor.draft.name = "  New name ";
    state.editor.draft.target = "";
    CHECK(!commit_edit(state, error));
    state.editor.draft.target = "new.exe";
    CHECK(commit_edit(state, error));
    CHECK(state.items[0].name == "New name" && state.items[0].target == "new.exe" && state.items[0].uid == uid);
    CHECK(state.items.size() == 2);

    // Index -1 starts a new item; saving appends it.
    begin_edit(state, -1);
    CHECK(state.editor.uid == 0 && state.editor.draft.name.empty());
    state.editor.draft = app_item("Fresh", "fresh.exe");
    CHECK(commit_edit(state, error));
    CHECK(state.items.size() == 3 && state.items[2].name == "Fresh" && state.items[2].uid != 0);

    // The item vanished while its dialog was open: saving re-adds it.
    begin_edit(state, 1);
    remove_item(state, 1);
    CHECK(commit_edit(state, error));
    CHECK(state.items.size() == 3 && state.items.back().name == "Other");
}

static void files_from_dialogs_and_drops() {
    AppState state;
    add_item(state, app_item("A", "C:\\a.exe"));
    accept_files(state, Browse::AddApps, {app_item("A again", "c:\\A.EXE")});
    CHECK(state.items.size() == 1 && state.status == "A again is already on the bar");
    accept_files(state, Browse::AddApps, {app_item("B", "C:\\b.exe"), app_item("C", "C:\\c.exe")});
    CHECK(order(state) == "ABC" && state.status == "Added 2 items");
    accept_files(state, Browse::AddApps, {});
    CHECK(state.items.size() == 3);

    // Browsing for a target fills the blanks from a shortcut but keeps what
    // the user already typed.
    begin_edit(state, -1);
    state.editor.draft.arguments = "--mine";
    BarItem shortcut = app_item("Tool", "C:\\tool.exe");
    shortcut.arguments = "--theirs";
    shortcut.start_in = "C:\\tools";
    shortcut.icon = "C:\\tool.ico";
    accept_files(state, Browse::EditTarget, {shortcut});
    const BarItem& draft = state.editor.draft;
    CHECK(draft.target == "C:\\tool.exe" && draft.name == "Tool" && draft.arguments == "--mine" && draft.start_in == "C:\\tools" && draft.icon == "C:\\tool.ico");
    accept_files(state, Browse::EditIcon, {app_item("pic", "C:\\pic.ico")});
    CHECK(state.editor.draft.icon == "C:\\pic.ico");
    CHECK(state.items.size() == 3); // none of that touched the bar itself
}

static void running_apps_are_matched() {
    RunningSnapshot open;
    open.executables = {"C:\\Program Files\\Editor\\Editor.exe", "C:\\Program Files\\WindowsApps\\Microsoft.WindowsNotepad_1.0\\Notepad\\Notepad.exe"};
    open.app_ids = {"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"};
    // By full path, whatever the letter case.
    CHECK(is_running("c:\\program files\\editor\\EDITOR.EXE", "", open));
    // By file name when the paths differ: System32's notepad.exe only starts
    // the packaged one, which is what actually owns the window.
    CHECK(is_running("C:\\Windows\\System32\\notepad.exe", "", open));
    CHECK(!is_running("C:\\Windows\\System32\\cmd.exe", "", open));
    CHECK(!is_running("C:\\Tools\\MyEditor.exe", "", open)); // a longer name that merely ends the same
    // Store apps by application id.
    CHECK(is_running("shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", "", open));
    CHECK(is_running("SHELL:appsfolder\\microsoft.windowscalculator_8wekyb3d8bbwe!app", "", open));
    CHECK(!is_running("shell:AppsFolder\\Some.Other_app!App", "", open));
    CHECK(!is_running("shell:AppsFolder\\", "", open));
    // A desktop app picked from the installed list: known by the program
    // the platform layer resolved it to.
    CHECK(is_running("shell:AppsFolder\\{6D809377-6AF0-444B-8957-A3773F02200E}\\Editor\\Editor.exe", "C:\\Program Files\\Editor\\Editor.exe", open));
    CHECK(!is_running("shell:AppsFolder\\{GUID}\\Other\\Other.exe", "C:\\Program Files\\Other\\Other.exe", open));
    CHECK(!is_running("shell:AppsFolder\\{GUID}\\Unresolved.exe", "", open)); // a shell name is not a path
    // Nothing open, nothing running; nothing named, nothing matched.
    CHECK(!is_running("C:\\Program Files\\Editor\\Editor.exe", "", RunningSnapshot{}));
    CHECK(!is_running("", "", open));
    CHECK(!is_running("C:\\Folder\\", "", open));

    AppState state;
    const int a = add_item(state, app_item("A", "a.exe"));
    const int b = add_item(state, app_item("B", "b.exe"));
    CHECK(!item_running(state, a));
    state.running = {b};
    CHECK(item_running(state, b) && !item_running(state, a));
    // Marking an app as running is not an edit to the saved list.
    const std::string before = serialize_config(state.settings, state.items);
    state.running = {a, b};
    CHECK(serialize_config(state.settings, state.items) == before);
    Settings off;
    off.show_running = false;
    Settings loaded;
    std::vector<BarItem> items;
    std::string error;
    CHECK(parse_config(serialize_config(off, {}), loaded, items, error) && !loaded.show_running);
    CHECK(Settings{}.show_running);
    CHECK(!parse_config("show_running=sometimes\n", loaded, items, error));
}

static void filtering() {
    CHECK(matches_filter("Visual Studio Code", ""));
    CHECK(matches_filter("Visual Studio Code", "studio"));
    CHECK(matches_filter("Visual Studio Code", "CODE vis"));
    CHECK(matches_filter("Visual Studio Code", "  code  "));
    CHECK(!matches_filter("Visual Studio Code", "studio 2022"));
    CHECK(!matches_filter("Notepad", "paint"));
}

static void commands_and_defaults() {
    AppState state;
    apply(state, Command::ZoomIn);
    CHECK(close_to(state.settings.ui_scale, 1.1f) && state.status == "Interface scale 110%");
    apply(state, Command::ZoomReset);
    CHECK(close_to(state.settings.ui_scale, 1.0f));
    apply(state, Command::ShowAbout);
    CHECK(state.about_requested);
    apply(state, Command::ToggleSettings);
    CHECK(state.show_settings);
    apply(state, Command::ToggleSettings);
    CHECK(!state.show_settings);
    apply(state, Command::ShowSettings);
    apply(state, Command::ShowSettings);
    CHECK(state.show_settings);
    apply(state, Command::Quit);
    CHECK(state.quit_requested);
    set_theme(state, 99, 5);
    CHECK(state.settings.theme == 4);
    set_theme(state, -3, 5);
    CHECK(state.settings.theme == 0);

    const std::vector<BarItem> starter = default_items("C:\\Windows");
    CHECK(starter.size() >= 3);
    for (const BarItem& item : starter) CHECK(item.kind == BarItem::Kind::App && !item.name.empty() && item.target.rfind("C:\\Windows\\", 0) == 0);
    BarItem with_override = app_item("X", "x.exe");
    CHECK(with_override.icon_source() == "x.exe");
    with_override.icon = "y.ico";
    CHECK(with_override.icon_source() == "y.ico");
}

int main() {
    scale_rules();
    icon_size_rules();
    config_round_trip();
    config_tolerates_comments_unknown_keys_and_crlf();
    config_rejects_bad_values_without_partial_apply();
    bar_geometry();
    item_editing();
    launching();
    edit_dialog();
    files_from_dialogs_and_drops();
    running_apps_are_matched();
    filtering();
    commands_and_defaults();
    std::printf(failures ? "model tests: %d failure(s)\n" : "model tests: all passed\n", failures);
    return failures ? 1 : 0;
}
