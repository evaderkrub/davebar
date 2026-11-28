#include "platform/shell.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <propsys.h>
#include <appmodel.h>
#include <shobjidl.h>
#include <knownfolders.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>

using Microsoft::WRL::ComPtr;

namespace dbar::platform::shell {
namespace {

constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kRunValue = L"DaveBar";
constexpr const wchar_t* kAppsFolder = L"shell:AppsFolder\\";

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length, nullptr, nullptr);
    return out;
}

std::string system_message(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                        nullptr, code, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring text(buffer ? buffer : L"", length);
    if (buffer) LocalFree(buffer);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r' || text.back() == L' ')) text.pop_back();
    if (text.empty()) text = L"Windows error " + std::to_wstring(code) + L".";
    return narrow(text);
}

// COM is entered per call rather than once per process so these functions
// work from whichever thread happens to call them (the app-list scan runs on
// a worker). A thread already in a different apartment still works; it just
// must not be balanced with an uninitialize.
struct ComScope {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~ComScope() { if (SUCCEEDED(result)) CoUninitialize(); }
};

std::wstring expand(const std::wstring& text) {
    if (text.find(L'%') == std::wstring::npos) return text;
    std::wstring out(32768, L'\0');
    const DWORD length = ExpandEnvironmentStringsW(text.c_str(), out.data(), static_cast<DWORD>(out.size()));
    if (length == 0 || length > out.size()) return text;
    out.resize(length - 1);
    return out;
}

bool is_shell_name(const std::wstring& text) {
    return text.size() >= 6 && _wcsnicmp(text.c_str(), L"shell:", 6) == 0;
}

// "notepad.exe" on its own is a legitimate target; find it the way Run does.
std::wstring resolve(const std::wstring& raw) {
    std::wstring text = expand(raw);
    if (text.empty() || is_shell_name(text) || text.find_first_of(L"\\/:") != std::wstring::npos) return text;
    std::wstring found(32768, L'\0');
    const DWORD length = SearchPathW(nullptr, text.c_str(), L".exe", static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (length == 0 || length >= found.size()) return text;
    found.resize(length);
    return found;
}

std::wstring lower_extension(const std::wstring& file) {
    const size_t dot = file.find_last_of(L'.');
    const size_t slash = file.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) return {};
    std::wstring ext = file.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return ext;
}

// Splits "C:\x\shell32.dll,-152" into file and index. A plain path that merely
// contains a comma is left whole: the suffix has to be a number.
bool split_icon_source(const std::wstring& source, std::wstring& file, int& index) {
    file = source;
    index = 0;
    const size_t comma = source.find_last_of(L',');
    if (comma == std::wstring::npos || comma + 1 >= source.size()) return false;
    size_t i = comma + 1;
    if (source[i] == L'-') ++i;
    if (i >= source.size()) return false;
    for (size_t k = i; k < source.size(); ++k)
        if (!std::iswdigit(source[k])) return false;
    file = source.substr(0, comma);
    index = _wtoi(source.c_str() + comma + 1);
    return true;
}

