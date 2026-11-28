// The bar itself: one borderless strip along a screen edge holding the
// pinned apps, with an add button and a settings button at its far end; and
// the second bar a folder opens beside it.
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/workspace.h"
#include "IconsMaterialDesign.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace dbar::ui {
namespace {

constexpr const char* kFolderPopup = "folder-bar";

int marks_drawn = 0;       // running marks on the last frame
float scroll = 0.0f;       // pixels scrolled along the bar when the apps overflow it
int dragged_uid = 0;       // item that has been moved during the current press
int pending_remove = 0;    // item a menu asked to remove; done once drawing is over
int popup_folder = 0;      // folder the second bar is currently showing
// The folder whose bar was just dismissed by the very press that is still
// held down on its icon. Without this, pressing a folder to close it would
// close it on the way down and open it again on the way up.
int suppress_folder = 0;
ImRect folder_anchor;      // where the open folder's icon is, in screen coordinates

// A bar-shaped area: the main bar or a folder's. Everything is laid out in
// (along, across) and turned into screen positions here, so the same code
// draws a horizontal and a vertical bar.
struct Strip {
    ImVec2 origin;
    bool vertical = false;
    float length = 0.0f; // long side
    float cross = 0.0f;  // short side
    ImVec2 at(float along, float across) const {
        return vertical ? ImVec2(origin.x + across, origin.y + along) : ImVec2(origin.x + along, origin.y + across);
    }
    ImVec2 box(float extent, float thickness) const { return vertical ? ImVec2(thickness, extent) : ImVec2(extent, thickness); }
};

// The face app names are drawn in. They have a size of their own, in pixels
// like the icons. PushFont multiplies by the interface scale, so that is
// divided out here; display scaling still applies.
struct NameFont {
    float base = 0.0f; // what PushFont takes
    float line = 0.0f; // resulting glyph height in pixels
    float step = 0.0f; // distance from one line to the next
};

NameFont name_font(const app::Settings& settings) {
    NameFont font;
    font.base = static_cast<float>(std::clamp(settings.label_size, app::kMinLabelSize, app::kMaxLabelSize)) / ImGui::GetStyle().FontScaleMain;
    ImGui::PushFont(fonts().regular, font.base);
    font.line = ImGui::GetFontSize();
    ImGui::PopFont();
    font.step = std::round(font.line * 1.12f);
    return font;
}

// An icon glyph centered in a square hit area, for the bars' own buttons.
bool glyph_button(const char* id, const char* glyph, ImVec2 at, float side, float glyph_size, const char* tooltip) {
    const Palette& p = palette();
    ImGui::SetCursorScreenPos(at);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(side, side));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (hovered || ImGui::IsItemActive())
        draw->AddRectFilled(at, ImVec2(at.x + side, at.y + side), ImGui::IsItemActive() ? p.surfaceActive : p.surfaceHovered, side * 0.22f);
    ImFont* font = fonts().regular;
    const ImVec2 extent = font->CalcTextSizeA(glyph_size, FLT_MAX, 0.0f, glyph);
    draw->AddText(font, glyph_size, ImVec2(std::round(at.x + (side - extent.x) * 0.5f), std::round(at.y + (side - extent.y) * 0.5f)),
                  hovered ? p.text : p.textMuted, glyph);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tooltip);
    return pressed;
}

// Wraps every app's name once, up front: on a vertical bar an item is as
// long as its own name needs, so the layout depends on them. A name gets its
// cell's width (on a vertical bar, the bar's), never more.
void wrap_names(const std::vector<app::BarItem>& items, const app::BarMetrics& m, const NameFont& font, const Strip& strip,
                std::vector<std::vector<std::string>>& names, std::vector<int>& lines) {
    names.assign(items.size(), {});
    lines.assign(items.size(), 0);
    if (!m.labels) return;
    const float room = strip.vertical ? strip.cross - 2.0f : static_cast<float>(m.cell_along);
    ImGui::PushFont(fonts().regular, font.base);
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].kind == app::BarItem::Kind::Separator) continue;
        names[i] = wrapped(items[i].name, room, app::kMaxLabelLines);
        lines[i] = static_cast<int>(names[i].size());
    }
    ImGui::PopFont();
}

