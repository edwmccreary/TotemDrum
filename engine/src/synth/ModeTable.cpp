#include "ModeTable.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace totem::synth {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kOuterRadius = 0.85; // the strip's ends: at the rim itself nothing moves

// Bessel function of the first kind, from its integral. The trapezium rule converges extremely
// fast here. (std::cyl_bessel_j isn't available everywhere.)
double besselJ(int order, double x) {
    constexpr int kSteps = 128;
    double sum = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        const double t = 2.0 * kPi * i / kSteps;
        sum += std::cos(order * t - x * std::sin(t));
    }
    return sum / kSteps;
}

struct Zero {
    double z;
    int m; // number of lines through the centre that stay still
    int n; // 1, 2, ...: circles that stay still, counting the rim
};

std::vector<Zero> besselZeros() {
    constexpr double kLargest = 32.0;
    constexpr double kStep = 0.05;
    std::vector<Zero> zeros;
    for (int m = 0; m < 30; ++m) {
        int n = 0;
        double previous = besselJ(m, kStep);
        for (double x = 2.0 * kStep; x < kLargest; x += kStep) {
            const double value = besselJ(m, x);
            if ((previous > 0.0) != (value > 0.0) && x > m) {
                double lo = x - kStep, hi = x;
                for (int i = 0; i < 50; ++i) {
                    const double mid = 0.5 * (lo + hi);
                    ((besselJ(m, mid) > 0.0) == (previous > 0.0) ? lo : hi) = mid;
                }
                zeros.push_back({0.5 * (lo + hi), m, ++n});
            }
            previous = value;
        }
    }
    std::sort(zeros.begin(), zeros.end(), [](const Zero& a, const Zero& b) { return a.z < b.z; });
    zeros.resize(kMaxModes);
    return zeros;
}

double placeOf(int point) { return 2.0 * point / (ModeTable::kPoints - 1) - 1.0; }

ModeTable makeHead() {
    ModeTable t;
    const std::vector<Zero> zeros = besselZeros();
    t.count = kMaxModes;
    for (int k = 0; k < kMaxModes; ++k) {
        const auto i = static_cast<std::size_t>(k);
        const auto [z, m, n] = zeros[i];
        const double edge = besselJ(m + 1, z);
        const double scale = (m == 0 ? 1.0 : std::sqrt(2.0)) / std::abs(edge);
        t.naturalRatio[i] = static_cast<float>(z / zeros[0].z);
        // In a tabla the paste on the skin pulls the modes into a harmonic series like this.
        t.tunedRatio[i] = static_cast<float>(m + 2 * n - 1);
        t.waveNumber[i] = static_cast<float>(z);
        // Modes with many still lines push air back and forth between neighbours and radiate less.
        t.sound[i] = static_cast<float>(1.0 / (1.0 + 0.1 * m));
        t.air[i] = m == 0 ? static_cast<float>(2.0 * edge / (z * std::abs(edge))) : 0.0f;
        for (int p = 0; p < ModeTable::kPoints; ++p) {
            const double place = placeOf(p);
            const double side = place < 0.0 && m % 2 == 1 ? -1.0 : 1.0;
            t.shape[static_cast<std::size_t>(p)][i] =
                static_cast<float>(side * scale * besselJ(m, z * kOuterRadius * std::abs(place)));
        }
    }
    return t;
}

ModeTable makeBar() {
    ModeTable t;
    t.count = 8;
    // Marimba makers carve the bar until the overtones sit at 4 and 10 times the pitch.
    constexpr double kTuned[] = {1.0, 4.0, 10.0, 17.0, 26.0, 37.0, 50.0, 65.0};
    double first = 0.0;
    for (int k = 0; k < t.count; ++k) {
        const auto i = static_cast<std::size_t>(k);
        const bool symmetric = k % 2 == 0;
        double b = (k + 1.5) * kPi; // solve cos(b) cosh(b) = 1
        for (int step = 0; step < 20; ++step)
            b -= (std::cos(b) - 1.0 / std::cosh(b)) / (-std::sin(b) + std::tanh(b) / std::cosh(b));
        if (k == 0)
            first = b;
        t.naturalRatio[i] = static_cast<float>((b * b) / (first * first));
        t.tunedRatio[i] = static_cast<float>(kTuned[k]);
        t.waveNumber[i] = static_cast<float>(b / 2.0);
        t.sound[i] = 1.0f;
        t.air[i] = k == 0 ? 1.0f : 0.0f; // a tube under the bar answers its lowest mode
        for (int p = 0; p < ModeTable::kPoints; ++p) {
            const double x = placeOf(p) * b / 2.0;
            const double h = b / 2.0;
            t.shape[static_cast<std::size_t>(p)][i] = static_cast<float>(
                symmetric ? std::cos(x) / std::cos(h) + std::cosh(x) / std::cosh(h)
                          : std::sin(x) / std::sin(h) + std::sinh(x) / std::sinh(h));
        }
    }
    return t;
}

} // namespace

void ModeTable::shapesAt(float place, float* out) const noexcept {
    const float p = (std::clamp(place, -1.0f, 1.0f) + 1.0f) * 0.5f * static_cast<float>(kPoints - 1);
    const int i = std::min(static_cast<int>(p), kPoints - 2);
    const float f = p - static_cast<float>(i);
    const auto& a = shape[static_cast<std::size_t>(i)];
    const auto& b = shape[static_cast<std::size_t>(i + 1)];
    for (std::size_t k = 0; k < kMaxModes; ++k)
        out[k] = a[k] + f * (b[k] - a[k]);
}

const ModeTable& headModes() {
    static const ModeTable table = makeHead();
    return table;
}

const ModeTable& barModes() {
    static const ModeTable table = makeBar();
    return table;
}

} // namespace totem::synth
