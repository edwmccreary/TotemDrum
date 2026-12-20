#include "ModeTable.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace totem::synth {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kOuterRadius = kStripRadius; // the strip's ends: at the rim itself nothing moves
constexpr double kCymbalStripRadius = 1.0;      // a cymbal's edge moves most of all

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

// How fast J_m(x) changes with x.
double besselSlope(int order, double x) {
    return order == 0 ? -besselJ(1, x) : 0.5 * (besselJ(order - 1, x) - besselJ(order + 1, x));
}

struct Zero {
    double z;
    int m; // number of lines through the centre that stay still
    int n; // 1, 2, ...: circles that stay still (counting the rim of a Head)
};

// The kMaxModes lowest zeros of f(m, x) for all m, smallest first.
template <typename F>
std::vector<Zero> zerosOf(F f) {
    constexpr double kLargest = 32.0;
    constexpr double kStep = 0.05;
    std::vector<Zero> zeros;
    for (int m = 0; m < 30; ++m) {
        int n = 0;
        double previous = f(m, kStep);
        for (double x = 2.0 * kStep; x < kLargest; x += kStep) {
            const double value = f(m, x);
            if ((previous > 0.0) != (value > 0.0) && x > m) { // below m the values are only rounding
                double lo = x - kStep, hi = x;
                for (int i = 0; i < 50; ++i) {
                    const double mid = 0.5 * (lo + hi);
                    ((f(m, mid) > 0.0) == (previous > 0.0) ? lo : hi) = mid;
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

std::vector<Zero> besselZeros() { return zerosOf(besselJ); }

double placeOf(int point) { return 2.0 * point / (ModeTable::kPoints - 1) - 1.0; }

ModeTable makeHead() {
    ModeTable t;
    t.stripRadius = static_cast<float>(kOuterRadius);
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
        t.lines[i] = m;
        t.scale[i] = static_cast<float>(scale);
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

// A cymbal is a thin plate: stiff, so its overtones spread out faster than a skin's, and free at
// the edge, so the edge moves most. Its shapes are taken as those of a skin with a free edge
// (J_m(z r) with dJ/dr = 0 at the rim); its frequencies rise by kPlateSpread per doubling of z,
// between a skin (1) and a flat plate (2), as the dome of a real cymbal does. Real cymbals are never
// quite round, so modes that would share a frequency are pulled a little apart.
// The rod holds the middle of the bell still: the round modes (m = 0), the only ones that move
// there, are pinned within kBellRadius of the centre.
constexpr double kBellRadius = 0.15;

double cymbalShape(int m, double z, double r) {
    const double j = besselJ(m, z * r);
    return m == 0 ? j - std::exp(-(r / kBellRadius) * (r / kBellRadius)) : j;
}

ModeTable makeCymbal() {
    constexpr double kPlateSpread = 1.45;
    ModeTable t;
    t.stripRadius = static_cast<float>(kCymbalStripRadius);
    const std::vector<Zero> zeros = zerosOf(besselSlope);
    t.count = kMaxModes;
    for (int k = 0; k < kMaxModes; ++k) {
        const auto i = static_cast<std::size_t>(k);
        const auto [z, m, n] = zeros[i];
        // Scaled so that, averaged over the plate, it moves as much as the plate moving as one.
        constexpr int kSteps = 400;
        double mean = 0.0;
        for (int s = 0; s < kSteps; ++s) {
            const double r = (s + 0.5) / kSteps;
            const double j = cymbalShape(m, z, r);
            mean += 2.0 * r * j * j / kSteps;
        }
        if (m > 0)
            mean *= 0.5; // cos^2 around the circle
        const double scale = 1.0 / std::sqrt(mean);
        const double detune = 1.0 + 0.03 * std::sin(12.9898 * (m + 1) + 78.233 * n); // the same every time
        t.naturalRatio[i] = static_cast<float>(std::pow(z / zeros[0].z, kPlateSpread) * (k == 0 ? 1.0 : detune));
        t.tunedRatio[i] = t.naturalRatio[i];
        t.waveNumber[i] = static_cast<float>(z);
        t.lines[i] = m;
        t.scale[i] = static_cast<float>(scale);
        t.sound[i] = static_cast<float>(1.0 / (1.0 + 0.05 * m));
        t.air[i] = 0.0f;
        for (int p = 0; p < ModeTable::kPoints; ++p) {
            const double place = placeOf(p);
            const double side = place < 0.0 && m % 2 == 1 ? -1.0 : 1.0;
            t.shape[static_cast<std::size_t>(p)][i] =
                static_cast<float>(side * scale * cymbalShape(m, z, kCymbalStripRadius * std::abs(place)));
        }
    }
    // Kept in order of frequency.
    std::vector<std::size_t> order(static_cast<std::size_t>(t.count));
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&t](std::size_t a, std::size_t b) { return t.naturalRatio[a] < t.naturalRatio[b]; });
    ModeTable sorted = t;
    for (std::size_t to = 0; to < order.size(); ++to) {
        const std::size_t from = order[to];
        sorted.naturalRatio[to] = t.naturalRatio[from];
        sorted.tunedRatio[to] = t.tunedRatio[from];
        sorted.waveNumber[to] = t.waveNumber[from];
        sorted.lines[to] = t.lines[from];
        sorted.scale[to] = t.scale[from];
        sorted.sound[to] = t.sound[from];
        sorted.air[to] = t.air[from];
        for (std::size_t p = 0; p < ModeTable::kPoints; ++p)
            sorted.shape[p][to] = t.shape[p][from];
    }
    return sorted;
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

const ModeTable& cymbalModes() {
    static const ModeTable table = makeCymbal();
    return table;
}

const ModeTable& modesOf(NodeType body) {
    switch (body) {
    case NodeType::Bar: return barModes();
    case NodeType::Cymbal: return cymbalModes();
    default: return headModes();
    }
}

int modeCount(NodeType body) noexcept { return modesOf(body).count; }

float stripRadius(NodeType body) noexcept { return modesOf(body).stripRadius; }

int modeLines(NodeType body, int mode) noexcept { return modesOf(body).lines[static_cast<std::size_t>(mode)]; }

float modeRadial(NodeType body, int mode, float radius) noexcept {
    const ModeTable& t = modesOf(body);
    const auto k = static_cast<std::size_t>(mode);
    const double r = std::min(radius, 1.0f);
    return t.scale[k] * static_cast<float>(body == NodeType::Cymbal ? cymbalShape(t.lines[k], t.waveNumber[k], r)
                                                                    : besselJ(t.lines[k], t.waveNumber[k] * r));
}

void modeShapesAt(NodeType body, float place, float* out) noexcept { modesOf(body).shapesAt(place, out); }

} // namespace totem::synth
