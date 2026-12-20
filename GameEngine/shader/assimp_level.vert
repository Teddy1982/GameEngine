#version 460 core
#extension GL_GOOGLE_include_directive : require
#include "assimp_scene.glsl"

layout (location = 0) in vec4 aPos; // last float is uv.x
layout (location = 1) in vec4 aColor;
layout (location = 2) in vec4 aNormal; // last float is uv.y
layout (location = 3) in uvec4 aBoneNum; // ignored
layout (location = 4) in vec4 aBoneWeight; // ignored

layout (location = 0) out vec4 color;
layout (location = 1) out vec4 normal;
layout (location = 2) out vec2 texCoord;
layout (location = 4) out vec3 worldPosition;

layout (push_constant) uniform Constants {
  uint modelStride;
  uint worldPosOffset;
  uint skinMatrixOffset;
};

layout (std430, set = 1, binding = 1) readonly restrict buffer WorldTransformMatrix {
  mat4 worldTransformMat[];
};

void main() {
  mat4 levelMat = worldTransformMat[worldPosOffset];
  vec4 worldVertex = levelMat * vec4(aPos.x, aPos.y, aPos.z, 1.0);
  worldPosition = worldVertex.xyz;
  gl_Position = projection * view * worldVertex;
  color = aColor;

  normal = transpose(inverse(levelMat)) * vec4(aNormal.x, aNormal.y, aNormal.z, 1.0);
  texCoord = vec2(aPos.w, aNormal.w);
}