// Reads any bitmap as top-down 32-bit BGRA. Returns false if GDI refuses.
bool read_pixels(HBITMAP bitmap, int& width, int& height, std::vector<std::uint8_t>& bgra) {
    BITMAP info{};
    if (!bitmap || !GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight == 0) return false;
    width = info.bmWidth;
    height = info.bmHeight < 0 ? -info.bmHeight : info.bmHeight;
    BITMAPINFO format{};
    format.bmiHeader.biSize = sizeof(format.bmiHeader);
    format.bmiHeader.biWidth = width;
    format.bmiHeader.biHeight = -height; // negative: first row is the top one
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    format.bmiHeader.biCompression = BI_RGB;
    bgra.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    const HDC dc = GetDC(nullptr);
    const int rows = GetDIBits(dc, bitmap, 0, static_cast<UINT>(height), bgra.data(), &format, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    return rows == height;
}

// `mask` is the icon's AND mask for old icons that carry no alpha channel.
bool to_image(HBITMAP color, HBITMAP mask, bool premultiplied, Image& out) {
    std::vector<std::uint8_t> bgra;
    if (!read_pixels(color, out.width, out.height, bgra)) return false;
    const size_t count = bgra.size() / 4;
    bool has_alpha = false;
    for (size_t i = 0; i < count && !has_alpha; ++i) has_alpha = bgra[i * 4 + 3] != 0;
    std::vector<std::uint8_t> mask_bits;
    int mask_width = 0, mask_height = 0;
    const bool use_mask = !has_alpha && mask && read_pixels(mask, mask_width, mask_height, mask_bits) &&
                          mask_width == out.width && mask_height >= out.height;
    out.rgba.resize(bgra.size());
    for (size_t i = 0; i < count; ++i) {
        unsigned b = bgra[i * 4], g = bgra[i * 4 + 1], r = bgra[i * 4 + 2], a = bgra[i * 4 + 3];
        if (!has_alpha) {
            a = use_mask && mask_bits[i * 4] != 0 ? 0u : 255u;
        } else if (premultiplied && a != 0 && a != 255) {
            r = std::min(255u, r * 255u / a);
            g = std::min(255u, g * 255u / a);
            b = std::min(255u, b * 255u / a);
        }
        out.rgba[i * 4] = static_cast<std::uint8_t>(r);
        out.rgba[i * 4 + 1] = static_cast<std::uint8_t>(g);
        out.rgba[i * 4 + 2] = static_cast<std::uint8_t>(b);
        out.rgba[i * 4 + 3] = static_cast<std::uint8_t>(a);
    }
    return true;
}

// Resource icons: asks for the exact size, so Windows picks the closest
// image in the file instead of stretching the 32-pixel one.
bool icon_from_resource(const std::wstring& file, int index, int size, Image& out) {
    HICON icon = nullptr;
    UINT id = 0;
    const UINT count = PrivateExtractIconsW(file.c_str(), index, size, size, &icon, &id, 1, 0);
    if (count == 0 || count == static_cast<UINT>(-1) || !icon) return false;
    ICONINFO info{};
    bool ok = false;
    if (GetIconInfo(icon, &info)) {
        ok = info.hbmColor && to_image(info.hbmColor, info.hbmMask, false, out);
        if (info.hbmColor) DeleteObject(info.hbmColor);
        if (info.hbmMask) DeleteObject(info.hbmMask);
    }
    DestroyIcon(icon);
    return ok;
}

// Everything else (documents, folders, store apps, .url files) goes through
// the shell, which knows the icon for any item it can name.
bool icon_from_shell(const std::wstring& name, int size, Image& out) {
    ComScope com;
    ComPtr<IShellItemImageFactory> factory;
    if (FAILED(SHCreateItemFromParsingName(name.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return false;
    HBITMAP bitmap = nullptr;
    if (FAILED(factory->GetImage(SIZE{size, size}, SIIGBF_ICONONLY, &bitmap)) || !bitmap) return false;
    const bool ok = to_image(bitmap, nullptr, true, out);
    DeleteObject(bitmap);
    return ok;
}

bool file_exists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES;
}

}

bool load_icon(const std::string& source, int size, Image& out, std::string& error) {
    out = Image{};
    if (source.empty() || size <= 0) { error = "No icon source."; return false; }
    std::wstring file;
    int index = 0;
    const bool indexed = split_icon_source(widen(source), file, index);
    file = resolve(file);
    const std::wstring ext = lower_extension(file);
    const bool resource = indexed || ext == L".exe" || ext == L".dll" || ext == L".ico" || ext == L".cpl" || ext == L".icl";
    if (resource && icon_from_resource(file, index, size, out)) return true;
    if (icon_from_shell(file, size, out)) return true;
    error = "No icon available for " + narrow(file) + ".";
    return false;
}

bool launch(const Launch& request, std::string& error) {
    const std::wstring file = resolve(widen(request.target));
    if (file.empty()) { error = "This item has no target to open."; return false; }
    const std::wstring arguments = expand(widen(request.arguments));
    std::wstring directory = expand(widen(request.start_in));
    // Many programs look for their data beside the executable, and Explorer
    // starts them there; a launcher that left them in its own folder would
    // break those.
    if (directory.empty() && !is_shell_name(file)) {
        const size_t slash = file.find_last_of(L"\\/");
        if (slash != std::wstring::npos && file_exists(file) && !(GetFileAttributesW(file.c_str()) & FILE_ATTRIBUTE_DIRECTORY))
            directory = file.substr(0, slash);
    }
    ComScope com;
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    // NO_UI: a failure comes back as an error string for the app's own modal
    // instead of a system message box the bar knows nothing about.
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.lpVerb = request.elevated ? L"runas" : nullptr;
    info.lpFile = file.c_str();
    info.lpParameters = arguments.empty() ? nullptr : arguments.c_str();
    info.lpDirectory = directory.empty() ? nullptr : directory.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) return true;
    const DWORD code = GetLastError();
    // Declining the elevation prompt is a decision, not a fault.
    if (code == ERROR_CANCELLED) { error.clear(); return false; }
    error = "Could not open " + narrow(file) + ": " + system_message(code);
    return false;
}

bool reveal(const std::string& target, std::string& error) {
    const std::wstring file = resolve(widen(target));
    if (is_shell_name(file) || !file_exists(file)) { error = "This item is not a file on disk, so it has no location to show."; return false; }
    const std::wstring parameters = L"/select,\"" + file + L"\"";
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", L"explorer.exe", parameters.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) > 32) return true;
    error = "Could not open Explorer.";
    return false;
}

void describe(const std::string& path, Shortcut& out) {
    out = Shortcut{};
    const std::wstring file = widen(path);
    out.target = path;
    const size_t slash = file.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? file : file.substr(slash + 1);
    const std::wstring ext = lower_extension(name);
    if (!ext.empty() && name.size() > ext.size()) name.resize(name.size() - ext.size());
    out.name = narrow(name);
    if (ext != L".lnk") return;

    ComScope com;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persist;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || FAILED(link.As(&persist))) return;
    if (FAILED(persist->Load(file.c_str(), STGM_READ))) return;
    std::wstring buffer(32768, L'\0');
    const int capacity = static_cast<int>(buffer.size());
    if (FAILED(link->GetPath(buffer.data(), capacity, nullptr, 0))) return;
    const std::wstring target = expand(buffer.c_str());
    // Installer-advertised shortcuts have no real path; those stay pointed at
    // the .lnk itself, which the shell still knows how to start.
    if (target.empty() || !file_exists(target)) return;
    out.target = narrow(target);
    if (SUCCEEDED(link->GetArguments(buffer.data(), capacity))) out.arguments = narrow(buffer.c_str());
    if (SUCCEEDED(link->GetWorkingDirectory(buffer.data(), capacity))) out.start_in = narrow(buffer.c_str());
    int index = 0;
    if (SUCCEEDED(link->GetIconLocation(buffer.data(), capacity, &index))) {
        const std::wstring icon = expand(buffer.c_str());
        const bool same_as_target = _wcsicmp(icon.c_str(), target.c_str()) == 0 && index == 0;
        if (!icon.empty() && !same_as_target && file_exists(icon))
            out.icon = narrow(icon) + (index != 0 ? "," + std::to_string(index) : std::string());
    }
}

