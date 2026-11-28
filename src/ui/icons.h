// App icons as textures. The cache is keyed by where the icon comes from and
// the pixel size it was extracted at, because Windows stores several sizes in
// one file and a 32-pixel image stretched to 96 looks like a mistake.
#pragma once
#include "imgui.h"
#include <string>

namespace dbar::ui::icons {

// The texture for `source` at `pixels`, or the closest size already loaded
// while the exact one waits its turn. 0 if the source has no icon at all.
ImTextureID get(const std::string& source, int pixels);

// Call once per frame before any get(): resets the per-frame extraction
// budget and frees sizes nobody has asked for in a while.
void begin_frame();

// True while some icon is still waiting for its turn, so the frame loop
// knows not to go to sleep yet.
bool pending();

// Releases every texture. Must run before the renderer shuts down.
void clear();

int loaded_count();

}
