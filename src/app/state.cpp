#include "app/state.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace dbar::app {

float clamp_scale(float scale) {
    if (!std::isfinite(scale) || scale <= 0.0f) return 1.0f;
    return std::clamp(scale, kMinScale, kMaxScale);
}

float step_scale(float scale, int direction) {
    const float steps = std::round(clamp_scale(scale) / kScaleStep) + static_cast<float>(direction);
    return clamp_scale(steps * kScaleStep);
}

int scale_percent(float scale) { return static_cast<int>(std::lround(clamp_scale(scale) * 100.0f)); }

int clamp_icon_size(int size) { return std::clamp(size, kMinIconSize, kMaxIconSize); }

int step_icon_size(int size, int direction) {
    // Snap to the grid first so stepping from an odd slider value such as 41
    // lands on 44 or 40 rather than carrying the odd pixel along forever.
    const int clamped = clamp_icon_size(size);
    const int snapped = direction > 0 ? clamped / kIconSizeStep * kIconSizeStep : (clamped + kIconSizeStep - 1) / kIconSizeStep * kIconSizeStep;
    return clamp_icon_size(snapped + (direction > 0 ? kIconSizeStep : direction < 0 ? -kIconSizeStep : 0));
}

namespace {

std::string_view trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
    return text;
}

bool parse_int(std::string_view text, int& value) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool parse_bool(std::string_view text, bool& value) {
    if (text == "1" || text == "true") { value = true; return true; }
    if (text == "0" || text == "false") { value = false; return true; }
    return false;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool equals_ignore_case(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}

template <size_t N>
bool parse_name(std::string_view text, const char* const (&names)[N], int& index) {
    for (size_t i = 0; i < N; ++i)
        if (equals_ignore_case(text, names[i])) { index = static_cast<int>(i); return true; }
    return false;
}

std::string lowered(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), lower);
    return out;
}

const char* flag(bool value) { return value ? "1" : "0"; }

// Colors are "auto" or #RRGGBB in the file, kLabelColorAuto or 0xRRGGBB in memory.
std::string color_text(int color) {
    if (color == kLabelColorAuto) return "auto";
    char hex[16];
    std::snprintf(hex, sizeof(hex), "#%06X", static_cast<unsigned>(color) & 0xFFFFFFu);
    return hex;
}

bool parse_color(std::string_view text, int& color) {
    if (equals_ignore_case(text, "auto")) { color = kLabelColorAuto; return true; }
    if (text.size() != 7 || text.front() != '#') return false;
    unsigned rgb = 0;
    const std::string_view digits = text.substr(1);
    const auto hex = std::from_chars(digits.data(), digits.data() + digits.size(), rgb, 16);
    if (hex.ec != std::errc{} || hex.ptr != digits.data() + digits.size()) return false;
    color = static_cast<int>(rgb);
    return true;
}

}

std::string serialize_config(const Settings& s, const std::vector<BarItem>& items) {
    std::string out;
    out += "theme=" + std::to_string(s.theme) + "\n";
    // Stored as a whole percentage so the file round-trips exactly.
    out += "ui_scale_percent=" + std::to_string(scale_percent(s.ui_scale)) + "\n";
    out += "icon_size=" + std::to_string(s.icon_size) + "\n";
    out += "spacing=" + std::to_string(s.spacing) + "\n";
    out += std::string("show_labels=") + flag(s.show_labels) + "\n";
    out += "label_size=" + std::to_string(s.label_size) + "\n";
    out += "label_color=" + color_text(s.label_color) + "\n";
    out += "separator_spacing=" + std::to_string(s.separator_spacing) + "\n";
    out += "separator_size=" + std::to_string(s.separator_size) + "\n";
    out += "separator_length=" + std::to_string(s.separator_length) + "\n";
    out += "separator_color=" + color_text(s.separator_color) + "\n";
    out += "edge=" + lowered(kEdgeNames[static_cast<int>(s.edge)]) + "\n";
    out += "align=" + lowered(kAlignNames[static_cast<int>(s.align)]) + "\n";
    out += "monitor=" + std::to_string(s.monitor) + "\n";
    out += std::string("always_on_top=") + flag(s.always_on_top) + "\n";
    out += std::string("reserve_space=") + flag(s.reserve_space) + "\n";
    out += std::string("run_at_startup=") + flag(s.run_at_startup) + "\n";
    out += std::string("show_running=") + flag(s.show_running) + "\n";
    for (const BarItem& item : items) {
        if (item.kind == BarItem::Kind::Separator) { out += "\n[separator]\n"; continue; }
        out += "\n[app]\n";
        out += "name=" + item.name + "\n";
        out += "target=" + item.target + "\n";
        // Optional fields are left out when empty to keep a hand-edited file short.
        if (!item.arguments.empty()) out += "arguments=" + item.arguments + "\n";
        if (!item.start_in.empty()) out += "start_in=" + item.start_in + "\n";
        if (!item.icon.empty()) out += "icon=" + item.icon + "\n";
    }
    return out;
}

