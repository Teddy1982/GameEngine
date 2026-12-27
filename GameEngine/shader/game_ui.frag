#version 450
layout(location = 0) in vec4 vertexColor;
layout(location = 0) out vec4 color;
layout(location = 1) in vec2 texCoord;
layout(set = 0, binding = 0) uniform sampler2D image;
void main() { color = vertexColor * texture(image, texCoord); }
