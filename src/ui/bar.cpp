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
constexpr const char* kFavoritesPopup = "favorites";

int marks_drawn = 0;       // running marks on the last frame
float scroll = 0.0f;       // pixels scrolled along the bar when the apps overflow it
int dragged_uid = 0;       // item that has been moved during the current press
bool drag_alive = false;   // something on either bar is being held this frame
// Where the app being dragged would land if it were let go now: inside a
// folder, or (dragged out of a folder) at a place on the main bar. Worked out
// while the button is down and acted on when it comes up.
int drop_folder = 0;
int drop_index = -1;
// Where the main bar's cells are this frame, along the bar. The folder's bar
// needs them to tell what an app dragged out of it is over.
std::vector<float> bar_starts, bar_extents;
int pending_remove = 0;    // item a menu asked to remove; done once drawing is over
int popup_folder = 0;      // folder the second bar is currently showing
// The folder whose bar was just dismissed by the very press that is still
// held down on its icon. Without this, pressing a folder to close it would
// close it on the way down and open it again on the way up.
int suppress_folder = 0;
ImRect folder_anchor;      // where the open folder's icon is, in screen coordinates
bool favorites_shown = false;      // the favorites list was open last frame
bool suppress_favorites = false;   // as suppress_folder, for the star button
ImRect favorites_anchor;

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
    // The same dialog as Edit, which opens with the name ready to type over;
    // it has its own entry because a name is the thing most often changed
    // and "Edit" does not say that it is in there.
    if (menu_item(ICON_MD_DRIVE_FILE_RENAME_OUTLINE, "Rename")) app::begin_edit_uid(s, item.uid);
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
void folder_bar(app::AppState& s, const app::BarMetrics& m, const NameFont& font, const Strip& bar, ImDrawList* bar_draw) {
    const Palette& p = palette();
    const ImGuiIO& io = ImGui::GetIO();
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
    // Close button, the apps, add button, with a rule between each part.
    strip.length = margin + button + margin + content + (children.empty() ? 0.0f : margin) + button + margin;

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
    const float glyph = std::clamp(static_cast<float>(m.icon) * 0.62f, 14.0f * s.dpi_scale, 30.0f * s.dpi_scale);
    const float button_cross = std::round((strip.cross - button) * 0.5f);
    float cursor = margin;
    // The way out that needs no knowing: an x at the head of the bar.
    if (glyph_button("###Close folder", ICON_MD_CLOSE, strip.at(cursor, button_cross), button, glyph, "Close")) close = true;
    cursor += button;
    draw->AddLine(strip.at(cursor + margin * 0.5f, strip.cross * 0.25f), strip.at(cursor + margin * 0.5f, strip.cross * 0.75f), p.border);
    cursor += margin;

    const int count = static_cast<int>(children.size());
    std::vector<float> starts(children.size()), extents(children.size());
    for (size_t i = 0; i < children.size(); ++i) {
        starts[i] = cursor;
        extents[i] = static_cast<float>(app::item_extent(m, children[i], lines[i]));
        cursor += extents[i];
    }
    const ImVec2 strip_size = strip.box(strip.length, strip.cross);
    const ImRect own(strip.origin, ImVec2(strip.origin.x + strip_size.x, strip.origin.y + strip_size.y));
    const ImVec2 bar_size = bar.box(bar.length, bar.cross);
    const ImRect main_bar(bar.origin, ImVec2(bar.origin.x + bar_size.x, bar.origin.y + bar_size.y));
    int move_from = -1, move_to = -1;
    char id[48];
    for (int index = 0; index < count; ++index) {
        const size_t i = static_cast<size_t>(index);
        const app::BarItem& child = children[i];
        const float extent = extents[i];
        const ImVec2 min = strip.at(starts[i], cross_start);
        const ImVec2 size = strip.box(extent, cell_cross);
        ImGui::SetCursorScreenPos(min);
        std::snprintf(id, sizeof(id), "app-%d", child.uid);
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        // Let go after a drag: onto another folder, onto the main bar, or
        // nowhere in particular, which leaves it where it was.
        if (ImGui::IsItemDeactivated() && dragged_uid == child.uid) {
            if (drop_folder) s.moves.push_back({child.uid, drop_folder});
            else if (drop_index >= 0) s.moves.push_back({child.uid, 0, drop_index});
        }
        bool outside = false;
        if (active) {
            drag_alive = true;
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, std::max(3.0f, static_cast<float>(m.icon) * 0.2f))) {
                dragged_uid = child.uid;
                drop_folder = 0;
                drop_index = -1;
                if (own.Contains(io.MousePos)) {
                    // Along its own bar it trades places with its neighbours,
                    // exactly as icons do on the main one.
                    const float pointer = strip.vertical ? io.MousePos.y - strip.origin.y : io.MousePos.x - strip.origin.x;
                    int target = index;
                    for (int j = 0; j < count; ++j) {
                        const float middle = starts[static_cast<size_t>(j)] + extents[static_cast<size_t>(j)] * 0.5f;
                        if (j > index && pointer >= middle) target = j;
                        if (j < index && pointer <= middle) { target = j; break; }
                    }
                    if (target != index) { move_from = index; move_to = target; }
                } else {
                    outside = true;
                    if (main_bar.Contains(io.MousePos)) {
                        // Over the main bar: into another folder if it is on
                        // the middle of one, else between the two icons it
                        // is nearest.
                        const float pointer = bar.vertical ? io.MousePos.y - bar.origin.y : io.MousePos.x - bar.origin.x;
                        const int bar_count = static_cast<int>(std::min(bar_starts.size(), s.items.size()));
                        drop_index = bar_count;
                        for (int j = 0; j < bar_count; ++j) {
                            const float from = bar_starts[static_cast<size_t>(j)], span = bar_extents[static_cast<size_t>(j)];
                            const app::BarItem& over = s.items[static_cast<size_t>(j)];
                            if (over.kind == app::BarItem::Kind::Folder && over.uid != folder->uid && pointer > from + span * 0.25f && pointer < from + span * 0.75f) {
                                drop_folder = over.uid;
                                drop_index = -1;
                                break;
                            }
                            if (pointer < from + span * 0.5f) { drop_index = j; break; }
                        }
                    }
                }
            }
        }
        const bool dragging = active && dragged_uid == child.uid;
        if (dragging) draw->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), p.accentFill, static_cast<float>(m.pad) * 1.2f);
        else if (hovered || active)
            draw->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), active ? p.surfaceActive : p.surfaceHovered, static_cast<float>(m.pad) * 1.2f);
        draw_cell(s, child, m, font, strip, s.settings.edge, starts[i], cross_start, min, size, names[i]);
        if (outside) {
            // Off its own bar the icon travels with the pointer, and the
            // main bar shows where it would go.
            const float icon = static_cast<float>(m.icon);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(static_cast<float>(m.pad), static_cast<float>(m.pad)));
            if (ImGui::BeginTooltip()) {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(icon, icon));
                draw_item_icon(ImGui::GetWindowDrawList(), child, at, icon);
                ImGui::EndTooltip();
            }
            ImGui::PopStyleVar();
            if (drop_index >= 0 && !bar_starts.empty()) {
                const size_t last = bar_starts.size() - 1;
                const float where = static_cast<size_t>(drop_index) <= last ? bar_starts[static_cast<size_t>(drop_index)] : bar_starts[last] + bar_extents[last];
                const float line = std::max(2.0f, std::round(3.0f * s.dpi_scale));
                const ImVec2 a = bar.at(std::round(where - line * 0.5f), std::round(bar.cross * 0.12f));
                const ImVec2 mark = bar.box(line, std::round(bar.cross * 0.76f));
                bar_draw->AddRectFilled(a, ImVec2(a.x + mark.x, a.y + mark.y), p.accent, line * 0.5f);
            }
        }
        if (pressed && dragged_uid != child.uid) {
            click_app(s, child.uid);
            // The folder has done its job once something in it is opened.
            close = true;
        }
        if (!m.labels && dragged_uid == 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.7f), em(0.4f)));
            ImGui::SetTooltip("%s", child.name.c_str());
            ImGui::PopStyleVar();
        }
        std::snprintf(id, sizeof(id), "app-menu-%d", child.uid);
        if (ImGui::BeginPopupContextItem(id)) {
            app_menu(s, child);
            ImGui::EndPopup();
        }
    }
    if (!children.empty()) {
        const float rule = cursor + margin * 0.5f;
        draw->AddLine(strip.at(rule, strip.cross * 0.25f), strip.at(rule, strip.cross * 0.75f), p.border);
        cursor += margin;
    }
    if (folder && glyph_button("###Add to folder", ICON_MD_ADD, strip.at(cursor, button_cross), button, glyph, "Add apps to this folder")) {
        app::request_picker(s, folder->uid);
        close = true;
    }
    // Only now, with nothing left to draw from the list.
    if (folder && move_from >= 0) app::move_child(s, folder->uid, move_from, move_to);
    if (close || s.open_folder == 0) {
        ImGui::CloseCurrentPopup();
        popup_folder = 0;
        s.open_folder = 0;
    }
    ImGui::EndPopup();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) suppress_folder = 0;
}

