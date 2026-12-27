// Match MaxPointLights and VkUploadMatrices in VkRenderData.h.
const uint maxPointLights = 32u;
// Match VkRenderData.h: the appearance SSBO is indexed by the world matrix slot.
struct AssimpInstanceAppearance {
  vec4 selection; // Highlight and pick ID occupy x/y.
  vec4 tint;
};

struct PointLight {
  vec4 positionAndRange;
  vec4 colorAndIntensity;
};

layout (std140, set = 1, binding = 0) uniform Matrices {
  mat4 view;
  mat4 projection;
  vec4 lightPos;
  vec4 lightColor;
  vec4 fogDensityAndColor; // x: density, yzw: linear RGB
  vec4 ambientLight;
  uvec4 pointLightInfo;
  PointLight pointLights[maxPointLights];
};