std::vector<InstalledApp> installed_apps() {
    std::vector<InstalledApp> apps;
    ComScope com;
    ComPtr<IShellItem> folder;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder)))) return apps;
    ComPtr<IEnumShellItems> items;
    if (FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) return apps;
    for (;;) {
        ComPtr<IShellItem> item;
        if (items->Next(1, &item, nullptr) != S_OK) break;
        PWSTR name = nullptr, id = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id)) &&
            name && id && *name && *id)
            apps.push_back({narrow(name), narrow(std::wstring(kAppsFolder) + id)});
        if (name) CoTaskMemFree(name);
        if (id) CoTaskMemFree(id);
    }
    std::sort(apps.begin(), apps.end(), [](const InstalledApp& a, const InstalledApp& b) {
        const int order = _stricmp(a.name.c_str(), b.name.c_str());
        return order != 0 ? order < 0 : a.target < b.target;
    });
    return apps;
}

bool run_at_startup_enabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;
    const bool present = RegQueryValueExW(key, kRunValue, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(key);
    return present;
}

bool set_run_at_startup(bool enabled, std::string& error) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) { error = "Could not open the startup list: " + system_message(static_cast<DWORD>(status)); return false; }
    if (enabled) {
        std::wstring exe(32768, L'\0');
        exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
        const std::wstring command = L"\"" + exe + L"\"";
        status = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                                static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        status = RegDeleteValueW(key, kRunValue);
        if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    if (status == ERROR_SUCCESS) return true;
    error = "Could not change the startup list: " + system_message(static_cast<DWORD>(status));
    return false;
}

