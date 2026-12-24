#pragma once
// Which reflection a frame asks for. No graphics API here, the hosts share it.
#include "settings/config.h"

namespace water
{
// HostView: nothing is produced here, and a host may supply a view through the Reflection call. The numbers are what
// the frame profile records.
enum class ReflectionProducer { HostView = 0, Owned = 1, Sky = 2 };

struct ReflectionChoice
{
    ReflectionProducer producer = ReflectionProducer::Sky;
    bool screen = false;  // the visible scene
    bool scenery = false; // geometry the screen does not show
};

// Owned still needs its geometry, see ResolveReflection.
inline ReflectionChoice SelectReflection(const Config& settings)
{
    const bool screen = settings.screenReflections, scenery = screen && settings.reflectionScenery;
    if (settings.reflectionProducer == 0) return {ReflectionProducer::HostView, screen, scenery};
    // The fixed scene (1) ignores ReflectionScenery.
    if (settings.reflectionProducer == 2 || !screen || (settings.reflectionProducer == 3 && !scenery)) return {};
    return {ReflectionProducer::Owned, true, true};
}

// hostFallback: the host's own view stands in for missing geometry instead of the sky.
inline ReflectionChoice ResolveReflection(const ReflectionChoice& choice, bool acquired, bool hostFallback = false)
{
    if (choice.producer != ReflectionProducer::Owned || acquired) return choice;
    if (hostFallback) return {ReflectionProducer::HostView, choice.screen, false};
    return {};
}
}
