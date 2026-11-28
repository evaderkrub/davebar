#include "platform/platform.h"
#include <SDL3/SDL.h>
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace dbar::platform {

std::filesystem::path executable_directory() {
    // Long-path aware: MAX_PATH is too small for a deeply nested Dropbox folder.
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    buffer.resize(length);
    return std::filesystem::path(buffer).parent_path();
}

namespace host {
namespace {

UINT appbar_message = 0;
bool registered = false;       // the window currently owns a reserved strip
bool subclassed = false;
bool wants_topmost = false;
bool reserving = false;
bool layout_changed = false;

HWND handle_of(SDL_Window* window) {
    return static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
}

APPBARDATA appbar(HWND hwnd) {
    APPBARDATA data{};
    data.cbSize = sizeof(data);
    data.hWnd = hwnd;
    return data;
}

// Appbar notifications are sent, not posted, so they never reach SDL's event
// queue; the window has to be subclassed to hear them.
LRESULT CALLBACK bar_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
    if (appbar_message && message == appbar_message) {
        if (wparam == ABN_POSCHANGED) layout_changed = true;
        // A full-screen video or game owns the whole monitor; a bar that
        // stayed on top of it would be the one thing the user cannot hide.
        if (wparam == ABN_FULLSCREENAPP)
            SetWindowPos(hwnd, lparam ? HWND_BOTTOM : (wants_topmost ? HWND_TOPMOST : HWND_NOTOPMOST), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return 0;
    }
    if (registered && (message == WM_ACTIVATE || message == WM_WINDOWPOSCHANGED)) {
        APPBARDATA data = appbar(hwnd);
        SHAppBarMessage(message == WM_ACTIVATE ? ABM_ACTIVATE : ABM_WINDOWPOSCHANGED, &data);
    }
    // Without a reservation nothing tells the bar the work area moved except
    // this broadcast. With one, the broadcast is partly our own doing and
    // ABN_POSCHANGED already covers everyone else's.
    if (message == WM_SETTINGCHANGE && wparam == SPI_SETWORKAREA && !reserving) layout_changed = true;
    return DefSubclassProc(hwnd, message, wparam, lparam);
}

RECT strip(const RECT& outer, app::Edge edge, int thickness) {
    RECT rect = outer;
    switch (edge) {
    case app::Edge::Bottom: rect.top = rect.bottom - thickness; break;
    case app::Edge::Top: rect.bottom = rect.top + thickness; break;
    case app::Edge::Left: rect.right = rect.left + thickness; break;
    case app::Edge::Right: rect.left = rect.right - thickness; break;
    }
    return rect;
}

UINT appbar_edge(app::Edge edge) {
    switch (edge) {
    case app::Edge::Bottom: return ABE_BOTTOM;
    case app::Edge::Top: return ABE_TOP;
    case app::Edge::Left: return ABE_LEFT;
    case app::Edge::Right: return ABE_RIGHT;
    }
    return ABE_BOTTOM;
}

RECT to_rect(const SDL_Rect& r) { return RECT{r.x, r.y, r.x + r.w, r.y + r.h}; }

}

void style_window(void* native_handle, bool dark, Corners corners) {
    const HWND hwnd = static_cast<HWND>(native_handle);
    if (!hwnd) return;
    // SDL does not pick up the resource icon by itself; without this the
    // taskbar and title bar show the generic application icon.
    for (const auto [kind, size] : {std::pair{ICON_SMALL, 32}, std::pair{ICON_BIG, 256}}) {
        const HANDLE icon = LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_SHARED);
        if (icon) SendMessageW(hwnd, WM_SETICON, static_cast<WPARAM>(kind), reinterpret_cast<LPARAM>(icon));
    }
    const BOOL value = dark ? TRUE : FALSE;
    // Attribute 20 is DWMWA_USE_IMMERSIVE_DARK_MODE and 33 is
    // DWMWA_WINDOW_CORNER_PREFERENCE; older SDKs lack the names and older
    // Windows versions ignore the calls.
    DwmSetWindowAttribute(hwnd, 20, &value, sizeof(value));
    const DWORD preference = corners == Corners::Square ? 1u : corners == Corners::Round ? 2u : 3u;
    DwmSetWindowAttribute(hwnd, 33, &preference, sizeof(preference));
}

int dock(SDL_Window* window, const Dock& request) {
    const HWND hwnd = handle_of(window);
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    if (!hwnd || !displays || count <= 0) { SDL_free(displays); return 0; }
    const int monitor = std::clamp(request.monitor, 0, count - 1);
    const SDL_DisplayID display = displays[monitor];
    SDL_free(displays);
    SDL_Rect full{}, usable{};
    SDL_GetDisplayBounds(display, &full);
    if (!SDL_GetDisplayUsableBounds(display, &usable)) usable = full;

    if (!subclassed) {
        appbar_message = RegisterWindowMessageW(L"DaveBarAppBarCallback");
        subclassed = SetWindowSubclass(hwnd, bar_proc, 1, 0) != FALSE;
    }
    wants_topmost = request.topmost;
    reserving = request.reserve;
    RECT rect{};
    if (request.reserve) {
        if (!registered) {
            APPBARDATA data = appbar(hwnd);
            data.uCallbackMessage = appbar_message;
            registered = SHAppBarMessage(ABM_NEW, &data) != 0;
        }
        // Propose the strip at the monitor's edge, let Windows push it inward
        // past the taskbar and any other docked bar, then restore our
        // thickness measured from wherever the outer edge ended up.
        APPBARDATA data = appbar(hwnd);
        data.uEdge = appbar_edge(request.edge);
        data.rc = strip(to_rect(full), request.edge, request.thickness);
        SHAppBarMessage(ABM_QUERYPOS, &data);
        data.rc = strip(data.rc, request.edge, request.thickness);
        SHAppBarMessage(ABM_SETPOS, &data);
        rect = data.rc;
    } else {
        if (registered) undock(window);
        rect = strip(to_rect(usable), request.edge, request.thickness);
    }
    SDL_SetWindowSize(window, rect.right - rect.left, rect.bottom - rect.top);
    SDL_SetWindowPosition(window, rect.left, rect.top);
    SDL_SetWindowAlwaysOnTop(window, request.topmost);
    return monitor;
}

void undock(SDL_Window* window) {
    if (!registered) return;
    APPBARDATA data = appbar(handle_of(window));
    SHAppBarMessage(ABM_REMOVE, &data);
    registered = false;
}

bool claim_single_instance() {
    // Deliberately never closed: the claim lasts exactly as long as the process.
    const HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\DaveBar.SingleInstance");
    return mutex && GetLastError() != ERROR_ALREADY_EXISTS;
}

bool take_layout_changed() { return std::exchange(layout_changed, false); }

bool save_window(void* native_handle, const std::filesystem::path& file) {
    const HWND hwnd = static_cast<HWND>(native_handle);
    RECT bounds{};
    if (!hwnd || !GetWindowRect(hwnd, &bounds)) return false;
    const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0) return false;
    const HDC screen = GetDC(nullptr);
    const HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO format{};
    format.bmiHeader.biSize = sizeof(format.bmiHeader);
    format.bmiHeader.biWidth = width;
    format.bmiHeader.biHeight = height; // bottom-up, the order a BMP file stores
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    format.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const HBITMAP bitmap = CreateDIBSection(screen, &format, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bitmap && bits) {
        const HGDIOBJ previous = SelectObject(memory, bitmap);
        // Flag 2 is PW_RENDERFULLCONTENT: without it a Direct3D window prints black.
        ok = PrintWindow(hwnd, memory, 2) != FALSE;
        GdiFlush();
        SelectObject(memory, previous);
        if (ok) {
            const DWORD size = static_cast<DWORD>(width) * static_cast<DWORD>(height) * 4;
            BITMAPFILEHEADER header{};
            header.bfType = 0x4D42; // "BM"
            header.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
            header.bfSize = header.bfOffBits + size;
            std::ofstream stream(file, std::ios::binary | std::ios::trunc);
            stream.write(reinterpret_cast<const char*>(&header), sizeof(header));
            stream.write(reinterpret_cast<const char*>(&format.bmiHeader), sizeof(format.bmiHeader));
            stream.write(static_cast<const char*>(bits), size);
            ok = static_cast<bool>(stream);
        }
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return ok;
}

}
}
