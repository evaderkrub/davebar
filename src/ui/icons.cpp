#include "ui/icons.h"
#include "platform/gpu.h"
#include "platform/shell.h"
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace dbar::ui::icons {
namespace {

struct Entry {
    ImTextureID texture = 0;
    int pixels = 0;
    int last_used = 0;
    bool failed = false;
};

// source -> the sizes loaded for it. A handful per source at most.
std::unordered_map<std::string, std::vector<Entry>> cache;
int frame = 0;
int budget = 0;
bool waiting = false;

// Extraction costs a few milliseconds each. Dragging the size slider asks for
// every icon at a new size every frame; without a cap the drag would stutter.
constexpr int kLoadsPerFrame = 3;
constexpr int kKeepFrames = 600;

}

void begin_frame() {
    ++frame;
    budget = kLoadsPerFrame;
    waiting = false;
    if (frame % 120 != 0) return;
    for (auto it = cache.begin(); it != cache.end();) {
        std::vector<Entry>& entries = it->second;
        // Keep at least the most recent size so a source that is still on
        // screen never drops back to the placeholder.
        for (size_t i = entries.size(); i-- > 0;) {
            if (entries.size() <= 1 || frame - entries[i].last_used < kKeepFrames) continue;
            if (entries[i].texture) platform::gpu::destroy_texture(entries[i].texture);
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i));
        }
        const bool stale = entries.size() == 1 && frame - entries[0].last_used >= kKeepFrames * 4;
        if (stale) {
            if (entries[0].texture) platform::gpu::destroy_texture(entries[0].texture);
            it = cache.erase(it);
        } else {
            ++it;
        }
    }
}

ImTextureID get(const std::string& source, int pixels) {
    if (source.empty() || pixels <= 0) return 0;
    std::vector<Entry>& entries = cache[source];
    Entry* closest = nullptr;
    for (Entry& entry : entries) {
        if (entry.pixels == pixels) {
            entry.last_used = frame;
            return entry.texture;
        }
        if (entry.texture && (!closest || std::abs(entry.pixels - pixels) < std::abs(closest->pixels - pixels))) closest = &entry;
        // A source that failed once has no icon at any size; do not ask again.
        if (entry.failed) return 0;
    }
    if (budget <= 0) {
        waiting = true;
        if (closest) closest->last_used = frame;
        return closest ? closest->texture : ImTextureID(0);
    }
    --budget;
    Entry entry;
    entry.pixels = pixels;
    entry.last_used = frame;
    platform::shell::Image image;
    std::string error;
    if (platform::shell::load_icon(source, pixels, image, error) && !image.rgba.empty())
        entry.texture = platform::gpu::create_texture(image.rgba.data(), image.width, image.height);
    entry.failed = entry.texture == 0;
    entries.push_back(entry);
    return entry.texture;
}

bool pending() { return waiting; }

void clear() {
    for (auto& [source, entries] : cache)
        for (Entry& entry : entries)
            if (entry.texture) platform::gpu::destroy_texture(entry.texture);
    cache.clear();
}

int loaded_count() {
    int count = 0;
    for (const auto& [source, entries] : cache)
        for (const Entry& entry : entries) count += entry.texture ? 1 : 0;
    return count;
}

}
