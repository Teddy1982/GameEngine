// Match MaxPointLights and VkUploadMatrices in VkRenderData.h.
const uint maxPointLights = 32u;
struct PointLight {
  vec4 positionAndRange;
  vec4 colorAndIntensity;
};

layout (std140, set = 1, binding = 0) uniform Matrices {
  mat4 view;
  mat4 projection;
  vec4 lightPos;
  vec4 lightColor;
  vec4 fogParameters; // x: density
  vec4 reserved;
  uvec4 pointLightInfo;
  PointLight pointLights[maxPointLights];
};
