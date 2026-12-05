# Building Lumen Glass

## Requirements

- Windows 10 or 11, x64
- [Visual Studio 2022 or later](https://visualstudio.microsoft.com/downloads/)
  with the **Desktop development with C++** workload. The free *Build Tools
  for Visual Studio* are enough; you don't need the full IDE.
- CMake 3.25 or later. The copy that comes with Visual Studio works.
- Git

There are no other dependencies. Everything links statically, so the built
`lumen-glass.exe` runs without installing any runtime.

## Build

Open a **Developer PowerShell for VS** (or any terminal where `cmake` is on
the `PATH`) in the repository folder:

```powershell
cmake --preset default
cmake --build --preset release
```

The program is at `build\Release\lumen-glass.exe`.

| Build preset | Use it for |
| --- | --- |
| `release` | Normal use and measuring resource use |
| `debug` | Debugging. Also checks the heap for leaks when the program exits |
| `asan` | Finding memory errors with AddressSanitizer (configure with `cmake --preset asan` first) |

Run the tests the same way: `ctest --preset release`. See
[TESTING.md](TESTING.md).

## Without presets

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

| CMake option | Default | Meaning |
| --- | --- | --- |
| `LUMEN_BUILD_TESTS` | `ON` | Build the unit tests and the soak test |
| `LUMEN_ASAN` | `OFF` | Build with AddressSanitizer (everything but the Explorer module, which runs inside Explorer) |

## Troubleshooting

- **`PathTooLongException` or "path too long" errors from MSBuild.** The
  repository is in a deeply nested folder. Clone it somewhere shorter, such
  as `C:\src\lumen-glass`, or put the build folder somewhere short:
  `cmake -S . -B C:\b\lumen-glass -A x64`.
- **Strange crashes after switching branches.** Rebuild from clean with
  `cmake --build --preset release --clean-first`. CI always builds from an
  empty folder.
- **Changes to a header are ignored.** MSBuild cannot track header changes
  when the build folder is under `%TEMP%` (it warns about this), so files
  that include the header are not rebuilt and the program can crash in odd
  places. Keep the build folder outside `%TEMP%`, or use `--clean-first`.
- **`AddressSanitizer runtime not found`.** Your Visual Studio install lacks
  the sanitizer. Add *C++ AddressSanitizer* in the Visual Studio Installer.

## Updating the icon

`res/lumen-glass.ico` is generated. To change it, edit
`tools/make-icon.ps1` and run it from the repository root:

```powershell
powershell -ExecutionPolicy Bypass -File tools/make-icon.ps1
```
