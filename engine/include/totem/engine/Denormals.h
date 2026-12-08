#pragma once

#include <cstdint>

#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#define TOTEM_DENORMALS_X86 1
#endif

namespace totem {

// Flushes denormal floats to zero for the lifetime of the object. Denormals can make
// decaying envelopes/filters many times slower, which causes audio dropouts.
class ScopedNoDenormals {
public:
    ScopedNoDenormals() noexcept {
#if defined(TOTEM_DENORMALS_X86)
        saved_ = _mm_getcsr();
        _mm_setcsr(static_cast<unsigned int>(saved_) | 0x8040u); // FTZ | DAZ
#elif defined(__aarch64__)
        std::uint64_t fpcr = 0;
        __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
        saved_ = fpcr;
        __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr | (1ull << 24))); // FZ
#endif
    }

    ~ScopedNoDenormals() noexcept {
#if defined(TOTEM_DENORMALS_X86)
        _mm_setcsr(static_cast<unsigned int>(saved_));
#elif defined(__aarch64__)
        __asm__ __volatile__("msr fpcr, %0" : : "r"(saved_));
#endif
    }

    ScopedNoDenormals(const ScopedNoDenormals&) = delete;
    ScopedNoDenormals& operator=(const ScopedNoDenormals&) = delete;

private:
    std::uint64_t saved_ = 0;
};

} // namespace totem
