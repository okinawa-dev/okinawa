---
title: Models
section: Reference
nav_order: 4
---

# Loading 3D models

Okinawa loads 3D models from files into an `OkItem` you can add to a scene:
**Wavefront OBJ** through `OkWavefrontImporter`, and **glTF 2.0** (`.gltf`
with its buffers, or `.glb`) through `OkGltfImporter`, which also reads
skins (see [Animation](/reference/animation.html)).

## OkWavefrontImporter

```cpp
#include "okinawa/importers/wavefront.hpp"

OkItem *model = OkWavefrontImporter::importFile("assets/car.obj");
if (model) {
  scene->addObject(model);
}
```

`importFile` returns a newly allocated `OkItem` (the scene takes ownership when
you add it), or `nullptr` if the file cannot be opened or parsed. The item name
is derived from the file name (without path or extension).

## What the OBJ parser reads

- `v x y z` — vertex positions.
- `vt u v` — texture coordinates.
- `vn x y z` — vertex normals.
- `f ...` — faces. Each corner may be written `v`, `v/vt`, `v//vn` or
  `v/vt/vn`, and an index may be negative, counting backwards from the end of
  what has been read so far. A corner naming something the file does not hold
  is dropped rather than read past the end. Faces with more than three corners
  are triangulated (triangle fan).
- If the file contains `vn` lines, the model is built with the normals it
  carries (8 floats per vertex: position, UV, normal). With `vt` but no `vn`
  it is built with 5 floats per vertex and **the normals are computed from the
  winding of the triangles**. With neither it is built from positions alone.

That last point is worth pausing on. A mesh with no normals of its own is lit
by the direction its triangles are wound in, which is a second thing an
exporter has to get right and which nothing complains about when it is wrong:
a model wound inward is not invisible, it is lit from the wrong side — the
undersides bright and everything facing the sky dark. Authoring normals is how
a model says what it means instead of implying it.

Other directives (`o`, `usemtl`, `mtllib`, comments) are ignored. In
particular the importer does **not** read the companion `.mtl`, so it does not
assign a texture: load and apply textures yourself (see
[Textures](/reference/textures.html)).

## Applying a texture to a loaded model

```cpp
OkItem *model = OkWavefrontImporter::importFile("assets/floor.obj");
if (model) {
  model->loadTextureFromFile("assets/floor.png");  // see Textures
  scene->addObject(model);
}
```

Position, scale and orient it like any other `OkItem` (`setPosition`,
`setScaling`, `setRotation`); render it as a wireframe with
`setWireframe(true)`. See [Items](/reference/items.html).

## Reading a model without building one

`importFile` hands back a finished `OkItem`, which is what an application
usually wants -- and also a GPU object it may not have asked for. A tool that
wants to measure a model, draw it in a panel it renders itself, or pass its
triangles to something else can read the numbers alone:

```cpp
std::vector<float>        vertices;   // three floats per vertex: x, y, z
std::vector<unsigned int> indices;    // one per corner, three to a face
if (OkWavefrontImporter::parseGeometry("assets/table.obj", vertices, indices)) {
  // ...
}
```

Nothing is uploaded and nothing is allocated on the graphics card, so this is
safe to call from a worker thread.

A face corner may be written as `v`, `v/vt`, `v//vn` or `v/vt/vn`; all four are
read, and a polygon of more than three corners is triangulated as a fan.

Two more readers sit beside it, for callers that want the model drawn rather
than measured:

```cpp
// x, y, z, u, v -- the layout OkItem and OkInstancedItem take.
OkWavefrontImporter::parseMesh("assets/table.obj", vertices, indices);

// x, y, z, u, v, nx, ny, nz -- with the normals the file carries. Returns
// false when the file has none, since there is then nothing this adds.
OkWavefrontImporter::parseMeshWithNormals("assets/table.obj", vertices,
                                          indices);
```

## OkGltfImporter

```cpp
#include "okinawa/importers/gltf.hpp"

OkGltfImporter::Result result;
if (!OkGltfImporter::importFile("assets/hero.glb", &result)) {
  OkLogger::error("Game", result.error);
} else {
  scene->addObject(result.item);           // the caller owns it
  for (size_t i = 0; i < result.unsupported.size(); i++) {
    OkLogger::warning("Game", result.unsupported[i]);
  }
}
```

A file becomes **one item** with a material range per primitive. What is read:

- Triangle lists, strips and fans, with positions, normals (computed from
  the winding when absent), the first texture coordinate set, indices.
  Quantized attributes (`KHR_mesh_quantization`) are read like any other.
