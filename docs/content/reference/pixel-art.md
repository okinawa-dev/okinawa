---
title: Pixel art
section: Reference
nav_order: 19
---

# Drawing items as pixel art

`OkPixelPass` draws objects into an `OkRenderTarget` the size of a sprite,
with what a hand-drawn sprite has: light cut into a few bands, a one-pixel
outline, a limited palette, and no antialiasing -- every pixel fully covered
or transparent.

```cpp
#include "okinawa/render/pixel_pass.hpp"

OkRenderTarget cell;
cell.resize(96, 80);

OkPixelPass           pass;      // owns GL objects: keep it, reuse it
OkPixelPass::Settings settings;  // 3 bands, outline from the palette
settings.palette   = OkPalette::fromImage(referenceRgba, width, height,
                                          OkPixelPass::DEFAULT_PALETTE_SIZE);
settings.depthEdge = modelHeight * 0.05f;

OkObject *objects[1] = {character};
pass.render(cell, view, projection, objects, 1, settings);
```

The objects go through the engine's world vertex stage, so a skinned,
instanced or parented item stands exactly where a frame would draw it. Its
colour is its own: texture, fill colour and material tint. Fog, shadows,
point lights and tint masks belong to a world and are not used.

## How the surfaces are drawn

- **Textures through a nearest sampler, at the base level.** While the
  surfaces are drawn a sampler object with nearest filtering is bound on
  unit 0, over whatever filter the texture itself has, and the shader reads
  mip level 0 (`textureLod(..., 0)`). A palette atlas (KayKit colours its
  models from a 1024 x 1024 one) is then read cell by cell: a pixel between
  two cells takes one of them, never their mix, and the mipmaps never
  average neighbours into a colour that is not in the atlas. An untextured
  material samples a 1 x 1 white texture the pass owns, never texture 0:
  the pass binds it before every object, and since a textured item binds
  texture 0 when it is done, an untextured item binds it again itself
  while the pass is on (`OkItem::getPassWhiteTexture()`), a child of a
  textured item included.
