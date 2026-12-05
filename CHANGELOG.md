# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
Until 1.0.0, minor versions may contain breaking changes.

## [Unreleased]

### Added

- Explorer module (`lumen-explorer.dll`): makes the Windows 11 taskbar's
  background see-through, so the blur behind it shows. Loaded through XAML
  diagnostics (no administrator rights needed), restored exactly when you
  quit, turn it off in the settings, or when Lumen Glass is closed in any
  other way. See [docs/EXPLORER.md](docs/EXPLORER.md).
- `--dump-taskbar` writes the taskbar's element tree to a file for bug
  reports; `--no-explorer` leaves the taskbar alone.
- Live test for the Explorer module that checks Explorer's memory and
  handle counts stay flat over 1,000 on/off cycles.
- Controller app (`lumen-glass.exe`): tray icon with a menu to open and
  reload the settings file, a commented `settings.ini` written on first run,
  single-instance check, and recovery when Explorer restarts. It stays idle
  (no timers or polling) and uses about 2 MB of memory.
- Settings file reader that never fails: invalid values keep their defaults,
  out-of-range numbers are clamped, and UTF-8 and UTF-16 files both work.
  See [docs/CONFIGURATION.md](docs/CONFIGURATION.md).
- CMake build with presets, static runtime, and hardening (Control Flow
  Guard, CET shadow stack compatibility). See [docs/BUILDING.md](docs/BUILDING.md).
- Test harness: unit tests with per-test leak checks in Debug builds, and a
  soak test that drives the real controller and fails on memory, handle, GDI
  or USER object growth, on idle CPU use, or on more than 25 MB of memory.
  See [docs/TESTING.md](docs/TESTING.md).
- CI on every pull request: clean Release and Debug builds with all tests,
  plus an AddressSanitizer build.
- App icon.
- Project scaffolding: license, contribution guidelines, code of conduct,
  security policy, issue and pull request templates, and design documents.

### Changed

- Renamed the project from Lumen Dock to Lumen Glass. The goal is now glass
  transparency across the whole desktop (taskbar, Start, flyouts and app
  windows) instead of a dock.

[Unreleased]: https://github.com/rajeeell/lumen-glass/commits/main
