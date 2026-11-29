// The settings window: a navigation rail and three pages. It is an ordinary
// top-level window with the system title bar, separate from the bar.
#include "app_info.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/workspace.h"
#include "IconsMaterialDesign.h"
#include "imgui_internal.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace dbar::ui {
namespace {

bool nav_item(const char* icon, const char* text, bool selected) {
    const Palette& p = palette();
    const float height = std::round(ImGui::GetFrameHeight() * 1.15f);
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton((std::string("###nav-") + text).c_str(), ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float rounding = ImGui::GetStyle().FrameRounding;
    if (selected) draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), p.accentFill, rounding);
    else if (hovered) draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), p.surfaceHovered, rounding);
    // The accent tick marks the current page even for someone who cannot
    // tell the fill colors apart.
    if (selected) draw->AddRectFilled(ImVec2(at.x, at.y + height * 0.25f), ImVec2(at.x + em(0.2f), at.y + height * 0.75f), p.accent, em(0.1f));
    const float text_y = at.y + (height - ImGui::GetFontSize()) * 0.5f;
    draw->AddText(ImVec2(at.x + em(0.8f), text_y), selected ? p.accent : p.textMuted, icon);
    draw->AddText(ImVec2(at.x + em(2.5f), text_y), selected || hovered ? p.text : p.textMuted, text);
    return pressed;
}

void page_header(const app::AppState& s, const char* title, const char* subtitle) {
    heading(title, 1.7f);
    // The last thing that happened sits opposite the title, so an action
    // taken on the bar is confirmed here without a dialog.
    if (!s.status.empty()) {
        const float width = ImGui::CalcTextSize(s.status.c_str()).x;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - width));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + em(0.7f));
        ImGui::PushStyleColor(ImGuiCol_Text, col(palette().textFaint));
        ImGui::TextUnformatted(s.status.c_str());
        ImGui::PopStyleColor();
    }
    muted(subtitle);
    ImGui::Dummy(ImVec2(0, em(0.5f)));
}

