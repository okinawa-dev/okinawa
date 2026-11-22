#version 410
#pragma shader_stage(vertex)

// The engine's single WORLD-pass vertex shader, used by every draw in the
// frame (scene, skybox dome, GUI pass -- only the uniforms change):
// applies the model/view/projection transform, forwards the UVs, computes
// the view-space distance the fragment shader's fog needs, and evaluates
// the GOURAUD directional sun: per-vertex diffuse from the day cycle's
// sun colour/direction over the vertex normal, on top of a flat ambient.
// lightingOn = 0 (skybox, GUI, debug passes) yields a neutral light of 1.

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
// Per-instance attributes (OkInstancedItem): world position + uniform
// scale, and the orientation as cos/sin of the Y rotation. Only read
// when `instanced` is set; the divisor makes them advance once per
// instance instead of once per vertex.
layout(location = 3) in vec4 aInstPosScale;
layout(location = 4) in vec4 aInstOrient;
// Per-instance colours of the three zones of a tint mask, for an
// instanced item whose instances are tinted apart. Only read when
// `instanceTints` is set.
layout(location = 5) in vec3 aInstTintA;
layout(location = 6) in vec3 aInstTintB;
layout(location = 7) in vec3 aInstTintC;

uniform bool instanced;
uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

uniform float lightingOn;    // 1 = world pass, 0 = neutral (sky/GUI/debug)
uniform vec3  sunDirection;  // normalized, pointing FROM the sun
uniform vec3  sunColor;      // day-cycle sun colour (black at night)
uniform float ambientLight;  // flat ambient floor

// Skinning (OkSkinnedItem): up to four bones per vertex, weighted. The
// joints arrive as floats -- exact for every index the array holds --
// and are read only when `skinned` is set, so every other draw ignores
// locations 8 and 9. A vertex whose weights add up to nothing is left
// where it is: a rigid piece of a skinned item. Skinned and instanced
// together is not supported: an instanced draw ignores the skin.
// Normals are turned by mat3(skin), which is right only while every bone
// scales the same along all its axes (rotation and uniform scale); a
// bone scaled unevenly would need the inverse transpose.
layout(location = 8) in vec4 aJoints;
layout(location = 9) in vec4 aWeights;
uniform bool skinned;
const int    MAX_SKIN_MATRICES = 128;  // OkSkinnedItem::MAX_BONES
uniform mat4 skinMatrices[MAX_SKIN_MATRICES];

mat4 skinMatrix(float joint) {
  return skinMatrices[clamp(int(joint + 0.5), 0, MAX_SKIN_MATRICES - 1)];
}

out vec2  TexCoord;
out float FogDist;  // view-space distance for the exponential fog
// The directional contribution travels apart from the ambient floor, so
// the fragment stage can shadow the first without touching the second.
out vec3  SunLight;
out vec3  AmbientLight;
out vec3  WorldPos; // for the per-fragment point lights
out vec3  WorldN;
out float ViewDepth;  // view-space depth (-z), for the cluster slice
// Flat: one instance, one set of colours, nothing to interpolate.
flat out vec3 InstTintA;
flat out vec3 InstTintB;
flat out vec3 InstTintC;

void main() {
  // Instanced draws build the world transform from the per-instance
  // attributes (Y rotation + uniform scale + translation) instead of
  // the model matrix uniform.
  vec3 localPos = aPos;
  vec3 localN   = aNormal;
  if (skinned) {
    float total = aWeights.x + aWeights.y + aWeights.z + aWeights.w;
    if (total > 0.0) {
      mat4 skin = aWeights.x * skinMatrix(aJoints.x) +
                  aWeights.y * skinMatrix(aJoints.y) +
                  aWeights.z * skinMatrix(aJoints.z) +
                  aWeights.w * skinMatrix(aJoints.w);
      localPos = (skin * vec4(localPos, 1.0)).xyz;
      localN   = mat3(skin) * localN;
    }
  }
  if (instanced) {
    float c = aInstOrient.x;
    float s = aInstOrient.y;
    vec3  p = aPos * aInstPosScale.w;
    localPos = vec3(p.x * c + p.z * s, p.y, -p.x * s + p.z * c) +
               aInstPosScale.xyz;
    localN   = vec3(aNormal.x * c + aNormal.z * s, aNormal.y,
                    -aNormal.x * s + aNormal.z * c);
  }

  // The model matrix applies either way. An instance carries where it
  // stands WITHIN its item, and the item carries where it stands in the
  // world -- which is what lets a set of instances hang off something
  // that moves, and what lets their positions be written relative to it
  // rather than in world coordinates. Skipping it for instanced draws
  // pinned every instance to the origin of the world and made a parent
  // above them mean nothing.
  vec4 worldPos4 = model * vec4(localPos, 1.0);
  vec4 viewPos   = view * worldPos4;
  gl_Position    = projection * viewPos;
  TexCoord       = aTexCoord;
  FogDist        = length(viewPos.xyz);

  vec3  worldN  = normalize(mat3(model) * localN);
  float diffuse = max(dot(worldN, -sunDirection), 0.0);
  // 0.6 keeps full sun-facing surfaces just over 1.0 (slight burnout,
  // the deliberately-poor-materials look) instead of washing them out.
  SunLight     = mix(vec3(0.0), sunColor * (diffuse * 0.6), lightingOn);
  AmbientLight = mix(vec3(1.0), vec3(ambientLight), lightingOn);

  // Point lights are evaluated PER FRAGMENT (world.frag.glsl): with the
  // city's huge ground triangles, per-vertex point light would smear one
  // lit vertex across a 100 m face. The fragment stage needs the world
  // position and normal.
  WorldPos  = worldPos4.xyz;
  WorldN    = worldN;
  ViewDepth = -viewPos.z;
  InstTintA = aInstTintA;
  InstTintB = aInstTintB;
  InstTintC = aInstTintC;
}
