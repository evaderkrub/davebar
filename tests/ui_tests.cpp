// End-to-end tests: the real application, driven through its widgets by the
// Dear ImGui test engine. Launches are recorded instead of performed, and the
// bar neither reserves screen space nor stays on top while these run.
#include "app/state.h"
#include "platform/platform.h"
#include "platform/shell.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui/workspace.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_test_engine/imgui_te_context.h"
#include "imgui_test_engine/imgui_te_engine.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

using namespace dbar;

static app::AppState& state(ImGuiTestContext* ctx) { return *static_cast<app::AppState*>(ctx->Test->UserData); }

static ImGuiWindow* shown(const char* name) {
    ImGuiWindow* window = ImGui::FindWindowByName(name);
    return window && window->WasActive && !window->Hidden ? window : nullptr;
}

static bool close_to(float a, float b) { return std::fabs(a - b) < 1e-3f; }

// Screenshots are opt-in: set APP_TEST_SCREENSHOTS to a folder to review the
// interface by eye. Each is one window, drawn by the window itself.
//
// The test script runs on its own thread while the window's thread waits for
// it, and asking a window to draw itself needs that thread; so the script
// only leaves a request here and the frame loop carries it out.
static void* capture_window = nullptr;
static std::filesystem::path capture_file;
static bool capture_saved = false;
void capture_test_frame() {
    if (!capture_window) return;
    capture_saved = platform::host::save_window(capture_window, capture_file);
    capture_window = nullptr;
}

static void capture(ImGuiTestContext* ctx, const char* name, const char* window_name) {
    const char* folder = std::getenv("APP_TEST_SCREENSHOTS");
    if (!folder) return;
    ctx->Yield(4);
    const ImGuiWindow* window = std::strcmp(window_name, "//$FOCUSED") == 0 ? ImGui::GetCurrentContext()->NavWindow : shown(window_name);
    IM_CHECK(window != nullptr);
    std::filesystem::create_directories(folder);
    capture_file = std::filesystem::path(folder) / (std::string(name) + ".bmp");
    capture_saved = false;
    capture_window = window->Viewport->PlatformHandleRaw;
    ctx->Yield(3);
    IM_CHECK(capture_saved);
}

static std::string bar_item(const app::BarItem& item) {
    char ref[64];
    std::snprintf(ref, sizeof(ref), "//%s/app-%d", ui::kBarWindow, item.uid);
    return ref;
}

static std::string order(const app::AppState& s) {
    std::string out;
    for (const app::BarItem& item : s.items) out += item.kind == app::BarItem::Kind::Separator ? "|" : item.name.substr(0, 1);
    return out;
}

// Every test starts from the same four apps and default settings, whatever
// the previous one left behind.
static void reset(ImGuiTestContext* ctx) {
    app::AppState& s = state(ctx);
    ctx->PopupCloseAll();
    s.settings = app::Settings{};
    app::set_items(s, app::default_items(platform::shell::windows_directory()));
    s.show_settings = false;
    s.page = app::Page::Apps;
    s.launches.clear();
    s.launched.clear();
    s.switched.clear();
    s.reveals.clear();
    s.error.clear();
    s.status.clear();
    s.quit_requested = false;
    s.picker = app::Picker{};
    s.running.clear();
    s.open_folder = 0;
    s.moves.clear();
    s.favorites.clear();
    s.favorites_open = false;
    ctx->Yield(6);
}

// A settings page can be taller than the window, and widgets scrolled out of
// view do not exist as far as the test engine is concerned.
static void scroll_page(ImGuiTestContext* ctx, float fraction) {
    const std::string prefix = std::string(ui::kSettingsWindow) + "/page_";
    for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        if (std::strncmp(window->Name, prefix.c_str(), prefix.size()) == 0) ImGui::SetScrollY(window, window->ScrollMax.y * fraction);
    ctx->Yield(3);
}

static void open_settings(ImGuiTestContext* ctx, const char* page) {
    app::AppState& s = state(ctx);
    if (!s.show_settings) {
        ctx->ItemClick((std::string("//") + ui::kBarWindow + "/###Settings").c_str());
        ctx->Yield(3);
    }
    IM_CHECK(shown(ui::kSettingsWindow) != nullptr);
    ctx->SetRef(ui::kSettingsWindow);
    ctx->ItemClick((std::string("**/###nav-") + page).c_str());
    ctx->Yield(2);
}

