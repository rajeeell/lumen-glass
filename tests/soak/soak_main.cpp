// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Soak test for lumen-glass.exe. It starts the real controller with its own
// settings folder and instance name, then:
//
//   1. checks the default settings file is written on first run,
//   2. checks a second copy with the same instance refuses to start,
//   3. checks a bad argument gives exit code 2,
//   4. drives the controller's allocating code paths thousands of times while
//      rewriting settings.ini with valid, broken, empty, huge and missing files
//      and simulating Explorer restarts,
//   5. fails if private memory, handles, GDI or USER objects keep growing,
//   6. measures idle CPU and the memory ceiling,
//   7. closes the controller and requires a clean exit (exit code 0; Debug
//      builds also fail with code 4 if any heap memory leaked).
//
// Usage: lumen_soak <lumen-glass.exe> [--cycles N] [--idle-seconds S]
//                   [--max-private-mb M] [--max-growth-kb K]

#include <windows.h>
#include <psapi.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <random>
#include <string>
#include <vector>

#include "core/settings.h"
#include "core/text.h"
#include "win/unique_handle.h"

using namespace lumen;

namespace {

int g_failures = 0;

void Fail(const char* what) {
    ++g_failures;
    std::printf("FAIL: %s\n", what);
}

void Check(bool ok, const char* what) {
    if (!ok) Fail(what);
}

struct Options {
    std::wstring exe;
    int cycles = 3000;
    int idleSeconds = 10;
    double maxPrivateMb = 25.0;
    double maxGrowthKb = 64.0;
};

bool ParseOptions(int argc, wchar_t** argv, Options& options) {
    if (argc < 2) return false;
    options.exe = argv[1];
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::wstring name = argv[i];
        const double value = std::wcstod(argv[i + 1], nullptr);
        if (value <= 0) return false;
        if (name == L"--cycles") options.cycles = static_cast<int>(value);
        else if (name == L"--idle-seconds") options.idleSeconds = static_cast<int>(value);
        else if (name == L"--max-private-mb") options.maxPrivateMb = value;
        else if (name == L"--max-growth-kb") options.maxGrowthKb = value;
        else return false;
    }
    return (argc % 2) == 0;
}

struct Sample {
    unsigned long long privateBytes = 0;
    DWORD handles = 0;
    DWORD gdi = 0;
    DWORD user = 0;
    unsigned long long cpu100ns = 0; // kernel + user time
};

Sample Measure(HANDLE process) {
    Sample s;
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        s.privateBytes = memory.PrivateUsage;
    }
    GetProcessHandleCount(process, &s.handles);
    s.gdi = GetGuiResources(process, GR_GDIOBJECTS);
    s.user = GetGuiResources(process, GR_USEROBJECTS);
    FILETIME created, exited, kernel, user;
    if (GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        auto toInt = [](FILETIME t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        s.cpu100ns = toInt(kernel) + toInt(user);
    }
    return s;
}

// Measures once private memory has stopped changing. The controller uses the
// segment heap (see res/lumen-glass.manifest), which gives freed pages back to
// Windows about a second after they are freed, not at once. Right after a busy
// burst of messages, up to a few hundred KB of private memory is already free
// but not yet given back, and a sample taken then sees more or less of it
// depending only on timing. Waiting until memory holds still for two of those
// periods removes that noise; a leak is still there after the wait.
Sample MeasureSettled(HANDLE process) {
    constexpr ULONGLONG kStableMs = 2000;
    constexpr ULONGLONG kMaxWaitMs = 10000;
    const ULONGLONG start = GetTickCount64();
    ULONGLONG stableSince = start;
    Sample s = Measure(process);
    while (GetTickCount64() - stableSince < kStableMs && GetTickCount64() - start < kMaxWaitMs) {
        Sleep(50);
        const Sample next = Measure(process);
        if (next.privateBytes != s.privateBytes) stableSince = GetTickCount64();
        s = next;
    }
    return s;
}

// Least-squares slope of private memory against the cycle count, in bytes per
// cycle. A leak grows steadily with the cycles; the slope ignores where in that
// line any one sample happens to fall.
double GrowthPerCycle(const std::vector<double>& cycles, const std::vector<Sample>& samples) {
    const double n = static_cast<double>(samples.size());
    double sumX = 0, sumY = 0, sumXX = 0, sumXY = 0;
    for (size_t i = 0; i < samples.size(); ++i) {
        const double x = cycles[i];
        const double y = static_cast<double>(samples[i].privateBytes);
        sumX += x;
        sumY += y;
        sumXX += x * x;
        sumXY += x * y;
    }
    const double denominator = n * sumXX - sumX * sumX;
    return denominator > 0 ? (n * sumXY - sumX * sumY) / denominator : 0.0;
}