void apps_page(app::AppState& s) {
    const Palette& p = palette();
    page_header(s, "Apps", "Everything on the bar, in order. Drop files onto the bar to pin them, and drag icons along it to rearrange.");
    if (accent_button(labelled(ICON_MD_ADD, "Add apps").c_str())) app::request_picker(s, 0);
    ImGui::SameLine();
    if (ImGui::Button(labelled(ICON_MD_FOLDER_OPEN, "Browse").c_str())) { s.picker.folder_uid = 0; s.browse = app::Browse::AddApps; }
    ImGui::SameLine();
    // A new folder goes straight into its dialog: one called "New folder"
    // is rarely what anyone wants to keep.
    if (ImGui::Button(labelled(ICON_MD_CREATE_NEW_FOLDER, "Add folder").c_str())) app::begin_edit_uid(s, app::add_folder(s, ""));
    ImGui::SameLine();
    if (ImGui::Button(labelled(ICON_MD_HORIZONTAL_RULE, "Add separator").c_str())) app::add_separator(s);
    ImGui::Dummy(ImVec2(0, em(0.3f)));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, col(p.surface));
    ImGui::PushStyleColor(ImGuiCol_Border, col(p.border));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.5f), em(0.4f)));
    ImGui::BeginChild("app-list", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float button = ImGui::GetFrameHeight();
    const float spacing = em(0.15f);
    const float buttons = button * 5.0f + spacing * 4.0f;
    // The list is not touched while it is being drawn: every button only
    // notes what it wants, and that is carried out after the loop.
    int edit = 0, remove = 0, reorder_folder = -1, reorder_from = -1, reorder_to = -1;
    if (s.items.empty()) {
        ImGui::Dummy(ImVec2(0, em(2.0f)));
        const char* empty = "Nothing on the bar yet. Add apps to get started.";
        ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - ImGui::CalcTextSize(empty).x) * 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Text, col(p.textFaint));
        ImGui::TextUnformatted(empty);
        ImGui::PopStyleColor();
    }
    // One row. `parent` is the uid of the folder the item is in, 0 on the
    // bar; `index` and `count` are its place among its siblings.
    const auto row = [&](const app::BarItem& item, int parent, int index, int count) {
        const bool separator = item.kind == app::BarItem::Kind::Separator;
        const bool folder = item.kind == app::BarItem::Kind::Folder;
        const float indent = parent ? em(2.4f) : 0.0f;
        const float height = std::round(separator ? em(2.0f) : parent ? em(2.7f) : em(3.1f));
        const float width = ImGui::GetContentRegionAvail().x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        // Reserve the row first, then place its parts by position; the cursor
        // goes back to `next` so the hand-placed parts never stretch the list.
        ImGui::Dummy(ImVec2(width, height));
        const ImVec2 next = ImGui::GetCursorScreenPos();
        if (ImGui::IsMouseHoveringRect(at, ImVec2(at.x + width, at.y + height)) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
            draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), with_alpha(p.surfaceHovered, 110), ImGui::GetStyle().FrameRounding);
        // A rule down the side ties a folder's apps to it.
        if (parent) draw->AddLine(ImVec2(at.x + em(1.6f), at.y - 1.0f), ImVec2(at.x + em(1.6f), at.y + height), p.border);

        const float text_x = at.x + indent + em(3.3f);
        const float text_width = width - indent - em(3.3f) - buttons - em(1.2f);
        if (separator) {
            const float y = std::round(at.y + height * 0.5f);
            const char* label = "Separator";
            const float label_width = ImGui::CalcTextSize(label).x;
            draw->AddLine(ImVec2(at.x + em(0.8f), y), ImVec2(text_x - em(0.5f), y), p.border);
            draw->AddText(ImVec2(text_x, at.y + (height - ImGui::GetFontSize()) * 0.5f), p.textFaint, label);
            draw->AddLine(ImVec2(text_x + label_width + em(0.6f), y), ImVec2(at.x + width - buttons - em(1.2f), y), p.border);
        } else {
            const float icon = std::round(parent ? em(1.6f) : em(1.9f));
            draw_item_icon(draw, item, ImVec2(at.x + indent + em(0.7f), at.y + (height - icon) * 0.5f), icon);
            draw->AddText(ImVec2(text_x, at.y + height * 0.5f - ImGui::GetFontSize() * 1.02f), p.text, ellipsized(item.name, text_width).c_str());
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.86f);
            std::string detail = item.arguments.empty() ? item.target : item.target + "  " + item.arguments;
            if (folder) detail = item.children.empty() ? "Folder, empty" : "Folder, " + std::to_string(item.children.size()) + (item.children.size() == 1 ? " app" : " apps");
            draw->AddText(ImVec2(text_x, at.y + height * 0.5f + ImGui::GetFontSize() * 0.12f), p.textFaint, ellipsized(detail, text_width).c_str());
            ImGui::PopFont();
        }

        const std::string uid = std::to_string(item.uid);
        ImGui::SetCursorScreenPos(ImVec2(at.x + width - buttons - em(0.4f), std::round(at.y + (height - button) * 0.5f)));
        if (icon_button(ICON_MD_KEYBOARD_ARROW_UP, ("up-" + uid).c_str(), "Move earlier", index > 0)) { reorder_folder = parent; reorder_from = index; reorder_to = index - 1; }
        ImGui::SameLine(0, spacing);
        if (icon_button(ICON_MD_KEYBOARD_ARROW_DOWN, ("down-" + uid).c_str(), "Move later", index + 1 < count)) { reorder_folder = parent; reorder_from = index; reorder_to = index + 1; }
        ImGui::SameLine(0, spacing);
        const std::string move_popup = "move-" + uid;
        if (icon_button(ICON_MD_DRIVE_FILE_MOVE, move_popup.c_str(), parent ? "Move to another folder or the bar" : "Move into a folder", item.kind == app::BarItem::Kind::App)) ImGui::OpenPopup(move_popup.c_str());
        if (ImGui::BeginPopup(move_popup.c_str())) {
            move_targets(s, item.uid);
            ImGui::EndPopup();
        }
        ImGui::SameLine(0, spacing);
        if (icon_button(ICON_MD_EDIT, ("edit-" + uid).c_str(), folder ? "Rename" : "Edit", !separator)) edit = item.uid;
        ImGui::SameLine(0, spacing);
        const char* remove_tip = folder ? "Remove the folder; its apps go back onto the bar" : parent ? "Remove from folder" : "Remove from bar";
        if (icon_button(ICON_MD_DELETE, ("remove-" + uid).c_str(), remove_tip)) remove = item.uid;
        // Ending on an item rather than a bare cursor move keeps ImGui's
        // layout bookkeeping honest; the empty item puts the row gap back.
        ImGui::SetCursorScreenPos(ImVec2(next.x, next.y - ImGui::GetStyle().ItemSpacing.y));
        ImGui::Dummy(ImVec2(0, 0));
    };
    const int count = static_cast<int>(s.items.size());
    for (int i = 0; i < count; ++i) {
        const app::BarItem& item = s.items[static_cast<size_t>(i)];
        row(item, 0, i, count);
        const int inside = static_cast<int>(item.children.size());
        for (int k = 0; k < inside; ++k) row(item.children[static_cast<size_t>(k)], item.uid, k, inside);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    if (edit) app::begin_edit_uid(s, edit);
    if (remove) app::remove_uid(s, remove);
    else if (reorder_from >= 0 && reorder_folder == 0) app::move_item(s, reorder_from, reorder_to);
    else if (reorder_from >= 0) app::move_child(s, reorder_folder, reorder_from, reorder_to);
}

