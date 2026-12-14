#pragma once

#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace water
{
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
