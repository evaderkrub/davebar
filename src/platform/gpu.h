// The renderer. Direct3D 11 rather than SDL's 2D renderer because the bar's
// menus, tooltips and settings have to open as their own top-level windows
// outside a strip a few dozen pixels tall, and Dear ImGui can only do that
// (multi-viewports) on a backend that owns its swap chains.
#pragma once
#include <cstdint>
#include <string>

struct SDL_Window;
struct ImDrawData;

namespace dbar::platform::gpu {

bool init(SDL_Window* window, std::string& error);
void shutdown();

// Dear ImGui renderer backend lifetime; the context must exist.
void imgui_init();
void imgui_shutdown();
void imgui_new_frame();

// Clears the main window, draws, and presents. Follows the window's size.
void render(ImDrawData* draw_data, float r, float g, float b, bool vsync);

// Textures for app icons. The id is what ImGui::Image takes; 0 means failure.
std::uint64_t create_texture(const std::uint8_t* rgba, int width, int height);
void destroy_texture(std::uint64_t id);

}
