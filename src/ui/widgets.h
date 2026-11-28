// Small drawing helpers shared by the bar, the settings window and the dialogs.
#pragma once
#include "app/state.h"
#include "imgui.h"
#include <string>
#include <vector>

namespace dbar::ui {

ImVec4 col(ImU32 color);

// Sizes are in multiples of the current font size so every hand-placed gap
// follows the interface scale without a separate multiplier.
float em(float value);

// "icon  Text###Text": the visible label carries the icon, the id is the
// plain text so tests and saved state can address it without the glyph.
std::string labelled(const char* icon, const char* text);
bool menu_item(const char* icon, const char* text, const char* shortcut = nullptr, bool selected = false, bool enabled = true);

void heading(const char* text, float size = 1.0f);
void muted(const char* text);
// Small caption above a group of controls.
void section(const char* text);

bool accent_button(const char* label, ImVec2 size = ImVec2(0, 0));
// Borderless square button holding one icon glyph, for row actions.
bool icon_button(const char* icon, const char* id, const char* tooltip, bool enabled = true);

// A switch. `id` is the widget id; the caption is drawn by the caller.
bool toggle(const char* id, bool* value);
// One settings line: title and explanation on the left, a control of
// `control_width` on the right. Submit the control, then end_row(), only if
// begin_row() returned true.
bool begin_row(const char* title, const char* description, float control_width);
void end_row();
// A settings line whose control is a switch. Its id is "###<title>".
bool toggle_row(const char* title, const char* description, bool* value);
// Mutually exclusive choices drawn as one joined control. Ids are
// "<id>-<label>" so tests can address a choice by name.
bool segmented(const char* id, int* value, const char* const* labels, int count);
// A pill-shaped option, filled when selected.
bool chip(const char* label, bool selected);

// A bordered, padded block that grows to fit its content.
void begin_card(const char* id);
void end_card();

// Text cut to `width` with a trailing ellipsis.
std::string ellipsized(const std::string& text, float width);

// Text broken at spaces into at most `max_lines` lines no wider than `width`.
// Whatever does not fit ends the last line with an ellipsis, as does a single
// word too long for a line.
std::vector<std::string> wrapped(const std::string& text, float width, int max_lines);

// Draws an app icon, or a generic glyph when the source has none.
void draw_app_icon(ImDrawList* draw, const std::string& source, ImVec2 top_left, float size, ImU32 tint = IM_COL32_WHITE);

// The picture for any bar item. A folder without an icon of its own is a
// tile showing its first four apps in miniature, so it can be told from
// another folder at a glance.
void draw_item_icon(ImDrawList* draw, const app::BarItem& item, ImVec2 top_left, float size);

// Middle of the work area of the monitor the bar is on.
ImVec2 monitor_center();
// Centers the next window where the user is looking: over the settings
// window when it is open, otherwise in the middle of the bar's monitor.
void center_next_window();

}
