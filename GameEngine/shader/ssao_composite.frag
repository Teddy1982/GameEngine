#version 460 core
layout(set = 0, binding = 0) uniform sampler2D occlusionMask;
layout(set = 0, binding = 1) uniform sampler2D sceneDepth;
layout(push_constant) uniform Composite {
  ivec2 origin;
  uint showMask;
  uint srgbAttachment;
};
layout(location = 0) out vec4 color;

void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy) - origin;
  float depth = texelFetch(sceneDepth, pixel, 0).r;
  float ao = depth < 1.0 ? clamp(texelFetch(occlusionMask, pixel, 0).r, 0.0, 1.0) : 1.0;
  if (showMask != 0u) {
    color = vec4(vec3(ao), 1.0);
  } else {
    // The usual UNORM swapchain stores gamma-encoded scene color.
    float multiplier = srgbAttachment == 0u ? pow(ao, 1.0 / 2.4) : ao;
    color = vec4(vec3(multiplier), 0.0);
  }
}
