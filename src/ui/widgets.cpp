#include "ui/widgets.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/workspace.h"
#include "IconsMaterialDesign.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>

namespace dbar::ui {

ImVec4 col(ImU32 color) { return ImGui::ColorConvertU32ToFloat4(color); }

float em(float value) { return value * ImGui::GetFontSize(); }

std::string labelled(const char* icon, const char* text) {
    return std::string(icon) + "  " + text + "###" + text;
}

bool menu_item(const char* icon, const char* text, const char* shortcut, bool selected, bool enabled) {
    return ImGui::MenuItem(labelled(icon, text).c_str(), shortcut, selected, enabled);
}

void heading(const char* text, float size) {
    ImGui::PushFont(fonts().bold, ImGui::GetStyle().FontSizeBase * size);
    ImGui::PushStyleColor(ImGuiCol_Text, col(palette().heading));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void muted(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, col(palette().textMuted));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void section(const char* text) {
    ImGui::Dummy(ImVec2(0, em(0.3f)));
    ImGui::PushFont(fonts().bold, ImGui::GetStyle().FontSizeBase * 0.85f);
    ImGui::PushStyleColor(ImGuiCol_Text, col(palette().textFaint));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, em(0.1f)));
}

bool accent_button(const char* label, ImVec2 size) {
    const Palette& p = palette();
    ImGui::PushStyleColor(ImGuiCol_Button, col(p.accent));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, col(p.accentHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, col(p.accentActive));
    ImGui::PushStyleColor(ImGuiCol_Text, col(p.accentText));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return pressed;
}

bool icon_button(const char* icon, const char* id, const char* tooltip, bool enabled) {
    const Palette& p = palette();
    const float side = ImGui::GetFrameHeight();
    const std::string label = std::string(icon) + "###" + id;
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, col(p.surfaceHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, col(p.surfaceActive));
    ImGui::PushStyleColor(ImGuiCol_Text, col(p.textMuted));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, ImGui::GetStyle().FramePadding.y));
    const bool pressed = ImGui::Button(label.c_str(), ImVec2(side, side));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    ImGui::EndDisabled();
    if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tooltip);
    return pressed;
}

bool toggle(const char* id, bool* value) {
    const Palette& p = palette();
    const float frame = ImGui::GetFrameHeight();
    const float height = std::round(frame * 0.72f);
    const float width = std::round(height * 1.85f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(width, frame));
    if (pressed) *value = !*value;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 min(at.x, at.y + std::round((frame - height) * 0.5f));
    const ImVec2 max(min.x + width, min.y + height);
    const ImU32 track = *value ? (hovered ? p.accentHovered : p.accent) : (hovered ? p.surfaceActive : p.surfaceHovered);
    draw->AddRectFilled(min, max, track, height * 0.5f);
    if (!*value) draw->AddRect(min, max, p.borderHovered, height * 0.5f);
    const float radius = height * 0.5f - std::max(2.0f, height * 0.16f);
    const float x = *value ? max.x - height * 0.5f : min.x + height * 0.5f;
    draw->AddCircleFilled(ImVec2(x, min.y + height * 0.5f), radius, *value ? p.accentText : p.textMuted);
    return pressed;
}

bool begin_row(const char* title, const char* description, float control_width) {
    if (!ImGui::BeginTable(title, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings)) return false;
    ImGui::TableSetupColumn("text", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthFixed, control_width);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(title);
    if (description && *description) {
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.9f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y * 0.6f);
        muted(description);
        ImGui::PopFont();
    }
    ImGui::TableNextColumn();
    return true;
}

void end_row() { ImGui::EndTable(); }

bool toggle_row(const char* title, const char* description, bool* value) {
    const float width = std::round(std::round(ImGui::GetFrameHeight() * 0.72f) * 1.85f);
    if (!begin_row(title, description, width)) return false;
    const bool changed = toggle((std::string("###") + title).c_str(), value);
    end_row();
    return changed;
}

