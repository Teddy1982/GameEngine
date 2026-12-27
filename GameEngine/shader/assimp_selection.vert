#version 460 core
#extension GL_GOOGLE_include_directive : require
#include "assimp_scene.glsl"

layout (location = 0) in vec4 aPos; // last float is uv.x
layout (location = 1) in vec4 aColor;
layout (location = 2) in vec4 aNormal; // last float is uv.y

layout (location = 0) out vec4 color;
layout (location = 1) out vec4 normal;
layout (location = 2) out vec2 texCoord;
layout (location = 3) flat out float selectInfo;
layout (location = 4) out vec3 worldPosition;

layout (push_constant) uniform Constants {
  uint modelStride;
  uint worldPosOffset;
  uint skinMatrixOffset;
};

layout (std430, set = 1, binding = 1) readonly restrict buffer WorldPosMatrices {
  mat4 worldPosMat[];
};

layout (std430, set = 1, binding = 2) readonly restrict buffer InstanceAppearance {
  AssimpInstanceAppearance appearance[];
};

void main() {
  uint instanceIndex = gl_InstanceIndex + worldPosOffset;
  mat4 modelMat = worldPosMat[instanceIndex];
  vec4 worldVertex = modelMat * vec4(aPos.xyz, 1.0);
  worldPosition = worldVertex.xyz;
  gl_Position = projection * view * worldVertex;

  AssimpInstanceAppearance instance = appearance[instanceIndex];
  color = aColor * vec4(instance.tint.rgb, 1.0) * instance.selection.x;
  if (instance.selection.x != 1.0) {
    gl_Position.z -= 1.0;
  }
  normal = transpose(inverse(modelMat)) * vec4(aNormal.xyz, 1.0);
  texCoord = vec2(aPos.w, aNormal.w);
  selectInfo = instance.selection.y;
}