namespace {

// Spelled out rather than taken from propkey.h so nothing extra is linked.
const PROPERTYKEY kAppUserModelId = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
const PROPERTYKEY kLinkTargetParsingPath = {{0xB9B4B3FC, 0x2B51, 0x4A42, {0xB5, 0xD8, 0x32, 0x41, 0x46, 0xAF, 0xCF, 0x25}}, 2};

void add_unique(std::vector<std::string>& list, std::string value) {
    if (value.empty()) return;
    for (const std::string& existing : list)
        if (_stricmp(existing.c_str(), value.c_str()) == 0) return;
    list.push_back(std::move(value));
}

BOOL CALLBACK collect_window(HWND hwnd, LPARAM parameter) {
    std::vector<OpenWindow>& windows = *reinterpret_cast<std::vector<OpenWindow>*>(parameter);
    // The windows a person would call "open": visible, not owned by another
    // window, not a tool palette, with a title. The taskbar uses much the
    // same test.
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) || GetWindowTextLengthW(hwnd) == 0) return TRUE;
    if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    // Cloaked windows exist but are not shown: suspended Store apps and
    // windows on other virtual desktops. 14 is DWMWA_CLOAKED.
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, 14, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
    // The desktop itself is a window of Explorer's; counting it would mark
    // File Explorer as open on every machine, always.
    wchar_t window_class[64] = {};
    GetClassNameW(hwnd, window_class, 64);
    if (wcscmp(window_class, L"Progman") == 0 || wcscmp(window_class, L"WorkerW") == 0) return TRUE;

    OpenWindow window;
    window.handle = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(hwnd));
    ComPtr<IPropertyStore> store;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store)))) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(store->GetValue(kAppUserModelId, &value)) && value.vt == VT_LPWSTR && value.pwszVal) add_unique(window.app_ids, narrow(value.pwszVal));
        PropVariantClear(&value);
    }
    DWORD process_id = 0;
    GetWindowThreadProcessId(hwnd, &process_id);
    if (const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_id)) {
        std::wstring path(32768, L'\0');
        DWORD length = static_cast<DWORD>(path.size());
        if (QueryFullProcessImageNameW(process, 0, path.data(), &length)) {
            path.resize(length);
            window.executable = narrow(path);
        }
        wchar_t id[512];
        UINT32 id_length = 512;
        if (GetApplicationUserModelId(process, &id_length, id) == ERROR_SUCCESS) add_unique(window.app_ids, narrow(id));
        CloseHandle(process);
    }
    windows.push_back(std::move(window));
    return TRUE;
}

}

std::string executable_for(const std::string& target) {
    const std::wstring file = resolve(widen(target));
    if (file.empty()) return {};
    if (!is_shell_name(file)) return lower_extension(file) == L".lnk" ? std::string() : narrow(file);
    ComScope com;
    ComPtr<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName(file.c_str(), nullptr, IID_PPV_ARGS(&item)))) return {};
    PWSTR path = nullptr;
    std::string result;
    if (SUCCEEDED(item->GetString(kLinkTargetParsingPath, &path)) && path) {
        const std::wstring found = expand(path);
        // Some entries answer with an id rather than a file; only a real
        // program on disk is of use for matching against running ones.
        if (found.find(L'\\') != std::wstring::npos && file_exists(found)) result = narrow(found);
    }
    if (path) CoTaskMemFree(path);
    return result;
}

std::vector<OpenWindow> open_windows() {
    std::vector<OpenWindow> windows;
    ComScope com;
    // EnumWindows walks from the front of the desktop to the back, which is
    // the order "the window the user last used" wants.
    EnumWindows(collect_window, reinterpret_cast<LPARAM>(&windows));
    return windows;
}

bool activate_window(std::uint64_t handle) {
    const HWND hwnd = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(handle));
    if (!hwnd || !IsWindow(hwnd)) return false;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    // Allowed because this is called straight from the user's own click on
    // the bar; Windows refuses the same call from a program acting alone.
    SetForegroundWindow(hwnd);
    return true;
}

Running running_apps() {
    Running running;
    for (OpenWindow& window : open_windows()) {
        add_unique(running.executables, std::move(window.executable));
        for (std::string& id : window.app_ids) add_unique(running.app_ids, std::move(id));
    }
    std::sort(running.executables.begin(), running.executables.end());
    std::sort(running.app_ids.begin(), running.app_ids.end());
    return running;
}

std::vector<std::pair<std::string, std::string>> usual_folders() {
    std::vector<std::pair<std::string, std::string>> folders;
    const std::pair<const char*, const KNOWNFOLDERID*> wanted[] = {{"Desktop", &FOLDERID_Desktop}, {"Documents", &FOLDERID_Documents}, {"Downloads", &FOLDERID_Downloads}};
    for (const auto& [name, id] : wanted) {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, KF_FLAG_DEFAULT, nullptr, &path)) && path && file_exists(path)) folders.emplace_back(name, narrow(path));
        if (path) CoTaskMemFree(path);
    }
    return folders;
}

std::string windows_directory() {
    std::wstring buffer(MAX_PATH, L'\0');
    buffer.resize(GetWindowsDirectoryW(buffer.data(), static_cast<UINT>(buffer.size())));
    return narrow(buffer);
}

}
