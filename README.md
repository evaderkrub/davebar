# DaveBar

![The bar docked along the bottom of the screen](docs/bar.png)

A bar for the apps you choose, docked to an edge of the screen like the
Windows taskbar. It holds only what you put on it, and the icons are whatever
size you want, from 16 to 128 pixels.

![The settings window, Apps page](docs/settings.png)

Native C++20 with SDL3 for windows and input and Dear ImGui (docking branch)
for the interface. The build is one folder that can be copied to another
Windows machine and run: SDL3, Dear ImGui and the C runtime are linked
statically, so no redistributable or installer is needed.

## Using it

- **Open an app**: click its icon. If the app already has a window open (its icon is marked), the click switches to that window instead; Shift+click opens another. Ctrl+Shift+click runs it as administrator.
- **Add apps**: press **+** on the bar and pick from everything installed
  (desktop and Store apps, with search), browse for any file, folder or
  shortcut, or just drop files onto the bar. A dropped shortcut is read
  through to what it points at, so its icon has no arrow overlay.
- **Arrange**: drag an icon along the bar. Separators group icons.
- **Folders**: a folder is an icon that holds apps. Click it and a second bar
  opens beside the first with the apps inside; click one to open it. Make a
  folder from an app's right-click menu (*Move to > New folder*), the bar's
  menu, or *Settings > Apps*. Drag an app onto the middle of a folder's icon
  to put it in. With the folder open, drag its apps along its bar to
  rearrange them, or out onto the main bar: a line shows where the app will
  land, and letting go over another folder puts it in that one. *Move to* in
  an app's menu does the same. Add to a folder with the **+** on its bar,
  close it with the **x** at its head, and remove a folder without losing
  its apps: they go back onto the bar. A folder is marked as running when
  anything in it is.
- **Favorite folders**: the star at the end of the bar lists folders on disk
  that you choose; click one to open it in File Explorer. *Add a folder* at
  the foot of the list picks more, and right-clicking an entry reorders or
  removes it. A new install starts with Desktop, Documents and Downloads.
  *Settings > Behavior* can hide the button, and can name a file manager to
  open the folders in instead of File Explorer (it is started with the
  folder as its argument).
- **Right-click an icon**: Open (or Switch to), New window, Run as administrator, Open file location,
  Rename (give the app any name you like; it shows under the icon and in the
  tooltip), Edit (name, target, arguments, start-in folder, custom icon), Remove.
- **Right-click the bar**: add apps, add a separator, icon size, Settings,
  About, Exit.
- **Settings**: the gear at the end of the bar, or Ctrl+, while the bar has
  focus.

### Icon size

Any of these change it, and the bar resizes to fit as you go:

- *Settings > Appearance > Icon size*: a slider for any size from 16 to 128 px
  and presets (Small 24, Medium 32, Large 48, Extra large 64, Huge 96).
- Ctrl + mouse wheel over the bar, in steps of 4 px.
- *Icon size* in the bar's right-click menu.

Icons are extracted from the app at the size being shown, so a large bar gets
the large artwork rather than a stretched small one. Sizes are in pixels at
100% display scaling and follow the monitor's scaling on top of that.

### Other settings

