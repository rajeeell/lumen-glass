// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "dwm/handshake.h"
#include "test.h"

#include <cmath>
#include <vector>

using namespace lumen::dwm;

namespace {

// The first two rows of a Gaussian's taps as DWM builds them: texels 0 to
// `reach`, the middle one's weight halved, paired 0 and 1, 2 and 3, ...
struct Row {
    float offset;
    float weight;
};
std::vector<Row> DwmRows(double sigma, int reach) {
    std::vector<double> w(reach + 2, 0.0);
    double sum = 0.0;
    for (int i = 0; i <= reach; ++i) {
        w[i] = std::exp(-i * i / (2.0 * sigma * sigma));
        sum += i == 0 ? w[i] : 2.0 * w[i];
    }
    w[0] /= 2.0;
    std::vector<Row> rows;
    for (int i = 0; i <= reach; i += 2) {
        const double pair = w[i] + w[i + 1];
        rows.push_back({static_cast<float>(i + w[i + 1] / pair), static_cast<float>(pair / sum)});
    }
    return rows;
}

// lens_kernel.hlsl's Unpair.
void Unpair(float packed, float& a, float& b) {
    const float high = std::floor(packed / 4096.0f);
    a = high / 16.0f;
    b = (packed - high * 4096.0f) / 16.0f;
}

} // namespace

TEST(TheTaskbarsKernelIsTheGaussianItWasMadeFrom) {
    // Blur 8 DIPs at 125% is 10 pixels, 5 texels at half resolution. DWM's
    // rows for it, as the probe logged them: 0.6622 and 2.4750.
    const auto rows = DwmRows(5.0, 13);
    CHECK(rows.size() == 7);
    CHECK_NEAR(rows[0].offset, 0.6622f, 1e-4f);
    CHECK_NEAR(rows[0].weight, 0.1189f, 1e-4f);
    CHECK_NEAR(rows[1].offset, 2.4750f, 1e-4f);
    CHECK_NEAR(SigmaOfRows(rows[0].offset, rows[1].offset), 5.0f, 1e-3f);
}

TEST(SigmaDoesNotDependOnTheRowCount) {
    for (double sigma : {2.5, 4.0, 6.7, 6.9, 12.0, 30.0}) {
        for (int reach : {8, 13, 17, 40}) {
            const auto rows = DwmRows(sigma, reach);
            CHECK_NEAR(SigmaOfRows(rows[0].offset, rows[1].offset), static_cast<float>(sigma), 2e-3f * sigma);
        }
    }
}

TEST(SigmaTellsTheShellApartFromWidgets) {
    // The two nine-row kernels the survey found differ in the fourth decimal
    // of their first row, but their strengths are clearly apart.
    const auto shell = DwmRows(6.91, 17);
    const auto widgets = DwmRows(6.66, 16);
    const float a = SigmaOfRows(shell[0].offset, shell[1].offset);
    const float b = SigmaOfRows(widgets[0].offset, widgets[1].offset);
    CHECK(a - b > 0.2f);
}

TEST(RowsThatAreNoGaussiansHaveNoSigma) {
    CHECK(SigmaOfRows(0.0f, 0.0f) == 0.0f);
    CHECK(SigmaOfRows(0.6622f, 1.5f) == 0.0f);  // row 1 not between texels 2 and 3
    CHECK(SigmaOfRows(0.6622f, 2.6f) == 0.0f);  // weights growing outwards
    CHECK(SigmaOfRows(0.40f, 2.4750f) == 0.0f); // row 0 not of the same Gaussian
}

TEST(PairsComeBackApart) {
    float a = 0.0f;
    float b = 0.0f;
    Unpair(PairOf(24.0f, 16.0f), a, b);
    CHECK(a == 24.0f && b == 16.0f);
    Unpair(PairOf(8.0625f, 0.0f), a, b);
    CHECK(a == 8.0625f && b == 0.0f);
    Unpair(PairOf(255.9375f, 255.9375f), a, b);
    CHECK(a == 255.9375f && b == 255.9375f);
    Unpair(PairOf(1000.0f, -3.0f), a, b); // out of range: clamped
    CHECK(a == 255.9375f && b == 0.0f);
}
