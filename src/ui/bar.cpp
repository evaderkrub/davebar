// The bar itself: one borderless strip along a screen edge holding the
// pinned apps, with an add button and a settings button at its far end.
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

int marks_drawn = 0;   // running marks on the last frame
float scroll = 0.0f;   // pixels scrolled along the bar when the apps overflow it
int dragged_uid = 0;   // app that has been moved during the current press

// An icon glyph centered in a square hit area, for the bar's own buttons.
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
    if (menu_item(ICON_MD_ADD, "Add apps")) s.picker.open_requested = true;
    if (menu_item(ICON_MD_HORIZONTAL_RULE, "Add separator")) app::add_separator(s);
    ImGui::Separator();
    icon_size_menu(s);
    if (menu_item(ICON_MD_SETTINGS, "Settings", "Ctrl+,")) app::apply(s, app::Command::ShowSettings);
    if (menu_item(ICON_MD_INFO, "About", "F1")) app::apply(s, app::Command::ShowAbout);
    ImGui::Separator();
    if (menu_item(ICON_MD_EXIT_TO_APP, "Exit", "Ctrl+Q")) app::apply(s, app::Command::Quit);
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

void draw_bar(app::AppState& s) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const Palette& p = palette();
    const ImGuiIO& io = ImGui::GetIO();

    // Names have a size of their own, in pixels like the icons. PushFont
    // multiplies by the interface scale, so that is divided out here; display
    // scaling still applies. Measured now because the bar's thickness depends
    // on it.
    const float label_base = static_cast<float>(std::clamp(s.settings.label_size, app::kMinLabelSize, app::kMaxLabelSize)) / ImGui::GetStyle().FontScaleMain;
    ImGui::PushFont(fonts().regular, label_base);
    const float label_line = ImGui::GetFontSize();
    ImGui::PopFont();
    const float label_step = std::round(label_line * 1.12f);
    const app::BarMetrics m = app::bar_metrics(s.settings, s.dpi_scale, label_step);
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
    const ImVec2 origin = viewport->Pos;
    const bool vertical = m.vertical;
    const float length = vertical ? viewport->Size.y : viewport->Size.x;
    const float cross = vertical ? viewport->Size.x : viewport->Size.y;
    // (along, across) in bar coordinates to a screen position.
    const auto at = [&](float along, float across) {
        return vertical ? ImVec2(origin.x + across, origin.y + along) : ImVec2(origin.x + along, origin.y + across);
    };
    const auto box = [&](float extent, float thickness) { return vertical ? ImVec2(thickness, extent) : ImVec2(extent, thickness); };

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

    // Names are wrapped before anything is placed: on a vertical bar an
    // item is as long as its own name needs, so the layout depends on them.
    // A name gets its cell's width (on a vertical bar, the bar's), never more.
    const int count = static_cast<int>(s.items.size());
    std::vector<std::vector<std::string>> names(static_cast<size_t>(count));
    std::vector<int> name_lines(static_cast<size_t>(count), 0);
    if (m.labels) {
        const float room = vertical ? cross - 2.0f : cell_extent;
        ImGui::PushFont(fonts().regular, label_base);
        for (int i = 0; i < count; ++i) {
            const app::BarItem& item = s.items[static_cast<size_t>(i)];
            if (item.kind != app::BarItem::Kind::App) continue;
            names[static_cast<size_t>(i)] = wrapped(item.name, room, app::kMaxLabelLines);
            name_lines[static_cast<size_t>(i)] = static_cast<int>(names[static_cast<size_t>(i)].size());
        }
        ImGui::PopFont();
    }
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
    int move_from = -1, move_to = -1, remove = -1, edit = -1;
    bool any_active = false;
    const app::BarItem* tooltip = nullptr;
    const ImVec2 clip_min = at(margin, 0.0f);
    const ImVec2 clip_extent = box(available, cross);
    draw->PushClipRect(clip_min, ImVec2(clip_min.x + clip_extent.x, clip_min.y + clip_extent.y), true);
    char id[48];
    // Dragging the item just submitted along the bar, apps and separators
    // alike. The item swaps once the pointer reaches the middle of a
    // neighbour: any earlier and two differently sized items trade places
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
        const ImVec2 min = at(along, cross_start);
        const ImVec2 size = box(extent, cell_cross);
        const ImVec2 max(min.x + size.x, min.y + size.y);
        ImGui::SetCursorScreenPos(min);

        if (item.kind == app::BarItem::Kind::Separator) {
            std::snprintf(id, sizeof(id), "separator-%d", item.uid);
            // The space a separator takes is exactly what the settings say,
            // which can be a single pixel. The area that answers the mouse
            // is kept wide enough to grab regardless, reaching a little over
            // its neighbours when it has to.
            const float grab = std::max(extent, std::round(9.0f * s.dpi_scale));
            const ImVec2 grab_min = at(along - std::round((grab - extent) * 0.5f), cross_start);
            const ImVec2 grab_size = box(grab, cell_cross);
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
            const ImVec2 a = at(line_along, line_cross);
            const ImVec2 extent_box = box(line, span_px);
            draw->AddRectFilled(a, ImVec2(a.x + extent_box.x, a.y + extent_box.y), separator_color(s.settings), std::min(line, span_px) * 0.5f);
            std::snprintf(id, sizeof(id), "separator-menu-%d", item.uid);
            if (ImGui::BeginPopupContextItem(id)) {
                if (menu_item(ICON_MD_DELETE, "Remove separator")) remove = i;
                ImGui::EndPopup();
            }
            continue;
        }

        std::snprintf(id, sizeof(id), "app-%d", item.uid);
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        drag(i, item.uid);
        const bool dragging = active && dragged_uid == item.uid;
        if (dragging) draw->AddRectFilled(min, max, p.accentFill, static_cast<float>(m.pad) * 1.2f);
        else if (hovered || active) draw->AddRectFilled(min, max, active ? p.surfaceActive : p.surfaceHovered, static_cast<float>(m.pad) * 1.2f);

        const ImVec2 icon_at = at(along + static_cast<float>(m.gap / 2), cross_start + static_cast<float>(m.pad));
        draw_app_icon(draw, item.icon_source(), icon_at, static_cast<float>(m.icon));
        if (s.settings.show_running && app::item_running(s, item.uid)) {
            // A short accent bar on the bar's outer edge, centered on the
            // icon: where the Windows taskbar puts its own mark, so it reads
            // the same way. It sits in the bar's margin and takes no room.
            const float mark = std::max(2.0f, std::round(3.0f * s.dpi_scale));
            const float mark_length = std::max(mark * 2.0f, std::round(static_cast<float>(m.icon) * 0.34f));
            const bool far_side = s.settings.edge == app::Edge::Bottom || s.settings.edge == app::Edge::Right;
            // One pixel in from the very edge, so it reads as a mark on the
            // bar rather than something cut off by the screen.
            const float inset = std::max(1.0f, std::round(s.dpi_scale));
            const float mark_cross = far_side ? cross - mark - inset : inset;
            const float mark_along = along + static_cast<float>(m.gap / 2) + std::round((static_cast<float>(m.icon) - mark_length) * 0.5f);
            const ImVec2 mark_min = at(mark_along, mark_cross);
            const ImVec2 mark_size = box(mark_length, mark);
            draw->AddRectFilled(mark_min, ImVec2(mark_min.x + mark_size.x, mark_min.y + mark_size.y), p.accent, mark * 0.5f);
            ++marks_drawn;
        }
        if (m.labels) {
            ImGui::PushFont(fonts().regular, label_base);
            float y = icon_at.y + static_cast<float>(m.icon) + label_line * 0.1f;
            for (const std::string& line : names[static_cast<size_t>(i)]) {
                const float line_width = ImGui::CalcTextSize(line.c_str()).x;
                draw->AddText(ImVec2(std::round(min.x + (size.x - line_width) * 0.5f), std::round(y)), label_color(s.settings), line.c_str());
                y += label_step;
            }
            ImGui::PopFont();
        }

        if (pressed && dragged_uid != item.uid) {
            // The taskbar's own conventions: a plain click goes to the app's
            // open window or starts it, Shift asks for another window, and
            // Ctrl+Shift for one run as administrator.
            if (io.KeyCtrl && io.KeyShift) app::request_launch(s, i, true);
            else if (io.KeyShift) app::request_launch(s, i, false);
            else app::open_item(s, i);
        }
        if (hovered && !active && dragged_uid == 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) tooltip = &item;

        std::snprintf(id, sizeof(id), "app-menu-%d", item.uid);
        if (ImGui::BeginPopupContextItem(id)) {
            if (menu_item(ICON_MD_OPEN_IN_NEW, app::item_running(s, item.uid) ? "Switch to" : "Open")) app::open_item(s, i);
            if (menu_item(ICON_MD_ADD_TO_PHOTOS, "New window", "Shift+click")) app::request_launch(s, i, false);
            if (menu_item(ICON_MD_ADMIN_PANEL_SETTINGS, "Run as administrator", "Ctrl+Shift+click")) app::request_launch(s, i, true);
            if (menu_item(ICON_MD_FOLDER_OPEN, "Open file location")) s.reveals.push_back(item.target);
            ImGui::Separator();
            if (menu_item(ICON_MD_EDIT, "Edit")) edit = i;
            if (menu_item(ICON_MD_DELETE, "Remove from bar")) remove = i;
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
    draw->AddLine(at(rule, cross * 0.25f), at(rule, cross * 0.75f), p.border);
    if (glyph_button("###Add apps", ICON_MD_ADD, at(add_at, button_cross), button, glyph, "Add apps")) s.picker.open_requested = true;
    if (glyph_button("###Settings", ICON_MD_SETTINGS, at(settings_at, button_cross), button, glyph, "Settings")) app::apply(s, app::Command::ToggleSettings);

    if (tooltip) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.7f), em(0.4f)));
        ImGui::SetTooltip("%s", tooltip->name.c_str());
        ImGui::PopStyleVar();
    }

    if (ImGui::BeginPopupContextWindow("bar-menu", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        bar_menu(s);
        ImGui::EndPopup();
    }
    ImGui::End();

    if (edit >= 0) app::begin_edit(s, edit);
    if (remove >= 0) app::remove_item(s, remove);
    else if (move_from >= 0) app::move_item(s, move_from, move_to);
}

}
