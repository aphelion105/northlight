#version 450
// The blob decal fixture's pixel shader: black under a DST_COLOR*ZERO modulate, so a drawn pixel goes dark and a
// hidden or faded one stays lit. One vec4 colour output, stored once: the shape the layer's fade rewrite accepts.
layout(location = 0) out vec4 colour;
void main() {
    colour = vec4(0.0, 0.0, 0.0, 1.0);
}
