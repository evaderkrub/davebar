#pragma once
#include "app/state.h"
#include "imgui.h"

namespace dbar::ui {

struct Fonts {
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* italic = nullptr;
    ImFont* mono = nullptr;
};
void set_fonts(Fonts fonts);
const Fonts& fonts();

// Window titles double as test-engine references, so they live in one place.
inline constexpr const char* kBarWindow = "##Bar";
inline constexpr const char* kSettingsWindow = "DaveBar Settings";
inline constexpr const char* kAboutPopup = "About";
inline constexpr const char* kErrorPopup = "Something went wrong";
inline constexpr const char* kPickerPopup = "Add apps";
inline constexpr const char* kEditorPopup = "Edit item";

// Draws one frame of the whole interface. Reads and edits `state` but owns
// nothing; everything persistent lives in app::AppState.
void draw_workspace(app::AppState& state);

// The color app names are drawn in on the bar: the user's choice, or the
// theme's text color when they have not made one.
ImU32 label_color(const app::Settings& settings);
// Likewise for separator lines; left alone they use the theme's faint text color.
ImU32 separator_color(const app::Settings& settings);

// How many running marks the bar drew on its last frame. For tests.
int running_marks_drawn();

// The pieces, one per file.
void draw_bar(app::AppState& state);
void draw_settings(app::AppState& state);
void draw_dialogs(app::AppState& state);

}
