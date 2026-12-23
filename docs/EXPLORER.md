# The Explorer module

`lumen-explorer.dll` gives the Windows 11 taskbar, Start menu, quick settings
and notification center their glass. It runs inside the shell process that
draws each one:

| Surface | Process |
| --- | --- |
| Taskbar | `explorer.exe` |
| Start | `StartMenuExperienceHost.exe` |
| Quick settings (Win+A) | `ShellHost.exe` |
| Notification center and calendar (Win+N), pop-up notifications, jump lists | `ShellExperienceHost.exe` |

This page explains how it gets there, what it changes, and how it stays safe.
Start and the flyouts have their own sections,
[The Start menu](#the-start-menu) and
[Quick settings and notifications](#quick-settings-and-notifications);
everything else applies to all of them.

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

Everything the controller needs to say is *posted*, never sent: one message
turns the glass on, with its whole look packed into 32 bits, or off. Windows
suspends some shell processes while their surface is closed (see
[below](#suspended-while-closed)); a sent message fails on a suspended
process, while a posted one waits until it resumes. The window's title,
`LumenGlass protocol 5`, says which protocol the module speaks, and reading
another process's window title asks nothing of that process.

Loading the module can take a moment, so the controller does it on a thread
of its own; its windows keep working meanwhile.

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

There is a second `BackgroundFill` in Explorer, behind the window preview
that appears when you hover over an app. It sits under `Taskbar.FlyoutFrame`,
not `Taskbar.TaskbarFrame`, so it is not the taskbar's: it gets the treatment
of [Explorer's other surfaces](#alt-tab-task-view-menus-and-previews). The
matching rules are in
[`src/core/surface_targets.cpp`](../src/core/surface_targets.cpp) and are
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

The look (blur, tint and light or dark mode) reaches the module packed into
the message that turns the glass on (`PackGlassRequest` in
[`glass_look.h`](../src/core/glass_look.h)): blur to 0.1, tint to 0.1%. The
module checks every value again after unpacking.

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
(see the [roadmap](ROADMAP.md) and [DWM.md](DWM.md)). The DWM host reads
`Refraction` and turns the lens on; until the controller starts the host,
the setting has no effect on its own.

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

## The Start menu

Start is drawn by its own process, `StartMenuExperienceHost.exe`, which also
runs as you. The controller finds it by name in your session and loads the
module into it the same way. The module looks at the name of the process it
was loaded into to know which surface it serves.

Its XAML tree (build 26300, trimmed):

```
StartMenu.StartBlendedFlexFrame
└─ Grid  FrameRoot
   └─ Grid  AnimationRoot
      ├─ Grid  MainMenu
      │  ├─ Border  AcrylicBorder          ← glass placed here
      │  └─ Grid    MainContent            (pins, recommended, all apps)
      └─ Grid  RightCompanionContainerGrid (the side panel, when shown)
         └─ … Border  AcrylicBorder        ← and here
```

Each panel's background is a `Border` named `AcrylicBorder`, painted with
Windows' acrylic brush (blurred desktop under a dark or light tint) and a thin
outline. The module gives that `Border` the glass as a child visual, clipped
to its rounded corners and inset by the outline's width, so Windows' outline
stays visible around the glass.

### Seeing through Start

Start is its own window over the desktop, and inside it only Windows' own
acrylic brush can see the desktop: a composition *host backdrop* brush draws
black there, and a new acrylic brush falls back to a solid colour. So the
module keeps Windows' brush and changes it in place: it sets the brush's
`TintOpacity` and `TintLuminosityOpacity` to 0, which leaves only the blurred
desktop. The glass samples that through a backdrop brush and adds its own
layers:

| Layer | What it is |
| --- | --- |
| Backdrop | The blurred desktop made more vivid (saturation 1.5). Windows' acrylic has blurred it by 11 DIPs, so it is blurred again only when `Blur` is higher, by what is missing |
| Tint | As on the taskbar but stronger (a tenth of the way from `Tint` to opaque), because Start shows small text over busy wallpapers |

The recipe is `PanelGlassLayers` in
[`src/core/glass_look.cpp`](../src/core/glass_look.cpp), unit tested like the
taskbar's.

### Folders in Start

A folder of pinned apps opens as a panel over the pins:

```
StartMenu.FolderModal  StartFolderModal
└─ Grid  Root
   ├─ Rectangle  LightDismissLayer
   ├─ Border                               ← takes the glass's tint
   └─ ContentControl                       (the folder's name and apps)
```

Its background is an unnamed `Border`, so it counts only right under a
folder's `Grid`: the apps inside have unnamed ones of their own. Its acrylic
blurs Start itself, not the desktop. Like Alt+Tab and the menus, it keeps that
acrylic and takes the glass's tint, in place of Windows' darker one.

### Restoring Start

The module saves the brush's two tint values before changing them and puts
them back exactly. Both panels may share one brush, so it counts its users and
restores the brush when the last panel lets go of it. When you change between
light and dark mode, Windows gives the panel a new brush: the module notices
(it listens for changes to the `Border`'s `Background`), restores the old
brush and clears the new one.

Start keeps its element tree while closed, so the glass is ready the moment
Start opens, and changing the glass while Start is closed costs nothing
visible.

### When the Start host restarts

Windows can end `StartMenuExperienceHost.exe` and start a new one (it does
so about 2 seconds later). There is no broadcast for this as there is for the
taskbar, so the controller holds a handle to the host and waits on it with a
thread-pool wait, which costs nothing until the process ends. Then it reads
the exit code for the crash guard and loads the module into the new host,
retrying every 2 seconds, up to 15 times, while it starts.

## Quick settings and notifications

The flyouts get the same panel glass as Start, with Windows' acrylic kept and
its tint turned off. Their backgrounds (build 26300):

| Flyout | Root element | Background |
| --- | --- | --- |
| Quick settings | `ControlCenter.ControlCenterPage` | `Grid ControlCenterRegion` (the toggles) and `Grid MediaTransportControlsRegion` (the media card) |
| Notification center | `ActionCenter.NotificationCenterPage` | `Grid NotificationCenterGrid` and `Grid CalendarCenterGrid` |
| Pop-up notifications | `ActionCenter.ToastCenterPage` | `Border ToastBackgroundBorder` |

### A layer under the content

Unlike Start's `AcrylicBorder`, most of these backgrounds are `Grid`s that
also hold the flyout's content. XAML draws a child visual *above* the
element's own children, so glass given to the `Grid` would cover the
toggles. Instead the module puts an empty `Border` of its own into the `Grid`
as its first child: spanning every row and column, stretched over the
`Grid`'s padding, at the lowest z-index, not clickable, and hidden from
screen readers. The glass is that `Border`'s child visual, so it sits under
everything Windows put in the `Grid`.

The layer is put in once. When the glass turns off it is collapsed (it then
takes no space and draws nothing) rather than taken out: XAML keeps a little
memory each time an element joins the tree, which added up to about 1.5 MB
per 1000 on and off cycles in testing. It is taken out when the panel goes
away or the glass cannot be shown.

A background with no children (pop-up notifications' `Border`) gets the glass
directly, as in Start.

### Jump lists

The taskbar's jump lists (right-click a taskbar button) are drawn by the same
process, under `JumpViewUI.TaskbarJumpListFrame`. Their background is
`Border JumpListRestyledAcrylic`, a rounded acrylic with no child: the list
of items sits beside it in the same `Grid`, above it. Like Alt+Tab and the
menus, a jump list keeps its acrylic, which takes the glass's tint. Jump
lists follow the `Flyouts` setting.

Windows can run more than one `ShellHost.exe`. The one with quick settings is
started without arguments; one started as `shellhost.exe loadComponent ...`
hosts something else (a part of Search, on build 26300.10253) and is skipped.

Quick settings builds its elements the first time it is opened after its
host starts, so before that there is nothing to change; the glass appears
from that first opening on.

### Suspended while closed

`ShellExperienceHost.exe` is a packaged, sandboxed (AppContainer) process,
and Windows suspends it while the notification center is closed. This has
three effects:

- **Loading.** A sandboxed process can only load a DLL its group, *ALL
  APPLICATION PACKAGES*, may read. Before the first load, the controller
  grants that group read and execute on `lumen-explorer.dll`, and lets it
  wait on the controller's process (so the module can restore the flyout if
  the controller is killed). Nothing else is changed.
- **Talking.** The controller posts its requests (see
  [How it gets into Explorer](#how-it-gets-into-explorer)); they are carried
  out when the process resumes, before the flyout is shown.
- **Reaching it at all.** A suspended process cannot load the module, and
  trying takes about two seconds to fail. So the controller asks Windows
  first whether the process is suspended, and leaves it alone if so. If the
  notification glass is wanted but could not be loaded, the controller
  watches which window comes to the front (a WinEvent hook, which runs only
  when the foreground changes). When the notification center opens, its
  host is awake, and the controller loads the module then. The hook is
  removed as soon as the module answers or the glass is no longer wanted.

## Alt+Tab, Task View, menus and previews

explorer.exe draws more of the shell with XAML than the taskbar, and the
module, already there, reaches it too. These parts follow the `Taskbar`
setting. Their backgrounds (build 26300):

| Part | Root element | Background |
| --- | --- | --- |
| Alt+Tab | `WindowsInternal.ComposableShell.Experiences.Switcher.AltTab` | `Border BackgroundElement` |
| Task View | `WindowsInternal.ComposableShell.Experiences.Switcher.TaskViewTimeline` | `Border BackgroundDimmingLayer` |
| Menus (Win+X, the taskbar's) | `Windows.UI.Xaml.Controls.MenuFlyoutPresenter` | its unnamed `Border` child |
| Window previews | `Taskbar.FlyoutFrame` | `Rectangle BackgroundFill` |
| Volume, brightness, mute and airplane mode bar | `HWConfirmatorUI.ConfirmatorHostControl` (a dump shows `UserControl`) | `Grid ConfirmatorMainGrid` |

Each is drawn with Windows' acrylic, which shows what is behind the window
and which the lens in DWM bends (see [SURFACES.md](SURFACES.md)). Unlike
Start's, Alt+Tab's and the menus' acrylic `Border`s hold the content
themselves, so nothing can be put between the acrylic and the content, and
the module does not rearrange Windows' elements. Nothing of ours is drawn
there:

- **Tint.** The acrylic brush takes the glass's tint: black (white in the
  light theme) at the strength of the panels' tint layer, in the acrylic's
  luminosity layer. Its tint layer is off: that one only takes colour away,
  so black there makes the glass grey, not darker. Windows' values are noted and put back exactly when the
  glass turns off, as for Start (menus share one brush, which is counted).

A menu's background has no name; the module looks up the parent's type only
for unnamed `Border`s in explorer.exe. Live run (build 26300, 125%): each
part changed with the glass on and matched its first screenshot exactly
after Lumen Glass quit (Alt+Tab up to the live thumbnails behind it).

## The emoji panel and clipboard history

`TextInputHost.exe` draws both (Win+. and Win+V) in one panel, the page
`ExpressiveSuggestionUIPage`. Its background is one acrylic,
`Grid SuggestionUIGrid`, under a transparent web view with the content. It
takes the glass's tint like the parts above.

The same process runs the touch keyboard, so this part is **off by default**
(`EmojiPanel`), and while it was never turned on the module is not loaded
there at all. The module only changes the acrylic's tint: it does not read
what is typed, picked or copied. Turned off again, the module stays loaded
but idle until the process ends, at the latest when you sign out.

The process may start some time after sign-in. Once the usual retries are
used up, the controller looks for it again each time another window comes to
the front.

## File Explorer's windows

File Explorer leaves the area behind its tabs and address bar to a material
that Windows draws behind the window: Mica's tabbed kind (backdrop type 4, on
build 26300). `src/controller/file_explorer_glass.*` asks for acrylic (type 3)
there instead, with `DwmSetWindowAttribute` on each `CabinetWClass` window.
That works from another process, so nothing is loaded into File Explorer and
the controller keeps a hook only for windows coming to the front, to reach
new ones. File Explorer sets its own type while a window opens, after it came
to the front, so the controller looks again every 150 ms for 3 s. Off, and on
quit, every window gets its own type back.

- The acrylic is Windows' own and much frostier than the taskbar's glass
  (about twice as strong a blur as Start's), so the lens leaves it alone.
- Windows draws it as plain grey while the window is not the active one.
- Other apps: Edge accepts the attribute too, and paints its tab strip
  opaque over it. Standard title bars drawn by Windows do show it, but few
  apps still have one, so only File Explorer gets it.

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

Start, quick settings and the notification center each have a guard of their
own, counted the same way when their host ends: two Start crashes turn only
the Start glass off, and the menu then offers **Turn Start glass back on**;
likewise for each flyout. Each guard is a section of `safety.ini`
(`Explorer`, `Start`, `QuickSettings`, `Notifications`).

The rules are in [`src/core/crash_guard.cpp`](../src/core/crash_guard.cpp)
and are unit tested; `tests/live/crash_guard.ps1` checks them against real
Explorer exits.

### Graphics resets

The glass lives in Explorer's own composition tree, so it survives a graphics
driver reset (for example *Win+Ctrl+Shift+B*): tested, the taskbar looked the
same before and after.

## Finding element names on a new Windows build

Windows updates can rename taskbar and Start elements. To see the current
names:

```powershell
lumen-glass.exe --dump-taskbar
lumen-glass.exe --dump-start
lumen-glass.exe --dump-quick-settings
lumen-glass.exe --dump-notifications
lumen-glass.exe --dump-emoji-panel
```

These write the whole tree to `%TEMP%\LumenGlass\<part>-tree.txt` (for
example `start-tree.txt`), one element per line: handle, parent handle, child
index, number of children, type and name, then what paints it (brush class
and colour, acrylic tint values, corner radius, border, padding, opacity and
size). Open the flyout once before dumping it, so its elements exist. The
notification host is sandboxed, so its file goes to that app's own
temporary folder,
`%LOCALAPPDATA%\Packages\Microsoft.Windows.ShellExperienceHost_cw5n1h2txyewy\AC\Temp\LumenGlass`.
Please attach the file to bug reports about that surface.

## Development notes

- Once Explorer has loaded `lumen-explorer.dll`, Windows locks the file until
  Explorer restarts. To try a new build of the module, restart Explorer
  (Task Manager → *Windows Explorer* → *Restart*). For Start, end
  `StartMenuExperienceHost.exe` in Task Manager's *Details* page; Windows
  starts a new one. Run test builds from a copy of the files so the build
  folder is not locked.
  For the flyouts, end `ShellHost.exe` or `ShellExperienceHost.exe` the same
  way; Windows starts new ones.
- A module from another protocol version (told by its window title) is never
  sent commands; the tray tooltip asks you to restart Explorer instead.
- `tests/live/explorer_live.cpp` stress-tests the module against the real
  taskbar, and `tests/live/explorer_restart.ps1` checks recovery after
  Explorer restarts. See [TESTING.md](TESTING.md#live-tests-of-the-explorer-module).
- The module reports how many taskbars show glass with the latest look
  (`kAppliedMessage`), so tests can check a change really happened without
  reading the screen.
