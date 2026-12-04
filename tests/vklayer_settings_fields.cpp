// Panel filter of the Vulkan layer (src/vklayer/layer_settings_fields.h).
#include <cstdio>
#include "../src/vklayer/layer_settings_fields.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static NorthlightSettings::Field field(unsigned file, const char* key) {
    NorthlightSettings::Field f;
    f.file = file;
    f.key = key;
    return f;
}

int main() {
    auto hiddenKey = field(1, "NativeMoreLights");
    CHECK(!nlvk::availableLayerSetting(hiddenKey, true));
    auto hostEnable = field(NorthlightSettings::WaterHostFile, "Enable");
    CHECK(!nlvk::availableLayerSetting(hostEnable, true));
    auto running = field(0, "AOStrength");
    CHECK(nlvk::availableLayerSetting(running, false));
    auto gated = field(0, "ShadowStrength");
    CHECK(!nlvk::availableLayerSetting(gated, false));
    CHECK(nlvk::availableLayerSetting(gated, true));
    auto unknown = field(0, "SomethingElse");
    CHECK(!nlvk::availableLayerSetting(unknown, true));
    std::printf(failures ? "vklayer settings fields: %d failure(s)\n" : "vklayer settings fields: all checks passed\n", failures);
    return failures ? 1 : 0;
}
