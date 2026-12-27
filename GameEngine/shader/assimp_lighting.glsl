#include "assimp_scene.glsl"

layout (set = 0, binding = 0) uniform sampler2D tex;
layout (location = 0) in vec4 color;
layout (location = 1) in vec4 normal;
layout (location = 2) in vec2 texCoord;
layout (location = 4) in vec3 worldPosition;

vec4 encodeCacaoNormal() {
  vec3 viewNormal = normalize(mat3(view) * normal.xyz);
  // CACAO reconstructs view space with +Z forward; engine view space uses -Z.
  viewNormal.z = -viewNormal.z;
  return vec4(viewNormal * 0.5 + 0.5, 1.0);
}

float toSRGB(float x) {
  return x <= 0.0031308 ? 12.92 * x : 1.055 * pow(x, 1.0 / 2.4) - 0.055;
}

vec4 shadeSurface() {
  vec3 norm = normalize(normal.xyz);
  vec3 ambient = ambientLight.rgb;
  vec3 diffuse = lightColor.rgb * max(dot(norm, normalize(lightPos.xyz)), 0.0);
  for (uint i = 0u; i < min(pointLightInfo.x, maxPointLights); ++i) {
    PointLight light = pointLights[i];
    vec3 toLight = light.positionAndRange.xyz - worldPosition;
    float distanceToLight = length(toLight);
    float range = light.positionAndRange.w;
    if (distanceToLight >= range) continue;

    float falloff = 1.0 - distanceToLight / range;
    float facing = max(dot(norm, toLight / max(distanceToLight, 0.0001)), 0.0);
    diffuse += light.colorAndIntensity.rgb * (light.colorAndIntensity.a * facing * falloff * falloff);
  }

  float fogDistance = gl_FragCoord.z / gl_FragCoord.w;
  float fogAmount = 1.0 - clamp(exp(-pow(fogDensityAndColor.x * fogDistance, 2.0)), 0.0, 1.0);
  vec4 fogColor = vec4(fogDensityAndColor.yzw, 0.25); // Preserve the existing alpha path.
  vec4 shaded = vec4(min(ambient + diffuse, vec3(1.0)), 1.0) * texture(tex, texCoord) * color;
  vec4 result = mix(shaded, fogColor * color, fogAmount);
  return vec4(toSRGB(result.r), toSRGB(result.g), toSRGB(result.b), result.a);
}