| Page | Setting | What it does |
| --- | --- | --- |
| Appearance | Icon spacing | Distance between neighbouring icons, 0 to 32 px. At 0 they touch. |
| Appearance | Show running apps | Marks the icon of every app that has a window open, with a small bar on the screen-edge side, as the taskbar does. |
| Appearance | Show names | Prints each app's name under its icon. A name wider than its icon wraps onto a second line; names never spread the icons apart. A horizontal bar is made two name-lines thicker; on a vertical bar each icon takes only the lines its own name needs. |
| Appearance | Name size | Height of the names, 8 to 32 px. Independent of icon size and interface scale. |
| Appearance | Name color | Automatic (the theme's text color, readable on every theme) or any color you pick. |
| Appearance | Separators | Their own spacing (the space on each side of the line, 0 to 32 px), thickness (1 to 16 px), length (10% to 100% of the bar's thickness) and color (automatic or any color). |
| Appearance | Theme | Ember Dark, Slate Dark, Light, Midnight, Nord. |
| Appearance | Interface scale | 70% to 200% for the settings window and menus (also Ctrl+= / Ctrl+- / Ctrl+0, or Ctrl+wheel off the bar). Icons and names keep their own sizes. |
| Behavior | Screen edge | Bottom, Top, Left or Right. Left and Right stack the icons vertically. |
| Behavior | Alignment | Start, Center or End of the bar. |
| Behavior | Display | Which monitor, when there is more than one. |
| Behavior | Always on top | Keeps the bar above other windows. It steps back for full-screen apps. |
| Behavior | Reserve screen space | Maximized windows stop at the bar, as they do for the taskbar. If the Windows taskbar is on the same edge, the bar sits against it. |
| Behavior | Start with Windows | Runs DaveBar at sign-in (a per-user Run entry; nothing is installed). |

Settings and the app list live in `settings.ini` beside the executable, a
plain text file that is safe to edit by hand or copy to another machine. A
malformed file is reported and replaced with defaults rather than half-applied.
Only one DaveBar runs at a time.

## Building

Requires Windows, Visual Studio 2022 or later with the C++ workload (MSVC,
CMake 3.24+ and Ninja ship with it) and an internet connection for the first
configure.

```powershell
./build.ps1              # configure, build, run all tests (Release)
./build.ps1 -SkipTests
./build.ps1 debug
```

`build.ps1` enters the Visual Studio developer shell itself. From a developer
prompt the presets work directly:

```powershell
cmake --preset release
cmake --build --preset release
ctest --preset release
```

Build output goes to `C:/buildfiles/davebar/<config>`, outside the project
folder. The application is staged in `portable/davebar/` inside it:

```
portable/davebar/
  davebar.exe
  README.md
  assets/fonts/      Open Sans, Fira Code, Material Icons
  assets/licenses/   upstream licenses
```

Every runtime path is resolved from the executable's own directory, never the
working directory, so the folder works from a shortcut or another drive.

## Tests

| Test | What it proves |
| --- | --- |
| `model` | `tests/model_tests.cpp`: icon-size and scale rules, settings file round-trip and rejection, bar geometry, list editing, the edit dialog's rules, dropped-file handling, search. No window. |
| `shell` | `tests/shell_tests.cpp`: the Windows shell layer against the real shell. Icons come back at the size asked for from executables, folders, documents, icon libraries and Store apps; shortcuts resolve; the installed-app list is populated and sorted; failures return an error string. Starts nothing. |
| `smoke` | The staged executable starts from its own folder, renders ten frames and exits cleanly. |
| `ui_end_to_end` | `tests/ui_tests.cpp`: the real app driven through its widgets by the Dear ImGui Test Engine. The bar docks with real icons, a click opens the app, icon size changes from the slider, presets, Ctrl+wheel and the bar menu and the window follows, icons drag to reorder, the icon menu edits and removes, the Apps page manages the list, the picker adds apps, About is modal, scale and themes apply, the bar moves between edges, errors show modally. |

Under test and in the smoke run the bar does not reserve screen space, stay on
top, write files, touch the registry or start programs: a launch is recorded
instead of performed.

Set `APP_TEST_SCREENSHOTS` to a folder before running `ui_tests.exe` to save a
BMP of each key window. Each picture is drawn by the window itself, so it
contains only DaveBar whatever else is on screen.

## Layout

```
CMakeLists.txt          project name, version, pinned dependencies
src/main.cpp            entry point, nothing else
src/app_info.h.in       names and version, generated into the build directory
src/app/                state and rules: settings, the app list, bar geometry. No ImGui, no OS.
src/ui/                 everything that draws: bar, settings, dialogs, widgets, theme, icon cache
src/platform/           frame loop, Direct3D 11 renderer, docking, Windows shell access
assets/                 fonts, icons, licenses
tests/                  console and end-to-end test binaries
tools/make_icon.ps1     regenerates assets/icons/app.ico
```

The renderer is Dear ImGui's Direct3D 11 backend rather than SDL's 2D
renderer. The bar's window is only as tall as the icons, so its menus,
tooltips, dialogs and the settings window have to be separate top-level
windows, and Dear ImGui can only create those (multi-viewports) through a
backend that owns a swap chain per window. Windows only for that reason and
because docking uses the Windows appbar interface.

Conventions: `/W4 /permissive-` with warnings treated as real; drawing code
reads application state but does not own it; no exceptions cross module
boundaries (failures come back as `bool` plus an error string the interface
shows); comments say why, not what.

## Dependencies

Fetched by CMake at pinned commits and linked statically:

- [SDL 3.2](https://github.com/libsdl-org/SDL) (zlib license)
- [Dear ImGui 1.92, docking](https://github.com/ocornut/imgui) (MIT)
- [Dear ImGui Test Engine](https://github.com/ocornut/imgui_test_engine), test binary only (see its license)

Started from [davecpptemplate](https://github.com/evaderkrub/davecpptemplate).
Bundled fonts and icons are listed with their licenses in `assets/NOTICE.md`.

## License

MIT, see [LICENSE](LICENSE). Third-party components keep their own licenses
(`assets/licenses/`). The Dear ImGui Test Engine, used only by the test
binary, has its own license with conditions for commercial use.