void theme_list(app::AppState& s) {
    const Palette& p = palette();
    for (int i = 0; i < theme_count(); ++i) {
        const ThemeTokens& t = theme_at(i);
        const bool selected = s.settings.theme == i;
        const std::string id = std::string("##theme-") + t.name;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetFrameHeight();
        const float width = ImGui::GetContentRegionAvail().x;
        if (ImGui::Selectable(id.c_str(), selected, 0, ImVec2(0, h))) app::set_theme(s, i, theme_count());
        // A swatch of the theme's own background and accent previews it
        // without the user having to switch to see it.
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float r = h * 0.28f;
        const ImVec2 center(at.x + em(0.4f) + r, at.y + h * 0.5f);
        draw->AddCircleFilled(center, r, t.background);
        draw->AddCircle(center, r, p.border);
        draw->AddCircleFilled(ImVec2(center.x + r * 0.9f, center.y), r * 0.62f, t.accent);
        draw->AddText(ImVec2(center.x + r * 2.4f, at.y + (h - ImGui::GetFontSize()) * 0.5f), selected ? p.text : p.textMuted, t.name);
        if (selected) {
            const ImVec2 check = ImGui::CalcTextSize(ICON_MD_CHECK);
            draw->AddText(ImVec2(at.x + width - check.x - em(0.4f), at.y + (h - check.y) * 0.5f), p.accent, ICON_MD_CHECK);
        }
    }
}

