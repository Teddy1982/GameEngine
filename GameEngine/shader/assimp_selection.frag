#version 460 core
#extension GL_GOOGLE_include_directive : require
#include "assimp_lighting.glsl"

layout (location = 0) out vec4 fragColor;
layout (location = 3) flat in float selectInfo;
layout (location = 1) out float selectedInstance;

layout (location = 2) out vec4 sceneNormal;

void main() {
  sceneNormal = encodeCacaoNormal();
  fragColor = shadeSurface();
  selectedInstance = selectInfo;
}
