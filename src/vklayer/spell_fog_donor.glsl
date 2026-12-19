#version 450

// Donor module for nlvk::foldSpellFog. It carries the Native nlFogSpell function and
// everything it calls, so the rewriter imports that code instead of restating its math.
layout(location = 0) in vec3 donorRgb;
layout(location = 1) flat in float donorBlend;
layout(location = 0) out vec4 donorResult;

// NORTHLIGHT_NATIVE_SPELL_FOG

void main() {
    donorResult = vec4(nlFogSpell(donorRgb, donorBlend), 1.0);
}