void PrintSample(const char* label, const Sample& s) {
    std::printf("  %-12s private %8.1f KB  handles %4lu  GDI %3lu  USER %3lu  CPU %6.1f ms\n", label,
                s.privateBytes / 1024.0, s.handles, s.gdi, s.user, s.cpu100ns / 10000.0);
}

struct Child {
    UniqueHandle process;
    DWORD pid = 0;
};

// Starts the controller inside a job that kills it if this harness dies.
Child Launch(const std::wstring& exe, const std::wstring& arguments, HANDLE job) {
    std::wstring commandLine = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    Child child;
    if (!CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr,
                        nullptr, &si, &pi)) {
        return child;
    }
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    child.process.Reset(pi.hProcess);
    child.pid = pi.dwProcessId;
    return child;
}

// Waits for a process to exit and returns its exit code, or -1 on timeout.
long long WaitForExit(HANDLE process, DWORD milliseconds) {
    if (WaitForSingleObject(process, milliseconds) != WAIT_OBJECT_0) return -1;
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    return code;
}

struct FindData {
    DWORD pid;
    HWND hwnd;
};

BOOL CALLBACK FindControllerWindow(HWND hwnd, LPARAM lParam) {
    auto* data = reinterpret_cast<FindData*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != data->pid) return TRUE;
    wchar_t name[64]{};
    if (GetClassNameW(hwnd, name, 64) && std::wcscmp(name, L"LumenGlass.Controller") == 0) {
        data->hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

HWND WaitForWindow(const Child& child, DWORD timeoutMs) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (GetTickCount64() < deadline) {
        FindData data{child.pid, nullptr};
        EnumWindows(&FindControllerWindow, reinterpret_cast<LPARAM>(&data));
        if (data.hwnd) {
            // Returns once the controller is pumping messages, i.e. has finished starting.
            DWORD_PTR ignored = 0;
            SendMessageTimeoutW(data.hwnd, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 5000, &ignored);
            return data.hwnd;
        }
        if (WaitForSingleObject(child.process.Get(), 25) == WAIT_OBJECT_0) return nullptr; // it exited
    }
    return nullptr;
}

bool WriteBytes(const std::wstring& path, const std::vector<uint8_t>& bytes) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return false;
    DWORD written = 0;
    return WriteFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
           written == bytes.size();
}

bool ReadBytes(const std::wstring& path, std::vector<uint8_t>& bytes) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.Get(), &size) || size.QuadPart > (1 << 20)) return false;
    bytes.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    return ReadFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) &&
           read == bytes.size();
}

std::vector<uint8_t> Ascii(const char* text) { return std::vector<uint8_t>(text, text + std::strlen(text)); }

constexpr char kValidSettings[] = "[General]\r\nEnabled=1\r\n[Glass]\r\nBlur=12\r\nRefraction=20\r\n";

// Rewrites settings.ini with one of several kinds of content.
void WriteVariant(const std::wstring& path, int variant, std::mt19937& rng) {
    switch (variant % 7) {
    case 0:
        WriteBytes(path, Ascii(kValidSettings));
        break;
    case 1:
        WriteBytes(path, Ascii("[General]\nEnabled=off\n[Surfaces]\nTaskbar=0\n"));
        break;
    case 2: { // random bytes
        std::vector<uint8_t> junk(4096);
        for (auto& b : junk) b = static_cast<uint8_t>(rng());
        WriteBytes(path, junk);
        break;
    }
    case 3:
        WriteBytes(path, {});
        break;
    case 4: { // UTF-16 with a byte order mark
        const std::wstring text = L"[Glass]\r\nBlur=3\r\n";
        std::vector<uint8_t> bytes{0xFF, 0xFE};
        for (wchar_t c : text) {
            bytes.push_back(static_cast<uint8_t>(c & 0xFF));
            bytes.push_back(static_cast<uint8_t>(c >> 8));
        }
        WriteBytes(path, bytes);
        break;
    }
    case 5: // too large to be a settings file
        WriteBytes(path, std::vector<uint8_t>((1 << 20) + 1, 'x'));
        break;
    case 6: // missing: the controller writes the default file again
        DeleteFileW(path.c_str());
        break;
    }
}