// Icon, running mark and name of one app or folder, inside the cell at
// (`along`, `cross_start`). The same on the main bar and in a folder's.
void draw_cell(const app::AppState& s, const app::BarItem& item, const app::BarMetrics& m, const NameFont& font, const Strip& strip, app::Edge edge,
               float along, float cross_start, ImVec2 min, ImVec2 size, const std::vector<std::string>& name) {
    const Palette& p = palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 icon_at = strip.at(along + static_cast<float>(m.gap / 2), cross_start + static_cast<float>(m.pad));
    draw_item_icon(draw, item, icon_at, static_cast<float>(m.icon));
    const bool running = item.kind == app::BarItem::Kind::Folder ? app::folder_running(s, item) : app::item_running(s, item.uid);
    if (s.settings.show_running && running) {
        // A short accent bar on the bar's outer edge, centered on the icon:
        // where the Windows taskbar puts its own mark, so it reads the same
        // way. It sits in the bar's margin and takes no room.
        const float mark = std::max(2.0f, std::round(3.0f * s.dpi_scale));
        const float mark_length = std::max(mark * 2.0f, std::round(static_cast<float>(m.icon) * 0.34f));
        const bool far_side = edge == app::Edge::Bottom || edge == app::Edge::Right;
        // One pixel in from the very edge, so it reads as a mark on the bar
        // rather than something cut off by the screen.
        const float inset = std::max(1.0f, std::round(s.dpi_scale));
        const float mark_cross = far_side ? strip.cross - mark - inset : inset;
        const float mark_along = along + static_cast<float>(m.gap / 2) + std::round((static_cast<float>(m.icon) - mark_length) * 0.5f);
        const ImVec2 mark_min = strip.at(mark_along, mark_cross);
        const ImVec2 mark_size = strip.box(mark_length, mark);
        draw->AddRectFilled(mark_min, ImVec2(mark_min.x + mark_size.x, mark_min.y + mark_size.y), p.accent, mark * 0.5f);
        ++marks_drawn;
    }
    if (m.labels) {
        ImGui::PushFont(fonts().regular, font.base);
        float y = icon_at.y + static_cast<float>(m.icon) + font.line * 0.1f;
        for (const std::string& line : name) {
            const float line_width = ImGui::CalcTextSize(line.c_str()).x;
            draw->AddText(ImVec2(std::round(min.x + (size.x - line_width) * 0.5f), std::round(y)), label_color(s.settings), line.c_str());
            y += font.step;
        }
        ImGui::PopFont();
    }
}

// The taskbar's own conventions: a plain click goes to the app's open window
// or starts it, Shift asks for another window, and Ctrl+Shift for one run as
// administrator.
void click_app(app::AppState& s, int uid) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && io.KeyShift) app::launch_uid(s, uid, true);
    else if (io.KeyShift) app::launch_uid(s, uid, false);
    else app::open_uid(s, uid);
}

// The right-click menu of an app, wherever it sits.
void app_menu(app::AppState& s, const app::BarItem& item) {
    const bool in_folder = app::parent_folder(s, item.uid) != 0;
    // Opening something from a folder puts the folder away, the same as
    // clicking the icon would; the other entries leave it open to go on with.
    const size_t asked = s.launches.size();
    if (menu_item(ICON_MD_OPEN_IN_NEW, app::item_running(s, item.uid) ? "Switch to" : "Open")) app::open_uid(s, item.uid);
    if (menu_item(ICON_MD_ADD_TO_PHOTOS, "New window", "Shift+click")) app::launch_uid(s, item.uid, false);
    if (menu_item(ICON_MD_ADMIN_PANEL_SETTINGS, "Run as administrator", "Ctrl+Shift+click")) app::launch_uid(s, item.uid, true);
    if (in_folder && s.launches.size() != asked) s.open_folder = 0;
    if (menu_item(ICON_MD_FOLDER_OPEN, "Open file location")) s.reveals.push_back(item.target);
    ImGui::Separator();
    if (menu_item(ICON_MD_EDIT, "Edit")) app::begin_edit_uid(s, item.uid);
    if (ImGui::BeginMenu(labelled(ICON_MD_DRIVE_FILE_MOVE, "Move to").c_str())) {
        move_targets(s, item.uid);
        ImGui::EndMenu();
    }
    if (menu_item(ICON_MD_DELETE, in_folder ? "Remove from folder" : "Remove from bar")) pending_remove = item.uid;
}