bool parse_config(std::string_view text, Settings& settings, std::vector<BarItem>& items, std::string& error) {
    Settings parsed = settings;
    std::vector<BarItem> list;
    BarItem* current = nullptr;
    bool in_unknown_section = false;
    int line_number = 0;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ++line_number;
        if (line.empty() || line.front() == '#') continue;
        const auto fail = [&](const std::string& why) {
            error = "Settings line " + std::to_string(line_number) + ": " + why;
            return false;
        };
        if (line.front() == '[') {
            current = nullptr;
            in_unknown_section = false;
            if (line == "[app]") { list.emplace_back(); current = &list.back(); }
            else if (line == "[separator]") { list.emplace_back(); list.back().kind = BarItem::Kind::Separator; }
            else in_unknown_section = true; // a section from a newer build
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string_view::npos) return fail("expected key=value.");
        const std::string_view key = trim(line.substr(0, equals));
        const std::string_view value = trim(line.substr(equals + 1));
        if (in_unknown_section) continue;
        if (current) {
            if (key == "name") current->name = value;
            else if (key == "target") current->target = value;
            else if (key == "arguments") current->arguments = value;
            else if (key == "start_in") current->start_in = value;
            else if (key == "icon") current->icon = value;
            continue;
        }
        if (!list.empty()) continue; // keys after a [separator] belong to nothing
        int number = 0;
        if (key == "theme") {
            if (!parse_int(value, parsed.theme) || parsed.theme < 0) return fail("theme must be a non-negative whole number.");
        } else if (key == "ui_scale_percent") {
            if (!parse_int(value, number)) return fail("ui_scale_percent must be a whole number.");
            parsed.ui_scale = clamp_scale(static_cast<float>(number) / 100.0f);
        } else if (key == "icon_size") {
            // Out-of-range sizes are clamped, not rejected: they are valid numbers.
            if (!parse_int(value, number)) return fail("icon_size must be a whole number of pixels.");
            parsed.icon_size = clamp_icon_size(number);
        } else if (key == "spacing") {
            if (!parse_int(value, number)) return fail("spacing must be a whole number of pixels.");
            parsed.spacing = std::clamp(number, 0, kMaxSpacing);
        } else if (key == "monitor") {
            if (!parse_int(value, number) || number < 0) return fail("monitor must be a non-negative whole number.");
            parsed.monitor = number;
        } else if (key == "edge") {
            if (!parse_name(value, kEdgeNames, number)) return fail("edge must be bottom, top, left or right.");
            parsed.edge = static_cast<Edge>(number);
        } else if (key == "align") {
            if (!parse_name(value, kAlignNames, number)) return fail("align must be start, center or end.");
            parsed.align = static_cast<Align>(number);
        } else if (key == "show_labels") {
            if (!parse_bool(value, parsed.show_labels)) return fail("show_labels must be 0 or 1.");
        } else if (key == "label_size") {
            if (!parse_int(value, number)) return fail("label_size must be a whole number of pixels.");
            parsed.label_size = std::clamp(number, kMinLabelSize, kMaxLabelSize);
        } else if (key == "label_color") {
            if (!parse_color(value, parsed.label_color)) return fail("label_color must be auto or a color such as #FFCC00.");
        } else if (key == "separator_color") {
            if (!parse_color(value, parsed.separator_color)) return fail("separator_color must be auto or a color such as #FFCC00.");
        } else if (key == "separator_spacing") {
            if (!parse_int(value, number)) return fail("separator_spacing must be a whole number of pixels.");
            parsed.separator_spacing = std::clamp(number, 0, kMaxSpacing);
        } else if (key == "separator_size") {
            if (!parse_int(value, number)) return fail("separator_size must be a whole number of pixels.");
            parsed.separator_size = std::clamp(number, kMinSeparatorSize, kMaxSeparatorSize);
        } else if (key == "separator_length") {
            if (!parse_int(value, number)) return fail("separator_length must be a whole percentage.");
            parsed.separator_length = std::clamp(number, kMinSeparatorLength, kMaxSeparatorLength);
        } else if (key == "always_on_top") {
            if (!parse_bool(value, parsed.always_on_top)) return fail("always_on_top must be 0 or 1.");
        } else if (key == "reserve_space") {
            if (!parse_bool(value, parsed.reserve_space)) return fail("reserve_space must be 0 or 1.");
        } else if (key == "run_at_startup") {
            if (!parse_bool(value, parsed.run_at_startup)) return fail("run_at_startup must be 0 or 1.");
        } else if (key == "show_running") {
            if (!parse_bool(value, parsed.show_running)) return fail("show_running must be 0 or 1.");
        }
    }
    settings = parsed;
    items = std::move(list);
    return true;
}

