#version 410
#pragma shader_stage(vertex)

// Depth-only pass for the shadow map: the scene as the light sees it.
// Only the position matters, but the instancing attributes are read too
// so instanced objects cast shadows in the right place, and the skinning
// ones so a posed body casts its posed shadow (see world.vert.glsl).
// Skinned and instanced together is not supported: instancing wins.

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec4 aInstPosScale;
layout(location = 4) in vec4 aInstOrient;
layout(location = 8) in vec4 aJoints;
layout(location = 9) in vec4 aWeights;

uniform mat4 lightSpace;
uniform mat4 model;
uniform bool instanced;
uniform bool skinned;
const int    MAX_SKIN_MATRICES = 128;  // OkSkinnedItem::MAX_BONES
uniform mat4 skinMatrices[MAX_SKIN_MATRICES];

mat4 skinMatrix(float joint) {
  return skinMatrices[clamp(int(joint + 0.5), 0, MAX_SKIN_MATRICES - 1)];
}

void main() {
  vec4 worldPos;
  if (instanced) {
    float c = aInstOrient.x;
    float s = aInstOrient.y;
    vec3  p = aPos * aInstPosScale.w;
    worldPos = vec4(vec3(p.x * c + p.z * s, p.y, -p.x * s + p.z * c) +
                        aInstPosScale.xyz,
                    1.0);
  } else {
    vec3 pos = aPos;
    if (skinned) {
      float total = aWeights.x + aWeights.y + aWeights.z + aWeights.w;
      if (total > 0.0) {
        mat4 skin = aWeights.x * skinMatrix(aJoints.x) +
                    aWeights.y * skinMatrix(aJoints.y) +
                    aWeights.z * skinMatrix(aJoints.z) +
                    aWeights.w * skinMatrix(aJoints.w);
        pos = (skin * vec4(pos, 1.0)).xyz;
      }
    }
    worldPos = model * vec4(pos, 1.0);
  }
  gl_Position = lightSpace * worldPos;
}