void folder_menu(app::AppState& s, const app::BarItem& folder) {
    if (menu_item(ICON_MD_FOLDER_OPEN, s.open_folder == folder.uid ? "Close" : "Open")) app::open_uid(s, folder.uid);
    if (menu_item(ICON_MD_ADD, "Add apps to folder")) app::request_picker(s, folder.uid);
    ImGui::Separator();
    if (menu_item(ICON_MD_EDIT, "Rename")) app::begin_edit_uid(s, folder.uid);
    // Its apps go back onto the bar; say so, since "remove" could be read
    // as taking them with it.
    if (menu_item(ICON_MD_DELETE, "Remove folder", "keeps its apps")) pending_remove = folder.uid;
}

void icon_size_menu(app::AppState& s) {
    if (!ImGui::BeginMenu(labelled(ICON_MD_PHOTO_SIZE_SELECT_LARGE, "Icon size").c_str())) return;
    for (const app::IconPreset& preset : app::kIconPresets) {
        const std::string label = std::string(preset.name) + "###" + preset.name;
        const std::string pixels = std::to_string(preset.size) + " px";
        if (ImGui::MenuItem(label.c_str(), pixels.c_str(), s.settings.icon_size == preset.size)) app::set_icon_size(s, preset.size);
    }
    ImGui::Separator();
    if (menu_item(ICON_MD_ADD, "Larger", "Ctrl+wheel up", false, s.settings.icon_size < app::kMaxIconSize)) app::apply(s, app::Command::IconsLarger);
    if (menu_item(ICON_MD_REMOVE, "Smaller", "Ctrl+wheel down", false, s.settings.icon_size > app::kMinIconSize)) app::apply(s, app::Command::IconsSmaller);
    ImGui::EndMenu();
}

void bar_menu(app::AppState& s) {
    if (menu_item(ICON_MD_ADD, "Add apps")) app::request_picker(s, 0);
    if (menu_item(ICON_MD_CREATE_NEW_FOLDER, "Add folder")) app::begin_edit_uid(s, app::add_folder(s, ""));
    if (menu_item(ICON_MD_HORIZONTAL_RULE, "Add separator")) app::add_separator(s);
    ImGui::Separator();
    icon_size_menu(s);
    if (menu_item(ICON_MD_SETTINGS, "Settings", "Ctrl+,")) app::apply(s, app::Command::ShowSettings);
    if (menu_item(ICON_MD_INFO, "About", "F1")) app::apply(s, app::Command::ShowAbout);
    ImGui::Separator();
    if (menu_item(ICON_MD_EXIT_TO_APP, "Exit", "Ctrl+Q")) app::apply(s, app::Command::Quit);
}

