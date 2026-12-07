# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
Until 1.0.0, minor versions may contain breaking changes.

## [Unreleased]

### Added

- **Refraction bends only the rim of small panels.** On a jump list, a menu
  or the volume pop-up the band that bends was as wide as the panel, so all
  of it rippled. The band is now at most a quarter of the panel's shorter
  side, and the bend narrows with it; larger panels look as before.
- **Tint and edge light on jump lists.** Right-click a taskbar button: the
  jump list now takes the glass's tint and edge light, like the menus. It
  follows the quick settings and notifications switch.
- **A settings window.** Click the tray icon (or choose **Settings**, or run
  `lumen-glass.exe` again) to open it: switches for the master switch and
  each part of the shell, sliders for blur, tint, edge light and refraction,
  **Start with Windows**, **Reset to defaults** and **Open settings file**.
  Changes show at once and are written to `settings.ini` without touching
  its comments or other lines. It follows the dark or light mode and the
  accent color, and is made of standard controls, so the keyboard and
  screen readers work. See
  [docs/CONFIGURATION.md](docs/CONFIGURATION.md#the-settings-window).
- **Tint and edge light on Alt+Tab, Task View, menus and previews.** The
  Explorer module now also reaches Explorer's other XAML surfaces: Alt+Tab,
  Task View, its menus (Win+X, the taskbar's) and the window previews. Their
  acrylic takes the glass's tint, and Alt+Tab, the menus and the previews
  get the edge light along their rounded edges. They follow the `Taskbar`
  setting, and are restored exactly when the glass turns off. See
  [docs/EXPLORER.md](docs/EXPLORER.md#alt-tab-task-view-menus-and-previews).
- **Lumen Glass starts the DWM host.** When the settings ask for
  refraction, Lumen Glass starts the host through a scheduled task, so
  Windows asks for administrator rights only once, to set the task up
  (`lumen-dwm-host --install`; `--uninstall` removes it). Reload settings
  has the host read them again, quitting stops it, and each time the lens
  changes the taskbar makes its glass again so it shows the new lens at
  once. See
  [docs/DWM.md](docs/DWM.md#how-lumen-glass-starts-the-host).
- **The DWM host turns the lens on from the settings.**
  `lumen-dwm-host --settings <file>` plans the lens from `Refraction`,
  `Blur`, the surfaces that are on and each display's scale, finds its
  place in this build of DWM from Microsoft's symbols (downloaded once per
  build), and hands it to the module. `--reload` reads the settings again;
  off pauses the lens, so it draws DWM's own blur; stopping the host pauses
  it too. DWM takes the lens only into effects it builds while the lens is
  in, so turning it on in a DWM that ran before restarts DWM once (the
  screen goes dark for about a second), and the host now loads the module
  into a new DWM as it starts. `Refraction` now defaults to 24 DIPs and `0`
  turns the bending off; existing settings files keep their value. See
  [docs/DWM.md](docs/DWM.md#turning-the-lens-on).
- **The lens works at any blur strength and display scale.** It now stands
  in for DWM's blur kernels of four to eight rows as well as seven and nine
  or more, so it fits the taskbar at any `Blur` setting and scale. Kernels
  are chosen by their strength (the Gaussian's standard deviation, which
  the module reads from a kernel's first two rows) instead of exact tap
  values. All 18 lens functions draw exactly like DWM's own when unmarked.
  See [docs/DWM.md](docs/DWM.md#which-kernels).
- **Surface survey:** `lumen_dwm_survey` opens each shell surface and
  records its windows and the blur kernels DWM draws for it. Nearly every
  shell surface shares the blur kernel Start uses, so the lens can reach the
  volume pop-up, Search, jump lists, the Win+X menu, Alt+Tab, Task View and
  window previews. Widgets uses a kernel of its own, and classic context
  menus have no blur at all. See [docs/SURFACES.md](docs/SURFACES.md).
  The lens trial now takes up to four kernels and, with `--all`,
  screenshots every one of these surfaces. The lens was seen bending them
  all.
- **Refraction groundwork:** the design of the DWM renderer that will bend
  the backdrop at the glass's edges ([docs/DWM.md](docs/DWM.md)), and its
  lens recipe as tested code (`src/core/refraction.*`) with a preview tool,
  `lumen_refraction_preview`, that draws it over a picture. Nothing in the
  app uses it yet.
- **DWM probe (stage 2 of refraction, first part):** DWM's symbols are
  downloaded from Microsoft's symbol server and read outside DWM. A probe
  counts calls through DWM's function tables without changing what they do.
  It showed that DWM builds each glass brush into one shader from pieces
  handed over through one interface, which is where refraction can go. See
  [docs/DWM.md](docs/DWM.md#what-the-probe-found). How DWM's blur shader is
  built, and a prototype lens kernel in the same shape, are in
  [docs/DWM.md](docs/DWM.md#how-dwm-builds-the-blur).
- **DWM host (stage 1 of refraction):** `lumen-dwm-host.exe` loads
  `lumen-dwm.dll` into `dwm.exe` from a folder only administrators can
  change, checks that DWM's DLLs are the builds it prepared for, and loads it
  again after DWM restarts, with a crash guard like Explorer's. The module
  changes nothing yet, and the app does not start the host yet. See
  [docs/DWM.md](docs/DWM.md#stage-1-as-built).
- **Flyout glass:** quick settings (Win+A), the notification center and
  calendar (Win+N) and pop-up notifications get the same glass as Start,
  under their content, with Windows' outline kept. Turned on by the
  `Flyouts` setting; restored exactly when you quit or turn it off, or by
  the flyout itself if Lumen Glass is killed. Each flyout has its own crash
  guard and **Turn … glass back on** menu item. `--dump-quick-settings` and
  `--dump-notifications` write their element trees. See
  [docs/EXPLORER.md](docs/EXPLORER.md#quick-settings-and-notifications).
- **Start menu glass:** the Start menu and its side panel show the desktop
  through frosted, tinted glass with a bright rim, following light and dark
  mode. Windows' own outline stays. Turned on by the `Start` setting; restored
  exactly when you quit or turn it off. Start has its own crash guard and
  **Turn Start glass back on** menu item, and the glass comes back by itself
  when Windows restarts Start's process. `--dump-start` writes Start's
  element tree for bug reports. See
  [docs/EXPLORER.md](docs/EXPLORER.md#the-start-menu).
- **Crash guard:** if Explorer crashes twice within 15 minutes while the
  taskbar glass is on, Lumen Glass stops loading its module, says so in a
  notification, and offers **Turn taskbar glass back on** in the menu. It
  remembers this in `safety.ini` and forgets it after a Windows or Lumen
  Glass update. See [docs/EXPLORER.md](docs/EXPLORER.md#the-crash-guard).
- **Start with Windows** in the tray menu (off by default): adds Lumen Glass
  to your own startup list, which needs no administrator rights and also
  shows in Task Manager. Turning it off removes the entry completely. See
  [docs/CONFIGURATION.md](docs/CONFIGURATION.md#start-with-windows).
- Explorer module (`lumen-explorer.dll`): gives the Windows 11 taskbar glass.
  What is behind the taskbar shows through frosted and slightly more vivid,
  under a tint that keeps icons readable, with a bright top edge and a soft
  sheen. It follows light and dark mode, is drawn by DWM on the GPU and
  costs nothing while nothing changes. Loaded through XAML diagnostics (no
  administrator rights needed), restored exactly when you quit, turn it off
  in the settings, or when Lumen Glass is closed in any other way. See
  [docs/EXPLORER.md](docs/EXPLORER.md).
- `Tint` and `Highlight` settings, and `Blur` now works. See
  [docs/CONFIGURATION.md](docs/CONFIGURATION.md).
- `--dump-taskbar` writes the taskbar's element tree to a file for bug
  reports; `--no-explorer` leaves the taskbar alone.
- Live test for the Explorer module that checks Explorer's memory and
  handle counts stay flat over thousands of on/off and look changes, and
  that each change really happened. It fails instead of passing when it
  cannot read the screen (including while the PC is locked), and reports
  INCONCLUSIVE when the PC was used during the run.
- Live test for Explorer restarts: the taskbar must have glass again in each
  new Explorer (2 to 9 seconds in testing), and Lumen Glass must not grow or
  leak.
- The Explorer module reports how many taskbars show glass with the latest
  look, so tests can check without reading the screen. Protocol version 3:
  restart Explorer after updating from an earlier build.
- Debug builds report heap corruption and failed assertions on stderr and
  exit with a known code (5 for `lumen-glass.exe`, 3 for the unit tests)
  instead of showing a dialog that would hang a test run.
- Release packaging: `tools/package.ps1` makes a zip with both files, a
  README and the license. CI uploads it with every run, and pushing a
  version tag creates a draft GitHub release. See
  [docs/RELEASING.md](docs/RELEASING.md).
- Controller app (`lumen-glass.exe`): tray icon with a menu to open and
  reload the settings file, a commented `settings.ini` written on first run,
  single-instance check, and recovery when Explorer restarts. It stays idle
  (no timers or polling) and uses about 2 MB of memory.
- Settings file reader that never fails: invalid values keep their defaults,
  out-of-range numbers are clamped, and UTF-8 and UTF-16 files both work.
  See [docs/CONFIGURATION.md](docs/CONFIGURATION.md).
- CMake build with presets, static runtime, and hardening (Control Flow
  Guard, CET shadow stack compatibility). See [docs/BUILDING.md](docs/BUILDING.md).
- Test harness: unit tests with per-test leak checks in Debug builds, and a
  soak test that drives the real controller and fails on memory, handle, GDI
  or USER object growth, on idle CPU use, or on more than 25 MB of memory.
  See [docs/TESTING.md](docs/TESTING.md).
- CI on every pull request: clean Release and Debug builds with all tests,
  plus an AddressSanitizer build. The Explorer module is never built with
  AddressSanitizer, because Explorer cannot load its runtime.
- App icon.
- Project scaffolding: license, contribution guidelines, code of conduct,
  security policy, issue and pull request templates, and design documents.

### Changed

- Renamed the project from Lumen Dock to Lumen Glass. The goal is now glass
  transparency across the whole desktop (taskbar, Start, flyouts and app
  windows) instead of a dock.
- The soak test's growth check no longer fails at random in Debug builds. It
  measured private memory the moment the last message returned, but the
  controller's segment heap gives freed pages back to Windows about a second
  later, so a sample could include up to a few hundred KB of memory that was
  already free. The soak now waits for memory to settle, samples five times
  with the same settings file loaded, and checks the trend through those
  samples over the whole run after the warm-up. The limit is unchanged and
  the check is stricter: it now catches a 24-byte leak per cycle in Release.

[Unreleased]: https://github.com/rajeeell/lumen-glass/commits/main
