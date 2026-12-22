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
  - [x] Refraction on the shell's acrylic, from the settings: Start,
        quick settings, the notification center, the volume pop-up, the
        Win+X menu, Alt+Tab and Task View, checked live with the lens on
        and off; the band narrows on small surfaces
  - [ ] Refraction still to check: window previews, and Search. Jump
        lists blur so strongly that nothing behind them shows, so their
        bend cannot be seen
  - [x] Tint on the XAML surfaces in Explorer: window
        previews, Alt+Tab, Task View and the Win+X menu
  - [x] Tint on jump lists
  - [x] Tint on the volume and brightness bar, and on the emoji panel and
        clipboard history (off by default)
  - [ ] WinUI 3 surfaces, which the Explorer module cannot reach (it works
        with Windows' own XAML): File Explorer's context menus (drawn in
        `Microsoft.UI.Content.PopupWindowSiteBridge` windows in
        explorer.exe) and Widgets (its own process; refraction through its
        own blur kernel)
  - [x] Context menus in the shell's XAML: the Win+X menu and the
        taskbar's menus

## 0.3 — App windows

- [x] Glass on File Explorer's tabs and address bar (Windows' own acrylic)
- Not planned: other apps. Most paint their own title bars over anything
  behind them (tried on Edge), so the glass would show in few of them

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