// A folder's own bar: the same strip as the main one, the same icon size,
// laid along the same direction, opening on the side away from the screen
// edge and centered on the folder's icon. Drawn as a popup of the main bar
// so that a click anywhere else puts it away.
void folder_bar(app::AppState& s, const app::BarMetrics& m, const NameFont& font, const Strip& bar) {
    const Palette& p = palette();
    const app::BarItem* folder = app::find_any(s, s.open_folder);
    if (folder && folder->kind != app::BarItem::Kind::Folder) folder = nullptr;
    if (!folder) s.open_folder = 0;
    if (s.open_folder && s.open_folder != popup_folder) {
        ImGui::OpenPopup(kFolderPopup);
        popup_folder = s.open_folder;
    }

    Strip strip;
    strip.vertical = bar.vertical;
    strip.cross = static_cast<float>(m.thickness);
    std::vector<std::vector<std::string>> names;
    std::vector<int> lines;
    static const std::vector<app::BarItem> none;
    const std::vector<app::BarItem>& children = folder ? folder->children : none;
    wrap_names(children, m, font, strip, names, lines);
    const float margin = static_cast<float>(m.margin);
    const float button = static_cast<float>(m.icon + 2 * m.pad);
    const float content = static_cast<float>(app::content_extent(m, children, lines));
    strip.length = margin + content + (children.empty() ? 0.0f : margin) + button + margin;

    // Beside the main bar, centered on the folder's icon, kept within the
    // bar's own span so it cannot hang off the end of the screen.
    const float gap = std::round(2.0f * s.dpi_scale);
    const ImVec2 center = folder_anchor.GetCenter();
    const float along_min = bar.vertical ? bar.origin.y : bar.origin.x;
    const float wanted = (bar.vertical ? center.y : center.x) - strip.length * 0.5f;
    const float along = std::round(std::clamp(wanted, along_min, std::max(along_min, along_min + bar.length - strip.length)));
    float across = 0.0f;
    switch (s.settings.edge) {
    case app::Edge::Bottom: across = bar.origin.y - strip.cross - gap; break;
    case app::Edge::Top: across = bar.origin.y + bar.cross + gap; break;
    case app::Edge::Left: across = bar.origin.x + bar.cross + gap; break;
    case app::Edge::Right: across = bar.origin.x - strip.cross - gap; break;
    }
    strip.origin = bar.vertical ? ImVec2(across, along) : ImVec2(along, across);
    ImGui::SetNextWindowPos(strip.origin);
    ImGui::SetNextWindowSize(strip.box(strip.length, strip.cross));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, col(p.surface));
    const bool open = ImGui::BeginPopup(kFolderPopup, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (!open) {
        if (popup_folder) {
            // Put away by a click somewhere else. If that click is on the
            // folder's own icon and still held, its release must not reopen it.
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) suppress_folder = popup_folder;
            popup_folder = 0;
            s.open_folder = 0;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) suppress_folder = 0;
        return;
    }

    bool close = !folder;
    const float cell_cross = static_cast<float>(m.cell_cross);
    const float cross_start = std::round((strip.cross - cell_cross) * 0.5f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    float cursor = margin;
    char id[48];
    for (size_t i = 0; i < children.size(); ++i) {
        const app::BarItem& child = children[i];
        const float extent = static_cast<float>(app::item_extent(m, child, lines[i]));
        const ImVec2 min = strip.at(cursor, cross_start);
        const ImVec2 size = strip.box(extent, cell_cross);
        ImGui::SetCursorScreenPos(min);
        std::snprintf(id, sizeof(id), "app-%d", child.uid);
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        if (hovered || ImGui::IsItemActive())
            draw->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), ImGui::IsItemActive() ? p.surfaceActive : p.surfaceHovered, static_cast<float>(m.pad) * 1.2f);
        draw_cell(s, child, m, font, strip, s.settings.edge, cursor, cross_start, min, size, names[i]);
        if (pressed) {
            click_app(s, child.uid);
            // The folder has done its job once something in it is opened.
            close = true;
        }
        if (!m.labels && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.7f), em(0.4f)));
            ImGui::SetTooltip("%s", child.name.c_str());
            ImGui::PopStyleVar();
        }
        std::snprintf(id, sizeof(id), "app-menu-%d", child.uid);
        if (ImGui::BeginPopupContextItem(id)) {
            app_menu(s, child);
            ImGui::EndPopup();
        }
        cursor += extent;
    }
    if (!children.empty()) {
        const float rule = cursor + margin * 0.5f;
        draw->AddLine(strip.at(rule, strip.cross * 0.25f), strip.at(rule, strip.cross * 0.75f), p.border);
        cursor += margin;
    }
    const float glyph = std::clamp(static_cast<float>(m.icon) * 0.62f, 14.0f * s.dpi_scale, 30.0f * s.dpi_scale);
    if (folder && glyph_button("###Add to folder", ICON_MD_ADD, strip.at(cursor, std::round((strip.cross - button) * 0.5f)), button, glyph, "Add apps to this folder")) {
        app::request_picker(s, folder->uid);
        close = true;
    }
    if (close || s.open_folder == 0) {
        ImGui::CloseCurrentPopup();
        popup_folder = 0;
        s.open_folder = 0;
    }
    ImGui::EndPopup();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) suppress_folder = 0;
}

}

