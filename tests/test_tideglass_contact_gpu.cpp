// GPU and Constants are supplied by shadow_transition_gpu.cpp.
int main(int argc, char** argv)
{
    assert(argc == 2);
    GPU gpu(argv[1]);
    auto solid = [&](float r, float g) {
        return gpu.tex(rgbaImage(1, 1, [&](unsigned, unsigned) { return std::array<float, 4>{r, g, 0, 0}; }));
    };
    auto* contact = gpu.shader("ps_contact.bin");
    Constants c{};
    c[0] = {0, 0, 3, 3};
    c[1] = {1.f/3, 1.f/3};
    c[2] = {1, 1};
    c[3] = {1, -.1f, .99999f};
    c[4] = c[16] = {1, 0, 0};
    c[5] = c[17] = {0, 1, 0};
    c[6] = c[18] = {0, 0, 1};
    c[26] = {-.5f, -.5f, 1};
    c[27] = {.01f, 1};
    gpu.bind(1, solid(.9f, 0));
    gpu.bind(7, solid(-2, 1));
    int errors = 0;
    auto check = [&](const char* label, float value, float expected) {
        std::printf("%s = %g, expected %g\n", label, value, expected);
        if (!std::isfinite(value) || std::abs(value - expected) > .001f)
            ++errors;
    };
    // A slime cell outside the view must keep the previous mark (-1), even
    // when an inverted projection would read a visible surface beyond it.
    for (float height : {-.5f, 0.f, .2f, 1.f}) {
        gpu.bind(4, solid(height, 1));
        check("contact", gpu.capture(contact, c, 1, 1)[0], height == 1.f ? 1.f : -1.f);
    }
    // A lone horizontal sample surrounded by sky has no valid normal.
    c[60][0] = 1;
    gpu.bind(1, gpu.tex(rgbaImage(3, 3, [](unsigned x, unsigned y) {
        return std::array<float, 4>{x == 1 && y == 1 ? .9f : 1.f, 0, 0, 0};
    })));
    check("sky edge", gpu.capture(contact, c, 1, 1)[0], 0);
    Constants r{};
    r[0] = {1, 0, 1, 1};
    r[2] = {1, 1, 1};
    r[4] = {.5f, .5f, 0, 1};
    gpu.bind(0, solid(0, 0));
    gpu.bind(1, solid(0, 1));
    gpu.bind(2, solid(0, 0));
    auto* ripple = gpu.shader("ps_ripple.bin");
    check("zero radius", gpu.capture(ripple, r, 1, 1)[0], -.75f);
    r[4][0] += .0005f;
    const float d = (r[4][0] - .5f) * (r[4][0] - .5f) / 1.e-6f;
    check("degenerate footprint", gpu.capture(ripple, r, 1, 1)[0], .25f * std::exp(-.25f*d) - std::exp(-d));
    r[2][0] = 0;
    check("no movers", gpu.capture(ripple, r, 1, 1)[0], 0);
    // MRT and the fallback must agree on stock colour. The signed depth
    // also carries the fel-magma palette through the single-target path.
    auto* capture = gpu.shader("ps_slime_capture.bin");
    gpu.bind(0, solid(.4f, 0));
    gpu.bind(1, solid(.8f, 0));
    gpu.bind(2, solid(.25f, .5f));
    c[8] = {0, 1, 1, 1};
    check("paired depth", gpu.capture(capture, c, 1, 1)[0], .4f);
    check("paired stock", gpu.capture(capture, c, 1, 1, 1)[0], .25f);
    c[8] = {1, 0, 0, 1};
    check("stock fallback", gpu.capture(capture, c, 1, 1)[0], .25f);
    c[8] = {0, -1, 0, 1};
    check("fel magma", gpu.capture(capture, c, 1, 1)[0], -.4f);
    c[8] = {2, 1, 0, 1};
    check("fade mark", gpu.capture(capture, c, 1, 1)[0], .8f);
    return errors;
}