BarMetrics bar_metrics(const Settings& s, float dpi_scale, float label_step) {
    const float dpi = std::isfinite(dpi_scale) && dpi_scale > 0.0f ? dpi_scale : 1.0f;
    const auto px = [&](float value) { return static_cast<int>(std::lround(value * dpi)); };
    BarMetrics m;
    m.vertical = is_vertical(s.edge);
    m.labels = s.show_labels;
    m.icon = std::max(1, px(static_cast<float>(clamp_icon_size(s.icon_size))));
    // The highlight grows with the icon but never gets thinner than a few
    // pixels, or small icons would have nothing to show hover with.
    m.pad = std::max(px(4.0f), static_cast<int>(std::lround(static_cast<float>(m.icon) * 0.16f)));
    m.gap = px(static_cast<float>(std::clamp(s.spacing, 0, kMaxSpacing)));
    m.cell_along = m.icon + m.gap;
    m.cell_cross = m.icon + 2 * m.pad;
    if (m.labels) {
        m.label_step = static_cast<int>(std::lround(std::max(0.0f, label_step)));
        m.label_tail = static_cast<int>(std::lround(static_cast<float>(m.label_step) * 0.2f));
        if (!m.vertical) m.cell_cross += kMaxLabelLines * m.label_step + m.label_tail;
    }
    m.margin = std::max(2, px(4.0f));
    // Exactly what the settings say, down to a hairline with no space around
    // it. Being able to grab something that thin is the drawing code's job.
    m.separator_line = std::max(1, px(static_cast<float>(std::clamp(s.separator_size, kMinSeparatorSize, kMaxSeparatorSize))));
    m.separator = m.separator_line + 2 * px(static_cast<float>(std::clamp(s.separator_spacing, 0, kMaxSpacing)));
    m.thickness = m.cell_cross + 2 * m.margin;
    return m;
}

int item_extent(const BarMetrics& m, const BarItem& item, int label_lines) {
    if (item.kind == BarItem::Kind::Separator) return m.separator;
    if (!m.labels || !m.vertical || label_lines <= 0) return m.cell_along;
    return m.cell_along + std::min(label_lines, kMaxLabelLines) * m.label_step + m.label_tail;
}

int content_extent(const BarMetrics& m, const std::vector<BarItem>& items, const std::vector<int>& label_lines) {
    int total = 0;
    for (size_t i = 0; i < items.size(); ++i) total += item_extent(m, items[i], i < label_lines.size() ? label_lines[i] : 0);
    return total;
}

int content_start(Align align, int length, int lead, int trail, int content) {
    const int last = length - trail - content;
    if (last <= lead) return lead;
    switch (align) {
    case Align::Start: return lead;
    case Align::Center: return std::clamp((length - content) / 2, lead, last);
    case Align::End: return last;
    }
    return lead;
}

void set_theme(AppState& state, int theme, int theme_count) {
    if (theme_count <= 0) return;
    state.settings.theme = std::clamp(theme, 0, theme_count - 1);
}

void set_icon_size(AppState& state, int size) {
    state.settings.icon_size = clamp_icon_size(size);
    state.status = "Icon size " + std::to_string(state.settings.icon_size) + " px";
}