ImU32 label_color(const app::Settings& settings) {
    // Automatic is the theme's full-strength text color, not the muted one:
    // these are small words on a strip at the edge of the screen.
    if (settings.label_color == app::kLabelColorAuto) return palette().text;
    const unsigned rgb = static_cast<unsigned>(settings.label_color);
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255);
}

int running_marks_drawn() { return marks_drawn; }

ImU32 separator_color(const app::Settings& settings) {
    if (settings.separator_color == app::kLabelColorAuto) return palette().textFaint;
    const unsigned rgb = static_cast<unsigned>(settings.separator_color);
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255);
}

void move_targets(app::AppState& s, int uid) {
    const int current = app::parent_folder(s, uid);
    for (const app::BarItem& item : s.items) {
        if (item.kind != app::BarItem::Kind::Folder || item.uid == current) continue;
        const std::string label = std::string(ICON_MD_FOLDER) + "  " + item.name + "###to-folder-" + std::to_string(item.uid);
        if (ImGui::MenuItem(label.c_str())) s.moves.push_back({uid, item.uid});
    }
    if (menu_item(ICON_MD_CREATE_NEW_FOLDER, "New folder")) s.moves.push_back({uid, app::kNewFolder});
    if (current && menu_item(ICON_MD_VERTICAL_ALIGN_BOTTOM, "The bar")) s.moves.push_back({uid, 0});
}

