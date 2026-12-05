# Roadmap

This roadmap is a direction, not a promise. Priorities can change based on
feedback; open an issue to discuss anything here.

## 0.1 — Foundation and taskbar

- [ ] Build system, CI with clean builds on every pull request
- [ ] Test harness: unit tests, plus soak tests that check memory and handle
      counts stay flat over long runs
- [ ] Controller app: tray icon, settings, start with Windows (opt-in)
- [ ] Explorer module: see-through taskbar background
- [ ] Glass renderer in DWM: blur, edge refraction and rim highlights behind
      the taskbar
- [ ] Safety: Windows build check, automatic unhook on failure, clean recovery
      when Explorer or DWM restarts

## 0.2 — Start and flyouts

- [ ] Start menu
- [ ] Quick settings and notification center
- [ ] Context menus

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