// A color setting: an Automatic chip and a swatch that opens a picker.
// `value` is app::kLabelColorAuto or 0xRRGGBB; `shown` is the color in use,
// which is what the swatch displays even while the setting is automatic.
// Widget ids are "<slug>-auto" and `swatch_id`.
void color_row(const char* title, const char* description, const char* slug, const char* swatch_id, int* value, ImU32 shown) {
    if (!begin_row(title, description, em(15.0f))) return;
    ImGui::PushID(slug);
    if (chip((std::string("Automatic###") + slug + "-auto").c_str(), *value == app::kLabelColorAuto)) *value = app::kLabelColorAuto;
    ImGui::SameLine();
    ImVec4 color = ImGui::ColorConvertU32ToFloat4(shown);
    const float side = ImGui::GetFrameHeight();
    // Drawn by hand rather than with ColorButton so the swatch has the same
    // rounded shape as the chip beside it.
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton((std::string("###") + swatch_id).c_str(), ImVec2(side * 1.6f, side))) ImGui::OpenPopup("picker");
    ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + side * 1.6f, at.y + side), shown, side * 0.5f);
    ImGui::GetWindowDrawList()->AddRect(at, ImVec2(at.x + side * 1.6f, at.y + side), ImGui::IsItemHovered() ? palette().borderHovered : palette().border, side * 0.5f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Pick a color");
    if (ImGui::BeginPopup("picker")) {
        if (ImGui::ColorPicker3("###picker", &color.x, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_DisplayHex)) {
            const ImU32 packed = ImGui::ColorConvertFloat4ToU32(color);
            *value = static_cast<int>(((packed & 0xFF) << 16) | (packed & 0xFF00) | ((packed >> 16) & 0xFF));
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    end_row();
}

void appearance_page(app::AppState& s) {
    page_header(s, "Appearance", "How the bar and this window look. Changes show on the bar as you make them.");
    section("ICONS");
    begin_card("icons");
    if (begin_row("Icon size", "The size of each app's icon. Ctrl + mouse wheel over the bar does the same.", em(15.0f))) {
        int size = s.settings.icon_size;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderInt("###Icon size", &size, app::kMinIconSize, app::kMaxIconSize, "%d px", ImGuiSliderFlags_AlwaysClamp)) app::set_icon_size(s, size);
        end_row();
    }
    for (const app::IconPreset& preset : app::kIconPresets) {
        const std::string label = std::string(preset.name) + "  " + std::to_string(preset.size) + "###size-" + std::to_string(preset.size);
        if (chip(label.c_str(), s.settings.icon_size == preset.size)) app::set_icon_size(s, preset.size);
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::Dummy(ImVec2(0, em(0.2f)));
    if (begin_row("Icon spacing", "The distance between neighbouring icons. At zero they touch.", em(15.0f))) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("###Spacing", &s.settings.spacing, 0, app::kMaxSpacing, "%d px", ImGuiSliderFlags_AlwaysClamp);
        end_row();
    }
    toggle_row("Show running apps", "Mark the icon of every app that has a window open. Clicking a marked icon switches to that window; Shift+click opens another.", &s.settings.show_running);
    toggle_row("Show names", "Print each app's name under its icon. Long names wrap onto a second line; the icons stay where they are.", &s.settings.show_labels);
    if (begin_row("Name size", "How tall the letters are.", em(15.0f))) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("###Name size", &s.settings.label_size, app::kMinLabelSize, app::kMaxLabelSize, "%d px", ImGuiSliderFlags_AlwaysClamp);
        end_row();
    }
    color_row("Name color", "Automatic uses the theme's text color, which always stands out against the bar.", "name-color", "Name color",
              &s.settings.label_color, label_color(s.settings));
    end_card();

    section("SEPARATORS");
    begin_card("separators");
    if (begin_row("Spacing", "The space on each side of a separator, apart from the spacing between icons.", em(15.0f))) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("###Separator spacing", &s.settings.separator_spacing, 0, app::kMaxSpacing, "%d px", ImGuiSliderFlags_AlwaysClamp);
        end_row();
    }
    if (begin_row("Thickness", "How heavy the line is.", em(15.0f))) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("###Separator thickness", &s.settings.separator_size, app::kMinSeparatorSize, app::kMaxSeparatorSize, "%d px", ImGuiSliderFlags_AlwaysClamp);
        end_row();
    }
    if (begin_row("Length", "How much of the bar's thickness the line spans.", em(15.0f))) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("###Separator length", &s.settings.separator_length, app::kMinSeparatorLength, app::kMaxSeparatorLength, "%d%%", ImGuiSliderFlags_AlwaysClamp);
        end_row();
    }
    color_row("Color", "Automatic uses a quiet color from the theme.", "separator-color", "Separator color", &s.settings.separator_color, separator_color(s.settings));
    end_card();

    section("THEME");
    begin_card("theme");
    theme_list(s);
    end_card();

    section("INTERFACE SCALE");
    begin_card("scale");
    if (begin_row("Text and controls", "The size of this window and the menus. Icons and names keep their own sizes.", em(15.0f))) {
        int percent = app::scale_percent(s.settings.ui_scale);
        const float side = ImGui::GetFrameHeight();
        if (ImGui::Button(ICON_MD_REMOVE "###Scale down", ImVec2(side, 0))) app::apply(s, app::Command::ZoomOut);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x);
        // Edits apply on release: re-scaling mid-drag moves the slider under the cursor.
        ImGui::SliderInt("###Scale", &percent, static_cast<int>(app::kMinScale * 100), static_cast<int>(app::kMaxScale * 100), "%d%%");
        if (ImGui::IsItemDeactivatedAfterEdit()) s.settings.ui_scale = app::clamp_scale(static_cast<float>(percent / 5 * 5) / 100.0f);
        ImGui::SameLine();
        if (ImGui::Button(ICON_MD_ADD "###Scale up", ImVec2(side, 0))) app::apply(s, app::Command::ZoomIn);
        end_row();
    }
    end_card();
}

