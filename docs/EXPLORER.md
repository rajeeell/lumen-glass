# The Explorer module

`lumen-explorer.dll` gives the Windows 11 taskbar its glass.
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
      └─ Grid                                        ← glass placed here
         ├─ Rectangle             BackgroundFill     ← hidden by Lumen Glass
         └─ Rectangle             BackgroundStroke   (the thin top line)
```

The module gives the `Grid` that holds `BackgroundFill` a child visual: the
glass. XAML draws an element's child visual on top of the element's own
children and below the elements that come after it, so the glass covers
Windows' background layers and sits under the taskbar's icons. The glass is
translucent, so the module also hides `BackgroundFill`, Windows' own tinted
layer, by setting its `Opacity` to 0.

**Glass or nothing:** if the glass cannot be placed (for example, something
else already put a visual there), the background is left exactly as it is.

There is a second `BackgroundFill` in Explorer, behind the thumbnail popup
that appears when you hover over an app. It sits under `Taskbar.FlyoutFrame`,
not `Taskbar.TaskbarFrame`, so the module leaves it alone: popups stay
readable. The matching rules are in
[`src/core/taskbar_targets.cpp`](../src/core/taskbar_targets.cpp) and are
unit tested.

### The glass

The glass is a stack of Windows.UI.Composition sprites, drawn by DWM on the
GPU. The recipe (which layers, their colours and sizes) is plain code in
[`src/core/glass_look.cpp`](../src/core/glass_look.cpp) and unit tested.
Bottom to top:

| Layer | What it is |
| --- | --- |
| Backdrop | What is behind the taskbar, blurred (`Blur`) and with its colours made a little richer (saturation 1.5): a composition backdrop brush through a Gaussian blur and a colour matrix effect |
| Tint | Black in dark mode, white in light mode, at `Tint` percent, so icons stay readable on any wallpaper |
| Sheen | A soft white gradient over the top 60% |
| Glow | A thin white gradient under the top edge |
| Rim | A one-pixel bright line along the top edge, exactly one physical pixel at any display scale |

`Highlight` scales the sheen, glow and rim together. The look (blur, tint,
highlight and light or dark mode) reaches the module in a `WM_COPYDATA`
message (`LookData` in [`protocol.h`](../src/explorer/protocol.h)).

Every object is made once and kept. Attaching a child visual costs Explorer
memory each time, and so do new sprites and brushes, so:

- the glass's container is attached once per taskbar and stays;
- turning the glass off hides the container (a hidden visual is not drawn);
- a new look changes the colours and sizes of the existing sprites. Only a
  new blur needs a new backdrop brush, and the compiled effect behind it is
  cached.

While nothing changes, nothing is redrawn: the glass costs no CPU, and DWM
only redraws it when what is behind the taskbar changes.

### Why there is no refraction yet

Liquid Glass bends what is behind its edges, like a lens. That needs the
backdrop to be sampled at shifted positions. Composition inside Explorer
cannot do that: a backdrop brush refuses transforms ("backdrop brushes cannot
be transformed"), and a scaled or captured copy of the backdrop draws
nothing. Refraction will need a renderer inside DWM itself, which is planned
(see the [roadmap](ROADMAP.md)). Until then `Refraction` is read but not used.

### Restoring

Before changing `Opacity`, the module reads the element's own (local)
value. To restore, it puts that value back, or clears it if there was none.
Clearing returns control to Windows' styles and themes, so the taskbar comes
back exactly as Windows would draw it now, including any theme change made
in the meantime. The glass is hidden at the same time; its container stays in place, hidden,
ready for next time.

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
up to 15 times. In testing, the glass was back 2 to 9 seconds after each
restart: the module can only load once the new Explorer has started its
XAML, and that time varies from PC to PC. Until then Windows draws its own
taskbar.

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

### The crash guard

If something goes wrong anyway, Lumen Glass stops instead of taking the
taskbar down again and again.

The controller keeps a handle to the Explorer it loaded the module into.
When the taskbar is created again (Explorer restarted), it reads how that
Explorer ended. A crash's exit code (an exception or fail-fast code, such as
an access violation or a XAML failure) is counted; a normal restart or a kill
from Task Manager is not. Nothing waits or polls in the meantime.

**Two crashes within 15 minutes** while the glass was on turn the taskbar
glass off:

- the module is no longer loaded, so the new Explorer runs untouched;
- a notification says so, the tray tooltip says *Taskbar glass off*, and the
  menu offers **Turn taskbar glass back on**;
- the state is kept in `safety.ini` next to `settings.ini`, so it lasts
  when Lumen Glass or Windows restarts;
- it is forgotten by itself when Windows or Lumen Glass is updated, since the
  update may have fixed the problem.

The rules are in [`src/core/crash_guard.cpp`](../src/core/crash_guard.cpp)
and are unit tested; `tests/live/crash_guard.ps1` checks them against real
Explorer exits.

### Graphics resets

The glass lives in Explorer's own composition tree, so it survives a graphics
driver reset (for example *Win+Ctrl+Shift+B*): tested, the taskbar looked the
same before and after.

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
- The module reports how many taskbars show glass with the latest look
  (`kAppliedMessage`), so tests can check a change really happened without
  reading the screen.
