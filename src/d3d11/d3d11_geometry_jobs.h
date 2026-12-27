#pragma once
#include "parallel_ranges.h"
#include <memory>

namespace nl11 {
// The immediate-context owner starts the pool on the first large capture
// or cube. Only frozen CPU data crosses to the workers. A pending capture
// retains this owner through its join, including during swapchain reset.
class GeometryJobs {
    NorthlightJobs::System pool;
    const unsigned workers;
public:
    explicit GeometryJobs(unsigned count):workers(count) {}
    NorthlightJobs::System *acquire(size_t count,size_t grain) {
        if (count<2*grain || !workers || !pool.startWithWorkers(workers)) return nullptr;
        return &pool;
    }
};
}