bool segmented(const char* id, int* value, const char* const* labels, int count) {
    const Palette& p = palette();
    const ImGuiStyle& style = ImGui::GetStyle();
    float cell = 0.0f;
    for (int i = 0; i < count; ++i) cell = std::max(cell, ImGui::CalcTextSize(labels[i]).x);
    cell = std::round(cell + style.FramePadding.x * 2.4f);
    const float height = ImGui::GetFrameHeight();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float rounding = style.FrameRounding;
    draw->AddRectFilled(origin, ImVec2(origin.x + cell * static_cast<float>(count), origin.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg), rounding);
    bool changed = false;
    for (int i = 0; i < count; ++i) {
        const ImVec2 min(origin.x + cell * static_cast<float>(i), origin.y);
        const ImVec2 max(min.x + cell, min.y + height);
        ImGui::SetCursorScreenPos(min);
        const std::string item = std::string("###") + id + "-" + labels[i];
        if (ImGui::InvisibleButton(item.c_str(), ImVec2(cell, height)) && *value != i) { *value = i; changed = true; }
        const bool selected = *value == i;
        if (selected) draw->AddRectFilled(min, max, p.accent, rounding);
        else if (ImGui::IsItemHovered()) draw->AddRectFilled(min, max, p.surfaceHovered, rounding);
        const ImVec2 size = ImGui::CalcTextSize(labels[i]);
        draw->AddText(ImVec2(min.x + (cell - size.x) * 0.5f, min.y + (height - size.y) * 0.5f), selected ? p.accentText : p.text, labels[i]);
        if (i + 1 < count) ImGui::SameLine(0, 0);
    }
    return changed;
}

bool chip(const char* label, bool selected) {
    const Palette& p = palette();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ImGui::GetFrameHeight() * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x * 1.3f, ImGui::GetStyle().FramePadding.y));
    if (selected) {
        ImGui::PushStyleColor(ImGuiCol_Button, col(p.accent));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, col(p.accentHovered));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, col(p.accentActive));
        ImGui::PushStyleColor(ImGuiCol_Text, col(p.accentText));
    }
    const bool pressed = ImGui::Button(label);
    if (selected) ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(2);
    return pressed;
}

void begin_card(const char* id) {
    const Palette& p = palette();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col(p.surface));
    ImGui::PushStyleColor(ImGuiCol_Border, col(p.border));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em(1.1f), em(0.9f)));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
}

void end_card() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    ImGui::Dummy(ImVec2(0, em(0.3f)));
}

std::string ellipsized(const std::string& text, float width) {
    if (ImGui::CalcTextSize(text.c_str()).x <= width) return text;
    static const char* const dots = "\xE2\x80\xA6";
    // Cut on UTF-8 character boundaries only, longest fit first.
    size_t end = text.size();
    while (end > 0) {
        --end;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
        const std::string candidate = text.substr(0, end) + dots;
        if (ImGui::CalcTextSize(candidate.c_str()).x <= width) return candidate;
    }
    return dots;
}

std::vector<std::string> wrapped(const std::string& text, float width, int max_lines) {
    std::vector<std::string> lines;
    size_t at = 0;
    while (at < text.size() && static_cast<int>(lines.size()) < max_lines) {
        while (at < text.size() && text[at] == ' ') ++at;
        if (at >= text.size()) break;
        // The last line takes everything that is left and is cut to fit.
        if (static_cast<int>(lines.size()) + 1 == max_lines) {
            lines.push_back(ellipsized(text.substr(at), width));
            break;
        }
        // Otherwise take as many whole words as fit.
        size_t end = at, fit = at;
        while (end < text.size()) {
            size_t word = text.find(' ', end);
            if (word == std::string::npos) word = text.size();
            if (ImGui::CalcTextSize(text.c_str() + at, text.c_str() + word).x > width) break;
            fit = word;
            end = word;
            while (end < text.size() && text[end] == ' ') ++end;
        }
        if (fit == at) {
            // Not even the first word fits: it gets the line to itself, cut.
            size_t word = text.find(' ', at);
            if (word == std::string::npos) word = text.size();
            lines.push_back(ellipsized(text.substr(at, word - at), width));
            at = word;
        } else {
            lines.push_back(text.substr(at, fit - at));
            at = fit;
        }
    }
    return lines;
}