std::wstring MakeTempDirectory() {
    wchar_t temp[MAX_PATH + 1]{};
    if (!GetTempPathW(MAX_PATH + 1, temp)) return {};
    const std::wstring dir = std::wstring(temp) + L"lumen-soak-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                             std::to_wstring(GetTickCount64());
    return CreateDirectoryW(dir.c_str(), nullptr) ? dir : std::wstring{};
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    Options options;
    if (!ParseOptions(argc, argv, options)) {
        std::printf("Usage: lumen_soak <lumen-glass.exe> [--cycles N] [--idle-seconds S] "
                    "[--max-private-mb M] [--max-growth-kb K]\n");
        return 2;
    }
    if (GetFileAttributesW(options.exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::printf("Controller not found: %ls\n", options.exe.c_str());
        return 2;
    }

    UniqueHandle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job.Get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits));

    const std::wstring dir = MakeTempDirectory();
    if (dir.empty()) {
        std::printf("Could not create a temporary folder.\n");
        return 1;
    }
    const std::wstring settingsPath = dir + L"\\settings.ini";
    const std::wstring instance = L"soak-" + std::to_wstring(GetCurrentProcessId());
    // --no-explorer: the soak test must never touch the real taskbar.
    const std::wstring arguments = L"--config-dir \"" + dir + L"\" --instance " + instance + L" --no-explorer";
    std::printf("Controller: %ls\nSettings:   %ls\n\n", options.exe.c_str(), dir.c_str());

    Child controller = Launch(options.exe, arguments, job.Get());
    HWND hwnd = controller.process ? WaitForWindow(controller, 10000) : nullptr;
    if (!hwnd) {
        Fail("the controller did not start or did not create its window within 10 s");
        DeleteFileW(settingsPath.c_str());
        RemoveDirectoryW(dir.c_str());
        return 1;
    }

    // 1. First run writes the default settings file, and it parses to defaults.
    std::printf("[1] default settings file\n");
    {
        std::vector<uint8_t> bytes;
        Check(ReadBytes(settingsPath, bytes), "settings.ini was not created on first run");
        Check(SettingsFromIni(IniDocument::Parse(DecodeTextFile(bytes))) == Settings{},
              "the default settings file does not parse to the default settings");
    }

    // 2. A second copy with the same instance name exits with code 3.
    std::printf("[2] single instance\n");
    {
        Child second = Launch(options.exe, arguments, job.Get());
        Check(second.process && WaitForExit(second.process.Get(), 5000) == 3,
              "a second copy did not exit with code 3 (already running)");
    }

    // 3. A bad argument exits with code 2.
    std::printf("[3] bad arguments\n");
    {
        Child bad = Launch(options.exe, L"--no-such-option", job.Get());
        Check(bad.process && WaitForExit(bad.process.Get(), 5000) == 2,
              "an unknown argument did not exit with code 2");
    }

    // 4. Exercise. Warm up first so caches and heap buckets settle.
    std::printf("[4] exercise: %d cycles\n", options.cycles);
    const UINT exercise = RegisterWindowMessageW(L"LumenGlass.Exercise");
    const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    std::mt19937 rng(20261205);
    unsigned long long expected = 0;
    bool responsive = true;

    auto exerciseOnce = [&] {
        DWORD_PTR result = 0;
        const bool answered = SendMessageTimeoutW(hwnd, exercise, 0, 0, SMTO_ABORTIFHUNG, 5000, &result) != 0;
        if (answered && result == ++expected) return;
        DWORD code = 0;
        // A crashing process may still be writing its report: give it a moment.
        if (WaitForSingleObject(controller.process.Get(), 2000) == WAIT_OBJECT_0 &&
            GetExitCodeProcess(controller.process.Get(), &code)) {
            Fail("the controller crashed or exited during the exercise");
            std::printf("  after %llu cycles, exit code 0x%08lX\n", expected - 1, code);
        } else {
            Fail(answered ? "the exercise counter is wrong (was the message handled?)"
                          : "the controller stopped responding");
        }
        responsive = false;
    };

    auto runCycles = [&](int count, int& variant) {
        for (int i = 0; i < count && responsive; ++i) {
            if (i % 25 == 0) WriteVariant(settingsPath, variant++, rng);
            if (i % 50 == 25) {
                DWORD_PTR ignored = 0;
                SendMessageTimeoutW(hwnd, taskbarCreated, 0, 0, SMTO_ABORTIFHUNG, 5000, &ignored);
            }
            exerciseOnce();
        }
    };

    // Every memory sample is taken in the same state: the same valid settings
    // file just loaded, then the controller left alone until memory settles.
    // Otherwise a sample also measures which file the controller last read.
    auto checkpoint = [&] {
        WriteBytes(settingsPath, Ascii(kValidSettings));
        if (responsive) exerciseOnce();
        return MeasureSettled(controller.process.Get());
    };

    // Growth is the trend through several samples after the warm-up, so no
    // single sample decides the result.
    constexpr int kSegments = 4;
    int variant = 0;
    const int warmup = options.cycles / 5;
    const int measured = options.cycles - warmup;
    runCycles(warmup, variant);
    std::vector<Sample> samples{checkpoint()};
    std::vector<double> sampledAt{0.0};
    for (int segment = 1; segment <= kSegments && responsive; ++segment) {
        runCycles(measured * segment / kSegments - measured * (segment - 1) / kSegments, variant);
        samples.push_back(checkpoint());
        sampledAt.push_back(static_cast<double>(measured) * segment / kSegments);
    }
    const Sample& afterWarmup = samples.front();
    const Sample& end = samples.back();

    if (!responsive) {
        TerminateProcess(controller.process.Get(), 1);
        WaitForExit(controller.process.Get(), 5000);
        DeleteFileW(settingsPath.c_str());
        RemoveDirectoryW(dir.c_str());
        std::printf("\nFAILED (%d failure%s)\n", g_failures, g_failures == 1 ? "" : "s");
        return 1;
    }

    // After a delete, one more cycle must write the default file again.
    DeleteFileW(settingsPath.c_str());
    DWORD_PTR ignored = 0;
    SendMessageTimeoutW(hwnd, exercise, 0, 0, SMTO_ABORTIFHUNG, 5000, &ignored);
    Check(GetFileAttributesW(settingsPath.c_str()) != INVALID_FILE_ATTRIBUTES,
          "a deleted settings file was not written again");

    for (size_t i = 0; i < samples.size(); ++i) {
        char label[32] = "after warm-up";
        if (i > 0) std::snprintf(label, sizeof(label), "+%.0f cycles", sampledAt[i]);
        PrintSample(label, samples[i]);
    }

    // 5. Growth. After the warm-up memory must be flat: a real leak grows
    // steadily with the cycles, while caches and heap buckets level off.
    std::printf("[5] growth\n");
    const double perCycle = GrowthPerCycle(sampledAt, samples);
    const double growthKb = perCycle * measured / 1024.0;
    std::printf("  private growth trend over %d cycles: %.1f KB (limit %.0f KB), %.2f bytes per cycle\n", measured,
                growthKb, options.maxGrowthKb, perCycle);
    Check(growthKb <= options.maxGrowthKb, "private memory kept growing (leak)");
    Check(end.handles <= afterWarmup.handles + 2, "kernel handle count kept growing (handle leak)");
    Check(end.gdi <= afterWarmup.gdi + 2, "GDI object count kept growing (GDI leak)");
    Check(end.user <= afterWarmup.user + 2, "USER object count kept growing (USER leak)");

    // 6. Idle cost and memory ceiling.
    std::printf("[6] idle for %d s\n", options.idleSeconds);
    WriteBytes(settingsPath, Ascii(""));
    SendMessageTimeoutW(hwnd, exercise, 0, 0, SMTO_ABORTIFHUNG, 5000, &ignored);
    // Lets anything the last message started finish, including the heap
    // giving freed pages back.
    const Sample idleStart = MeasureSettled(controller.process.Get());
    Sleep(static_cast<DWORD>(options.idleSeconds) * 1000);
    const Sample idleEnd = Measure(controller.process.Get());
    const double idleCpuMs = (idleEnd.cpu100ns - idleStart.cpu100ns) / 10000.0;
    const double idleLimitMs = options.idleSeconds * 5.0; // 0.05% of one core
    const double privateMb = idleEnd.privateBytes / (1024.0 * 1024.0);
    std::printf("  idle CPU %.1f ms over %d s (limit %.0f ms), private memory %.2f MB (limit %.0f MB)\n", idleCpuMs,
                options.idleSeconds, idleLimitMs, privateMb, options.maxPrivateMb);
    Check(idleCpuMs <= idleLimitMs, "the controller used CPU while idle");
    Check(privateMb <= options.maxPrivateMb, "private memory is over the limit");

    // 7. Clean shutdown.
    std::printf("[7] shutdown\n");
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    const long long exitCode = WaitForExit(controller.process.Get(), 5000);
    if (exitCode == -1) {
        Fail("the controller did not exit within 5 s of WM_CLOSE");
        TerminateProcess(controller.process.Get(), 1);
    } else if (exitCode == 4) {
        Fail("the controller leaked heap memory (Debug leak check at exit)");
    } else if (exitCode != 0) {
        Fail("the controller exited with an unexpected code");
        std::printf("  exit code 0x%08llX\n", static_cast<unsigned long long>(exitCode));
    }

    DeleteFileW(settingsPath.c_str());
    if (!RemoveDirectoryW(dir.c_str())) std::printf("note: could not remove %ls\n", dir.c_str());

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
