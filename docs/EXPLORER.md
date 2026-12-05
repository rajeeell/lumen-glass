# The Explorer module

`lumen-explorer.dll` makes the Windows 11 taskbar's background see-through.
It runs inside `explorer.exe`. This page explains how it gets there, what it
changes, and how it stays safe.

## How it gets into Explorer

Windows 11 draws the taskbar with XAML. Windows has a supported, public API
for inspecting a running XAML app, **XAML diagnostics**, which is what Visual
Studio's *Live Visual Tree* uses. Its `InitializeXamlDiagnosticsEx` function
asks a process to load a diagnostics DLL and hands that DLL the process's
live element tree.

The controller calls it for the `explorer.exe` that owns the taskbar
(`Shell_TrayWnd`), naming `lumen-explorer.dll` next to `lumen-glass.exe`.
This needs no administrator rights: Explorer runs as you.

Once loaded, the module is told about every element of the taskbar as it is
created or removed. It creates a hidden message-only window
(`LumenGlass.ExplorerModule`); the controller talks to it through that
window. The messages are listed in [`src/explorer/protocol.h`](../src/explorer/protocol.h).

## What it changes

The taskbar's XAML tree on Windows 11 (build 26300) looks like this, trimmed:

```
Taskbar.TaskbarFrame              TaskbarFrame
└─ Grid                           RootGrid
   └─ Taskbar.TaskbarBackground   BackgroundControl
      └─ Grid
         ├─ Rectangle             BackgroundFill     ← hidden by Lumen Glass
         └─ Rectangle             BackgroundStroke   (the thin top line)
```

The module hides `BackgroundFill`, the tinted layer Windows paints over its
blur, by setting its `Opacity` to 0. Behind it, the taskbar's own blur
of the desktop shows through.

There is a second `BackgroundFill` in Explorer, behind the thumbnail popup
that appears when you hover over an app. It sits under `Taskbar.FlyoutFrame`,
not `Taskbar.TaskbarFrame`, so the module leaves it alone: popups stay
readable. The matching rules are in
[`src/core/taskbar_targets.cpp`](../src/core/taskbar_targets.cpp) and are
unit tested.

### Restoring

Before changing `Opacity`, the module reads the element's own (local)
value. To restore, it puts that value back, or clears it if there was none.
Clearing returns control to Windows' styles and themes, so the taskbar comes
back exactly as Windows would draw it now, including any theme change made
in the meantime.

The taskbar is restored when:

- you quit Lumen Glass;
- you turn off `Enabled` or `Taskbar` in the settings and reload;
- the controller process ends in any other way (crash, Task Manager). The
  module watches the controller's process with a thread-pool wait, which
  costs nothing until it fires.

### When Explorer restarts

A new Explorer starts without the module. Windows tells every program that
the taskbar was created again, and the controller then loads the module into
the new Explorer. If the taskbar is not ready yet, it retries every 2 seconds,
up to 15 times. In testing, the taskbar was see-through again about 2
seconds after each restart.

## Safety rules

Code inside Explorer can take the taskbar down, so the module follows these
rules:

- **No exception ever leaves** a function that Explorer or XAML calls.
- **XAML objects are only touched on their own UI thread.** Requests from the
  controller are posted to that thread's dispatcher.
- **No lock is held while calling into XAML**, so a callback from XAML can
  never deadlock with us.
- **It never unloads.** `DllCanUnloadNow` always says no, so no thread or
  callback can ever run code that is gone. When turned off it is inert: it
  only listens for messages.
- **It does no work while idle.** It runs only when the taskbar's elements
  change or the controller sends a message.

## Finding element names on a new Windows build

Windows updates can rename taskbar elements. To see the current names:

```powershell
lumen-glass.exe --dump-taskbar
```

This writes the whole tree to `%TEMP%\LumenGlass\taskbar-tree.txt`, one
element per line: handle, parent handle, child index, number of children,
type and name. Please attach this file to bug reports about the taskbar.

## Development notes

- Once Explorer has loaded `lumen-explorer.dll`, Windows locks the file until
  Explorer restarts. To try a new build of the module, restart Explorer
  (Task Manager → *Windows Explorer* → *Restart*). Run test builds from a copy
  of the files so the build folder is not locked.
- A module from another protocol version is never sent commands; the tray
  tooltip asks you to restart Explorer instead.
- `tests/live/explorer_live.cpp` stress-tests the module against the real
  taskbar, and `tests/live/explorer_restart.ps1` checks recovery after
  Explorer restarts. See [TESTING.md](TESTING.md#live-tests-of-the-explorer-module).
- The module reports how many taskbars it has made see-through
  (`kAppliedMessage`), so tests can check a change really happened without
  reading the screen.
