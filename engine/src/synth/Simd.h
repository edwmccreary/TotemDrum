#pragma once

// Four floats at a time: SSE on a PC, NEON on the Pi, plain code elsewhere.

#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

namespace totem::synth {

#if defined(_M_X64) || defined(__x86_64__)
struct Float4 {
    __m128 v;
    static Float4 load(const float* p) noexcept { return {_mm_loadu_ps(p)}; }
    static Float4 all(float x) noexcept { return {_mm_set1_ps(x)}; }
    void store(float* p) const noexcept { _mm_storeu_ps(p, v); }
    float sum() const noexcept {
        const __m128 pairs = _mm_add_ps(v, _mm_movehl_ps(v, v));
        return _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 1)));
    }
    friend Float4 operator+(Float4 a, Float4 b) noexcept { return {_mm_add_ps(a.v, b.v)}; }
    friend Float4 operator-(Float4 a, Float4 b) noexcept { return {_mm_sub_ps(a.v, b.v)}; }
    friend Float4 operator*(Float4 a, Float4 b) noexcept { return {_mm_mul_ps(a.v, b.v)}; }
};
#elif defined(__aarch64__) || defined(_M_ARM64)
struct Float4 {
    float32x4_t v;
    static Float4 load(const float* p) noexcept { return {vld1q_f32(p)}; }
    static Float4 all(float x) noexcept { return {vdupq_n_f32(x)}; }
    void store(float* p) const noexcept { vst1q_f32(p, v); }
    float sum() const noexcept { return vaddvq_f32(v); }
    friend Float4 operator+(Float4 a, Float4 b) noexcept { return {vaddq_f32(a.v, b.v)}; }
    friend Float4 operator-(Float4 a, Float4 b) noexcept { return {vsubq_f32(a.v, b.v)}; }
    friend Float4 operator*(Float4 a, Float4 b) noexcept { return {vmulq_f32(a.v, b.v)}; }
};
#else
struct Float4 {
    float v[4];
    static Float4 load(const float* p) noexcept { return {{p[0], p[1], p[2], p[3]}}; }
    static Float4 all(float x) noexcept { return {{x, x, x, x}}; }
    void store(float* p) const noexcept {
        for (int i = 0; i < 4; ++i)
            p[i] = v[i];
    }
    float sum() const noexcept { return v[0] + v[1] + v[2] + v[3]; }
    friend Float4 operator+(Float4 a, Float4 b) noexcept {
        return {{a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], a.v[3] + b.v[3]}};
    }
    friend Float4 operator-(Float4 a, Float4 b) noexcept {
        return {{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2], a.v[3] - b.v[3]}};
    }
    friend Float4 operator*(Float4 a, Float4 b) noexcept {
        return {{a.v[0] * b.v[0], a.v[1] * b.v[1], a.v[2] * b.v[2], a.v[3] * b.v[3]}};
    }
};
#endif

} // namespace totem::synth