// The list behind the star button: favorite folders by name, each one click
// away. A list rather than another strip of icons, because
// folders all look alike and it is the name that tells them apart.
void favorites_list(app::AppState& s, const Strip& bar) {
    const Palette& p = palette();
    if (s.favorites_open && !favorites_shown) {
        ImGui::OpenPopup(kFavoritesPopup);
        favorites_shown = true;
    }
    // Beside the bar, lined up with the button that opened it.
    const float gap = std::round(2.0f * s.dpi_scale);
    ImVec2 pos, pivot;
    switch (s.settings.edge) {
    case app::Edge::Bottom: pos = ImVec2(favorites_anchor.Max.x, bar.origin.y - gap); pivot = ImVec2(1, 1); break;
    case app::Edge::Top: pos = ImVec2(favorites_anchor.Max.x, bar.origin.y + bar.cross + gap); pivot = ImVec2(1, 0); break;
    case app::Edge::Left: pos = ImVec2(bar.origin.x + bar.cross + gap, favorites_anchor.Max.y); pivot = ImVec2(0, 1); break;
    case app::Edge::Right: pos = ImVec2(bar.origin.x - gap, favorites_anchor.Max.y); pivot = ImVec2(1, 1); break;
    }
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.5f), em(0.5f)));
    const bool open = ImGui::BeginPopup(kFavoritesPopup, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PopStyleVar();
    if (!open) {
        if (favorites_shown) {
            // Put away by a click somewhere else; if that click is on the
            // star itself and still held, its release must not reopen it.
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) suppress_favorites = true;
            favorites_shown = false;
            s.favorites_open = false;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) suppress_favorites = false;
        return;
    }

    ImGui::PushFont(fonts().bold, ImGui::GetStyle().FontSizeBase * 0.85f);
    ImGui::PushStyleColor(ImGuiCol_Text, col(p.textFaint));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + em(0.4f));
    ImGui::TextUnformatted("FAVORITE FOLDERS");
    ImGui::PopStyleColor();
    ImGui::PopFont();

    // Wide enough for the longest name, within reason.
    float width = em(15.0f);
    for (const app::Favorite& favorite : s.favorites) width = std::max(width, ImGui::CalcTextSize(favorite.name.c_str()).x + em(4.0f));
    width = std::min(width, em(28.0f));
    const float row = std::round(em(2.3f));
    const float icon = std::round(em(1.5f));
    ImDrawList* draw = ImGui::GetWindowDrawList();
    int remove = 0, move_from = -1, move_to = -1;
    const int count = static_cast<int>(s.favorites.size());
    for (int i = 0; i < count; ++i) {
        const app::Favorite& favorite = s.favorites[static_cast<size_t>(i)];
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const std::string id = "###favorite-" + std::to_string(favorite.uid);
        if (ImGui::Selectable(id.c_str(), false, 0, ImVec2(width, row))) app::open_favorite(s, favorite.uid);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", favorite.path.c_str());
        draw_app_icon(draw, favorite.path, ImVec2(at.x + em(0.4f), at.y + (row - icon) * 0.5f), icon);
        draw->AddText(ImVec2(at.x + em(2.5f), at.y + (row - ImGui::GetFontSize()) * 0.5f), p.text, ellipsized(favorite.name, width - em(3.0f)).c_str());
        if (ImGui::BeginPopupContextItem(("favorite-menu-" + std::to_string(favorite.uid)).c_str())) {
            if (menu_item(ICON_MD_OPEN_IN_NEW, "Open")) { app::open_favorite(s, favorite.uid); s.favorites_open = false; }
            if (menu_item(ICON_MD_KEYBOARD_ARROW_UP, "Move up", nullptr, false, i > 0)) { move_from = i; move_to = i - 1; }
            if (menu_item(ICON_MD_KEYBOARD_ARROW_DOWN, "Move down", nullptr, false, i + 1 < count)) { move_from = i; move_to = i + 1; }
            ImGui::Separator();
            if (menu_item(ICON_MD_DELETE, "Remove from favorites")) remove = favorite.uid;
            ImGui::EndPopup();
        }
    }
    if (s.favorites.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, col(p.textMuted));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + em(0.4f));
        ImGui::TextUnformatted("No favorite folders yet.");
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
    if (ImGui::Selectable(labelled(ICON_MD_CREATE_NEW_FOLDER, "Add a folder").c_str(), false, 0, ImVec2(width, row))) s.browse = app::Browse::AddFavorite;
    if (!s.favorites_open) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) suppress_favorites = false;

    if (remove) app::remove_favorite(s, remove);
    else if (move_from >= 0) app::move_favorite(s, move_from, move_to);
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

    // The buttons at the end are sized to their own glyphs, not to the app
    // icons: at a large icon size they would otherwise take as much of the
    // bar as three apps. On a vertical bar wide enough for it they sit side
    // by side, so together they cost the height of one small button; a
    // horizontal bar has length to spare and keeps them in a row.
    const float glyph = std::clamp(static_cast<float>(m.icon) * 0.62f, 14.0f * s.dpi_scale, 24.0f * s.dpi_scale);
    const float button = std::round(glyph * 1.5f);
    const float margin = static_cast<float>(m.margin);
    const float end_buttons = s.settings.show_favorites ? 3.0f : 2.0f;
    // Each button already carries a quarter of a glyph of padding on either
    // side, so the row may run the full width of the bar.
    const bool buttons_across = vertical && cross >= button * end_buttons;
    const float buttons_along = buttons_across ? button : button * end_buttons;
    const float trail = margin + buttons_along + margin * 2.0f;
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
    std::vector<float>& starts = bar_starts;
    std::vector<float>& extents = bar_extents;
    starts.assign(static_cast<size_t>(count), 0.0f);
    extents.assign(static_cast<size_t>(count), 0.0f);
    float cursor = start;
    for (int i = 0; i < count; ++i) {
        starts[static_cast<size_t>(i)] = cursor;
        extents[static_cast<size_t>(i)] = static_cast<float>(app::item_extent(m, s.items[static_cast<size_t>(i)], name_lines[static_cast<size_t>(i)]));
        cursor += extents[static_cast<size_t>(i)];
    }

    marks_drawn = 0;
    int move_from = -1, move_to = -1;
    drag_alive = false;
    const app::BarItem* tooltip = nullptr;
    const ImVec2 clip_min = strip.at(margin, 0.0f);
    const ImVec2 clip_extent = strip.box(available, cross);
    draw->PushClipRect(clip_min, ImVec2(clip_min.x + clip_extent.x, clip_min.y + clip_extent.y), true);
    char id[48];
    // Dragging the item just submitted along the bar: apps, folders and
    // separators alike. The item swaps once the pointer reaches the middle of
    // a neighbour: any earlier and two differently sized items trade places
    // forever.
    //
    // A folder is also somewhere to put an app: let go over the middle half
    // of a folder's icon and the app goes into it. So an app does not trade
    // places with a folder until it is most of the way across, which leaves
    // the middle free to mean "in here".
    const auto drag = [&](int i, const app::BarItem& item) {
        const int uid = item.uid;
        if (ImGui::IsItemDeactivated() && dragged_uid == uid && drop_folder) s.moves.push_back({uid, drop_folder});
        if (!ImGui::IsItemActive()) return;
        drag_alive = true;
        if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left, std::max(3.0f, static_cast<float>(m.icon) * 0.2f))) return;
        const float pointer = vertical ? io.MousePos.y - origin.y : io.MousePos.x - origin.x;
        const float across = vertical ? io.MousePos.x - origin.x : io.MousePos.y - origin.y;
        const bool droppable = item.kind == app::BarItem::Kind::App && across >= 0.0f && across < cross;
        int target = i;
        int into = 0;
        for (int j = 0; j < count; ++j) {
            const float from = starts[static_cast<size_t>(j)], span = extents[static_cast<size_t>(j)];
            const bool holds = droppable && j != i && s.items[static_cast<size_t>(j)].kind == app::BarItem::Kind::Folder;
            const float near_side = from + span * (holds ? 0.25f : 0.5f);
            const float far_side = from + span * (holds ? 0.75f : 0.5f);
            if (holds && pointer > near_side && pointer < far_side) into = s.items[static_cast<size_t>(j)].uid;
            if (j > i && pointer >= far_side) target = j;
            if (j < i && pointer <= near_side) { target = j; break; }
        }
        if (target != i) { move_from = i; move_to = target; }
        drop_folder = into;
        drop_index = -1;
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
            drag(i, item);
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
        drag(i, item);
        const bool dragging = active && dragged_uid == item.uid;
        const bool showing = folder && s.open_folder == item.uid;
        if (dragging) draw->AddRectFilled(min, max, p.accentFill, static_cast<float>(m.pad) * 1.2f);
        else if (hovered || active || showing) draw->AddRectFilled(min, max, active || showing ? p.surfaceActive : p.surfaceHovered, static_cast<float>(m.pad) * 1.2f);
        // The folder an app is being held over says so: letting go now
        // puts the app in it.
        if (folder && drop_folder == item.uid && dragged_uid != 0) {
            draw->AddRectFilled(min, max, p.accentFill, static_cast<float>(m.pad) * 1.2f);
            draw->AddRect(min, max, p.accent, static_cast<float>(m.pad) * 1.2f, 0, std::max(1.0f, std::round(2.0f * s.dpi_scale)));
        }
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

    if (app::app_count(s) == 0) {
        const char* hint = vertical ? "" : "Drop apps here, or press + to pick them";
        const ImVec2 extent = ImGui::CalcTextSize(hint);
        if (extent.x < available)
            draw->AddText(ImVec2(std::round(origin.x + (length - extent.x) * 0.5f), std::round(origin.y + (cross - extent.y) * 0.5f)), p.textFaint, hint);
    }

    // Add and Settings stay put at the far end whatever the apps do.
    const float buttons_from = length - margin - buttons_along;
    // Slot 0 is nearest the apps (or first across the bar), in reading order.
    const float first_slot = 3.0f - end_buttons;
    const auto slot = [&](float index) {
        const float step = (index - first_slot) * button;
        return buttons_across ? strip.at(buttons_from, std::round((cross - button * end_buttons) * 0.5f) + step)
                              : strip.at(buttons_from + step, std::round((cross - button) * 0.5f));
    };
    const float rule = buttons_from - margin;
    draw->AddLine(strip.at(rule, cross * 0.25f), strip.at(rule, cross * 0.75f), p.border);
    if (s.settings.show_favorites) {
        const ImVec2 corner = slot(0.0f);
        if (s.favorites_open) draw->AddRectFilled(corner, ImVec2(corner.x + button, corner.y + button), p.surfaceActive, button * 0.22f);
        if (glyph_button("###Favorites", ICON_MD_STAR, corner, button, glyph, "Favorite folders") && !suppress_favorites) s.favorites_open = !s.favorites_open;
        favorites_anchor = ImRect(corner, ImVec2(corner.x + button, corner.y + button));
    } else {
        s.favorites_open = false;
    }
    if (glyph_button("###Add apps", ICON_MD_ADD, slot(1.0f), button, glyph, "Add apps")) app::request_picker(s, 0);
    if (glyph_button("###Settings", ICON_MD_SETTINGS, slot(2.0f), button, glyph, "Settings")) app::apply(s, app::Command::ToggleSettings);

    if (tooltip) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.7f), em(0.4f)));
        ImGui::SetTooltip("%s", tooltip->name.c_str());
        ImGui::PopStyleVar();
    }

    if (ImGui::BeginPopupContextWindow("bar-menu", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        bar_menu(s);
        ImGui::EndPopup();
    }
    folder_bar(s, m, font, strip, draw);
    favorites_list(s, strip);
    ImGui::End();
    // Both bars have had their say about what is being held.
    if (!drag_alive) {
        dragged_uid = 0;
        drop_folder = 0;
        drop_index = -1;
    }

    // The list is only changed here, after everything that was drawn from it.
    if (pending_remove) app::remove_uid(s, pending_remove);
    else if (move_from >= 0) app::move_item(s, move_from, move_to);
    pending_remove = 0;
}

}
