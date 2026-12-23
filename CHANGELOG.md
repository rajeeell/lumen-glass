# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
Until 1.0.0, minor versions may contain breaking changes.

## [Unreleased]

## [0.1.4] - 2026-12-23

### Added

- **An installer**, `LumenGlass-0.1.4-Setup.exe`. It needs no administrator
  rights, puts Lumen Glass in the Start menu and in Settings > Apps, updates
  an older version in place (also one started from the zip) and uninstalls
  completely. The zip stays for those who prefer it.
- `--open-settings` shows the settings window, `--unload` quits Lumen Glass
  and has the shell let go of its files, and `lumen-dwm-host --uninstall
  --purge` also removes its log and symbols.

### Fixed

- The settings window no longer freezes on the first start, while Windows asks
  for administrator rights, nor for about two seconds after each change until
  the notification center was first opened. The module is now loaded in the
  background, and not into a process Windows has suspended.
- A folder of pinned apps in Start has the glass's tint when it opens. It
  kept Windows' own dark acrylic.
- **Start with Windows** follows a new version in another folder: start it
  once, and it is the one that starts when you sign in. Windows kept starting
  the old one.

## [0.1.3] - 2026-12-23

### Added

- The bar that shows the volume, brightness, mute and airplane mode keys has
  the glass's tint, like the window previews. It follows the Taskbar switch.
- The emoji panel (Win+.) and clipboard history (Win+V) can have it too. Off
  by default: it loads Lumen Glass into the process that also runs the touch
  keyboard.

### Changed

- Start, quick settings and notifications are clearer: what is behind them
  is no longer blurred twice, by Windows and again by `Blur`. A `Blur` above
  11 still makes them frostier.
- The tint on Start, quick settings, notifications and the other pop-ups is
  lighter, closer to the taskbar's: 28% instead of 40% at the default `Tint`.

### Fixed

- The tint on Alt+Tab, Task View, menus, window previews and jump lists
  darkens the glass (lightens it in the light theme), as on Start. It only
  turned the colours behind it grey.

## [0.1.2] - 2026-12-23

The first public release: glass on the taskbar, Start, quick settings,
notifications, Alt+Tab, Task View, the shell's menus and File Explorer's tabs
and address bar. Versions 0.1.0 and 0.1.1 were only tested, never published;
their sections in the changelog list everything it does.

### Added

- The settings open by themselves on the very first start, and say how to open
  them again and how to quit.

### Fixed

- The guide in the zip still described the removed edge light, and not File
  Explorer's glass.

## [0.1.1] - 2026-12-23

### Added

- Glass on File Explorer's tabs and address bar, with its own switch
  (`FileExplorer`). It is Windows' own acrylic, so it is frostier than the
  taskbar and turns grey while another window is active.
- The glass turns off while battery saver is on or Windows' transparency
  effects are off, and comes back by itself.

### Fixed

- Rainbow streaks along the edges of Start and the other glass, over
  high-contrast wallpapers: the lens no longer bends colours apart.
- Moving the Blur slider could take the edge refraction off the taskbar until
  the settings were next read.
- Quick settings had no glass when Windows ran a second `ShellHost.exe` (for
  Search): the module went to the wrong one.

### Changed

- The glass is plain see-through: the light along its top edge is gone, and
  with it the `Highlight` setting.
- The `Windows` setting, which did nothing, is gone.

## [0.1.0] - 2026-12-08

The first preview of Lumen Glass.

### Added

- **Glass on the Windows 11 shell.** What is behind the shell shows through
  frosted and slightly more vivid, under a tint that keeps text readable,
  with light along the edges, following light and dark mode:
  - the taskbar;
  - the Start menu and its side panel;
  - quick settings, the notification center and calendar, and pop-up
    notifications;
  - Alt+Tab, Task View, the Win+X and taskbar menus, jump lists and window
    previews (tint and edge light on Windows' own acrylic).
- **Edge refraction.** A lens in Windows' compositor (`dwm.exe`) bends what
  is behind the glass along its rim, with a faint coloured fringe, on the
  taskbar, Start, the flyouts and the other shell surfaces drawn with
  Windows' acrylic. Small panels bend only at their rim. It runs in
  `lumen-dwm-host.exe`, which Windows asks administrator rights for once,
  to set up the task that starts it. `Refraction=0` turns it off and needs
  no administrator rights. See [docs/DWM.md](docs/DWM.md).
- **A settings window.** Click the tray icon: switches for the glass and
  each part of the shell, sliders for blur, tint, edge light and
  refraction, **Start with Windows**, **Reset to defaults** and **Open
  settings file**. Changes show at once and are written to `settings.ini`
  without touching its comments. It follows dark or light mode and the
  accent color, and works with the keyboard and screen readers. See
  [docs/CONFIGURATION.md](docs/CONFIGURATION.md).
- **Safety.** Quitting, turning a part off or closing Lumen Glass in any
  other way puts back exactly what Windows drew. Explorer, Start and each
  flyout have a crash guard that turns their glass off if their process
  keeps crashing, with a menu item to turn it back on; the glass comes back
  by itself when Windows restarts one of them. The DWM host checks the
  Windows build and has a crash guard of its own. See
  [docs/EXPLORER.md](docs/EXPLORER.md#the-crash-guard).
- **Light on resources.** The tray app stays idle (no timers or polling)
  and uses a few MB of memory; the glass is drawn by DWM on the GPU and
  costs nothing while nothing changes. Soak tests check that memory and
  handle counts stay flat.
- `--dump-<part>` writes a part of the shell's element tree for bug
  reports; `--config-dir` reads the settings from another folder.

### Known limits

- App windows (title bars, frames, Mica and Acrylic apps) are not covered
  yet.
- File Explorer's right-click menus and Widgets are drawn with WinUI 3,
  which Lumen Glass does not reach. Classic (Win32) context menus are out of
  scope.
- Turning refraction on restarts Windows' compositor once (the screen goes
  dark for about a second), and the first run on a new Windows build
  downloads DWM's symbols from Microsoft.
- The program is not code-signed, so Windows SmartScreen warns about an
  unknown publisher.

[Unreleased]: https://github.com/rajeeell/lumen-glass/compare/v0.1.4...HEAD
[0.1.4]: https://github.com/rajeeell/lumen-glass/compare/v0.1.3...v0.1.4
[0.1.3]: https://github.com/rajeeell/lumen-glass/compare/v0.1.2...v0.1.3
[0.1.2]: https://github.com/rajeeell/lumen-glass/compare/v0.1.1...v0.1.2
[0.1.1]: https://github.com/rajeeell/lumen-glass/compare/v0.1.0...v0.1.1
[0.1.0]: https://github.com/rajeeell/lumen-glass/releases/tag/v0.1.0