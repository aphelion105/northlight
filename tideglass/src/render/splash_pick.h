#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#if defined(_WIN32) && !defined(_WIN64)
#include <float.h>
#include <xmmintrin.h>
#endif

namespace water
{
// A fixed splash keeps the same ring pick throughout its lifetime. Only the
// result for a bit-exact sin argument is cached, never the age, coverage, intensity or ring order.
class SplashPicks
{
    static constexpr unsigned Slots = 1u << 15;
    struct Entry { uint32_t bits; float pick; };
    std::unique_ptr<Entry[]> entries;
#if defined(_WIN32) && !defined(_WIN64)
    unsigned control = 0, sse = 0;
#endif

public:
    bool prepare()
    {
#if defined(_WIN32) && !defined(_WIN64)
        const unsigned mode = _controlfp(0, 0);
        const unsigned csr = _mm_getcsr() & ~63u;
        if (entries && (mode != control || csr != sse))
            entries.reset();
        control = mode;
        sse = csr;
#endif
        if (!entries)
            entries.reset(new(std::nothrow) Entry[Slots]());
        return entries != nullptr;
    }
    static float evaluate(float argument)
    {
        const float h = std::sin(argument) * 43758.5453f;
        return h - std::floor(h);
    }
    float pick(float x, float y, bool cached)
    {
        const float argument = x * 12.9898f + y * 78.233f;
        if (!cached || argument == 0.f || !std::isfinite(argument))
            return evaluate(argument);
        uint32_t key;
        std::memcpy(&key, &argument, sizeof(key));
        Entry& e = entries[(key * 2654435761u) >> 17];
        if (e.bits != key)
            e = {key, evaluate(argument)};
        return e.pick;
    }
};
}