void apply(AppState& state, Command command) {
    Settings& s = state.settings;
    switch (command) {
    case Command::None: break;
    case Command::Quit: state.quit_requested = true; break;
    case Command::ShowAbout: state.about_requested = true; break;
    case Command::ShowSettings: state.show_settings = true; break;
    case Command::ToggleSettings: state.show_settings = !state.show_settings; break;
    case Command::ZoomIn: s.ui_scale = step_scale(s.ui_scale, +1); break;
    case Command::ZoomOut: s.ui_scale = step_scale(s.ui_scale, -1); break;
    case Command::ZoomReset: s.ui_scale = 1.0f; break;
    case Command::IconsLarger: set_icon_size(state, step_icon_size(s.icon_size, +1)); break;
    case Command::IconsSmaller: set_icon_size(state, step_icon_size(s.icon_size, -1)); break;
    }
    if (command == Command::ZoomIn || command == Command::ZoomOut || command == Command::ZoomReset)
        state.status = "Interface scale " + std::to_string(scale_percent(s.ui_scale)) + "%";
}

void set_items(AppState& state, std::vector<BarItem> items) {
    state.items = std::move(items);
    for (BarItem& item : state.items) item.uid = state.next_uid++;
}

int add_item(AppState& state, BarItem item, int index) {
    item.uid = state.next_uid++;
    const int uid = item.uid;
    const int size = static_cast<int>(state.items.size());
    const int at = index < 0 || index > size ? size : index;
    if (item.kind == BarItem::Kind::App) state.status = "Added " + item.name;
    state.items.insert(state.items.begin() + at, std::move(item));
    return uid;
}

void add_separator(AppState& state, int index) {
    BarItem separator;
    separator.kind = BarItem::Kind::Separator;
    add_item(state, std::move(separator), index);
    state.status = "Added a separator";
}

void remove_item(AppState& state, int index) {
    if (index < 0 || index >= static_cast<int>(state.items.size())) return;
    const BarItem& item = state.items[static_cast<size_t>(index)];
    state.status = item.kind == BarItem::Kind::Separator ? "Removed a separator" : "Removed " + item.name;
    state.items.erase(state.items.begin() + index);
}

void move_item(AppState& state, int from, int to) {
    const int size = static_cast<int>(state.items.size());
    if (from < 0 || from >= size || to < 0 || to >= size || from == to) return;
    // rotate keeps every other item in order, which is what dragging one icon
    // past several neighbours should look like.
    const auto begin = state.items.begin();
    if (from < to) std::rotate(begin + from, begin + from + 1, begin + to + 1);
    else std::rotate(begin + to, begin + from, begin + from + 1);
}

int find_item(const AppState& state, int uid) {
    for (size_t i = 0; i < state.items.size(); ++i)
        if (state.items[i].uid == uid) return static_cast<int>(i);
    return -1;
}

bool has_target(const AppState& state, std::string_view target) {
    return std::any_of(state.items.begin(), state.items.end(), [&](const BarItem& item) {
        return item.kind == BarItem::Kind::App && equals_ignore_case(item.target, target);
    });
}

int app_count(const AppState& state) {
    return static_cast<int>(std::count_if(state.items.begin(), state.items.end(), [](const BarItem& item) { return item.kind == BarItem::Kind::App; }));
}

void request_launch(AppState& state, int index, bool elevated) {
    if (index < 0 || index >= static_cast<int>(state.items.size())) return;
    const BarItem& item = state.items[static_cast<size_t>(index)];
    if (item.kind != BarItem::Kind::App) return;
    state.launches.push_back({item.name, item.target, item.arguments, item.start_in, elevated, false});
}

void open_item(AppState& state, int index) {
    if (index < 0 || index >= static_cast<int>(state.items.size())) return;
    const BarItem& item = state.items[static_cast<size_t>(index)];
    if (item.kind != BarItem::Kind::App) return;
    state.launches.push_back({item.name, item.target, item.arguments, item.start_in, false, item_running(state, item.uid)});
}

void record_switch(AppState& state, const LaunchRequest& request) {
    state.switched.push_back(request);
    if (state.switched.size() > kLaunchHistoryLimit)
        state.switched.erase(state.switched.begin(), state.switched.begin() + static_cast<std::ptrdiff_t>(state.switched.size() - kLaunchHistoryLimit));
    state.status = "Switched to " + request.name;
}

void record_launch(AppState& state, const LaunchRequest& request) {
    state.launched.push_back(request);
    if (state.launched.size() > kLaunchHistoryLimit)
        state.launched.erase(state.launched.begin(), state.launched.begin() + static_cast<std::ptrdiff_t>(state.launched.size() - kLaunchHistoryLimit));
    state.status = "Opened " + request.name;
}

