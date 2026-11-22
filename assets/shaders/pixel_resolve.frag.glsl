#version 410
#pragma shader_stage(fragment)

// The pixel-art pass, second stage: light, outline and palette, one
// pixel of the target at a time, from what the first stage left. Every
// pixel comes out fully covered or empty.

uniform sampler2D albedoTex;    // rgb surface colour, a = covered
uniform sampler2D normalIdTex;  // rgb normal * 0.5 + 0.5, a = id / 255
uniform sampler2D depthTex;     // r = distance from the eye

// World space, like the normals the surface stage wrote: the light stays
// on the body whichever way the camera looks at it.
uniform vec3  keyDirection;  // the way the key light travels
uniform vec3  keyColor;
uniform float ambient;       // how bright the darkest band is, 0..1
uniform int   bands;         // how many steps the light is cut into

uniform int   outlineOn;
uniform int   interiorEdges;  // 0: the silhouette alone is outlined
uniform vec3  outlineColor;
uniform float depthEdge;     // a step in depth beyond this is an edge
uniform int   outlineIndex;  // palette colour kept for the outline, -1 none
uniform int   thinKeepsColor;  // 1: a pixel empty on both sides is lit
// 0 lit, 1 bands, 2 palette, 3 full (OkPixelPass::Stage's values). Set
// on every draw: left unset it is 0 and the pass would stop at the light.
uniform int   stage;
// 0 keeps every object; otherwise only this object's pixels (its id) and
// the others' next to them.
uniform int   onlyObject;

const int    MAX_PALETTE = 64;  // OkPalette::MAX_COLORS
uniform vec3 palette[MAX_PALETTE];
uniform int  paletteSize;       // 0 keeps the colours as they come

out vec4 FragColor;

bool coveredAt(ivec2 p, ivec2 size) {
  if (p.x < 0 || p.y < 0 || p.x >= size.x || p.y >= size.y) {
    return false;  // past the edge counts as empty
  }
  return texelFetch(albedoTex, p, 0).a > 0.5;
}

// Whether pixel p is covered by object `object` (its id).
bool isObject(ivec2 p, ivec2 size, int object) {
  if (!coveredAt(p, size)) {
    return false;
  }
  float id = texelFetch(normalIdTex, p, 0).a;
  return abs(id * 255.0 - float(object)) <= 0.5;
}

// Whether pixel p, of object `id` at `depth`, is on an edge against its
// neighbour q. The outline goes on the far side of every edge, so the
// nearer shape keeps all its pixels.
bool edgeAgainst(ivec2 q, ivec2 size, float id, float depth) {
  if (!coveredAt(q, size)) {
    return true;  // the silhouette
  }
  if (interiorEdges == 0) {
    return false;  // folds and objects meeting are not drawn
  }
  float qid   = texelFetch(normalIdTex, q, 0).a;
  float qdepth = texelFetch(depthTex, q, 0).r;
  if (abs(qid - id) > 0.5 / 255.0) {
    // Another object: the one behind takes the line; on a tie, the
    // higher id.
    return qdepth < depth || (qdepth == depth && qid < id);
  }
  return depth - qdepth > depthEdge;  // a fold of the same object
}

// The nearest palette colour to c, leaving out index `skip` (-1 none).
vec3 quantize(vec3 c, int skip) {
  if (paletteSize <= 0) {
    return c;
  }
  int   best     = 0;
  float bestDist = 1.0e9;
  for (int i = 0; i < MAX_PALETTE; i++) {
    if (i >= paletteSize) {
      break;
    }
    if (i == skip) {
      continue;
    }
    vec3  d    = c - palette[i];
    float dist = dot(d, d);
    if (dist < bestDist) {  // ties keep the lower index, like OkPalette
      bestDist = dist;
      best     = i;
    }
  }
  return palette[best];
}

void main() {
  ivec2 size = textureSize(albedoTex, 0);
  ivec2 p    = ivec2(gl_FragCoord.xy);
  if (!coveredAt(p, size)) {
    FragColor = vec4(0.0);
    return;
  }
  float id    = texelFetch(normalIdTex, p, 0).a;
  float depth = texelFetch(depthTex, p, 0).r;
  // One object's layer: the others' pixels are left empty, after they
  // have hidden whatever of it is behind them, except those next to one
  // of its pixels. Those keep the colour the full render gives them (the
  // line where the two meet, on whichever side it falls, or no line), so
  // the layer laid over the rest drawn without it is the full render.
  if (onlyObject > 0 && !isObject(p, size, onlyObject) &&
      !isObject(p + ivec2(1, 0), size, onlyObject) &&
      !isObject(p + ivec2(-1, 0), size, onlyObject) &&
      !isObject(p + ivec2(0, 1), size, onlyObject) &&
      !isObject(p + ivec2(0, -1), size, onlyObject)) {
    FragColor = vec4(0.0);
    return;
  }
  // Nothing on both sides, one way or the other: a feature one pixel
  // wide, all silhouette.
  bool thin = (!coveredAt(p + ivec2(1, 0), size) &&
               !coveredAt(p + ivec2(-1, 0), size)) ||
              (!coveredAt(p + ivec2(0, 1), size) &&
               !coveredAt(p + ivec2(0, -1), size));
  // The outline is the last stage.
  if (stage >= 3 && outlineOn == 1 && !(thin && thinKeepsColor == 1) &&
      (edgeAgainst(p + ivec2(1, 0), size, id, depth) ||
       edgeAgainst(p + ivec2(-1, 0), size, id, depth) ||
       edgeAgainst(p + ivec2(0, 1), size, id, depth) ||
       edgeAgainst(p + ivec2(0, -1), size, id, depth))) {
    FragColor = vec4(quantize(outlineColor, -1), 1.0);
    return;
  }
  vec3  albedo  = texelFetch(albedoTex, p, 0).rgb;
  vec3  n       = normalize(texelFetch(normalIdTex, p, 0).rgb * 2.0 - 1.0);
  float lambert = clamp(dot(n, -normalize(keyDirection)), 0.0, 1.0);
  // Lit: the light as it falls. From the bands on, cut into steps.
  float shade   = stage == 0 ? lambert : 1.0;
  if (stage >= 1 && bands > 1) {
    float level = min(floor(lambert * float(bands)), float(bands - 1));
    shade       = level / float(bands - 1);
  }
  vec3 light  = vec3(ambient) + (1.0 - ambient) * shade * keyColor;
  vec3 colour = albedo * light;
  // The palette from its stage on.
  FragColor = vec4(stage >= 2 ? quantize(colour, outlineIndex) : colour, 1.0);
}
