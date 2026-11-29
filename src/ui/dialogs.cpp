// Modal dialogs: About, errors, the app picker and the item editor.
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
#include <vector>

namespace dbar::ui {
namespace {

std::string editor_error;
bool focus_search = false;

void about(app::AppState& s) {
    const Palette& p = palette();
    if (s.about_requested) { ImGui::OpenPopup(kAboutPopup); s.about_requested = false; }
    center_next_window();
    // About is always modal: it blocks the rest of the interface until closed.
    if (!ImGui::BeginPopupModal(kAboutPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar)) return;
    ImGui::PushFont(fonts().bold, ImGui::GetStyle().FontSizeBase * 2.4f);
    ImGui::TextColored(col(p.accent), ICON_MD_CALL_TO_ACTION);
    ImGui::PopFont();
    heading(APP_DISPLAY_NAME, 1.6f);
    ImGui::PushStyleColor(ImGuiCol_Text, col(p.textMuted));
    ImGui::TextUnformatted("Version " APP_VERSION);
    ImGui::PopStyleColor();
    // The link goes out as a launch like any icon's, so the platform layer
    // opens it in the browser and a test run only records it.
    if (ImGui::TextLink(APP_HOMEPAGE "###homepage")) s.launches.push_back({APP_DISPLAY_NAME " on GitHub", APP_HOMEPAGE, {}, {}, false, false});
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Open the source repository in your browser");
    ImGui::Dummy(ImVec2(0, em(0.6f)));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + em(26.0f));
    ImGui::TextWrapped("A bar for the apps you choose, docked to any edge of the screen, with icons at whatever size suits you. "
                       "Click an icon to open it; right-click for more.");
    ImGui::Dummy(ImVec2(0, em(0.4f)));
    muted("Built with SDL3 and Dear ImGui. Open Sans, Fira Code and Material Icons are bundled under their own licenses; "
          "see the assets/licenses folder beside the executable.");
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, em(0.8f)));
    if (accent_button("Close", ImVec2(em(7.0f), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void problem(app::AppState& s) {
    const Palette& p = palette();
    if (!s.error.empty() && !ImGui::IsPopupOpen(kErrorPopup)) ImGui::OpenPopup(kErrorPopup);
    center_next_window();
    if (!ImGui::BeginPopupModal(kErrorPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar)) return;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
    ImGui::TextColored(col(p.danger), ICON_MD_ERROR_OUTLINE);
    ImGui::PopFont();
    ImGui::SameLine();
    heading(kErrorPopup, 1.3f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + em(26.0f));
    ImGui::TextWrapped("%s", s.error.c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, em(0.6f)));
    if (accent_button("OK", ImVec2(em(7.0f), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        s.error.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void picker(app::AppState& s) {
    const Palette& p = palette();
    app::Picker& picker = s.picker;
    if (picker.open_requested) {
        ImGui::OpenPopup(kPickerPopup);
        picker.open_requested = false;
        picker.filter.clear();
        // The list is fetched the first time it is wanted, not at startup:
        // most launches of the bar never open this dialog.
        if (!picker.loaded && !picker.loading) picker.refresh_requested = true;
        focus_search = true;
    }
    center_next_window();
    ImGui::SetNextWindowSize(ImVec2(em(32.0f), em(36.0f)), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal(kPickerPopup, nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;
    const app::BarItem* into = app::find_any(s, picker.folder_uid);
    heading(into ? ("Add apps to " + into->name).c_str() : kPickerPopup, 1.4f);
    muted("Pick from the apps installed on this PC, or browse for any file, folder or shortcut.");
    ImGui::Dummy(ImVec2(0, em(0.2f)));
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (focus_search) { ImGui::SetKeyboardFocusHere(); focus_search = false; }
    ImGui::InputTextWithHint("###Search", "Search apps", &picker.filter);

    const float footer = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col(p.surface));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(0.4f), em(0.4f)));
    ImGui::BeginChild("apps", ImVec2(0, -footer), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    std::vector<int> shown;
    for (size_t i = 0; i < picker.apps.size(); ++i)
        if (app::matches_filter(picker.apps[i].name, picker.filter)) shown.push_back(static_cast<int>(i));
    if (shown.empty()) {
        const char* text = picker.loading ? "Looking for installed apps..." : picker.apps.empty() ? "No installed apps were found. Browse for a file instead." : "Nothing matches that search.";
        ImGui::Dummy(ImVec2(0, em(3.0f)));
        ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - ImGui::CalcTextSize(text).x) * 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Text, col(p.textFaint));
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
    }
    const float row = std::round(em(2.5f));
    const float icon = std::round(em(1.7f));
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(shown.size()), row + ImGui::GetStyle().ItemSpacing.y);
    while (clipper.Step()) {
        for (int line = clipper.DisplayStart; line < clipper.DisplayEnd; ++line) {
            const app::InstalledApp& entry = picker.apps[static_cast<size_t>(shown[static_cast<size_t>(line)])];
            const bool pinned = app::has_target(s, entry.target);
            ImGui::PushID(shown[static_cast<size_t>(line)]);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            if (ImGui::Selectable(("###pick-" + entry.name).c_str(), false, 0, ImVec2(0, row)) && !pinned) {
                app::BarItem item;
                item.name = entry.name;
                item.target = entry.target;
                app::add_app(s, std::move(item), picker.folder_uid);
            }
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw_app_icon(draw, entry.target, ImVec2(at.x + em(0.5f), at.y + (row - icon) * 0.5f), icon);
            const float text_y = at.y + (row - ImGui::GetFontSize()) * 0.5f;
            draw->AddText(ImVec2(at.x + em(3.0f), text_y), pinned ? p.textMuted : p.text, ellipsized(entry.name, width - em(10.0f)).c_str());
            if (pinned) {
                const char* note = ICON_MD_CHECK "  On the bar";
                draw->AddText(ImVec2(at.x + width - ImGui::CalcTextSize(note).x - em(0.6f), text_y), p.success, note);
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::Dummy(ImVec2(0, 0));
    if (ImGui::Button(labelled(ICON_MD_FOLDER_OPEN, "Browse for a file").c_str())) s.browse = app::Browse::AddApps;
    const float done = em(7.0f);
    ImGui::SameLine(ImGui::GetWindowWidth() - done - ImGui::GetStyle().WindowPadding.x);
    if (accent_button("Done", ImVec2(done, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// A captioned text field, optionally with a browse button at its end.
bool field(const char* caption, const char* hint, std::string& value, bool browse, bool* entered = nullptr) {
    const bool lead = entered != nullptr;
    ImGui::PushStyleColor(ImGuiCol_Text, col(palette().textMuted));
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.9f);
    ImGui::TextUnformatted(caption);
    ImGui::PopFont();
    ImGui::PopStyleColor();
    const float side = ImGui::GetFrameHeight();
    ImGui::SetNextItemWidth(browse ? -(side + ImGui::GetStyle().ItemSpacing.x) : -FLT_MIN);
    // The leading field takes the keyboard as the dialog opens, with its text
    // selected, so renaming is: open, type, Enter.
    if (lead && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextWithHint((std::string("###") + caption).c_str(), hint, &value, lead ? ImGuiInputTextFlags_AutoSelectAll : 0);
    // Enter ends the edit; read here, while the text field is still the last item.
    if (lead) *entered = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
    bool pressed = false;
    if (browse) {
        ImGui::SameLine();
        pressed = ImGui::Button((std::string(ICON_MD_FOLDER_OPEN "###browse-") + caption).c_str(), ImVec2(side, 0));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Browse");
    }
    ImGui::Dummy(ImVec2(0, em(0.15f)));
    return pressed;
}

void editor(app::AppState& s) {
    const Palette& p = palette();
    app::Editor& editor = s.editor;
    if (editor.open_requested) {
        ImGui::OpenPopup(kEditorPopup);
        editor.open_requested = false;
        editor_error.clear();
    }
    center_next_window();
    ImGui::SetNextWindowSize(ImVec2(em(34.0f), 0), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal(kEditorPopup, nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;
    app::BarItem& draft = editor.draft;
    const float icon = std::round(em(2.6f));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool folder = draft.kind == app::BarItem::Kind::Folder;
    draw_item_icon(ImGui::GetWindowDrawList(), draft, at, icon);
    ImGui::Dummy(ImVec2(icon, icon));
    ImGui::SameLine(0, em(0.8f));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + em(0.4f));
    heading(folder ? "Folder" : editor.uid ? kEditorPopup : "New item", 1.4f);
    ImGui::Dummy(ImVec2(0, em(0.3f)));

    // Enter in the name saves, the way a rename does everywhere else.
    bool entered = false;
    field("Name", "Shown under the icon and in the tooltip", draft.name, false, &entered);
    if (folder) {
        // A folder opens its own bar, so it has nothing to point at; what
        // goes in it is managed from the bar and the Apps page.
        if (field("Icon", "Defaults to a tile of the apps inside", draft.icon, true)) s.browse = app::Browse::EditIcon;
    } else {
        if (field("Opens", "A program, file, folder or shortcut", draft.target, true)) s.browse = app::Browse::EditTarget;
        field("Arguments", "Optional", draft.arguments, false);
        field("Start in", "Defaults to the target's own folder", draft.start_in, false);
        if (field("Icon", "Defaults to the target's own icon", draft.icon, true)) s.browse = app::Browse::EditIcon;
    }

    if (!editor_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, col(p.danger));
        ImGui::TextWrapped(ICON_MD_ERROR_OUTLINE "  %s", editor_error.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0, em(0.4f)));
    const float width = em(7.0f);
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - width * 2.0f - ImGui::GetStyle().ItemSpacing.x - ImGui::GetStyle().WindowPadding.x);
    if (ImGui::Button("Cancel", ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    if ((accent_button("Save", ImVec2(width, 0)) || entered) && app::commit_edit(s, editor_error)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

}

void draw_dialogs(app::AppState& s) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(1.6f), em(1.4f)));
    about(s);
    picker(s);
    editor(s);
    problem(s);
    ImGui::PopStyleVar();
}

}
