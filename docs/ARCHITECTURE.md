# Architecture

This is the planned design. It will be updated as each part lands.

## Parts

```
lumen-glass.exe (controller, runs as the user)
 ├─ tray icon, settings, start with Windows
 ├─ watches Windows builds, Explorer and DWM restarts
 ├─ loads the Explorer module ──▶ explorer.exe: glass under the taskbar
 │                                 StartMenuExperienceHost.exe: Start
 │                                 ShellHost.exe: quick settings
 │                                 ShellExperienceHost.exe: notifications
 │                                 (later: context menus)
 └─ asks the elevated helper ───▶ dwm.exe
                                   glass renderer: blur, refraction and rim
                                   behind windows and shell surfaces
```

- **Controller.** A small native process with no GPU device of its own, so it
  stays well under the memory target. It never draws glass itself.
- **Explorer module.** Loaded into `explorer.exe` for the taskbar,
  `StartMenuExperienceHost.exe` for Start, `ShellHost.exe` for quick settings
  and `ShellExperienceHost.exe` for notifications. All are drawn with XAML; the
  module finds their background elements and puts composition glass under
  their content (blur and tint). Which elements belong to which
  surface is in `src/core/surface_targets.*`. Refraction needs the DWM
  renderer.
- **DWM renderer.** Loaded into `dwm.exe`, the Windows compositor, which
  already owns the GPU and every window's pixels. That is the only place where
  the real content behind a window is available without screen capture, so
  refraction costs almost nothing extra. Loading code into `dwm.exe` needs
  administrator rights: the controller starts its host through a scheduled
  task, set up once with one UAC prompt. Its design, and what was found
  inside DWM, is in [DWM.md](DWM.md).

## Code layout

| Folder | What |
| --- | --- |
| `src/core` | Pure code with no Windows calls: text and INI parsing, settings, command-line options, glass geometry. Unit tested. |
| `src/controller` | `lumen-glass.exe`: tray icon, settings file, main window |
| `src/explorer` | `lumen-explorer.dll`, loaded into the shell: taskbar and Start glass ([details](EXPLORER.md)) |
| `src/dwm` | The DWM renderer: `lumen-dwm.dll`, loaded into `dwm.exe`, and `lumen-dwm-host.exe`, the elevated program that loads it ([details](DWM.md)). Not used by the app yet. |
| `src/win` | Small Windows helpers shared by the programs |
| `res` | Icon, version information and application manifest |
| `tests/unit` | Unit tests for `src/core` |
| `tests/soak` | Soak test that drives the real controller and checks for leaks and idle cost |
| `tests/live` | Live tests on the real desktop: the Explorer module, Explorer restarts, the crash guard, Start with Windows and the DWM host (run by hand) |
| `tests/setup` | Installs, updates and uninstalls for real (run by CI) |
| `tools` | The installer (`installer.iss`), packaging, the icon generator and the refraction preview |

The controller wakes only for window messages: the tray icon, Explorer
restarting (`TaskbarCreated`), Start's process ending (a thread-pool wait
posts a message), and its menu. Its only timer is a short retry, two seconds
apart and at most 15 times, while a shell process is still starting.

## Why the glass is cheap

- DWM only recomposes the screen when something changes. The glass is drawn as
  part of that composition, so when nothing moves, it costs nothing.
- No screen capture, no extra copies of the screen, no timers.

## Safety

Code running inside `dwm.exe` or `explorer.exe` can take the desktop down if
it is wrong. So:

1. Before hooking, the renderer checks the exact Windows build and finds the
   functions it needs through Microsoft's public symbols. If anything is
   missing or unexpected, it does not hook.
2. Every hook can be removed at runtime, leaving Windows as it was.
3. If DWM or Explorer restarts, the controller waits and re-applies cleanly.
4. Soak tests run the hooks for hours while checking memory and handle counts
   for leaks.

## Settings Lumen Glass respects

Light and dark mode, transparency effects off, and battery saver.