void register_app_tests(ImGuiTestEngine* engine, app::AppState& shared) {
    const auto add = [&](const char* name, void (*fn)(ImGuiTestContext*)) {
        ImGuiTest* test = IM_REGISTER_TEST(engine, "app", name);
        test->UserData = &shared;
        test->TestFunc = fn;
    };

    add("bar_opens_docked_with_app_icons", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        ImGuiWindow* bar = shown(ui::kBarWindow);
        IM_CHECK(bar != nullptr);
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        // The window is the bar: as thick as the settings say, spanning the
        // screen edge, and sitting at the bottom of it.
        IM_CHECK(s.bar_thickness > 0);
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
        IM_CHECK(viewport->Size.x > viewport->Size.y * 8);
        IM_CHECK_EQ(bar->Viewport, viewport);
        IM_CHECK_EQ(app::app_count(s), 4);
        const ui::Fonts& f = ui::fonts();
        IM_CHECK(f.regular && f.bold && f.italic && f.mono);
        // Real icons, extracted from the executables, not placeholders.
        ctx->Yield(10);
        IM_CHECK(ui::icons::loaded_count() >= 4);
        // Icons are centered: the first one starts well inside the bar.
        const ImGuiTestItemInfo first = ctx->ItemInfo(bar_item(s.items[0]).c_str());
        IM_CHECK(first.ID != 0);
        IM_CHECK(first.RectFull.Min.x > viewport->Pos.x + viewport->Size.x * 0.25f);
        capture(ctx, "01-bar", ui::kBarWindow);
    });

    add("clicking_an_icon_opens_the_app", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(2);
        IM_CHECK_EQ(s.launched.size(), static_cast<size_t>(1));
        IM_CHECK(s.launched[0].name == "Notepad");
        IM_CHECK(s.launched[0].target.find("notepad.exe") != std::string::npos);
        IM_CHECK(!s.launched[0].elevated);
        IM_CHECK(s.status == "Opened Notepad");
        // Ctrl+Shift+click asks for elevation, as on the Windows taskbar.
        ctx->KeyDown(ImGuiMod_Ctrl | ImGuiMod_Shift);
        ctx->ItemClick(bar_item(s.items[2]).c_str());
        ctx->KeyUp(ImGuiMod_Ctrl | ImGuiMod_Shift);
        ctx->Yield(2);
        IM_CHECK_EQ(s.launched.size(), static_cast<size_t>(2));
        IM_CHECK(s.launched[1].name == "Command Prompt" && s.launched[1].elevated);
    });

    add("icon_size_is_configurable", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float default_thickness = viewport->Size.y;
        const float default_icon = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetWidth();
        open_settings(ctx, "Appearance");
        capture(ctx, "03-appearance", ui::kSettingsWindow);

        // A preset: the setting, the icon cells and the bar window all grow.
        ctx->ItemClick("**/###size-96");
        ctx->Yield(8);
        IM_CHECK_EQ(s.settings.icon_size, 96);
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
        IM_CHECK(viewport->Size.y > default_thickness + 50.0f);
        IM_CHECK(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetWidth() > default_icon * 2.0f);
        capture(ctx, "04-bar-huge", ui::kBarWindow);

        ctx->ItemClick("**/###size-24");
        ctx->Yield(8);
        IM_CHECK_EQ(s.settings.icon_size, 24);
        IM_CHECK(viewport->Size.y < default_thickness);
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
        capture(ctx, "05-bar-small", ui::kBarWindow);

        // The slider takes any size in range and clamps the rest.
        ctx->ItemInputValue("**/###Icon size", 57);
        ctx->Yield(8);
        IM_CHECK_EQ(s.settings.icon_size, 57);
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
        ctx->ItemInputValue("**/###Icon size", 9999);
        IM_CHECK_EQ(s.settings.icon_size, app::kMaxIconSize);

        // Spacing is the distance between neighbouring icons, to the pixel:
        // at zero they touch, and the bar is no thicker or thinner for it.
        app::set_icon_size(s, 40);
        ctx->Yield(6);
        const float thickness = viewport->Size.y;
        const auto pitch = [&] { return ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull.Min.x - ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x; };
        const float icon_px = std::round(40.0f * s.dpi_scale);
        ctx->ItemInputValue("**/###Spacing", 0);
        ctx->Yield(4);
        IM_CHECK_EQ(s.settings.spacing, 0);
        IM_CHECK(close_to(pitch(), icon_px));
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetWidth(), icon_px));
        ctx->ItemInputValue("**/###Spacing", 30);
        ctx->Yield(4);
        IM_CHECK_EQ(s.settings.spacing, 30);
        IM_CHECK(close_to(pitch(), icon_px + std::round(30.0f * s.dpi_scale)));
        IM_CHECK(close_to(viewport->Size.y, thickness));
        // Cells tile: no strip between two icons where a click lands on nothing.
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Max.x, ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull.Min.x));
    });

    add("icon_size_from_the_bar_itself", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        // Ctrl + wheel over the bar steps the size.
        ctx->MouseMove(bar_item(s.items[0]).c_str());
        ctx->KeyDown(ImGuiMod_Ctrl);
        ctx->MouseWheelY(1.0f);
        ctx->MouseWheelY(1.0f);
        ctx->KeyUp(ImGuiMod_Ctrl);
        ctx->Yield(3);
        IM_CHECK_EQ(s.settings.icon_size, app::kDefaultIconSize + 2 * app::kIconSizeStep);
        // The interface scale must not have moved: that is Ctrl+wheel elsewhere.
        IM_CHECK(close_to(s.settings.ui_scale, 1.0f));
        ctx->KeyDown(ImGuiMod_Ctrl);
        ctx->MouseWheelY(-1.0f);
        ctx->KeyUp(ImGuiMod_Ctrl);
        IM_CHECK_EQ(s.settings.icon_size, app::kDefaultIconSize + app::kIconSizeStep);

        // The bar's own menu (right-click on empty space) has the presets.
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ctx->MouseMoveToPos(ImVec2(viewport->Pos.x + 30.0f, viewport->Pos.y + viewport->Size.y * 0.5f));
        ctx->MouseClick(ImGuiMouseButton_Right);
        ctx->Yield(2);
        ctx->SetRef("//$FOCUSED");
        ctx->MenuClick("###Icon size/###Extra large");
        ctx->Yield(6);
        IM_CHECK_EQ(s.settings.icon_size, 64);
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
    });

    add("icon_menu_edits_and_removes", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        const int notepad = s.items[1].uid;
        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->Yield(2);
        capture(ctx, "06-icon-menu", "//$FOCUSED");
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Run as administrator");
        ctx->Yield(2);
        IM_CHECK(s.launched.size() == 1 && s.launched[0].elevated && s.launched[0].name == "Notepad");

        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Open file location");
        ctx->Yield(2);
        IM_CHECK(s.reveals.empty()); // handed to the platform layer and consumed

        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Edit");
        ctx->Yield(3);
        ImGuiWindow* editor = shown(ui::kEditorPopup);
        IM_CHECK(editor != nullptr && (editor->Flags & ImGuiWindowFlags_Modal));
        capture(ctx, "07-editor", ui::kEditorPopup);
        ctx->SetRef(ui::kEditorPopup);
        // Enter in the name field saves, so the name goes in last.
        ctx->ItemInputValue("###Arguments", "--new");
        ctx->ItemInputValue("###Name", "Text Editor");
        ctx->Yield(2);
        IM_CHECK(shown(ui::kEditorPopup) == nullptr);
        IM_CHECK(s.items[1].uid == notepad && s.items[1].name == "Text Editor" && s.items[1].arguments == "--new");

        // Rename gives the app a name of the user's own: the dialog opens
        // with the name selected, so typing replaces it and Enter saves.
        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Rename");
        ctx->Yield(3);
        IM_CHECK(shown(ui::kEditorPopup) != nullptr);
        ctx->SetRef(ui::kEditorPopup);
        IM_CHECK_EQ(ImGui::GetActiveID(), ctx->GetID("###Name"));
        ctx->KeyCharsReplaceEnter("Notes");
        ctx->Yield(2);
        IM_CHECK(shown(ui::kEditorPopup) == nullptr);
        IM_CHECK(s.items[1].uid == notepad && s.items[1].name == "Notes" && s.items[1].arguments == "--new");
        IM_CHECK(s.status == "Saved Notes");

        // Clearing the target is refused, inline, and the dialog stays open.
        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Edit");
        ctx->Yield(3);
        ctx->SetRef(ui::kEditorPopup);
        ctx->ItemInputValue("###Opens", "");
        ctx->ItemClick("Save");
        ctx->Yield(2);
        IM_CHECK(shown(ui::kEditorPopup) != nullptr);
        IM_CHECK(s.items[1].target.find("notepad.exe") != std::string::npos);
        ctx->ItemClick("Cancel");
        ctx->Yield(2);
        IM_CHECK(shown(ui::kEditorPopup) == nullptr);

        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Remove from bar");
        ctx->Yield(2);
        IM_CHECK_EQ(app::app_count(s), 3);
        IM_CHECK_EQ(app::find_item(s, notepad), -1);
        IM_CHECK(s.status == "Removed Notes");
    });

    add("dragging_an_icon_reorders_the_bar", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        IM_CHECK(order(s) == "FNCT");
        const std::string first = bar_item(s.items[0]), third = bar_item(s.items[2]);
        ctx->ItemDragAndDrop(first.c_str(), third.c_str());
        ctx->Yield(3);
        IM_CHECK(order(s) == "NCFT");
        // Letting go after a drag must not also open the app.
        IM_CHECK(s.launched.empty());
        const std::string last = bar_item(s.items[3]), head = bar_item(s.items[0]);
        ctx->ItemDragAndDrop(last.c_str(), head.c_str());
        ctx->Yield(3);
        IM_CHECK(order(s) == "TNCF");
        IM_CHECK(s.launched.empty());
        // And a plain click still works afterwards.
        ctx->ItemClick(bar_item(s.items[0]).c_str());
        ctx->Yield(2);
        IM_CHECK(s.launched.size() == 1 && s.launched[0].name == "Task Manager");
    });

    add("apps_page_manages_the_list", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        open_settings(ctx, "Apps");
        capture(ctx, "02-settings-apps", ui::kSettingsWindow);
        const int explorer = s.items[0].uid;
        ctx->ItemClick(("**/###down-" + std::to_string(explorer)).c_str());
        IM_CHECK(order(s) == "NFCT");
        ctx->ItemClick(("**/###up-" + std::to_string(explorer)).c_str());
        IM_CHECK(order(s) == "FNCT");
        ctx->ItemClick("**/###Add separator");
        IM_CHECK(order(s) == "FNCT|");
        const int separator = s.items[4].uid;
        ctx->ItemClick(("**/###up-" + std::to_string(separator)).c_str());
        ctx->ItemClick(("**/###up-" + std::to_string(separator)).c_str());
        IM_CHECK(order(s) == "FN|CT");
        // The separator is a real item on the bar, between the two groups.
        ctx->Yield(2);
        char ref[64];
        std::snprintf(ref, sizeof(ref), "//%s/separator-%d", ui::kBarWindow, separator);
        const ImGuiTestItemInfo line = ctx->ItemInfo(ref);
        IM_CHECK(line.ID != 0);
        IM_CHECK(line.RectFull.Min.x > ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull.Min.x);
        IM_CHECK(line.RectFull.Max.x < ctx->ItemInfo(bar_item(s.items[3]).c_str()).RectFull.Max.x);
        capture(ctx, "21-bar-separator", ui::kBarWindow);
        // A separator is dragged along the bar exactly like an icon: past
        // the last app to the end, then back to just after the first.
        const std::string divider = ref;
        ctx->ItemDragAndDrop(divider.c_str(), bar_item(s.items[4]).c_str());
        ctx->Yield(3);
        IM_CHECK(order(s) == "FNCT|");
        ctx->ItemDragAndDrop(divider.c_str(), bar_item(s.items[1]).c_str());
        ctx->Yield(3);
        IM_CHECK(order(s) == "F|NCT");
        // Dragging an app across a separator works too, and opens nothing.
        ctx->ItemDragAndDrop(bar_item(s.items[0]).c_str(), bar_item(s.items[2]).c_str());
        ctx->Yield(3);
        IM_CHECK(order(s) == "|NFCT");
        IM_CHECK(s.launched.empty());
        app::move_item(s, 0, 2);
        app::move_item(s, 0, 1);
        ctx->Yield(3);
        IM_CHECK(order(s) == "FN|CT");

        ctx->SetRef(ui::kSettingsWindow);
        ctx->ItemClick(("**/###edit-" + std::to_string(s.items[3].uid)).c_str());
        ctx->Yield(3);
        IM_CHECK(shown(ui::kEditorPopup) != nullptr);
        ctx->SetRef(ui::kEditorPopup);
        ctx->ItemInputValue("###Name", "Terminal");
        ctx->Yield(2);
        IM_CHECK(s.items[3].name == "Terminal");

        ctx->SetRef(ui::kSettingsWindow);
        ctx->ItemClick(("**/###remove-" + std::to_string(separator)).c_str());
        ctx->ItemClick(("**/###remove-" + std::to_string(explorer)).c_str());
        IM_CHECK(order(s) == "NTT");
        IM_CHECK_EQ(app::find_item(s, explorer), -1);
    });

    add("picker_adds_installed_apps", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        ctx->ItemClick((std::string("//") + ui::kBarWindow + "/###Add apps").c_str());
        ctx->Yield(4);
        ImGuiWindow* picker = shown(ui::kPickerPopup);
        IM_CHECK(picker != nullptr && (picker->Flags & ImGuiWindowFlags_Modal));
        IM_CHECK(s.picker.loaded && s.picker.apps.size() >= 3);
        ctx->Yield(10);
        capture(ctx, "08-picker", ui::kPickerPopup);
        ctx->SetRef(ui::kPickerPopup);
        ctx->ItemClick("**/###pick-Paint");
        ctx->Yield(2);
        IM_CHECK_EQ(app::app_count(s), 5);
        IM_CHECK(s.items.back().name == "Paint" && s.items.back().target.find("mspaint.exe") != std::string::npos);
        // Picking something already on the bar does not add it twice.
        ctx->ItemClick("**/###pick-Paint");
        ctx->ItemClick("**/###pick-Notepad");
        IM_CHECK_EQ(app::app_count(s), 5);

        // Search narrows the list.
        ctx->ItemInputValue("###Search", "char");
        ctx->Yield(3);
        IM_CHECK(ctx->ItemExists("**/###pick-Character Map"));
        IM_CHECK(!ctx->ItemExists("**/###pick-Paint"));
        ctx->ItemClick("**/###pick-Character Map");
        IM_CHECK_EQ(app::app_count(s), 6);
        ctx->ItemClick("Done");
        ctx->Yield(2);
        IM_CHECK(shown(ui::kPickerPopup) == nullptr);
        // The new apps are on the bar with icons of their own.
        ctx->Yield(6);
        IM_CHECK(ctx->ItemInfo(bar_item(s.items.back()).c_str()).ID != 0);
        IM_CHECK(ui::icons::loaded_count() >= 6);
    });

    add("about_box_is_modal", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        open_settings(ctx, "About");
        ctx->Yield(2);
        ImGuiWindow* about = ImGui::FindWindowByName(ui::kAboutPopup);
        IM_CHECK(about != nullptr && about->Active);
        IM_CHECK((about->Flags & ImGuiWindowFlags_Modal) != 0);
        IM_CHECK(ImGui::GetTopMostPopupModal() == about);
        capture(ctx, "09-about", ui::kAboutPopup);
        // While it is open the rest of the interface must not take clicks:
        // neither the bar's icons nor the settings window behind it.
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ctx->MouseMoveToPos(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetCenter());
        ctx->MouseClick(0);
        ctx->Yield(2);
        IM_CHECK(s.launched.empty());
        IM_CHECK(ImGui::GetTopMostPopupModal() == about);
        IM_UNUSED(viewport);
        // Its link opens the public repository, and leaves the box open.
        ctx->SetRef(ui::kAboutPopup);
        const size_t opened = s.launched.size();
        ctx->ItemClick("###homepage");
        ctx->Yield(3);
        IM_CHECK_EQ(s.launched.size(), opened + 1);
        IM_CHECK(s.launched.back().target == "https://github.com/evaderkrub/davebar" && s.launched.back().arguments.empty() && !s.launched.back().elevated);
        IM_CHECK(ImGui::GetTopMostPopupModal() == about);
        ctx->ItemClick("Close");
        ctx->Yield(2);
        IM_CHECK(ImGui::GetTopMostPopupModal() == nullptr);
        // F1 opens it too, and Escape closes it.
        ctx->KeyPress(ImGuiKey_F1);
        ctx->Yield(2);
        IM_CHECK(ImGui::GetTopMostPopupModal() == ImGui::FindWindowByName(ui::kAboutPopup));
        ctx->KeyPress(ImGuiKey_Escape);
        ctx->Yield(2);
        IM_CHECK(ImGui::GetTopMostPopupModal() == nullptr);
    });

    add("interface_scales_and_themes_change", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        open_settings(ctx, "Appearance");
        const float base_font = ImGui::GetFontSize();
        const float base_padding = ImGui::GetStyle().FramePadding.x;
        const float icon_cell = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetWidth();
        scroll_page(ctx, 1.0f);
        ctx->ItemClick("**/###Scale up");
        ctx->ItemClick("**/###Scale up");
        ctx->Yield(3);
        IM_CHECK(close_to(s.settings.ui_scale, 1.2f));
        // The live style follows the setting: fonts and metrics both grow.
        IM_CHECK(close_to(ImGui::GetStyle().FontScaleMain, 1.2f));
        IM_CHECK(ImGui::GetFontSize() > base_font * 1.15f);
        IM_CHECK(ImGui::GetStyle().FramePadding.x > base_padding * 1.15f);
        // Icons have their own size; scaling the interface leaves them alone.
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetWidth(), icon_cell));
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_Minus);
        IM_CHECK(close_to(s.settings.ui_scale, 1.1f));
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_Equal);
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_Equal);
        IM_CHECK(close_to(s.settings.ui_scale, 1.3f));
        capture(ctx, "10-scaled", ui::kSettingsWindow);
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_0);
        IM_CHECK(close_to(s.settings.ui_scale, 1.0f));
        ctx->ItemClick("**/###Scale down");
        ctx->Yield(3);
        IM_CHECK(close_to(ImGui::GetStyle().FontScaleMain, 0.9f));
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_0);
        ctx->Yield(3);

        const ImVec4 dark_bg = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
        ctx->ItemClick("**/##theme-Light");
        ctx->Yield(3);
        const int light = ui::theme_index_by_name("Light");
        IM_CHECK_EQ(s.settings.theme, light);
        IM_CHECK_EQ(ui::current_theme(), light);
        IM_CHECK(ImGui::GetStyle().Colors[ImGuiCol_WindowBg].x > dark_bg.x + 0.5f);
        capture(ctx, "11-light", ui::kSettingsWindow);
        capture(ctx, "12-bar-light", ui::kBarWindow);
        ctx->ItemClick("**/##theme-Nord");
        ctx->Yield(3);
        IM_CHECK_EQ(ui::current_theme(), ui::theme_index_by_name("Nord"));
        // Re-applying the same theme every frame would be wasted work.
        const unsigned applies = ui::apply_count_for_tests();
        ctx->Yield(5);
        IM_CHECK_EQ(ui::apply_count_for_tests(), applies);
    });

    add("bar_moves_between_screen_edges", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 bottom_pos = viewport->Pos;
        open_settings(ctx, "Behavior");
        capture(ctx, "13-behavior", ui::kSettingsWindow);
        ctx->ItemClick("**/###edge-Left");
        ctx->Yield(8);
        IM_CHECK(s.settings.edge == app::Edge::Left);
        // A vertical strip now: thin and tall, with the icons stacked.
        IM_CHECK_EQ(static_cast<int>(viewport->Size.x), s.bar_thickness);
        IM_CHECK(viewport->Size.y > viewport->Size.x * 4);
        const ImRect a = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull;
        const ImRect b = ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull;
        IM_CHECK(b.Min.y >= a.Max.y && close_to(a.Min.x, b.Min.x));
        capture(ctx, "14-bar-left", ui::kBarWindow);
        ctx->ItemClick(bar_item(s.items[0]).c_str());
        ctx->Yield(2);
        IM_CHECK(s.launched.size() == 1 && s.launched[0].name == "File Explorer");

        ctx->SetRef(ui::kSettingsWindow);
        ctx->ItemClick("**/###edge-Top");
        ctx->Yield(8);
        IM_CHECK(s.settings.edge == app::Edge::Top);
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
        IM_CHECK(viewport->Pos.y < bottom_pos.y);

        // Alignment moves the icons along the bar.
        const float centered = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x;
        ctx->ItemClick("**/###align-Start");
        ctx->Yield(3);
        const float at_start = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x;
        IM_CHECK(at_start < viewport->Pos.x + 40.0f && at_start < centered);
        ctx->ItemClick("**/###align-End");
        ctx->Yield(3);
        IM_CHECK(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x > centered);

        ctx->ItemClick("**/###edge-Bottom");
        ctx->Yield(8);
        IM_CHECK(close_to(viewport->Pos.y, bottom_pos.y));

        // Switches are plain settings; the platform layer acts on them.
        ctx->ItemClick("**/###Always on top");
        ctx->ItemClick("**/###Reserve screen space");
        IM_CHECK(!s.settings.always_on_top && !s.settings.reserve_space);
        ctx->ItemClick("**/###Always on top");
        IM_CHECK(s.settings.always_on_top);
    });

    add("names_under_icons_are_readable_and_sizable", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float plain = viewport->Size.y;
        const ImRect first_plain = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull;
        const ImRect last_plain = ctx->ItemInfo(bar_item(s.items[3]).c_str()).RectFull;
        open_settings(ctx, "Appearance");
        ctx->ItemClick("**/###Show names");
        ctx->Yield(8);
        IM_CHECK(s.settings.show_labels);
        // Names go under the icons and wrap there. They do not widen the
        // cells or push the icons apart: every icon is where it was.
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x, first_plain.Min.x));
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetWidth(), first_plain.GetWidth()));
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[3]).c_str()).RectFull.Max.x, last_plain.Max.x));
        // Wrapping: whole words per line, two lines at most, the rest cut.
        const float narrow = ImGui::CalcTextSize("Command").x + 2.0f;
        const std::vector<std::string> two = ui::wrapped("Command Prompt", narrow, 2);
        IM_CHECK(two.size() == 2 && two[0] == "Command" && two[1] == "Prompt");
        const std::vector<std::string> cut = ui::wrapped("Command Prompt For Developers", narrow, 2);
        IM_CHECK(cut.size() == 2 && cut[0] == "Command" && cut[1].find("\xE2\x80\xA6") != std::string::npos);
        IM_CHECK(ImGui::CalcTextSize(cut[1].c_str()).x <= narrow);
        const std::vector<std::string> one_line = ui::wrapped("Notepad", 500.0f, 2);
        IM_CHECK(one_line.size() == 1 && one_line[0] == "Notepad");
        const std::vector<std::string> long_word = ui::wrapped("Supercalifragilistic App", narrow, 2);
        IM_CHECK(long_word.size() == 2 && ImGui::CalcTextSize(long_word[0].c_str()).x <= narrow && long_word[1] == "App");
        IM_CHECK(viewport->Size.y > plain + 8.0f);
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
        const float small = viewport->Size.y;
        capture(ctx, "15-bar-names", ui::kBarWindow);

        // Left alone, names are drawn in the theme's full text color, which
        // has to stand out against the bar in every theme, dark or light.
        IM_CHECK_EQ(s.settings.label_color, app::kLabelColorAuto);
        for (int theme = 0; theme < ui::theme_count(); ++theme) {
            app::set_theme(s, theme, ui::theme_count());
            ctx->Yield(3);
            IM_CHECK_EQ(ui::label_color(s.settings), ui::palette().text);
            IM_CHECK(ui::contrast_ratio(ui::label_color(s.settings), ui::palette().surface) >= 7.0f);
        }
        app::set_theme(s, 0, ui::theme_count());
        ctx->Yield(3);

        // Size is its own setting: the names grow, the bar makes room for
        // them, and the icons stay the size they were.
        ctx->ItemInputValue("**/###Name size", 26);
        ctx->Yield(8);
        IM_CHECK_EQ(s.settings.label_size, 26);
        IM_CHECK(viewport->Size.y > small + 12.0f);
        // Bigger names still leave every icon where it was.
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x, first_plain.Min.x));
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[3]).c_str()).RectFull.Max.x, last_plain.Max.x));
        IM_CHECK_EQ(static_cast<int>(viewport->Size.y), s.bar_thickness);
        capture(ctx, "17-bar-names-large", ui::kBarWindow);
        const float large = viewport->Size.y;
        // Scaling the interface does not change the names: they have a size.
        app::apply(s, app::Command::ZoomIn);
        app::apply(s, app::Command::ZoomIn);
        ctx->Yield(8);
        IM_CHECK(close_to(viewport->Size.y, large));
        app::apply(s, app::Command::ZoomReset);
        ctx->Yield(4);
        ctx->ItemInputValue("**/###Name size", 2);
        IM_CHECK_EQ(s.settings.label_size, app::kMinLabelSize);
        ctx->ItemInputValue("**/###Name size", 16);
        ctx->Yield(4);

        // A color of the user's own is used as given until they go back to
        // automatic.
        s.settings.label_color = 0xFFCC00;
        ctx->Yield(3);
        IM_CHECK_EQ(ui::label_color(s.settings), static_cast<ImU32>(IM_COL32(0xFF, 0xCC, 0x00, 255)));
        capture(ctx, "18-bar-names-colored", ui::kBarWindow);
        capture(ctx, "19-appearance-names", ui::kSettingsWindow);
        ctx->ItemClick("**/###name-color-auto");
        IM_CHECK_EQ(s.settings.label_color, app::kLabelColorAuto);
        // The swatch opens the color picker.
        ctx->ItemClick("**/###Name color");
        ctx->Yield(3);
        IM_CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId));
        ctx->PopupCloseAll();

        // A vertical bar with spacing at zero: each icon is followed by its
        // own name and then, immediately, the next icon. A one-line name
        // does not hold a second line's worth of empty space open.
        s.settings.edge = app::Edge::Left;
        s.settings.spacing = 0;
        ctx->Yield(10);
        const float icon_px = std::round(static_cast<float>(s.settings.icon_size) * s.dpi_scale);
        const ImRect explorer = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull;
        const ImRect notepad = ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull;
        const ImRect prompt = ctx->ItemInfo(bar_item(s.items[2]).c_str()).RectFull;
        IM_CHECK(close_to(notepad.Min.y, explorer.Max.y));
        IM_CHECK(close_to(prompt.Min.y, notepad.Max.y));
        const float single = notepad.GetHeight() - icon_px;
        const float doubled = explorer.GetHeight() - icon_px;
        IM_CHECK(single > 0.0f && single < static_cast<float>(s.settings.label_size) * s.dpi_scale * 1.6f);
        IM_CHECK(doubled > single * 1.6f && doubled < single * 2.2f);
        // And the bar is no wider than it is without names.
        const float with_names = viewport->Size.x;
        s.settings.show_labels = false;
        ctx->Yield(10);
        IM_CHECK(close_to(viewport->Size.x, with_names));
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull.GetHeight(), icon_px));
        s.settings.show_labels = true;
        ctx->Yield(10);
        capture(ctx, "20-bar-left-names-tight", ui::kBarWindow);

        // The buttons at the end are sized to themselves, not to the icons,
        // so large icons do not cost the bar three apps' worth of length.
        // Stacked on a narrow vertical bar, they take less than one large
        // icon's cell each...
        ctx->SetRef(ui::kBarWindow);
        ImRect star = ctx->ItemInfo("###Favorites").RectFull, plus = ctx->ItemInfo("###Add apps").RectFull, gear = ctx->ItemInfo("###Settings").RectFull;
        IM_CHECK(close_to(plus.Min.y, star.Max.y) && close_to(gear.Min.y, plus.Max.y) && close_to(star.Min.x, gear.Min.x));
        IM_CHECK(star.GetHeight() < icon_px);
        // ...and on one wide enough they sit side by side in a single row,
        // no bigger for the icons having grown.
        const float small_button = star.GetHeight();
        s.settings.icon_size = 96;
        ctx->Yield(12);
        star = ctx->ItemInfo("###Favorites").RectFull, plus = ctx->ItemInfo("###Add apps").RectFull, gear = ctx->ItemInfo("###Settings").RectFull;
        IM_CHECK(close_to(star.Min.y, plus.Min.y) && close_to(plus.Min.y, gear.Min.y));
        IM_CHECK(close_to(plus.Min.x, star.Max.x) && close_to(gear.Min.x, plus.Max.x));
        IM_CHECK(star.Min.x >= viewport->Pos.x && gear.Max.x <= viewport->Pos.x + viewport->Size.x);
        IM_CHECK(star.GetHeight() < small_button * 2.0f && star.GetHeight() < 96.0f * s.dpi_scale * 0.5f);
        capture(ctx, "42-bar-left-end-buttons", ui::kBarWindow);
        // Without the star the other two still share the row.
        s.settings.show_favorites = false;
        ctx->Yield(6);
        IM_CHECK(!ctx->ItemExists("###Favorites"));
        IM_CHECK(close_to(ctx->ItemInfo("###Add apps").RectFull.Min.y, ctx->ItemInfo("###Settings").RectFull.Min.y));
    });

    add("separators_have_their_own_spacing_size_and_color", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        app::add_separator(s, 2);
        ctx->Yield(4);
        IM_CHECK(order(s) == "FN|CT");
        const auto gap = [&] { return ctx->ItemInfo(bar_item(s.items[3]).c_str()).RectFull.Min.x - ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull.Max.x; };
        const auto px = [&](int value) { return std::round(static_cast<float>(value) * s.dpi_scale); };
        const float icons_apart = ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull.Min.x - ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x;
        open_settings(ctx, "Appearance");
        scroll_page(ctx, 0.5f);

        // The room between the icons either side of a separator is its line
        // plus its own spacing on each side, to the pixel.
        ctx->ItemInputValue("**/###Separator spacing", 20);
        ctx->ItemInputValue("**/###Separator thickness", 4);
        ctx->Yield(4);
        IM_CHECK_EQ(s.settings.separator_spacing, 20);
        IM_CHECK_EQ(s.settings.separator_size, 4);
        IM_CHECK(close_to(gap(), px(4) + 2.0f * px(20)));
        // It is a separate setting: the icons have not moved apart.
        IM_CHECK(close_to(ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull.Min.x - ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.Min.x, icons_apart));
        capture(ctx, "22-bar-separator-wide", ui::kBarWindow);
        // And the icon spacing does not change the separator's.
        s.settings.spacing = 0;
        ctx->Yield(4);
        IM_CHECK(close_to(gap(), px(4) + 2.0f * px(20)));
        // Down to a hairline with nothing around it, which can still be
        // found and dragged.
        ctx->ItemInputValue("**/###Separator spacing", 0);
        ctx->ItemInputValue("**/###Separator thickness", 1);
        ctx->Yield(4);
        IM_CHECK(close_to(gap(), px(1)));
        char ref[64];
        std::snprintf(ref, sizeof(ref), "//%s/separator-%d", ui::kBarWindow, s.items[2].uid);
        IM_CHECK(ctx->ItemInfo(ref).RectFull.GetWidth() >= 8.0f);
        ctx->ItemDragAndDrop(ref, bar_item(s.items[4]).c_str());
        ctx->Yield(3);
        IM_CHECK(order(s) == "FNCT|");
        IM_CHECK(s.launched.empty());
        app::move_item(s, 4, 2);

        ctx->ItemInputValue("**/###Separator length", 40);
        IM_CHECK_EQ(s.settings.separator_length, 40);
        ctx->ItemInputValue("**/###Separator length", 0);
        IM_CHECK_EQ(s.settings.separator_length, app::kMinSeparatorLength);
        ctx->ItemInputValue("**/###Separator thickness", 99);
        IM_CHECK_EQ(s.settings.separator_size, app::kMaxSeparatorSize);

        // Color: the theme's by default, the user's when they pick one.
        IM_CHECK_EQ(ui::separator_color(s.settings), ui::palette().textFaint);
        s.settings.separator_color = 0x33AAFF;
        s.settings.separator_size = 6;
        s.settings.separator_spacing = 12;
        s.settings.separator_length = 60;
        ctx->Yield(4);
        IM_CHECK_EQ(ui::separator_color(s.settings), static_cast<ImU32>(IM_COL32(0x33, 0xAA, 0xFF, 255)));
        capture(ctx, "23-bar-separator-colored", ui::kBarWindow);
        capture(ctx, "24-appearance-separators", ui::kSettingsWindow);
        ctx->ItemClick("**/###separator-color-auto");
        IM_CHECK_EQ(s.settings.separator_color, app::kLabelColorAuto);
        ctx->ItemClick("**/###Separator color");
        ctx->Yield(3);
        IM_CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId));
        ctx->PopupCloseAll();
        // The two color settings are independent of each other.
        IM_CHECK_EQ(s.settings.label_color, app::kLabelColorAuto);
    });

    add("running_apps_are_marked_on_the_bar", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        ctx->Yield(3);
        IM_CHECK_EQ(ui::running_marks_drawn(), 0);
        // The platform layer reports which items have a window open; here
        // the test plays that part.
        s.running = {s.items[1].uid, s.items[3].uid};
        ctx->Yield(3);
        IM_CHECK_EQ(ui::running_marks_drawn(), 2);
        capture(ctx, "25-bar-running", ui::kBarWindow);
        // The mark follows the app when it is moved, and goes when the app
        // closes or is taken off the bar.
        app::move_item(s, 1, 0);
        ctx->Yield(3);
        IM_CHECK_EQ(ui::running_marks_drawn(), 2);
        s.running = {s.items[0].uid};
        ctx->Yield(3);
        IM_CHECK_EQ(ui::running_marks_drawn(), 1);
        app::remove_item(s, 0);
        ctx->Yield(3);
        IM_CHECK_EQ(ui::running_marks_drawn(), 0);
        // A mark takes no room: the bar is the size it was, on any edge.
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float thickness = viewport->Size.y;
        s.running = {s.items[0].uid, s.items[1].uid, s.items[2].uid};
        ctx->Yield(6);
        IM_CHECK(close_to(viewport->Size.y, thickness));
        IM_CHECK_EQ(ui::running_marks_drawn(), 3);
        s.settings.edge = app::Edge::Left;
        ctx->Yield(10);
        IM_CHECK_EQ(ui::running_marks_drawn(), 3);
        capture(ctx, "26-bar-left-running", ui::kBarWindow);
        s.settings.edge = app::Edge::Bottom;
        ctx->Yield(10);

        // Clicking a marked icon goes to its window instead of starting a
        // second copy; an unmarked one starts as before.
        s.running = {s.items[0].uid};
        ctx->Yield(3);
        ctx->ItemClick(bar_item(s.items[0]).c_str());
        ctx->Yield(2);
        IM_CHECK(s.launched.empty());
        IM_CHECK(s.switched.size() == 1 && s.switched[0].name == s.items[0].name);
        IM_CHECK(s.status == "Switched to " + s.items[0].name);
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(2);
        IM_CHECK(s.launched.size() == 1 && s.launched[0].name == s.items[1].name && s.switched.size() == 1);
        // Shift+click asks for another window of a running app.
        ctx->KeyDown(ImGuiMod_Shift);
        ctx->ItemClick(bar_item(s.items[0]).c_str());
        ctx->KeyUp(ImGuiMod_Shift);
        ctx->Yield(2);
        IM_CHECK(s.launched.size() == 2 && s.launched[1].name == s.items[0].name && !s.launched[1].elevated && s.switched.size() == 1);
        // Ctrl+Shift+click still means "as administrator", running or not.
        ctx->KeyDown(ImGuiMod_Ctrl | ImGuiMod_Shift);
        ctx->ItemClick(bar_item(s.items[0]).c_str());
        ctx->KeyUp(ImGuiMod_Ctrl | ImGuiMod_Shift);
        ctx->Yield(2);
        IM_CHECK(s.launched.size() == 3 && s.launched[2].elevated && s.switched.size() == 1);
        // The icon's menu says which it will do, and offers the other.
        ctx->ItemClick(bar_item(s.items[0]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        IM_CHECK(ctx->ItemExists("###Switch to") && !ctx->ItemExists("###Open"));
        ctx->ItemClick("###Switch to");
        ctx->Yield(2);
        IM_CHECK(s.switched.size() == 2 && s.launched.size() == 3);
        ctx->ItemClick(bar_item(s.items[0]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###New window");
        ctx->Yield(2);
        IM_CHECK(s.launched.size() == 4 && s.switched.size() == 2);
        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        IM_CHECK(ctx->ItemExists("###Open") && !ctx->ItemExists("###Switch to"));
        ctx->PopupCloseAll();

        // It can be switched off.
        open_settings(ctx, "Appearance");
        ctx->ItemClick("**/###Show running apps");
        ctx->Yield(3);
        IM_CHECK(!s.settings.show_running);
        IM_CHECK_EQ(ui::running_marks_drawn(), 0);
        ctx->ItemClick("**/###Show running apps");
        ctx->Yield(3);
        IM_CHECK_EQ(ui::running_marks_drawn(), 1);
    });

    add("folders_open_their_apps_in_a_second_bar", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        const ImGuiViewport* bar = ImGui::GetMainViewport();
        const int notepad = s.items[1].uid, prompt = s.items[2].uid;
        const auto child_ref = [](int uid) { return "app-" + std::to_string(uid); };
        const auto folder_window = [] { return ImGui::GetCurrentContext()->NavWindow; };

        // An app's menu can start a folder: the folder takes the app's place
        // on the bar and holds it.
        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->MenuClick("###Move to/###New folder");
        ctx->Yield(4);
        IM_CHECK_EQ(s.items.size(), static_cast<size_t>(4));
        IM_CHECK(s.items[1].kind == app::BarItem::Kind::Folder && s.items[1].children.size() == 1 && s.items[1].children[0].uid == notepad);
        const int folder = s.items[1].uid;
        // And another app's menu now offers that folder by name.
        ctx->ItemClick(bar_item(s.items[2]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->MenuClick(("###Move to/###to-folder-" + std::to_string(folder)).c_str());
        ctx->Yield(4);
        IM_CHECK_EQ(s.items.size(), static_cast<size_t>(3));
        IM_CHECK(s.items[1].children.size() == 2 && s.items[1].children[1].uid == prompt);
        IM_CHECK(app::find_item(s, prompt) == -1);

        // Rename it from its own menu.
        ctx->ItemClick(bar_item(s.items[1]).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Rename");
        ctx->Yield(3);
        IM_CHECK(shown(ui::kEditorPopup) != nullptr);
        ctx->SetRef(ui::kEditorPopup);
        // A folder has a name and an icon; it opens nothing by itself.
        IM_CHECK(ctx->ItemExists("###Name") && ctx->ItemExists("###Icon") && !ctx->ItemExists("###Opens") && !ctx->ItemExists("###Arguments"));
        capture(ctx, "27-folder-editor", ui::kEditorPopup);
        ctx->ItemInputValue("###Name", "Tools");
        ctx->Yield(3);
        IM_CHECK(s.items[1].name == "Tools" && s.items[1].kind == app::BarItem::Kind::Folder && s.items[1].children.size() == 2);
        capture(ctx, "28-bar-with-folder", ui::kBarWindow);

        // Clicking the folder opens a second bar beside the first: its own
        // window, as thick as the bar, above it, holding the folder's apps.
        IM_CHECK_EQ(s.open_folder, 0);
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        IM_CHECK_EQ(s.open_folder, folder);
        ImGuiWindow* second = folder_window();
        IM_CHECK(second != nullptr && (second->Flags & ImGuiWindowFlags_Popup) && second->Viewport != bar);
        IM_CHECK_EQ(static_cast<int>(second->Size.y), s.bar_thickness);
        IM_CHECK(second->Pos.y + second->Size.y <= bar->Pos.y);
        const ImRect folder_cell = ctx->ItemInfo(bar_item(s.items[1]).c_str()).RectFull;
        IM_CHECK(second->Pos.x < folder_cell.GetCenter().x && second->Pos.x + second->Size.x > folder_cell.GetCenter().x);
        ctx->SetRef(second->ID);
        const ImGuiTestItemInfo first = ctx->ItemInfo(child_ref(notepad).c_str());
        const ImGuiTestItemInfo second_app = ctx->ItemInfo(child_ref(prompt).c_str());
        IM_CHECK(first.ID != 0 && second_app.ID != 0);
        // Same icons, same size, same spacing as on the main bar.
        IM_CHECK(close_to(first.RectFull.GetWidth(), ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull.GetWidth()));
        IM_CHECK(close_to(second_app.RectFull.Min.x, first.RectFull.Max.x));
        ctx->Yield(8);
        capture(ctx, "29-folder-bar", "//$FOCUSED");

        // Clicking an app in it opens that app and puts the folder away.
        ctx->ItemClick(child_ref(notepad).c_str());
        ctx->Yield(4);
        IM_CHECK(s.launched.size() == 1 && s.launched[0].name == "Notepad");
        IM_CHECK_EQ(s.open_folder, 0);

        // Pressing the folder again while it is open closes it, rather than
        // closing on the press and reopening on the release.
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        IM_CHECK_EQ(s.open_folder, folder);
        ctx->MouseMoveToPos(folder_cell.GetCenter());
        ctx->MouseClick(ImGuiMouseButton_Left);
        ctx->Yield(4);
        IM_CHECK_EQ(s.open_folder, 0);
        // So does a click anywhere else.
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        IM_CHECK_EQ(s.open_folder, folder);
        ctx->MouseMoveToPos(ImVec2(bar->Pos.x + 40.0f, bar->Pos.y + bar->Size.y * 0.5f));
        ctx->MouseClick(ImGuiMouseButton_Left);
        ctx->Yield(4);
        IM_CHECK_EQ(s.open_folder, 0);
        IM_CHECK_EQ(s.launched.size(), static_cast<size_t>(1));

        // Running apps are marked inside the folder, and on the folder
        // itself; clicking one switches to it.
        s.running = {prompt};
        ctx->Yield(3);
        IM_CHECK_EQ(ui::running_marks_drawn(), 1); // the folder, closed
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        IM_CHECK_EQ(ui::running_marks_drawn(), 2); // the folder and the app in it
        capture(ctx, "30-folder-bar-running", "//$FOCUSED");
        ctx->SetRef(folder_window()->ID);
        ctx->ItemClick(child_ref(prompt).c_str());
        ctx->Yield(4);
        IM_CHECK(s.switched.size() == 1 && s.switched[0].name == "Command Prompt" && s.launched.size() == 1);
        s.running.clear();

        // The + at the end of the folder's bar adds apps to that folder.
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        ctx->SetRef(folder_window()->ID);
        ctx->ItemClick("###Add to folder");
        ctx->Yield(6);
        IM_CHECK(shown(ui::kPickerPopup) != nullptr && s.picker.folder_uid == folder);
        ctx->SetRef(ui::kPickerPopup);
        ctx->ItemClick("**/###pick-Paint");
        ctx->Yield(2);
        IM_CHECK(s.items[1].children.size() == 3 && s.items[1].children[2].name == "Paint" && s.items.size() == 3);
        ctx->ItemClick("Done");
        ctx->Yield(3);
        // While the + on the main bar still adds to the main bar.
        ctx->ItemClick((std::string("//") + ui::kBarWindow + "/###Add apps").c_str());
        ctx->Yield(6);
        IM_CHECK_EQ(s.picker.folder_uid, 0);
        ctx->SetRef(ui::kPickerPopup);
        ctx->ItemClick("**/###pick-Character Map");
        ctx->ItemClick("Done");
        ctx->Yield(3);
        IM_CHECK(s.items.size() == 4 && s.items[3].name == "Character Map" && s.items[1].children.size() == 3);
        app::remove_uid(s, s.items[3].uid);

        // An app's menu inside the folder can send it back to the bar; it
        // lands just after the folder.
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        ctx->SetRef(folder_window()->ID);
        ctx->ItemClick(child_ref(prompt).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->MenuClick("###Move to/###The bar");
        ctx->Yield(4);
        IM_CHECK(s.items.size() == 4 && s.items[2].uid == prompt && s.items[1].children.size() == 2);
        // Rearranging leaves the folder open to carry on with; opening
        // something from an app's menu puts it away, as a click does.
        IM_CHECK_EQ(s.open_folder, folder);
        ctx->SetRef(folder_window()->ID);
        ctx->ItemClick(child_ref(notepad).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###New window");
        ctx->Yield(4);
        IM_CHECK(s.launched.size() == 2 && s.launched[1].name == "Notepad");
        IM_CHECK_EQ(s.open_folder, 0);

        // On a vertical bar the folder's bar is vertical too, beside it.
        s.settings.edge = app::Edge::Left;
        ctx->Yield(10);
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        ImGuiWindow* side = folder_window();
        IM_CHECK(side != nullptr && s.open_folder == folder);
        IM_CHECK_EQ(static_cast<int>(side->Size.x), s.bar_thickness);
        IM_CHECK(side->Pos.x >= bar->Pos.x + bar->Size.x);
        IM_CHECK(side->Size.y > side->Size.x);
        ctx->Yield(6);
        capture(ctx, "31-folder-bar-left", "//$FOCUSED");
        ctx->SetRef(side->ID);
        const ImRect upper = ctx->ItemInfo(child_ref(notepad).c_str()).RectFull;
        const ImRect lower = ctx->ItemInfo(child_ref(s.items[1].children[1].uid).c_str()).RectFull;
        IM_CHECK(lower.Min.y >= upper.Max.y && close_to(lower.Min.x, upper.Min.x));
        s.open_folder = 0;
        s.settings.edge = app::Edge::Bottom;
        ctx->Yield(10);

        // The Apps page lists a folder's apps under it and manages them.
        open_settings(ctx, "Apps");
        capture(ctx, "32-settings-folder", ui::kSettingsWindow);
        const int paint = s.items[1].children[1].uid;
        ctx->ItemClick(("**/###up-" + std::to_string(paint)).c_str());
        IM_CHECK(s.items[1].children[0].uid == paint && s.items[1].children[1].uid == notepad);
        ctx->ItemClick(("**/###move-" + std::to_string(paint)).c_str());
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###The bar");
        ctx->Yield(4);
        IM_CHECK(s.items[1].children.size() == 1 && s.items[2].uid == paint);
        ctx->SetRef(ui::kSettingsWindow);
        ctx->ItemClick(("**/###remove-" + std::to_string(paint)).c_str());
        IM_CHECK_EQ(app::find_item(s, paint), -1);
        // A new folder goes straight to its name.
        ctx->ItemClick("**/###Add folder");
        ctx->Yield(3);
        IM_CHECK(shown(ui::kEditorPopup) != nullptr);
        ctx->SetRef(ui::kEditorPopup);
        ctx->ItemInputValue("###Name", "Games");
        ctx->Yield(3);
        IM_CHECK(s.items.back().kind == app::BarItem::Kind::Folder && s.items.back().name == "Games" && s.items.back().children.empty());
        const int games = s.items.back().uid;
        // Removing a folder gives its apps back to the bar, in its place.
        ctx->SetRef(ui::kSettingsWindow);
        ctx->ItemClick(("**/###remove-" + std::to_string(folder)).c_str());
        ctx->Yield(3);
        IM_CHECK(app::find_any(s, folder) == nullptr);
        IM_CHECK(app::find_item(s, notepad) == 1 && s.items[1].name == "Notepad");
        ctx->ItemClick(("**/###remove-" + std::to_string(games)).c_str());
        IM_CHECK(app::find_any(s, games) == nullptr);
    });

    add("apps_are_dragged_into_and_out_of_folders", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        const auto folder_window = []() -> ImGuiWindow* {
            for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
                if ((window->Flags & ImGuiWindowFlags_Popup) && !(window->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_ChildMenu | ImGuiWindowFlags_Modal)) && window->WasActive && !window->Hidden) return window;
            return nullptr;
        };
        const auto child_ref = [](int uid) { return "app-" + std::to_string(uid); };
        const int explorer = s.items[0].uid, notepad = s.items[1].uid, prompt = s.items[2].uid;
        const int box = app::add_folder(s, "Box", 1);
        ctx->Yield(4);
        IM_CHECK(order(s) == "FBNCT");

        // Let go of an app over a folder's icon and it goes into the folder,
        // without opening the app or the folder.
        ctx->ItemDragAndDrop(bar_item(s.items[2]).c_str(), bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        IM_CHECK(order(s) == "FBCT");
        IM_CHECK(s.items[1].children.size() == 1 && s.items[1].children[0].uid == notepad);
        IM_CHECK(s.launched.empty() && s.open_folder == 0);
        // From the other side too.
        ctx->ItemDragAndDrop(bar_item(s.items[0]).c_str(), bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        IM_CHECK(order(s) == "BCT");
        IM_CHECK(s.items[0].children.size() == 2 && s.items[0].children[1].uid == explorer);
        // Carried right across a folder to its far side, an app still just
        // changes places with it.
        IM_CHECK(s.items[1].uid == prompt);
        const ImRect box_cell = ctx->ItemInfo(bar_item(s.items[0]).c_str()).RectFull;
        ctx->MouseMove(bar_item(s.items[1]).c_str());
        ctx->MouseDown(ImGuiMouseButton_Left);
        ctx->MouseMoveToPos(ImVec2(box_cell.Min.x + box_cell.GetWidth() * 0.1f, box_cell.GetCenter().y));
        ctx->MouseUp(ImGuiMouseButton_Left);
        ctx->Yield(4);
        IM_CHECK(order(s) == "CBT" && s.items[1].children.size() == 2);
        IM_CHECK(s.launched.empty());

        // The folder's bar has an x at its head that puts it away.
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        IM_CHECK_EQ(s.open_folder, box);
        ImGuiWindow* second = folder_window();
        IM_CHECK(second != nullptr);
        ctx->SetRef(second->ID);
        const ImGuiTestItemInfo x = ctx->ItemInfo("###Close folder");
        IM_CHECK(x.ID != 0 && x.RectFull.Max.x <= ctx->ItemInfo(child_ref(notepad).c_str()).RectFull.Min.x);
        ctx->Yield(6);
        capture(ctx, "33-folder-bar-close", "//$FOCUSED");
        ctx->ItemClick("###Close folder");
        ctx->Yield(4);
        IM_CHECK_EQ(s.open_folder, 0);
        IM_CHECK(s.launched.empty());

        // Inside the folder's bar, dragging rearranges its apps.
        ctx->ItemClick(bar_item(s.items[1]).c_str());
        ctx->Yield(4);
        ctx->SetRef(folder_window()->ID);
        ctx->ItemDragAndDrop(child_ref(notepad).c_str(), child_ref(explorer).c_str());
        ctx->Yield(4);
        IM_CHECK(s.items[1].children.size() == 2 && s.items[1].children[0].uid == explorer && s.items[1].children[1].uid == notepad);
        IM_CHECK(s.launched.empty() && s.open_folder == box);

        // Dragged out over the main bar, an app lands where it is let go:
        // here just before the last icon.
        const ImRect last = ctx->ItemInfo(bar_item(s.items[2]).c_str()).RectFull;
        ctx->SetRef(folder_window()->ID);
        ctx->MouseMove(child_ref(notepad).c_str());
        ctx->MouseDown(ImGuiMouseButton_Left);
        ctx->MouseMoveToPos(ImVec2(last.Min.x + last.GetWidth() * 0.25f, last.GetCenter().y));
        ctx->Yield(3);
        capture(ctx, "34-drag-out-of-folder", ui::kBarWindow);
        ctx->MouseUp(ImGuiMouseButton_Left);
        ctx->Yield(4);
        IM_CHECK(order(s) == "CBNT" && s.items[2].uid == notepad);
        IM_CHECK(s.items[1].children.size() == 1 && s.items[1].children[0].uid == explorer);
        IM_CHECK(s.launched.empty() && s.status == "Moved Notepad to the bar");

        // Or straight into another folder. Let go anywhere else and it
        // stays where it was.
        const int games = app::add_folder(s, "Games");
        ctx->Yield(4);
        IM_CHECK(order(s) == "CBNTG");
        if (s.open_folder != box) { ctx->ItemClick(bar_item(s.items[1]).c_str()); ctx->Yield(4); }
        IM_CHECK(folder_window() != nullptr);
        const ImRect bar_rect = shown(ui::kBarWindow)->Rect();
        ctx->SetRef(folder_window()->ID);
        ctx->MouseMove(child_ref(explorer).c_str());
        ctx->MouseDown(ImGuiMouseButton_Left);
        ctx->MouseMoveToPos(ImVec2(bar_rect.GetCenter().x, bar_rect.Min.y - 300.0f));
        ctx->MouseUp(ImGuiMouseButton_Left);
        ctx->Yield(4);
        IM_CHECK(order(s) == "CBNTG" && s.items[1].children.size() == 1);
        if (s.open_folder != box) { ctx->ItemClick(bar_item(s.items[1]).c_str()); ctx->Yield(4); }
        const ImRect games_cell = ctx->ItemInfo(bar_item(s.items[4]).c_str()).RectFull;
        ctx->SetRef(folder_window()->ID);
        ctx->MouseMove(child_ref(explorer).c_str());
        ctx->MouseDown(ImGuiMouseButton_Left);
        ctx->MouseMoveToPos(games_cell.GetCenter());
        ctx->MouseUp(ImGuiMouseButton_Left);
        ctx->Yield(4);
        IM_CHECK(order(s) == "CBNTG" && s.items[1].children.empty());
        IM_CHECK(app::parent_folder(s, explorer) == games && s.launched.empty());
        s.open_folder = 0;
        ctx->Yield(4);
    });

    add("star_button_lists_favorite_folders", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        const ImGuiViewport* bar = ImGui::GetMainViewport();
        const std::string windows = platform::shell::windows_directory();
        const std::string star = std::string("//") + ui::kBarWindow + "/###Favorites";
        const auto list = [] { return ImGui::GetCurrentContext()->NavWindow; };
        app::add_favorite(s, windows, "Windows");
        app::add_favorite(s, windows + "\\System32");
        app::add_favorite(s, windows + "\\Fonts", "Fonts");
        const int system = s.favorites[1].uid;
        ctx->Yield(3);

        // The star sits with the other two buttons at the end of the bar.
        const ImGuiTestItemInfo button = ctx->ItemInfo(star.c_str());
        IM_CHECK(button.ID != 0);
        IM_CHECK(button.RectFull.Max.x <= ctx->ItemInfo((std::string("//") + ui::kBarWindow + "/###Add apps").c_str()).RectFull.Min.x);
        IM_CHECK(button.RectFull.Min.x > ctx->ItemInfo(bar_item(s.items[3]).c_str()).RectFull.Max.x);

        // It opens a list beside the bar: a window of its own, above it.
        ctx->ItemClick(star.c_str());
        ctx->Yield(4);
        IM_CHECK(s.favorites_open);
        ImGuiWindow* window = list();
        IM_CHECK(window != nullptr && (window->Flags & ImGuiWindowFlags_Popup) && window->Viewport != bar);
        IM_CHECK(window->Pos.y + window->Size.y <= bar->Pos.y);
        ctx->SetRef(window->ID);
        for (const app::Favorite& favorite : s.favorites) IM_CHECK(ctx->ItemExists(("###favorite-" + std::to_string(favorite.uid)).c_str()));
        ctx->Yield(8);
        capture(ctx, "40-favorites", "//$FOCUSED");

        // Choosing a folder opens it and puts the list away.
        ctx->ItemClick(("###favorite-" + std::to_string(system)).c_str());
        ctx->Yield(4);
        IM_CHECK(s.launched.size() == 1 && s.launched[0].name == "System32" && s.launched[0].target == windows + "\\System32");
        IM_CHECK(!s.launched[0].elevated && !s.favorites_open);

        // Pressing the star again closes the list instead of reopening it.
        ctx->ItemClick(star.c_str());
        ctx->Yield(4);
        IM_CHECK(s.favorites_open);
        ctx->MouseMoveToPos(button.RectFull.GetCenter());
        ctx->MouseClick(ImGuiMouseButton_Left);
        ctx->Yield(4);
        IM_CHECK(!s.favorites_open);

        // Each entry's menu reorders and removes.
        ctx->ItemClick(star.c_str());
        ctx->Yield(4);
        ctx->SetRef(list()->ID);
        ctx->ItemClick(("###favorite-" + std::to_string(system)).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Move up");
        ctx->Yield(3);
        IM_CHECK(s.favorites[0].uid == system && s.favorites[1].name == "Windows");
        IM_CHECK(s.favorites_open); // still open to carry on with
        ctx->SetRef(list()->ID);
        ctx->ItemClick(("###favorite-" + std::to_string(s.favorites[2].uid)).c_str(), ImGuiMouseButton_Right);
        ctx->SetRef("//$FOCUSED");
        ctx->ItemClick("###Remove from favorites");
        ctx->Yield(3);
        IM_CHECK(s.favorites.size() == 2 && s.status == "Removed Fonts from favorites");
        // "Add a folder" hands over to the system's folder dialog.
        ctx->SetRef(list()->ID);
        IM_CHECK(ctx->ItemExists("###Add a folder"));
        ctx->ItemClick("###Add a folder");
        ctx->Yield(3);
        IM_CHECK(s.browse == app::Browse::None); // taken up by the platform layer
        IM_CHECK(!s.favorites_open);
        IM_CHECK_EQ(s.launched.size(), static_cast<size_t>(1));

        // On a vertical bar the list opens to the side.
        s.settings.edge = app::Edge::Left;
        ctx->Yield(10);
        ctx->ItemClick(star.c_str());
        ctx->Yield(4);
        IM_CHECK(s.favorites_open && list() != nullptr && list()->Pos.x >= bar->Pos.x + bar->Size.x);
        s.favorites_open = false;
        s.settings.edge = app::Edge::Bottom;
        ctx->Yield(10);
        IM_CHECK(!s.favorites_open);

        // A file manager of the user's choosing opens the folders instead of
        // File Explorer: it is started with the folder as its argument.
        open_settings(ctx, "Behavior");
        scroll_page(ctx, 1.0f);
        ctx->ItemInputValue("**/###Folder opener", "C:\\Tools\\files.exe");
        ctx->Yield(2);
        IM_CHECK(s.settings.folder_opener == "C:\\Tools\\files.exe");
        capture(ctx, "41-behavior-folders", ui::kSettingsWindow);
        ctx->ItemClick(star.c_str());
        ctx->Yield(4);
        ctx->SetRef(list()->ID);
        ctx->ItemClick(("###favorite-" + std::to_string(system)).c_str());
        ctx->Yield(4);
        IM_CHECK_EQ(s.launched.size(), static_cast<size_t>(2));
        IM_CHECK(s.launched[1].target == "C:\\Tools\\files.exe" && s.launched[1].arguments == "\"" + windows + "\\System32\"");
        IM_CHECK(s.launched[1].name == "System32" && s.status == "Opened System32");
        // Its browse button hands over to the file dialog.
        ctx->SetRef(ui::kSettingsWindow);
        ctx->ItemClick("**/###browse-folder-opener");
        ctx->Yield(3);
        IM_CHECK(s.browse == app::Browse::None);
        // Cleared, folders go back to File Explorer.
        ctx->ItemInputValue("**/###Folder opener", "");
        IM_CHECK(s.settings.folder_opener.empty());

        // The button can be hidden, which gives its room back to the apps.
        ctx->ItemClick("**/###Favorite folders button");
        ctx->Yield(3);
        IM_CHECK(!s.settings.show_favorites);
        IM_CHECK(!ctx->ItemExists(star.c_str()));
        ctx->ItemClick("**/###Favorite folders button");
        ctx->Yield(3);
        IM_CHECK(ctx->ItemExists(star.c_str()));
    });

    add("errors_show_in_a_modal_until_dismissed", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        s.error = "Could not open C:\\Tools\\gone.exe: The system cannot find the file specified.";
        ctx->Yield(3);
        ImGuiWindow* problem = ImGui::FindWindowByName(ui::kErrorPopup);
        IM_CHECK(problem && problem->Active && (problem->Flags & ImGuiWindowFlags_Modal));
        capture(ctx, "16-error", ui::kErrorPopup);
        ctx->SetRef(ui::kErrorPopup);
        ctx->ItemClick("OK");
        ctx->Yield(2);
        IM_CHECK(s.error.empty());
        IM_CHECK(ImGui::GetTopMostPopupModal() == nullptr);
    });

    add("settings_window_opens_and_closes_and_exit_is_requested", [](ImGuiTestContext* ctx) {
        reset(ctx);
        app::AppState& s = state(ctx);
        IM_CHECK(shown(ui::kSettingsWindow) == nullptr);
        const std::string gear = std::string("//") + ui::kBarWindow + "/###Settings";
        ctx->ItemClick(gear.c_str());
        ctx->Yield(3);
        ImGuiWindow* settings = shown(ui::kSettingsWindow);
        IM_CHECK(settings != nullptr);
        // It is a window of its own, not something squeezed into the bar.
        IM_CHECK(settings->Viewport != ImGui::GetMainViewport());
        IM_CHECK(settings->Size.y > ImGui::GetMainViewport()->Size.y * 3);
        ctx->ItemClick(gear.c_str());
        ctx->Yield(3);
        IM_CHECK(!s.show_settings && shown(ui::kSettingsWindow) == nullptr);
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_Comma);
        ctx->Yield(3);
        IM_CHECK(s.show_settings);

        IM_CHECK(!s.quit_requested);
        ctx->SetRef(ui::kSettingsWindow);
        ctx->ItemClick("**/###nav-Exit DaveBar");
        IM_CHECK(s.quit_requested);
        s.quit_requested = false;
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_Q);
        IM_CHECK(s.quit_requested);
        s.quit_requested = false;
        s.show_settings = false;
    });
}
