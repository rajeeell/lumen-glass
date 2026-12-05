# Roadmap

This roadmap is a direction, not a promise. Priorities can change based on
feedback; open an issue to discuss anything here.

## 0.1 — Dock prototype

- [ ] Floating glass dock on the primary monitor
- [ ] Glass baked from the wallpaper: blur, edge refraction, rim highlights
- [ ] Pinned apps taken from the Windows taskbar pins, or from a config file
- [ ] Hover magnification and app name labels
- [ ] Reserve screen space so maximized windows stop above the dock
- [ ] Hide for fullscreen apps; respect battery saver, reduced motion and
      transparency settings
- [ ] CI builds and unit tests

## 0.2 — A usable daily dock

- [ ] Running-app indicators and click-to-switch
- [ ] Drag to reorder and pin or unpin
- [ ] Auto-hide
- [ ] Multi-monitor support
- [ ] Start with Windows (opt-in)
- [ ] Settings window

## 0.3 — Beyond the dock

- [ ] Launcher (Start menu replacement) with search
- [ ] Quick settings panel: Wi-Fi, volume, brightness and toggles
- [ ] Optional high-quality mode: live refraction of windows behind the glass,
      captured at a low frame rate and only while hovering or animating

## Later

- [ ] Notification center
- [ ] Theming: tint, blur and refraction strength presets
- [ ] Localization

## Non-goals

- Restyling the inside of other applications (their buttons, scrollbars and
  menus).
- Injecting code into `explorer.exe`, `dwm.exe` or any other process.
