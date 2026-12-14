#pragma once

#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#if defined(_WIN32) && !defined(_WIN64) && (defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#include <xmmintrin.h>
#define WATER_SPLASH_PACKET_SSE2 1
#endif

namespace water
{
// A packet also defines the outer edge of the rain map. Even splashes
// outside the time window contribute to reach. Visit survivors in packet
// order so repeated coordinates keep their original first landing time.
template<class Record, class Visit>
void visitRainPacket(const Record* packet, size_t count, const float* camera, float elapsed,
                     float radius, float lifetime, float& reach, Visit visit)
{
    size_t i = 0;
#if defined(WATER_SPLASH_PACKET_SSE2)
    const __m128 x = _mm_set1_ps(camera[0]), y = _mm_set1_ps(camera[1]);
    const __m128 end = _mm_set1_ps(lifetime), now = _mm_set1_ps(elapsed);
    const __m128 edge = _mm_set1_ps(radius);
    __m128 farthest = _mm_set1_ps(reach);
    for (; i + 4 <= count; i += 4)
    {
        const auto* p = packet + i;
        const auto pair = [](const Record& a, const Record& b) {
            __m128 v = _mm_setzero_ps();
            std::memcpy(&v, a.position, 2 * sizeof(float));
            std::memcpy(reinterpret_cast<char*>(&v) + 2 * sizeof(float), b.position, 2 * sizeof(float));
            return v;
        };
        const __m128 a = pair(p[0], p[1]), b = pair(p[2], p[3]);
        const __m128 dx = _mm_sub_ps(_mm_shuffle_ps(a, b, _MM_SHUFFLE(2, 0, 2, 0)), x);
        const __m128 dy = _mm_sub_ps(_mm_shuffle_ps(a, b, _MM_SHUFFLE(3, 1, 3, 1)), y);
        // Compare after sqrt, including the last rounded value at the boundary.
        const __m128 distance = _mm_sqrt_ps(_mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dy, dy)));
        const __m128 inside = _mm_cmple_ps(distance, edge);
        farthest = _mm_max_ps(farthest, _mm_and_ps(inside, distance));
        const __m128 age = _mm_sub_ps(now, _mm_setr_ps(p[0].shows, p[1].shows, p[2].shows, p[3].shows));
        const __m128 expired = _mm_or_ps(_mm_cmplt_ps(age, _mm_setzero_ps()), _mm_cmpge_ps(age, end));
        const int mask = _mm_movemask_ps(_mm_andnot_ps(expired, inside));
        if (mask)
        {
            float ages[4];
            _mm_storeu_ps(ages, age);
            for (int j = 0; j < 4; ++j)
                if (mask & (1 << j)) visit(p[j], ages[j]);
        }
    }
    float distances[4];
    _mm_storeu_ps(distances, farthest);
    for (float d : distances) if (d > reach) reach = d;
#endif
    for (; i < count; ++i)
    {
        const auto& s = packet[i];
        const float dx = s.position[0] - camera[0];
        const float dy = s.position[1] - camera[1];
        const float distance = std::sqrt(dx * dx + dy * dy);
        if (!std::isfinite(distance) || distance > radius) continue;
        if (distance > reach) reach = distance;
        const float age = elapsed - s.shows;
        if (age < 0.0f || age >= lifetime) continue;
        visit(s, age);
    }
}

// Large showers keep thousands of rings alive. Distances are nonnegative
// float32, so their unsigned representation has the same order. No distance
// rounding or quantization is allowed. Fall back for any ambiguity in
// selection or in the per-pixel order of floating-point accumulation.
class SplashOrder
{
    static constexpr unsigned Limit = 16384;
    struct Entry { uint32_t bits, index; };
    std::unique_ptr<Entry[]> workspace;

public:
    template<class Candidate, class Splash>
    bool copyNearest(const Candidate* input, size_t count, Splash* out, size_t kept, float quadExtent = 0)
    {
        if (count < 256 || count > Limit || !kept || kept > count)
            return false;
        if (!workspace)
            workspace.reset(new (std::nothrow) Entry[2 * Limit]);
        if (!workspace)
            return false;

        auto* a = workspace.get();
        auto* b = a + Limit;
        uint16_t low[1024] = {}, middle[1024] = {}, high[2048] = {};
        for (unsigned i = 0; i < count; ++i)
        {
            uint32_t bits;
            static_assert(sizeof(input[i].distance) == sizeof(bits));
            std::memcpy(&bits, &input[i].distance, sizeof(bits));
            if (bits >= 0x7f800000u)
                return false;
            a[i] = {bits, i};
            ++low[bits & 1023];
            ++middle[(bits >> 10) & 1023];
            ++high[bits >> 20];
        }
        const auto offsets = [](auto& histogram) {
            uint16_t sum = 0;
            for (auto& cursor : histogram)
            {
                const auto n = cursor;
                cursor = sum;
                sum += n;
            }
        };
        offsets(low);
        offsets(middle);
        offsets(high);
        for (unsigned i = 0; i < count; ++i)
            b[low[a[i].bits & 1023]++] = a[i];
        for (unsigned i = 0; i < count; ++i)
            a[middle[(b[i].bits >> 10) & 1023]++] = b[i];
        for (unsigned i = 0; i < count; ++i)
            b[high[a[i].bits >> 20]++] = a[i];
        for (unsigned i = 1; i < count && i <= kept; ++i)
        {
            if (b[i].bits != b[i-1].bits)
                continue;
            // Keep the original algorithm for cutoff ties and groups of
            // three or more. A pair can swap only when both rings are
            // retained and their drawn quads have no shared pixels. Allow
            // another full quad width for rounding at world coordinates.
            if (i == kept || !(quadExtent > 0) || (i+1 < count && b[i].bits == b[i+1].bits))
                return false;
            const auto& left = input[b[i-1].index].splash;
            const auto& right = input[b[i].index].splash;
            const auto separate = [quadExtent](float x, float y) {
                return std::fabs(x) < 100000.f && std::fabs(y) < 100000.f &&
                       std::fabs(x-y) > 4.f * quadExtent;
            };
            if (!separate(left.x, right.x) && !separate(left.y, right.y))
                return false;
        }
        for (unsigned i = 0; i < kept; ++i)
            out[i] = input[b[i].index].splash;
        return true;
    }
};
}