- Materials as base colour: `baseColorFactor` (linear in the file, turned
  into the engine's sRGB by `OkGltfImporter::linearToSrgb`) and
  `baseColorTexture`. `alphaMode` `MASK` is a cutout (at 0.5), `BLEND` is
  seen through.
- Skins: the item is then an `OkSkinnedItem`. Skins over the same joints are
  merged into one skeleton; tip nodes under joints (`Head_end`) become bones
  with no weights; meshes hung under a joint are weighted to it and move with
  it. The skeleton rests in the **bind pose** (the inverse bind matrices), in
  the scene's space: whatever turned or scaled the armature is inside its
  root bones. A skin may write its vertices and inverse binds in the scene
  or in the mesh node's own space; the importer finds which from the skin's
  root joint (`nodeWorld(root) * IBM(root)`), and so **assumes the root
  joint stands at its bind pose in the node tree** -- true of the exporters
  tried (FBX2glTF, KayKit). The pose the file's nodes stand in comes back as
  `result.nodePose`.
- Unskinned meshes are baked where their nodes put them.

### Images

The importer decodes every image itself (PNG or JPEG, through stb_image),
whether it lives in the buffer -- every image of a `.glb` -- or in a file
beside a `.gltf` (a relative or `file://` URI, percent-escapes decoded), and
puts it in the texture cache under a **versioned name**: the file's
canonical path (one spelling shared by every other), the image's place in
it, and a stamp of what it held -- the file's write time and size and an
FNV-1a fingerprint of the image bytes. A model exported again under the same
name is therefore read again rather than drawn with the pixels cached the
first time, and an item imported earlier keeps the image it was imported
with. `OkItem::getRangeTextureName(range)` returns the name a range is drawn
from. Images embedded as data URIs are not read (use a `.glb`, or a file
beside the `.gltf`).

### Animations

The animations of a skinned file come back in `result.animations`, in the
file's order, each an `OkClip` of the item's skeleton that places every bone
in every frame:

```cpp
OkGltfImporter::Result result;
OkGltfImporter::importFile("assets/adventurer.glb", &result);   // 30 fps
int idle = result.findAnimation("Idle");   // or "CharacterArmature|Idle"
animator.play(&result.animations[idle].clip, true, 0.25f);
```

The name drops the armature prefix exporters add (`CharacterArmature|Idle`
is `Idle`; `sourceName` keeps the file's), and an unnamed one is
`animation N`. Translation and rotation keys -- LINEAR, STEP and
CUBICSPLINE -- are evaluated over the node tree and every bone read back
the way `result.nodePose` is, so keys on an armature above the skeleton move
its root. Frames go from the first key to the last at the rate asked
(`importFile(path, &result, fps)`, 30 by default) or a little over it, so
that a whole number of frames lasts exactly as long as the animation. The
clips do not loop: a cycle exported from a DCC tool ends on the pose it
starts with, so play it looped with `OkAnimator` or `sampleFor(..., true,
...)`. Scale keys, morph weight keys and keys on nodes outside the skeleton
are listed, not read; a file without a skin lists its animations as
ignored.

### What is not read

What is not read is **listed** in `result.unsupported`, one line per kind:
animations of a file without a skin, scale and morph weight keys, cameras, lights, scenes other than the default, morph targets,
points and lines, more than four influences per vertex, texture coordinate
sets after the first, vertex colours and custom attributes, metallic and
roughness (except a plain colour: fully rough, no metallic-roughness
texture, metallic 1 as glTF's default or 0 as `OkGltfExporter` writes it)
and every other PBR input, double sides, sampler settings,
texture transforms, alpha cutoffs other than 0.5, data-URI images,
extensions.

Required extensions follow one rule: a file that **requires** an extension
that changes what the buffers or images hold -- `EXT_meshopt_compression`,
`KHR_draco_mesh_compression`, any other `*_compression`,
`KHR_texture_basisu`, `EXT_texture_webp`, `EXT_texture_avif` -- is refused,
since read without it the data would come in wrong or empty. Any other
required extension (texture transforms, material or light extensions) only
changes how the file is drawn: it is listed and the file is imported
without it. Extensions that are only used are listed as ignored.

The import fails, with `result.error`, only when nothing can be drawn: the
file does not read or validate, its buffers cannot be loaded, it requires a
data extension, it holds no triangles, or its skeleton has more than 128
bones.

The importer creates GL objects: call it on the loop thread.

## OkGltfExporter

```cpp
#include "okinawa/exporters/gltf.hpp"
```

Writes a model as one `.glb`: a mesh node with a primitive per material
(positions, normals, indices, a base colour) and, when the model has a
skeleton, a node per bone and a skin over them, bound at the skeleton's
rest pose unless `inverseBind` says otherwise. Colours are given in sRGB
and written linear, as glTF wants them; `OkGltfImporter` reads them back
within 1/255. Materials are written non-metallic and fully rough (a plain
diffuse colour, as other tools should show it), which the importer reads as
the plain colour it is, with nothing listed under `unsupported`. A base
colour whose alpha is below 1 is written with `alphaMode` `BLEND`, so it
imports blended.

What is written is checked first, and `error` names the primitive and
vertex at fault: positions, normals and weights must be finite, normals
must have a length that a float holds (they are written unit length),
weights must not be negative, must not all be 0 and must add up to what a
float holds (each vertex's are written normalised to add up to 1), and
every inverse bind matrix must be finite (and there are none without a
skeleton). Bones need no
check, since `OkSkeleton::addBone` refuses what is not finite and keeps
rotations unit length. The skin names its `skeleton` root only when the
skeleton has exactly one root bone.

```cpp
OkGltfExporter::Model model;
model.name     = "Body";
model.skeleton = skeleton;            // empty: a plain mesh
OkGltfExporter::Primitive skin;
skin.positions = {...};               // x, y, z a vertex
skin.normals   = {...};
skin.indices   = {...};               // three a triangle
skin.joints    = {...};               // four bone indices a vertex
skin.weights   = {...};               // four weights a vertex
skin.baseColor = {0.88f, 0.67f, 0.54f, 1.0f};
model.primitives.push_back(skin);
std::string error;
if (!OkGltfExporter::writeGlb(model, "body.glb", &error)) { ... }
```

`model.generator` is written as the file's `asset.generator` (empty
writes `okinawa OkGltfExporter`): a tool that must recognise its own files
later, before overwriting one, can name itself there. `model.extras`
(name to text) is written as `asset.extras` when not empty: what the tool
wants to read back from its own file, such as what the file was made from.

`toGlb` gives the bytes instead of writing them. It builds bytes only and
touches no GL, so it can run in a job.