void draw_bar(app::AppState& s) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const Palette& p = palette();
    const ImGuiIO& io = ImGui::GetIO();

    // Measured now because the bar's thickness depends on it.
    const NameFont font = name_font(s.settings);
    const app::BarMetrics m = app::bar_metrics(s.settings, s.dpi_scale, font.step);
    s.bar_thickness = m.thickness;

    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, col(p.surface));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
    const bool open = ImGui::Begin(kBarWindow, nullptr, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    if (!open) { ImGui::End(); return; }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    Strip strip;
    strip.origin = viewport->Pos;
    strip.vertical = m.vertical;
    strip.length = m.vertical ? viewport->Size.y : viewport->Size.x;
    strip.cross = m.vertical ? viewport->Size.x : viewport->Size.y;
    const ImVec2 origin = strip.origin;
    const bool vertical = strip.vertical;
    const float length = strip.length;
    const float cross = strip.cross;

    // The line on the side facing the desktop separates the bar from whatever
    // window sits against it.
    switch (s.settings.edge) {
    case app::Edge::Bottom: draw->AddLine(origin, ImVec2(origin.x + viewport->Size.x, origin.y), p.border); break;
    case app::Edge::Top: draw->AddLine(ImVec2(origin.x, origin.y + cross - 1), ImVec2(origin.x + viewport->Size.x, origin.y + cross - 1), p.border); break;
    case app::Edge::Left: draw->AddLine(ImVec2(origin.x + cross - 1, origin.y), ImVec2(origin.x + cross - 1, origin.y + viewport->Size.y), p.border); break;
    case app::Edge::Right: draw->AddLine(origin, ImVec2(origin.x, origin.y + viewport->Size.y), p.border); break;
    }

    // The two buttons at the end are plain squares even when apps have labels.
    const float button = static_cast<float>(m.icon + 2 * m.pad);
    const float button_gap = static_cast<float>(std::max(2, m.gap / 2));
    const float margin = static_cast<float>(m.margin);
    const float trail = margin + button * 2.0f + button_gap + margin * 2.0f;
    const float cell_extent = static_cast<float>(m.cell_along);
    const float cell_cross = static_cast<float>(m.cell_cross);
    const float cross_start = std::round((cross - cell_cross) * 0.5f);

    const int count = static_cast<int>(s.items.size());
    std::vector<std::vector<std::string>> names;
    std::vector<int> name_lines;
    wrap_names(s.items, m, font, strip, names, name_lines);
    const float content = static_cast<float>(app::content_extent(m, s.items, name_lines));
    const float available = std::max(0.0f, length - margin - trail);
    const float max_scroll = std::max(0.0f, content - available);

    const bool bar_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (bar_hovered && io.MouseWheel != 0.0f) {
        // Ctrl+wheel over the bar resizes the icons, the way it zooms a page.
        if (io.KeyCtrl) app::apply(s, io.MouseWheel > 0 ? app::Command::IconsLarger : app::Command::IconsSmaller);
        else scroll -= io.MouseWheel * cell_extent;
    }
    scroll = std::clamp(scroll, 0.0f, max_scroll);
    const float start = static_cast<float>(app::content_start(s.settings.align, static_cast<int>(length), m.margin, static_cast<int>(trail), static_cast<int>(content))) - scroll;

    // Positions first: dragging needs to know where every neighbour is.
    // Cells sit edge to edge; the spacing is inside them, around the icon.
    std::vector<float> starts(static_cast<size_t>(count)), extents(static_cast<size_t>(count));
    float cursor = start;
    for (int i = 0; i < count; ++i) {
        starts[static_cast<size_t>(i)] = cursor;
        extents[static_cast<size_t>(i)] = static_cast<float>(app::item_extent(m, s.items[static_cast<size_t>(i)], name_lines[static_cast<size_t>(i)]));
        cursor += extents[static_cast<size_t>(i)];
    }

    marks_drawn = 0;
    int move_from = -1, move_to = -1;
    bool any_active = false;
    const app::BarItem* tooltip = nullptr;
    const ImVec2 clip_min = strip.at(margin, 0.0f);
    const ImVec2 clip_extent = strip.box(available, cross);
    draw->PushClipRect(clip_min, ImVec2(clip_min.x + clip_extent.x, clip_min.y + clip_extent.y), true);
    char id[48];
    // Dragging the item just submitted along the bar: apps, folders and
    // separators alike. The item swaps once the pointer reaches the middle of
    // a neighbour: any earlier and two differently sized items trade places
    // forever.
    const auto drag = [&](int i, int uid) {
        if (!ImGui::IsItemActive()) return;
        any_active = true;
        if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left, std::max(3.0f, static_cast<float>(m.icon) * 0.2f))) return;
        const float pointer = vertical ? io.MousePos.y - origin.y : io.MousePos.x - origin.x;
        int target = i;
        for (int j = 0; j < count; ++j) {
            const float middle = starts[static_cast<size_t>(j)] + extents[static_cast<size_t>(j)] * 0.5f;
            if (j > i && pointer >= middle) target = j;
            if (j < i && pointer <= middle) { target = j; break; }
        }
        if (target != i) { move_from = i; move_to = target; }
        dragged_uid = uid;
    };
    for (int i = 0; i < count; ++i) {
        const app::BarItem& item = s.items[static_cast<size_t>(i)];
        const float along = starts[static_cast<size_t>(i)];
        const float extent = extents[static_cast<size_t>(i)];
        const ImVec2 min = strip.at(along, cross_start);
        const ImVec2 size = strip.box(extent, cell_cross);
        const ImVec2 max(min.x + size.x, min.y + size.y);
        ImGui::SetCursorScreenPos(min);

        if (item.kind == app::BarItem::Kind::Separator) {
            std::snprintf(id, sizeof(id), "separator-%d", item.uid);
            // The space a separator takes is exactly what the settings say,
            // which can be a single pixel. The area that answers the mouse
            // is kept wide enough to grab regardless, reaching a little over
            // its neighbours when it has to.
            const float grab = std::max(extent, std::round(9.0f * s.dpi_scale));
            const ImVec2 grab_min = strip.at(along - std::round((grab - extent) * 0.5f), cross_start);
            const ImVec2 grab_size = strip.box(grab, cell_cross);
            ImGui::SetCursorScreenPos(grab_min);
            ImGui::InvisibleButton(id, grab_size);
            drag(i, item.uid);
            // Lighting up under the pointer is what says it can be picked
            // up and moved.
            const bool held = ImGui::IsItemActive();
            const bool over = held || ImGui::IsItemHovered();
            if (over) {
                draw->AddRectFilled(grab_min, ImVec2(grab_min.x + grab_size.x, grab_min.y + grab_size.y), held ? p.accentFill : p.surfaceHovered, 3.0f);
                ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
            }
            const float line = static_cast<float>(m.separator_line);
            const float span_px = std::round(cell_cross * static_cast<float>(std::clamp(s.settings.separator_length, app::kMinSeparatorLength, app::kMaxSeparatorLength)) / 100.0f);
            const float line_along = along + std::round((extent - line) * 0.5f);
            const float line_cross = cross_start + std::round((cell_cross - span_px) * 0.5f);
            const ImVec2 a = strip.at(line_along, line_cross);
            const ImVec2 extent_box = strip.box(line, span_px);
            draw->AddRectFilled(a, ImVec2(a.x + extent_box.x, a.y + extent_box.y), separator_color(s.settings), std::min(line, span_px) * 0.5f);
            std::snprintf(id, sizeof(id), "separator-menu-%d", item.uid);
            if (ImGui::BeginPopupContextItem(id)) {
                if (menu_item(ICON_MD_DELETE, "Remove separator")) pending_remove = item.uid;
                ImGui::EndPopup();
            }
            continue;
        }

        const bool folder = item.kind == app::BarItem::Kind::Folder;
        std::snprintf(id, sizeof(id), "app-%d", item.uid);
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        drag(i, item.uid);
        const bool dragging = active && dragged_uid == item.uid;
        const bool showing = folder && s.open_folder == item.uid;
        if (dragging) draw->AddRectFilled(min, max, p.accentFill, static_cast<float>(m.pad) * 1.2f);
        else if (hovered || active || showing) draw->AddRectFilled(min, max, active || showing ? p.surfaceActive : p.surfaceHovered, static_cast<float>(m.pad) * 1.2f);
        if (showing) folder_anchor = ImRect(min, max);
        draw_cell(s, item, m, font, strip, s.settings.edge, along, cross_start, min, size, names[static_cast<size_t>(i)]);

        if (pressed && dragged_uid != item.uid) {
            if (!folder) click_app(s, item.uid);
            else if (suppress_folder != item.uid) {
                // The anchor is needed on the very frame the bar opens.
                folder_anchor = ImRect(min, max);
                app::open_uid(s, item.uid);
            }
        }
        if (hovered && !active && !showing && dragged_uid == 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) tooltip = &item;

        std::snprintf(id, sizeof(id), "app-menu-%d", item.uid);
        if (ImGui::BeginPopupContextItem(id)) {
            if (folder) folder_menu(s, item); else app_menu(s, item);
            ImGui::EndPopup();
        }
    }
    draw->PopClipRect();
    if (!any_active) dragged_uid = 0;

    if (app::app_count(s) == 0) {
        const char* hint = vertical ? "" : "Drop apps here, or press + to pick them";
        const ImVec2 extent = ImGui::CalcTextSize(hint);
        if (extent.x < available)
            draw->AddText(ImVec2(std::round(origin.x + (length - extent.x) * 0.5f), std::round(origin.y + (cross - extent.y) * 0.5f)), p.textFaint, hint);
    }

    // Add and Settings stay put at the far end whatever the apps do.
    const float glyph = std::clamp(static_cast<float>(m.icon) * 0.62f, 14.0f * s.dpi_scale, 30.0f * s.dpi_scale);
    const float button_cross = std::round((cross - button) * 0.5f);
    const float settings_at = length - margin - button;
    const float add_at = settings_at - button_gap - button;
    const float rule = add_at - margin;
    draw->AddLine(strip.at(rule, cross * 0.25f), strip.at(rule, cross * 0.75f), p.border);
    if (glyph_button("###Add apps", ICON_MD_ADD, strip.at(add_at, button_cross), button, glyph, "Add apps")) app::request_picker(s, 0);
    if (glyph_button("###Settings", ICON_MD_SETTINGS, strip.at(settings_at, button_cross), button, glyph, "Settings")) app::apply(s, app::Command::ToggleSettings);

    if (tooltip) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.7f), em(0.4f)));
        ImGui::SetTooltip("%s", tooltip->name.c_str());
        ImGui::PopStyleVar();
    }

    if (ImGui::BeginPopupContextWindow("bar-menu", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        bar_menu(s);
        ImGui::EndPopup();
    }
    folder_bar(s, m, font, strip);
    ImGui::End();

    // The list is only changed here, after everything that was drawn from it.
    if (pending_remove) app::remove_uid(s, pending_remove);
    else if (move_from >= 0) app::move_item(s, move_from, move_to);
    pending_remove = 0;
}

}
