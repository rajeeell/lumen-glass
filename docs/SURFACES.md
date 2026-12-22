# Shell surfaces

Glass that stops at the taskbar and Start looks unfinished. The volume
pop-up, Search, the Win+X menu and Alt+Tab sit right next to them. This page
lists the shell's surfaces and how Lumen Glass reaches each one. It covers
two routes:

- **The Explorer module** reaches XAML in explorer.exe and in the shell's
  other XAML hosts (see [EXPLORER.md](EXPLORER.md)). It gives a surface the
  glass's tint and vibrancy.
- **The lens in DWM** works on DWM's blur kernels (see [DWM.md](DWM.md)). It
  bends the kernels of the blur strengths it is given, so it reaches
  every surface drawn with a kernel it knows, whatever process owns the
  surface.

## The survey

`lumen_dwm_survey` (see [TESTING.md](TESTING.md#the-surface-survey)) opens
each surface in turn and records two things:

- the windows that appear, with the process that owns them;
- the blur kernels DWM draws while the surface is open, by their rows and
  first tap row, from the constants DWM uploads for each draw.

It ran on Windows 11 build 26300, once with Lumen Glass running and once
without.

| Surface | New window (process) | Blur kernel | Without Lumen Glass |
|---|---|---|---|
| Start | (always there) | `9,0.6643,0.0871`, and `7,0.6622,0.1189` | `9,0.6643,0.0871` |
| Quick settings | (always there) | `9,0.6643,0.0871`, and `7,…` | `9,0.6643,0.0871` |
| Notification center | (always there) | `9,0.6643,0.0871`, and `7,…` | `9,0.6643,0.0871` |
| Search | (always there) | `9,0.6643,0.0871` | the same |
| Volume pop-up | (always there) | `9,0.6643,0.0871` | the same |
| Jump list | (always there) | `9,0.6643,0.0871` | the same |
| Window previews (Win+T) | `Xaml_WindowedPopupClass` (explorer.exe, XAML) | `9,0.6643,0.0871` | the same |
| Alt+Tab | `XamlExplorerHostIslandWindow` (explorer.exe, XAML) | `9,0.6643,0.0871` | the same |
| Task View | `ThumbnailDeviceHelperWnd` (explorer.exe, XAML) | `9,0.6643,0.0871` | the same |
| Win+X menu | `Xaml_WindowedPopupClass` (explorer.exe, XAML) | `9,0.6643,0.0871` | the same |
| Widgets | `WindowsDashboard` (WidgetBoard.exe: WinUI 3 and WebView2) | `9,0.6642,0.0899` | the same |
| Classic (Win32) context menu | `#32768` (the app's own process) | none | none |

"Always there" means the surface's window exists, and counts as visible,
before the surface opens, so the survey cannot tell it apart. The hosts of
Start, quick settings and the notification center are known (see
[EXPLORER.md](EXPLORER.md)). Search's, the volume pop-up's and the jump
list's still have to be confirmed.

DWM redraws only what changes, so a surface that sits still draws its blur
once. The number of draws says nothing about how big a surface is.

## What it means

- **One kernel blurs almost the whole shell.** Every surface except Widgets
  and classic menus is blurred with nine rows and a first tap row of 0.6643
  and 0.0871, which is Windows' own shell acrylic. It is drawn whether Lumen
  Glass runs or not. Start's glass from the Explorer module uses the same
  strength, so it has the same kernel. Its strength is σ = 6.897 texels at
  125% (see [DWM.md](DWM.md#which-kernels)), and the lens bends it, so it can bend the volume pop-up, Search, jump
  lists, the Win+X menu, Alt+Tab, Task View and window previews with no new
  work in DWM. The lens trial with `--all` confirms it on screen (see
  [On screen](#on-screen)).
- **The seven-row kernel is ours.** `7,0.6622,0.1189` (σ = 5) appears only while
  Lumen Glass runs: it is the taskbar glass. It shows up in the Start, quick
  settings and notification center rows because DWM redraws the taskbar
  under them.
- **Widgets needs its own entry.** Its board is WinUI 3 (Microsoft.UI.Xaml)
  with WebView2 content in its own process. The Explorer module cannot reach
  it, but the lens can: its kernel `9,0.6642,0.0899` is σ = 6.667, close to
  the shell's, and one range covers both.
- **Classic menus have no blur at all.** DWM draws no blur kernel behind a
  `#32768` menu, so the lens has nothing to bend. Such a menu first needs a
  backdrop of its own, set on the menu window in every app, which means
  loading code into every app. Lumen Glass leaves them alone (see the
  roadmap's non-goals).
- **Most of the rest is XAML in explorer.exe.** Window previews, Alt+Tab,
  Task View and the Win+X menu belong to explorer.exe, which the Explorer
  module is already in. It gives them the glass's tint (see
  [EXPLORER.md](EXPLORER.md#alt-tab-task-view-menus-and-previews)).

## On screen

`lumen_dwm_lens --all` was run with three kernels: the taskbar's, the shell
acrylic's and Widgets'. It used band 24, bend 16 and dispersion 0.3, and
DWM drew all three with the lens in their constants. In the screenshots the
backdrop bends along the edges and rounded corners of:

- the volume pop-up;
- Search;
- the Win+X menu;
- jump lists;
- Alt+Tab;
- the notification center;
- quick settings and Start, as before.

Widgets' kernel carried the lens too. Its board's dark tint hides most of
the bend.

On small surfaces the band was too wide. A jump list is about 35 texels
tall, so a 24-texel band from each edge covered all of it, and the whole
menu rippled instead of only its rim. The band is now at most a quarter of
the glass's shorter side, and the bend narrows with it
([DWM.md](DWM.md#the-lens-as-built)).

GPU time with the lens on all these surfaces was within the measurement's
noise. It was 29.45% without the lens and 28.42% with it, under the
moving pattern.

## Caution

The lens marks kernels by their strength, so it bends every surface
blurred as strongly as one it is given, not only Lumen Glass's. For the shell this is the goal.
App windows that use acrylic of the same strength would be bent too. Whether
any do, and whether that is wanted, is still open. The acrylic File Explorer
gets (see [EXPLORER.md](EXPLORER.md#file-explorers-windows)) is much stronger,
so it is not bent.