void begin_edit(AppState& state, int index) {
    state.editor = Editor{};
    if (index >= 0 && index < static_cast<int>(state.items.size())) {
        state.editor.draft = state.items[static_cast<size_t>(index)];
        state.editor.uid = state.editor.draft.uid;
    }
    state.editor.open_requested = true;
}

bool commit_edit(AppState& state, std::string& error) {
    BarItem draft = state.editor.draft;
    draft.name = trim(draft.name);
    draft.target = trim(draft.target);
    draft.icon = trim(draft.icon);
    draft.start_in = trim(draft.start_in);
    if (draft.target.empty()) { error = "Choose what this item opens."; return false; }
    if (draft.name.empty()) { error = "Give the item a name."; return false; }
    draft.kind = BarItem::Kind::App;
    const int index = find_item(state, state.editor.uid);
    if (index < 0) {
        add_item(state, std::move(draft));
    } else {
        draft.uid = state.editor.uid;
        state.status = "Saved " + draft.name;
        state.items[static_cast<size_t>(index)] = std::move(draft);
    }
    return true;
}

void accept_files(AppState& state, Browse purpose, const std::vector<BarItem>& files) {
    if (files.empty()) return;
    switch (purpose) {
    case Browse::None: break;
    case Browse::AddApps: {
        int added = 0;
        std::string skipped;
        for (const BarItem& file : files) {
            // Pinning the same thing twice is almost always a slip of the hand.
            if (has_target(state, file.target)) { skipped = file.name; continue; }
            add_item(state, file);
            ++added;
        }
        if (added > 1) state.status = "Added " + std::to_string(added) + " items";
        else if (added == 0 && !skipped.empty()) state.status = skipped + " is already on the bar";
        break;
    }
    case Browse::EditTarget: {
        BarItem& draft = state.editor.draft;
        const BarItem& file = files.front();
        draft.target = file.target;
        // A shortcut brings its own arguments and folder; keep anything the
        // user already typed over them.
        if (draft.name.empty()) draft.name = file.name;
        if (draft.arguments.empty()) draft.arguments = file.arguments;
        if (draft.start_in.empty()) draft.start_in = file.start_in;
        if (draft.icon.empty()) draft.icon = file.icon;
        break;
    }
    case Browse::EditIcon:
        state.editor.draft.icon = files.front().icon_source();
        break;
    }
}

namespace {
constexpr std::string_view kAppsFolder = "shell:appsfolder\\";

std::string_view file_name(std::string_view path) {
    const size_t slash = path.find_last_of("\\/");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}
}

bool is_running(std::string_view target, std::string_view executable, const RunningSnapshot& snapshot) {
    const std::string wanted_target = lowered(target);
    if (wanted_target.rfind(kAppsFolder, 0) == 0) {
        const std::string_view id = std::string_view(wanted_target).substr(kAppsFolder.size());
        for (const std::string& running : snapshot.app_ids)
            if (!id.empty() && lowered(running) == id) return true;
    }
    // The resolved program if there is one, else the target itself when it
    // is a file path rather than a shell name.
    const std::string program = !executable.empty() ? lowered(executable) : wanted_target.rfind("shell:", 0) == 0 ? std::string() : wanted_target;
    if (program.empty()) return false;
    const std::string_view name = file_name(program);
    if (name.empty()) return false;
    for (const std::string& running : snapshot.executables) {
        const std::string candidate = lowered(running);
        if (candidate == program || file_name(candidate) == name) return true;
    }
    return false;
}

bool item_running(const AppState& state, int uid) {
    return std::find(state.running.begin(), state.running.end(), uid) != state.running.end();
}

bool matches_filter(std::string_view name, std::string_view query) {
    const std::string haystack = lowered(name);
    const std::string needles = lowered(query);
    size_t at = 0;
    while (at < needles.size()) {
        const size_t space = needles.find(' ', at);
        const size_t end = space == std::string::npos ? needles.size() : space;
        if (end > at && haystack.find(needles.substr(at, end - at)) == std::string::npos) return false;
        at = end + 1;
    }
    return true;
}

std::vector<BarItem> default_items(const std::string& windows_directory) {
    const auto app = [&](const char* name, const char* relative) {
        BarItem item;
        item.name = name;
        item.target = windows_directory + relative;
        return item;
    };
    return {app("File Explorer", "\\explorer.exe"), app("Notepad", "\\System32\\notepad.exe"),
            app("Command Prompt", "\\System32\\cmd.exe"), app("Task Manager", "\\System32\\Taskmgr.exe")};
}

}
