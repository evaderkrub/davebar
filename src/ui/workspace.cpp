#include "ui/workspace.h"
#include "ui/icons.h"
#include "imgui_internal.h"
#include <cstring>

namespace dbar::ui {
namespace {

Fonts loaded_fonts;

bool over_bar() {
    const ImGuiWindow* hovered = ImGui::GetCurrentContext()->HoveredWindow;
    return hovered && hovered->RootWindow && std::strcmp(hovered->RootWindow->Name, kBarWindow) == 0;
}

void shortcuts(app::AppState& s) {
    // Global routing: the keys work whichever of our windows has focus, but a
    // text field that wants the same chord still wins because it claims the
    // key first.
    constexpr ImGuiInputFlags global = ImGuiInputFlags_RouteGlobal;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Equal, global) || ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_KeypadAdd, global)) app::apply(s, app::Command::ZoomIn);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Minus, global) || ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_KeypadSubtract, global)) app::apply(s, app::Command::ZoomOut);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_0, global) || ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Keypad0, global)) app::apply(s, app::Command::ZoomReset);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Comma, global)) app::apply(s, app::Command::ShowSettings);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Q, global)) app::apply(s, app::Command::Quit);
    if (ImGui::Shortcut(ImGuiKey_F1, global)) app::apply(s, app::Command::ShowAbout);
    // Ctrl+wheel scales the interface, except over the bar, where the same
    // gesture resizes the icons instead (handled by the bar itself).
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && io.MouseWheel != 0.0f && !over_bar() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
        app::apply(s, io.MouseWheel > 0 ? app::Command::ZoomIn : app::Command::ZoomOut);
}

}

void set_fonts(Fonts value) { loaded_fonts = value; }
const Fonts& fonts() { return loaded_fonts; }

void draw_workspace(app::AppState& s) {
    icons::begin_frame();
    shortcuts(s);
    draw_bar(s);
    draw_settings(s);
    draw_dialogs(s);
    // Moves between the bar and folders were only noted while the lists
    // were on screen; nothing is drawing from them any more.
    app::apply_moves(s);
}

}