- **Every material solid.** The pass draws with `OkItem::setOpaquePass(true)`:
  a blended material goes in with blending off and depth writes on, because
  blending would mix the normal and object-id targets with their clear
  value. Coverage is cut at half alpha, so a blended material whose opacity
  (times its texture's alpha) is below 0.5 does not appear at all.
- **Both faces**, no culling: a face an exporter wound the other way round
  leaves no hole.
- **Nothing culled**: no frustum, whatever one was active.

`render` puts back everything it touched: framebuffer, viewport, program,
vertex array, the textures on units 0 to 2 and the sampler on unit 0, the
active unit, depth test, function and mask, blending, culling, scissor, the
wireframe switch, the opaque-pass switch, the frustum and the view the items
are sorted by. It can be called from inside another pass, a frame or a
preview.

## Settings

| Field | Default | Meaning |
|---|---|---|
| `keyDirection` | `(-0.40, -0.82, -0.41)` | The way the key light travels, in **world space** (not the camera's), any length. |
| `keyColor` | white | Its colour. |
| `ambient` | 0.35 | How bright the darkest band is. |
| `bands` | 3 | Steps the light is cut into; 1 is flat. |
| `outline` | on | The 1 px outline. |
| `interiorEdges` | on | Outline folds and objects meeting too; off draws the silhouette alone. |
| `outlineFromPalette` | on | Outline in the palette's darkest colour. |
| `reserveOutline` | off | Keep the palette's darkest colour for the outline alone (see below). |
| `thinKeepsColor` | off | A pixel with nothing on both sides is lit, not outline (see below). |
| `outlineColor` | `(0.08, 0.06, 0.10)` | The outline colour otherwise (snapped to the palette when there is one). |
| `depthEdge` | 0.1 | A step in depth (world units) that is an edge. |
| `palette` | empty | Colours allowed; empty keeps every colour. |
| `stage` | `Stage::FULL` | Where the pass stops (see Stages). |
| `onlyObject` | 0 | 0 keeps every object; otherwise only that object's pixels and the others' next to them (see Layers). |

A pixel is lit as `ambient + (1 - ambient) * band / (bands - 1)`, where the
band is the key light's lambert term cut into `bands` steps.

The light is in the world, where the objects stand: one pose rendered from
several view cameras (the four or eight directions of a sprite sheet) keeps
the light on the same side of the body. To keep it on the same side of the
screen instead, turn the direction with the camera. A key direction of zero
length, or one that is not a number, lights from the default direction.

### Stages

`Settings::stage` stops the pass part-way, to show how a sprite is made:
`Stage::LIT` is the key light and ambient as they fall (no bands, no
palette, no outline), `Stage::BANDS` cuts the light into `bands` steps,
`Stage::PALETTE` snaps every colour to the palette (keeping the outline's
reserved colour out of the fill, as the full pass does), and `Stage::FULL`,
the default, adds the outline.

### Layers

`Settings::onlyObject` keeps the pixels of one object alone (its index in
the list plus one) and leaves every other pixel empty, except the other
objects' pixels next to one of its own. Every object is still drawn, so
the ones in front hide it: a sword drawn with the body it is held by,
`onlyObject` the sword's, comes out as the sword the full render shows,
with a hole wherever the body is in front, and a one-pixel fringe of the
body round it, coloured as the full render colours it.

The fringe is there because the outline goes on the far side of an edge:
where the sword is in front, the line is on the body's pixels, and where
it is behind, the body's pixels have no line that the body drawn alone
would give them (a silhouette). Laid over the body drawn alone (the
layer's pixels wherever it has any), the layer gives the full render
pixel for pixel, with every edge outlined or the silhouette alone, and
can be swapped for another weapon's layer. Only the objects drawn in the
layer's render take part: two layers drawn each with the body alone and
laid over it miss whatever one hides of the other, or their line.

## The outline

Drawn **inside the silhouette**, so a sprite never grows past its cell and
the outline is itself one of the silhouette's pixels. A covered pixel is
outline when one of its four neighbours is empty (or outside the target),
belongs to another object nearer the eye (on a tie the lower id wins), or
belongs to the same object and is nearer by more than `depthEdge`. The line
lands on the far side of every edge, so the nearer shape keeps all its
pixels. Objects are told apart by their place in the list given to `render`
(up to 255; an object's children share its id).

With `interiorEdges` off only the first rule is kept: a pixel is outline when
a neighbour is empty or outside the target, and folds and objects meeting
are left to the light. An arm in front of the body then keeps its lit
pixels instead of being drawn around, which at sprite sizes can be most of
the arm.

Two switches, both off by default, help with dark or thin models:

- `reserveOutline`: with `outline` and `outlineFromPalette` on and a
  palette of two colours or more, the darkest colour is kept for the
  outline and the fill snaps to the nearest of the others. Without it a
  dark surface can land on the outline's own colour and merge with it.
- `thinKeepsColor`: a covered pixel whose neighbours are both empty, left
  and right or above and below, is a feature one pixel wide (a cape seen
  edge on). It is all silhouette, so it would be drawn entirely as
  outline, a dark streak; with this on it is lit like the inside. Edges
  against other objects or folds are not drawn on such pixels either.

## Palettes

`OkPalette` holds up to 64 colours (`OkPalette::MAX_COLORS`). `nearest` and
`darkest` answer the obvious questions with the same arithmetic the shader
uses. `fromImage` takes the opaque pixels of an image (alpha 128 or more)
and returns them exactly when there are few enough, or cuts them down by
median cut, the same way for the same pixels every time.

## Capturing the result

A pass draws into an `OkRenderTarget`; give the target a name (`setName`) and
an agent can look at it with the MCP `view_target` tool. The engine registers
no pixel-art tools of its own: what to render, and when, is the
application's.
