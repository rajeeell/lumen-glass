// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/crash_guard.h"

#include "core/settings.h"

namespace lumen {

namespace {

constexpr uint32_t kKilled = 0xFFFFFFFFu;            // TerminateProcess(-1), e.g. Stop-Process
constexpr uint32_t kControlCExit = 0xC000013Au;      // STATUS_CONTROL_C_EXIT: closed, not crashed

// A non-negative decimal integer, or `fallback`.
long long ParseCount(std::wstring_view text, long long fallback) {
    while (!text.empty() && text.front() == L' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == L' ') text.remove_suffix(1);
    if (text.empty() || text.size() > 18) return fallback;
    long long value = 0;
    for (wchar_t c : text) {
        if (c < L'0' || c > L'9') return fallback;
        value = value * 10 + (c - L'0');
    }
    return value;
}

// Builds and versions are short and plain; anything else is not one of ours.
std::wstring CleanToken(std::wstring_view text) {
    std::wstring out;
    for (wchar_t c : text) {
        if (out.size() >= 64) break;
        if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'.' ||
            c == L'-' || c == L'+' || c == L'_') {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

bool IsCrashExitCode(uint32_t exitCode) {
    return exitCode >= 0x80000000u && exitCode != kKilled && exitCode != kControlCExit;
}

ExitVerdict RecordHostExit(CrashGuard& guard, uint32_t exitCode, long long now,
                           std::wstring_view windowsBuild, std::wstring_view version) {
    if (!IsCrashExitCode(exitCode)) return ExitVerdict::Ignored;
    const bool recent = guard.crashes > 0 && now >= guard.lastCrash && now - guard.lastCrash <= kCrashWindowSeconds;
    guard.crashes = recent ? guard.crashes + 1 : 1;
    guard.lastCrash = now;
    if (guard.off || guard.crashes < kCrashLimit) return ExitVerdict::Counted;
    guard.off = true;
    guard.windowsBuild = CleanToken(windowsBuild);
    guard.version = CleanToken(version);
    return ExitVerdict::TurnedOff;
}

bool ForgetAfterUpdate(CrashGuard& guard, std::wstring_view windowsBuild, std::wstring_view version) {
    if (!guard.off) return false;
    if (guard.windowsBuild == CleanToken(windowsBuild) && guard.version == CleanToken(version)) return false;
    guard = CrashGuard{};
    return true;
}

namespace {

const wchar_t* GuardSection(Surface surface) {
    switch (surface) {
    case Surface::Taskbar:
        return L"Explorer";
    case Surface::Start:
        return L"Start";
    case Surface::QuickSettings:
        return L"QuickSettings";
    case Surface::Notifications:
        return L"Notifications";
    case Surface::EmojiPanel:
        return L"EmojiPanel";
    }
    return L"Unknown";
}

std::wstring GuardSectionText(std::wstring_view section, const CrashGuard& guard) {
    return L"[" + std::wstring(section) + L"]\r\n" +
           L"Crashes=" + std::to_wstring(guard.crashes) + L"\r\n" +
           L"LastCrash=" + std::to_wstring(guard.lastCrash) + L"\r\n" +
           L"Off=" + (guard.off ? L"1" : L"0") + L"\r\n" +
           L"WindowsBuild=" + guard.windowsBuild + L"\r\n" +
           L"Version=" + guard.version + L"\r\n";
}

} // namespace

CrashGuard CrashGuardFromIni(const IniDocument& ini, Surface surface) {
    return CrashGuardFromIniSection(ini, GuardSection(surface));
}

CrashGuard CrashGuardFromIniSection(const IniDocument& ini, std::wstring_view section) {
    CrashGuard guard;
    const auto get = [&](const wchar_t* key) { return ini.Get(section, key).value_or(L""); };
    const long long crashes = ParseCount(get(L"Crashes"), 0);
    guard.crashes = static_cast<int>(crashes > 1000 ? 1000 : crashes);
    guard.lastCrash = ParseCount(get(L"LastCrash"), 0);
    guard.off = ParseBool(get(L"Off"), false);
    guard.windowsBuild = CleanToken(get(L"WindowsBuild"));
    guard.version = CleanToken(get(L"Version"));
    return guard;
}

std::wstring CrashGuardsToIni(const CrashGuards& guards) {
    std::wstring text = L"; Written by Lumen Glass: its crash guard for each part of the shell.\r\n"
                        L"; Delete this file to reset it.\r\n";
    for (size_t i = 0; i < kSurfaceCount; ++i) text += GuardSectionText(GuardSection(kAllSurfaces[i]), guards[i]);
    return text;
}

std::wstring CrashGuardToIniSection(std::wstring_view section, const CrashGuard& guard) {
    return GuardSectionText(section, guard);
}

} // namespace lumen
