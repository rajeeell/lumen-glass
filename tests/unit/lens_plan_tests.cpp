// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "core/lens_plan.h"
#include "test.h"

#include <cmath>
#include <limits>
#include <vector>

using namespace lumen;

namespace {

bool Covers(const LensPlan& plan, float sigma) {
    for (const SigmaRange& range : plan.ranges) {
        if (sigma >= range.from && sigma <= range.to) return true;
    }
    return false;
}

} // namespace

TEST(TheDefaultsBendTheTaskbarAndTheShell) {
    const LensPlan plan = PlanLens(Settings{}, {1.25f});
    CHECK(plan.ranges.size() == 2);
    // Blur 8 DIPs at 125%: 5 texels, as DWM's rows measured it.
    CHECK_NEAR(plan.ranges[0].from, 4.9f, 1e-4f);
    CHECK_NEAR(plan.ranges[0].to, 5.1f, 1e-4f);
    CHECK_NEAR(plan.ranges[1].from, 6.5f, 1e-4f);
    CHECK_NEAR(plan.ranges[1].to, 7.125f, 1e-4f);
    // What the survey measured at 125%: the taskbar, the shell, Widgets.
    CHECK(Covers(plan, 5.000f));
    CHECK(Covers(plan, 6.897f));
    CHECK(Covers(plan, 6.667f));
    CHECK(!Covers(plan, 4.5f));
    CHECK(!Covers(plan, 7.5f));
}

TEST(TheShapeFollowsRefractionAndThePrimaryScale) {
    const LensPlan plan = PlanLens(Settings{}, {1.25f, 1.0f});
    CHECK_NEAR(plan.bend, 15.0f, 1e-4f);
    CHECK_NEAR(plan.band, 22.5f, 1e-4f);
    CHECK_NEAR(plan.radius, 5.0f, 1e-4f);

    Settings settings;
    settings.refraction = 10.0f;
    const LensPlan small = PlanLens(settings, {2.0f});
    CHECK_NEAR(small.bend, 10.0f, 1e-4f);
    CHECK_NEAR(small.band, 15.0f, 1e-4f);
    CHECK_NEAR(small.radius, 8.0f, 1e-4f);
}

TEST(NoLensWhenItIsOff) {
    Settings off;
    off.enabled = false;
    CHECK(PlanLens(off, {1.0f}).ranges.empty());

    Settings flat;
    flat.refraction = 0.0f;
    CHECK(PlanLens(flat, {1.0f}).ranges.empty());

    Settings none;
    none.taskbar = false;
    none.start = false;
    none.flyouts = false;
    CHECK(PlanLens(none, {1.0f}).ranges.empty());

    // A clear taskbar has no blur for the lens to ride on.
    Settings clear;
    clear.blur = 0.0f;
    clear.start = false;
    clear.flyouts = false;
    CHECK(PlanLens(clear, {1.0f}).ranges.empty());
}

TEST(EachSurfaceBringsItsOwnRange) {
    Settings taskbarOnly;
    taskbarOnly.start = false;
    taskbarOnly.flyouts = false;
    const LensPlan a = PlanLens(taskbarOnly, {1.0f});
    CHECK(a.ranges.size() == 1);
    CHECK(Covers(a, 4.0f));

    Settings shellOnly;
    shellOnly.taskbar = false;
    shellOnly.flyouts = false; // Start alone still uses the shell's acrylic
    const LensPlan b = PlanLens(shellOnly, {1.0f});
    CHECK(b.ranges.size() == 1);
    CHECK(Covers(b, 5.5f));
    CHECK(!Covers(b, 4.0f));

    Settings emojiOnly;
    emojiOnly.taskbar = false;
    emojiOnly.start = false;
    emojiOnly.flyouts = false;
    CHECK(PlanLens(emojiOnly, {1.0f}).ranges.empty()); // off by default
    emojiOnly.emojiPanel = true;
    CHECK(Covers(PlanLens(emojiOnly, {1.0f}), 5.5f));
}

TEST(EveryDisplayGetsItsRangesOnce) {
    const LensPlan plan = PlanLens(Settings{}, {1.5f, 1.0f, 1.5f});
    CHECK(plan.ranges.size() == 4);
    CHECK(Covers(plan, 6.0f)); // taskbar at 150%
    CHECK(Covers(plan, 4.0f)); // taskbar at 100%
    CHECK(Covers(plan, 11.0f * 1.5f / 2.0f));
    CHECK(Covers(plan, 11.0f / 2.0f));
}

TEST(ManyDisplaysKeepThePrimarysRanges) {
    const LensPlan plan = PlanLens(Settings{}, {1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.25f});
    CHECK(plan.ranges.size() == kMaxSigmaRanges);
    CHECK(Covers(plan, 4.0f));
    CHECK(Covers(plan, 5.5f));
}

TEST(OddScalesFallBackToOne) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const LensPlan none = PlanLens(Settings{}, {});
    const LensPlan odd = PlanLens(Settings{}, {nan, 0.0f, 9.0f});
    const LensPlan one = PlanLens(Settings{}, {1.0f});
    CHECK(none.ranges == one.ranges);
    CHECK(odd.ranges == one.ranges);
    CHECK_NEAR(odd.bend, 12.0f, 1e-4f);
}

TEST(OutOfRangeSettingsAreClampedFirst) {
    Settings wild;
    wild.refraction = 400.0f;
    const LensPlan plan = PlanLens(wild, {1.0f});
    CHECK_NEAR(plan.bend, 20.0f, 1e-4f); // 40 DIPs, the most
}
