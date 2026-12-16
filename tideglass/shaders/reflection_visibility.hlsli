// Fogged geometry still hides the reflected sky if only its RGB fades.
// Match the native view-depth ramp over both legs of the mirrored ray.
float ReflectionVisibility(LiquidSurface surface, float travel)
{
    float span = cFogRange.y - cFogRange.x;
    float viewZ = (surface.distance + travel) * abs(dot(surface.toCamera, cViewToWorld2.xyz));
    return span > 0.0 && cFogRange.y > 0.0 ? saturate((cFogRange.y - viewZ) / max(span, 1.0e-5)) : 1.0;
}
