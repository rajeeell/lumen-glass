# Roadmap

This roadmap is a direction, not a promise. Priorities can change based on
feedback; open an issue to discuss anything here.

## 0.1 — Foundation and taskbar

- [x] Build system, CI with clean builds on every pull request
- [x] Test harness: unit tests, plus soak tests that check memory and handle
      counts stay flat over long runs
- [x] Controller app: tray icon and settings
- [x] Settings window: switches and sliders that apply at once
- [x] Start with Windows (opt-in)
- [x] Explorer module: taskbar glass with blur, vibrancy, tint and edge
      lighting, following light and dark mode
- [ ] Glass renderer in DWM: edge refraction (bending what is behind the
      glass edge), which composition inside Explorer cannot do
      ([design](DWM.md))
- [x] Recovery when Explorer restarts
- [x] Safety: crash guard that turns the taskbar glass off if Explorer keeps
      crashing; the glass survives graphics resets
- [ ] Safety for the DWM renderer: Windows build check, automatic unhook on
      failure, recovery when DWM restarts (build check, crash guard and
      reloading after a DWM restart are built; see [DWM.md](DWM.md#stage-1-as-built))
- [x] Release packaging: zip on GitHub Releases, built from a tag by CI
- [ ] Code signing

## 0.2 — Start and flyouts

- [x] Start menu, with its own crash guard
- [x] Quick settings, notification center and pop-up notifications, each
      with its own crash guard
- [ ] The rest of the shell, so the glass is the same everywhere (which
      surface takes which route: [SURFACES.md](SURFACES.md))
  - [ ] Refraction on every surface drawn with the shell's acrylic: the
        volume pop-up, Search, jump lists, the Win+X menu, Alt+Tab, Task
        View and window previews (drawn in the lens trial; Lumen Glass
        starts the DWM host, which turns it on from the settings; next, the
        band narrows on small surfaces)
  - [x] Tint and edge lighting on the XAML surfaces in Explorer: window
        previews, Alt+Tab, Task View and the Win+X menu
  - [x] Tint and edge lighting on jump lists
  - [ ] Widgets (WinUI 3 in its own process; refraction through its own
        blur kernel)
  - [ ] Context menus: the XAML ones in Explorer (the Win+X menu and the
        taskbar's menus are done; File Explorer's are still to check)

## 0.3 — App windows

- [ ] Glass title bars and frames on all windows
- [ ] Glass behind apps that use Mica or Acrylic backgrounds
- [ ] Per-app exclusions

## Later

- [ ] Theming: tint, blur and refraction strength presets
- [ ] Localization

## Non-goals

- Restyling the inside of other applications (their own buttons, lists and
  backgrounds).
- Patching Windows files on disk.
- Classic (Win32) context menus. Windows draws no blur behind them, so
  giving them glass would mean loading code into every app; the XAML menus
  of the shell and Explorer are covered.
