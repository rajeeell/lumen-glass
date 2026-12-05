# Contributing to Lumen Glass

Thanks for your interest in Lumen Glass! This document explains how to propose
changes and what we expect from a pull request.

By participating you agree to follow the [Code of Conduct](CODE_OF_CONDUCT.md).

## Ways to contribute

- **Report bugs** with the bug report template. Include your Windows build
  (`winver`), display scaling and the steps to reproduce.
- **Suggest features** with the feature request template. Explain the problem
  first, then the solution you have in mind.
- **Improve documentation**: typos, unclear guides and missing explanations are
  all welcome fixes.
- **Send code**: pick an issue labelled `good first issue` or `help wanted`, or
  open an issue first for anything larger than a small fix so we can agree on
  the approach before you spend time on it.

## Ground rules for code

Lumen Glass's main promise is that it is *light*. Every change is reviewed with
that in mind:

1. **No work while idle.** Nothing may run on a timer or render loop while the
   glass is not animating. Prefer window messages and system notifications over
   polling.
2. **No continuous screen capture** in the default configuration.
3. **Hooks must never take Windows down.** Lumen Glass runs code inside
   `dwm.exe` and `explorer.exe`, so a bug there can blank or restart the
   desktop. Hook code must check every pointer, verify the Windows build it
   was written for before hooking anything, and on any doubt unhook itself
   and leave Windows exactly as it was. Never patch files on disk.
4. **No new runtime dependencies** (frameworks, web views, managed runtimes)
   without discussing it in an issue first.
5. **Respect user settings**: battery saver, reduced motion (animation effects
   off), transparency effects off, and fullscreen apps.

If your change affects idle CPU, GPU or memory use, include before and after
numbers in the pull request (Task Manager's *Details* tab is enough).

## Development setup

See [docs/BUILDING.md](docs/BUILDING.md) to build and
[docs/TESTING.md](docs/TESTING.md) for the tests. In short:

```powershell
cmake --preset default
cmake --build --preset release
ctest --preset release
```

## Coding style

- C++20, compiled with MSVC at warning level 4 with warnings treated as errors.
- Format with the repository's [`.clang-format`](.clang-format) file.
- Use `Microsoft::WRL::ComPtr` for COM objects; never call `Release()` by hand.
- Check every `HRESULT`. Failures in optional features should degrade
  gracefully instead of crashing Explorer, DWM or Lumen Glass.
- Keep pure logic (layout, math) free of Windows API calls so it can be unit
  tested in `tests/unit`.
- Code that allocates or holds handles should be reachable from the soak test
  (`tests/soak`), so leaks are caught automatically.
- Changes to the Explorer module or the code that talks to it
  (`src/explorer`, `src/controller/explorer_link.*`) must pass both live tests
  in [docs/TESTING.md](docs/TESTING.md#live-tests-of-the-explorer-module) on a
  real desktop, because CI cannot run them.

## Branches and commits

- Branch from `main` using a descriptive prefix: `feat/…`, `fix/…`, `docs/…`,
  `refactor/…`, `build/…` or `ci/…`.
- Write commit messages in the
  [Conventional Commits](https://www.conventionalcommits.org/) style, for
  example `feat(taskbar): make the taskbar background glass` or
  `fix(glass): handle tiled wallpapers`.

## Pull requests

1. Keep each pull request focused on one change.
2. Make sure the project builds without warnings and the tests pass in both
   Release and Debug (`ctest --preset release`, `ctest --preset debug`). CI
   also runs an AddressSanitizer build.
3. Add an entry under `## [Unreleased]` in [CHANGELOG.md](CHANGELOG.md) for
   any user-visible change.
4. Update the documentation in `docs/` when you change behaviour or
   configuration.
5. Fill in the pull request template, including how you tested the change.

A maintainer will review your pull request. Please be patient; this is a
volunteer project.

## License

By contributing, you agree that your contributions are licensed under the
[Apache License 2.0](LICENSE), the same license as the project.
