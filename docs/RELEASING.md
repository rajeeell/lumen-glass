# Releasing

Releases are built by GitHub Actions from a tag, never on someone's PC, so
every published zip comes from a clean build that passed the tests.

## Before tagging

A release is final only when all of these pass on the commit you tag:

1. CI is green: Release, Debug and AddressSanitizer builds with the unit and
   soak tests.
2. The live tests pass on a real desktop, with the PC unlocked
   (see [TESTING.md](TESTING.md#live-tests-of-the-explorer-module)):
   - `lumen_explorer_live.exe --cycles 1000` from a Release build, without
     touching the PC (INCONCLUSIVE means: run it again);
   - `tests\live\explorer_restart.ps1`, `tests\live\crash_guard.ps1` and
     `tests\live\start_with_windows.ps1` with a Debug build.
3. You have used the build yourself for a while: the taskbar turns
   to glass in light and dark mode, quitting restores it, and nothing else
   on the desktop changed.

## Steps

1. Set the version in `CMakeLists.txt` (`project(LumenGlass VERSION x.y.z)`).
2. In `CHANGELOG.md`, rename `## [Unreleased]` to `## [x.y.z] - YYYY-MM-DD`,
   add a new empty `## [Unreleased]` above it, and update the links at the
   bottom.
3. Open a pull request with those two changes and merge it once CI passes.
4. Tag the merge commit and push the tag:

   ```powershell
   git tag -a vx.y.z -m "Lumen Glass x.y.z"
   git push origin vx.y.z
   ```

5. The [Release workflow](../.github/workflows/release.yml) checks the tag
   matches the version and that the changelog has a section for it, builds
   and tests again, installer included, then creates a **draft** release with
   `LumenGlass-x.y.z-Setup.exe`, `LumenGlass-x.y.z-x64.zip`, their `.sha256`
   files, and the changelog section as notes. Versions before 1.0 are marked as pre-releases.
6. Download the installer from the draft, try it once more, then publish the
   draft.

## Making a package by hand

To try the packaging locally:

```powershell
cmake --build --preset release
powershell -ExecutionPolicy Bypass -File tools/package.ps1
```

The zip and its `.sha256` file are written to `dist\`. Add `-Installer` to
build the installer too; it needs [Inno Setup](https://jrsoftware.org/isinfo.php)
6.6 or later, which GitHub's runners have. Every CI run also uploads the
packaged folder and the installer; find it under *Artifacts* on the run's page.

## Not yet

- **Code signing.** Without it, Windows SmartScreen warns that the program
  is from an unknown publisher. The README in the zip explains how to run
  it anyway.
- **Automatic updates.** A new version is installed by running its
  installer, which finds the old one by its `AppId` (never change it).
