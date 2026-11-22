#version 410
#pragma shader_stage(fragment)

// The pixel-art pass, first stage: what each pixel IS, not how it is lit.
// Drawn over the engine's own world vertex stage (positions, skinning,
// instancing), so an object stands exactly where a frame draws it. The
// colour uniforms are the ones OkItem already sends for every draw.

in vec2  TexCoord;
in vec3  WorldN;
in float ViewDepth;

uniform sampler2D texture0;
uniform bool      hasTexture;
uniform vec4      wireframeColor;  // the item's fill colour, untextured
uniform vec4      tintColor;       // the material's colour (base colour)
uniform float     pixelObjectId;   // 1..255, set per object by the pass

layout(location = 0) out vec4 outAlbedo;    // rgb colour, a = covered
layout(location = 1) out vec4 outNormalId;  // rgb normal, a = id / 255
layout(location = 2) out vec4 outDepth;     // r = distance from the eye

// A pixel of a sprite is covered or it is not: there is no half.
const float COVERAGE_THRESHOLD = 0.5;

void main() {
  // The base level, always: a palette atlas filtered through its
  // mipmaps bleeds each cell's colour into its neighbours'.
  vec4 color = hasTexture ? textureLod(texture0, TexCoord, 0.0) : wireframeColor;
  color *= tintColor;
  if (color.a < COVERAGE_THRESHOLD) {
    discard;
  }
  vec3 n = normalize(WorldN);
  if (!gl_FrontFacing) {
    n = -n;  // a back face seen is lit as the side it shows
  }
  outAlbedo   = vec4(color.rgb, 1.0);
  outNormalId = vec4(n * 0.5 + 0.5, pixelObjectId / 255.0);
  outDepth    = vec4(ViewDepth, 0.0, 0.0, 1.0);
}