void draw_app_icon(ImDrawList* draw, const std::string& source, ImVec2 top_left, float size, ImU32 tint) {
    const float pixels = std::round(size);
    const ImVec2 at(std::round(top_left.x), std::round(top_left.y));
    if (const ImTextureID texture = icons::get(source, static_cast<int>(pixels))) {
        draw->AddImage(ImTextureRef(texture), at, ImVec2(at.x + pixels, at.y + pixels), ImVec2(0, 0), ImVec2(1, 1), tint);
        return;
    }
    // No icon to show (a missing file, a web address): a neutral tile keeps
    // the item visible and clickable so it can still be fixed or removed.
    const Palette& p = palette();
    draw->AddRectFilled(at, ImVec2(at.x + pixels, at.y + pixels), p.neutralFill, pixels * 0.22f);
    ImFont* font = fonts().regular;
    const float glyph = pixels * 0.62f;
    const ImVec2 extent = font->CalcTextSizeA(glyph, FLT_MAX, 0.0f, ICON_MD_APPS);
    draw->AddText(font, glyph, ImVec2(at.x + (pixels - extent.x) * 0.5f, at.y + (pixels - extent.y) * 0.5f), p.textMuted, ICON_MD_APPS);
}

void draw_item_icon(ImDrawList* draw, const app::BarItem& item, ImVec2 top_left, float size) {
    if (item.kind != app::BarItem::Kind::Folder || !item.icon.empty()) {
        draw_app_icon(draw, item.icon_source(), top_left, size);
        return;
    }
    const Palette& p = palette();
    const float pixels = std::round(size);
    const ImVec2 at(std::round(top_left.x), std::round(top_left.y));
    draw->AddRectFilled(at, ImVec2(at.x + pixels, at.y + pixels), with_alpha(p.textFaint, 70), pixels * 0.22f);
    const float inset = std::max(2.0f, std::round(pixels * 0.13f));
    const float gap = std::max(1.0f, std::round(pixels * 0.07f));
    const float mini = std::floor((pixels - 2.0f * inset - gap) * 0.5f);
    if (item.children.empty() || mini < 6.0f) {
        // Nothing in it yet, or no room for miniatures: a plain folder.
        ImFont* font = fonts().regular;
        const float glyph = pixels * 0.6f;
        const ImVec2 extent = font->CalcTextSizeA(glyph, FLT_MAX, 0.0f, ICON_MD_FOLDER);
        draw->AddText(font, glyph, ImVec2(at.x + (pixels - extent.x) * 0.5f, at.y + (pixels - extent.y) * 0.5f), p.textMuted, ICON_MD_FOLDER);
        return;
    }
    // Up to four, in a grid that is centered whatever it holds: one or two
    // apps sit in the middle of the tile rather than huddled in a corner.
    const size_t shown = std::min<size_t>(item.children.size(), 4);
    const float columns = shown > 1 ? 2.0f : 1.0f, rows = shown > 2 ? 2.0f : 1.0f;
    const float left = at.x + std::round((pixels - columns * mini - (columns - 1.0f) * gap) * 0.5f);
    const float top = at.y + std::round((pixels - rows * mini - (rows - 1.0f) * gap) * 0.5f);
    for (size_t i = 0; i < shown; ++i) {
        const ImVec2 corner(left + static_cast<float>(i % 2) * (mini + gap), top + static_cast<float>(i / 2) * (mini + gap));
        draw_app_icon(draw, item.children[i].icon_source(), corner, mini);
    }
}

ImVec2 monitor_center() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 bar = viewport->GetCenter();
    for (const ImGuiPlatformMonitor& monitor : ImGui::GetPlatformIO().Monitors) {
        const ImRect bounds(monitor.MainPos, ImVec2(monitor.MainPos.x + monitor.MainSize.x, monitor.MainPos.y + monitor.MainSize.y));
        if (bounds.Contains(bar)) return ImVec2(monitor.WorkPos.x + monitor.WorkSize.x * 0.5f, monitor.WorkPos.y + monitor.WorkSize.y * 0.5f);
    }
    return bar;
}

void center_next_window() {
    ImVec2 center = monitor_center();
    if (const ImGuiWindow* settings = ImGui::FindWindowByName(kSettingsWindow); settings && settings->WasActive && !settings->Hidden)
        center = settings->Rect().GetCenter();
    // Always, not Appearing: an auto-resizing modal has no size on its first
    // frame, so a one-off centre lands it down and to the right.
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
}

}
