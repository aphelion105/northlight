#pragma once

// The source-linked client owns its command stream. Its x64 GI library
// and the client consuming that library must see the same GI definitions.
// The replay stand keeps its reference solver.
#if defined(_WIN32) && (defined(__i386__) || defined(__x86_64__) || defined(_M_X64))
#define NORTHLIGHT_WINDOWS_CPU 1
#if !defined(NORTHLIGHT_NATIVE_GX)
#define NORTHLIGHT_WINDOWS_WORKER_TARGET 1
#if !defined(NORTHLIGHT_REPLAY_STAND)
#define NORTHLIGHT_WINDOWS_WORKERS 1
#endif
#endif
#if defined(NORTHLIGHT_WINDOWS_WORKERS) || (defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND))
#define NORTHLIGHT_WINDOWS_GI_WORKERS 1
#endif
#endif

// Keep the Win32 stand's original paged geometry builder. Other hosts
// enter the parallel builder only when a worker budget is in scope.
// SahBatch uses Windows thread-pool callbacks even when the solver is portable.
#if defined(_WIN32) && (defined(NORTHLIGHT_WINDOWS_GI_WORKERS) || (!defined(_WIN64) && defined(__SSE2__)))
#define NORTHLIGHT_PARALLEL_SAH 1
#endif

namespace NorthlightJobs {
// Only the geometry owner may raise the lane count for a large build.
// Cancellation and allocation failures must restore the enclosing budget.
inline thread_local unsigned geometrySahLanes=0;
struct GeometrySahScope {
    unsigned previous=geometrySahLanes;
    explicit GeometrySahScope(unsigned lanes){geometrySahLanes=lanes;}
    ~GeometrySahScope(){geometrySahLanes=previous;}
    GeometrySahScope(const GeometrySahScope&)=delete;
    GeometrySahScope& operator=(const GeometrySahScope&)=delete;
};
}
