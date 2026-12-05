// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/crash_guard.h"
#include "test.h"

using namespace lumen;

namespace {

constexpr uint32_t kAccessViolation = 0xC0000005u;
constexpr uint32_t kStowedException = 0xC000027Bu; // how XAML failures end a process
constexpr uint32_t kFailFast = 0xC0000409u;
constexpr long long kT = 1'800'000'000; // some time in 2027

} // namespace

TEST(CrashExitCodesAreRecognised) {
    CHECK(IsCrashExitCode(kAccessViolation));
    CHECK(IsCrashExitCode(kStowedException));
    CHECK(IsCrashExitCode(kFailFast));
    CHECK(IsCrashExitCode(0x80000003u)); // breakpoint
    CHECK(!IsCrashExitCode(0));
    CHECK(!IsCrashExitCode(1));           // Explorer's own restart
    CHECK(!IsCrashExitCode(0xFFFFFFFFu)); // killed, e.g. Stop-Process
    CHECK(!IsCrashExitCode(0xC000013Au)); // closed with Ctrl+C
}

TEST(TwoCrashesCloseTogetherTurnTheGlassOff) {
    CrashGuard g;
    CHECK(RecordExplorerExit(g, kAccessViolation, kT, L"26300.1", L"0.1.0") == ExitVerdict::Counted);
    CHECK(!g.off);
    CHECK(RecordExplorerExit(g, kStowedException, kT + 60, L"26300.1", L"0.1.0") == ExitVerdict::TurnedOff);
    CHECK(g.off);
    CHECK(g.crashes == 2);
    CHECK(g.windowsBuild == L"26300.1");
    CHECK(g.version == L"0.1.0");
    // Further crashes are still counted, but it only turns off once.
    CHECK(RecordExplorerExit(g, kAccessViolation, kT + 120, L"26300.1", L"0.1.0") == ExitVerdict::Counted);
}

TEST(CrashesFarApartDoNotAddUp) {
    CrashGuard g;
    RecordExplorerExit(g, kAccessViolation, kT, L"b", L"v");
    CHECK(RecordExplorerExit(g, kAccessViolation, kT + kCrashWindowSeconds + 1, L"b", L"v") == ExitVerdict::Counted);
    CHECK(g.crashes == 1);
    CHECK(!g.off);
    // Exactly at the edge of the window still counts as close together.
    CHECK(RecordExplorerExit(g, kAccessViolation, g.lastCrash + kCrashWindowSeconds, L"b", L"v") ==
          ExitVerdict::TurnedOff);
}

TEST(NormalExitsAndKillsAreNotCounted) {
    CrashGuard g;
    RecordExplorerExit(g, kAccessViolation, kT, L"b", L"v");
    CHECK(RecordExplorerExit(g, 1, kT + 10, L"b", L"v") == ExitVerdict::Ignored);
    CHECK(RecordExplorerExit(g, 0xFFFFFFFFu, kT + 20, L"b", L"v") == ExitVerdict::Ignored);
    CHECK(g.crashes == 1);
    CHECK(!g.off);
}

TEST(AClockGoingBackStartsAFreshCount) {
    CrashGuard g;
    RecordExplorerExit(g, kAccessViolation, kT, L"b", L"v");
    CHECK(RecordExplorerExit(g, kAccessViolation, kT - 5, L"b", L"v") == ExitVerdict::Counted);
    CHECK(g.crashes == 1);
}

TEST(AnUpdateForgetsTheTurnOff) {
    CrashGuard g;
    RecordExplorerExit(g, kAccessViolation, kT, L"26300.1", L"0.1.0");
    RecordExplorerExit(g, kAccessViolation, kT + 1, L"26300.1", L"0.1.0");
    CHECK(g.off);
    CHECK(!ForgetAfterUpdate(g, L"26300.1", L"0.1.0")); // same build and version: stays off
    CHECK(g.off);
    CrashGuard windowsUpdated = g;
    CHECK(ForgetAfterUpdate(windowsUpdated, L"26300.2", L"0.1.0"));
    CHECK(windowsUpdated == CrashGuard{});
    CrashGuard appUpdated = g;
    CHECK(ForgetAfterUpdate(appUpdated, L"26300.1", L"0.1.1"));
    CHECK(!appUpdated.off);
    CrashGuard on;
    CHECK(!ForgetAfterUpdate(on, L"x", L"y")); // nothing to forget
}

TEST(GuardSurvivesTheFile) {
    CrashGuard g;
    RecordExplorerExit(g, kAccessViolation, kT, L"26300.7019", L"0.1.0-dev");
    RecordExplorerExit(g, kAccessViolation, kT + 3, L"26300.7019", L"0.1.0-dev");
    const CrashGuard back = CrashGuardFromIni(IniDocument::Parse(CrashGuardToIni(g)));
    CHECK(back == g);
    CHECK(CrashGuardFromIni(IniDocument::Parse(CrashGuardToIni(CrashGuard{}))) == CrashGuard{});
}

TEST(BadFilesGiveDefaults) {
    CHECK(CrashGuardFromIni(IniDocument::Parse(L"")) == CrashGuard{});
    const CrashGuard g = CrashGuardFromIni(IniDocument::Parse(L"[Explorer]\nCrashes=-3\nLastCrash=soon\nOff=maybe\n"
                                                              L"WindowsBuild=\"26300\" & del *\nVersion=\n"));
    CHECK(g.crashes == 0);
    CHECK(g.lastCrash == 0);
    CHECK(!g.off);
    CHECK(g.windowsBuild == L"26300del"); // reduced to safe characters
    CHECK(CrashGuardFromIni(IniDocument::Parse(L"[Explorer]\nCrashes=99999999999\n")).crashes == 1000);
}