void behavior_page(app::AppState& s) {
    page_header(s, "Behavior", "Where the bar sits and how it shares the screen with other windows.");
    section("POSITION");
    begin_card("position");
    const float control = em(17.0f);
    if (begin_row("Screen edge", "Left and right stack the icons vertically.", control)) {
        int edge = static_cast<int>(s.settings.edge);
        if (segmented("edge", &edge, app::kEdgeNames, 4)) s.settings.edge = static_cast<app::Edge>(edge);
        end_row();
    }
    if (begin_row("Alignment", "Where the icons gather along the bar.", control)) {
        int align = static_cast<int>(s.settings.align);
        if (segmented("align", &align, app::kAlignNames, 3)) s.settings.align = static_cast<app::Align>(align);
        end_row();
    }
    if (s.monitor_count > 1 && begin_row("Display", "Which monitor the bar lives on.", control)) {
        static const char* const numbers[] = {"1", "2", "3", "4", "5", "6"};
        int monitor = std::clamp(s.settings.monitor, 0, s.monitor_count - 1);
        if (segmented("display", &monitor, numbers, std::min(s.monitor_count, 6))) s.settings.monitor = monitor;
        end_row();
    }
    end_card();

    section("WINDOW");
    begin_card("window");
    toggle_row("Always on top", "Keep the bar above other windows.", &s.settings.always_on_top);
    toggle_row("Reserve screen space", "Maximized windows stop at the bar instead of covering it, as they do for the Windows taskbar.", &s.settings.reserve_space);
    toggle_row("Start with Windows", "Open DaveBar when you sign in.", &s.settings.run_at_startup);
    toggle_row("Favorite folders button", "A star at the end of the bar that lists folders you choose and opens them.", &s.settings.show_favorites);
    if (begin_row("Open favorite folders with", "A file manager to use instead of File Explorer. It is started with the folder as its argument.", em(17.0f))) {
        const float side = ImGui::GetFrameHeight();
        ImGui::SetNextItemWidth(-(side + ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputTextWithHint("###Folder opener", "File Explorer", &s.settings.folder_opener);
        ImGui::SameLine();
        if (ImGui::Button(ICON_MD_FOLDER_OPEN "###browse-folder-opener", ImVec2(side, 0))) s.browse = app::Browse::FolderOpener;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Browse for a program");
        end_row();
    }
    end_card();
}

}

void draw_settings(app::AppState& s) {
    if (!s.show_settings) return;
    const Palette& p = palette();
    // An independent top-level window with the system's own title bar and
    // taskbar button: not owned by the bar, so it does not ride above every
    // other window just because the bar does.
    ImGuiWindowClass window_class;
    window_class.ParentViewportId = 0;
    window_class.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    ImGui::SetNextWindowClass(&window_class);
    ImGui::SetNextWindowPos(monitor_center(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(em(56.0f), em(38.0f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(em(42.0f), em(24.0f)), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    const bool open = ImGui::Begin(kSettingsWindow, &s.show_settings, flags);
    ImGui::PopStyleVar();
    if (!open) { ImGui::End(); return; }

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.7f), em(1.0f)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col(p.surface));
    ImGui::BeginChild("rail", ImVec2(em(12.5f), 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImGui::Dummy(ImVec2(0, em(0.2f)));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + em(0.6f));
    ImGui::PushFont(fonts().bold, ImGui::GetStyle().FontSizeBase * 1.25f);
    ImGui::TextColored(col(p.accent), ICON_MD_CALL_TO_ACTION);
    ImGui::SameLine(0, em(0.4f));
    ImGui::TextUnformatted(APP_DISPLAY_NAME);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, em(0.8f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, em(0.2f)));
    if (nav_item(ICON_MD_APPS, "Apps", s.page == app::Page::Apps)) s.page = app::Page::Apps;
    if (nav_item(ICON_MD_PALETTE, "Appearance", s.page == app::Page::Appearance)) s.page = app::Page::Appearance;
    if (nav_item(ICON_MD_TUNE, "Behavior", s.page == app::Page::Behavior)) s.page = app::Page::Behavior;
    // About and Exit sit at the foot of the rail, apart from the pages.
    const float foot = ImGui::GetWindowHeight() - std::round(ImGui::GetFrameHeight() * 1.15f) * 2.0f - em(1.4f);
    if (foot > ImGui::GetCursorPosY()) ImGui::SetCursorPosY(foot);
    if (nav_item(ICON_MD_INFO, "About", false)) app::apply(s, app::Command::ShowAbout);
    if (nav_item(ICON_MD_EXIT_TO_APP, "Exit DaveBar", false)) app::apply(s, app::Command::Quit);
    ImGui::PopStyleVar();
    ImGui::EndChild();

    ImGui::SameLine(0, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(1.8f), em(1.3f)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col(p.background));
    ImGui::BeginChild("page", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    switch (s.page) {
    case app::Page::Apps: apps_page(s); break;
    case app::Page::Appearance: appearance_page(s); break;
    case app::Page::Behavior: behavior_page(s); break;
    }
    ImGui::EndChild();
    ImGui::End();
}

}
