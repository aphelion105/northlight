#version 450
// The rain-streak blend fixture's pixel shader: a quarter grey, opaque. Under the stock DST_COLOR*SRC_COLOR blend a drawn
// pixel is half the background; under the source-alpha rewrite it is the source colour, 0.25.
layout(location = 0) out vec4 colour;
void main() {
    colour = vec4(0.25, 0.25, 0.25, 1.0);
}
