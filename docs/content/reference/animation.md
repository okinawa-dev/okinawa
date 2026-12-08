---
title: Animation
section: Reference
nav_order: 18
---

# Skeletons, clips and skinned items

Three plain types describe a moving body, and one item draws it:

- `OkSkeleton` -- bones with a parent and a rest transform.
- `OkPose` -- how every bone stands at one instant.
- `OkClip` -- frames over time, sampled into poses.
- `OkSkinnedItem` -- a mesh whose vertices follow the bones.

The first three touch no GL: build, sample, load and save them from a job.

## Skeletons and poses

```cpp
#include "okinawa/animation/skeleton.hpp"

OkSkeleton skeleton;
glm::quat  still = OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);  // x y z w
int pelvis = skeleton.addBone("pelvis", -1, glm::vec3(0, 1, 0), still);
int neck   = skeleton.addBone("neck", pelvis, glm::vec3(0, 0.5f, 0), still);

OkPose pose = skeleton.restPose();
pose.rotations[neck] = glm::angleAxis(0.3f, glm::vec3(1, 0, 0));
std::vector<glm::mat4> world;
skeleton.worldTransforms(pose, &world);   // world[neck][3] is where it is
```

Bones are added parents first; `addBone` returns -1 for an empty or repeated
name, a parent that is not an earlier bone, a zero rotation, a zero scale, or
a value that is not finite. A bone's world
transform is its parent's times `T(translation) * R(rotation) * S(rest scale)`.
A pose carries a local translation and rotation for **every** bone: most rigs
only turn bones, but some hang the feet from the root and move them, and the
pose has to be able to say so. The scale is the skeleton's.

Quaternions are `glm::quat`. Build them with `OkSkeleton::makeQuat(x, y, z, w)`:
glm's own constructor takes `w` first, and the files take it last.
`OkSkeleton::compose` and `decompose` go between a matrix and its
translation, rotation and scale.

### okinawa-skeleton

```json
{ "format": "okinawa-skeleton", "version": 1,
  "bones": [ { "name": "pelvis", "parent": null,
               "translation": [0, 1, 0], "rotation": [0, 0, 0, 1],
               "scale": [1, 1, 1] },
             { "name": "neck", "parent": "pelvis",
               "translation": [0, 0.5, 0], "rotation": [0, 0, 0, 1] } ] }
```

`toJson` / `fromJson` and `save` / `load`. A parent names an earlier bone;
`scale` may be left out. A document that does not read is refused with a
message naming the bone and field, and the skeleton is left as it was.

## Clips

```cpp
#include "okinawa/animation/clip.hpp"

OkClip clip;
clip.setBoneNames(names);       // the first is the root
clip.setFps(12.0f);
clip.setLoop(true);
clip.addFrame(rootPosition, rotations);   // one rotation per name
...
OkPose pose;
clip.sampleFor(skeleton, seconds, &pose);
```

A frame is the root's translation and every named bone's rotation. Sampling
interpolates the root linearly and the rotations along the shorter arc. A
looping clip of N frames lasts N / fps and goes from its last frame back to
its first; one that does not loop lasts (N - 1) / fps and holds its ends.
`sampleFor` maps the clip onto any skeleton by bone name, starting from the
skeleton's rest pose, so bones the clip does not name stay at rest.

A clip can also place **every** bone: `addFrame(translations, rotations)`
takes one translation and one rotation per bone, and `hasTranslations()` is
then true. Rigs that hang the feet or pole targets from the root move them
by translation, so clips imported from glTF are of this kind. Every frame of
a clip is of one kind. `sampleFor(skeleton, time, loop, &pose)` plays a clip
looped or held whatever its own loop flag: looped, the time wraps over
`getDuration()`; held, it stops on the first and last frames.

### Blending and the animator

```cpp
#include "okinawa/animation/animator.hpp"

OkSkeleton::blend(from, to, 0.3f, &pose);  // 30 % of the way

OkAnimator animator;
animator.setSkeleton(item->getSkeleton());
animator.play(&idle, true, 0.0f);        // looped, no fade
animator.play(&wave, false, 0.25f);      // held at its end, 0.25 s fade
animator.update(dt);
animator.getPose(&pose);
item->setPose(pose);
```

`OkSkeleton::blend` mixes two poses bone by bone: translations in a straight
line, rotations along the shorter arc. `OkAnimator` plays one clip at a time
and crossfades to the next: the clip it fades from keeps playing under the
new one, and a clip started in the middle of a fade fades from the pose
showing at that moment, so nothing jumps. It does not own the clips.

### okinawa-clip

```json
{ "format": "okinawa-clip", "version": 1, "fps": 12, "loop": true,
  "frameCount": 2, "bones": ["pelvis", "neck"],
  "frames": [ { "root": [0, 1, 0], "rotations": [[0, 0, 0, 1], [0, 0, 0, 1]] },
              { "root": [0, 1.02, 0], "rotations": [[0, 0, 0, 1], [0.1, 0, 0, 0.995]] } ] }
```

`frameCount` may be left out; when present it must match the frames. A clip
that places every bone is written as version 2, whose frames carry
`"translations": [[x, y, z], ...]` (one per bone, the first the root's)
instead of `"root"`; a clip that moves only its root is still version 1.

## Skinned items

```cpp
#include "okinawa/item/skinned_item.hpp"

OkSkinnedItem *body = new OkSkinnedItem("body");
body->setSkeleton(skeleton);                 // binds at the rest pose
body->addSkinnedMesh(vertices, floatCount, indices, indexCount,
                     "assets/body.png", 8, joints4, weights4);
body->upload();                              // OkItem's own upload
body->setPose(pose);                         // every frame it moves
```

Each vertex follows up to four bones; joints and weights come four per
vertex, weights are normalised, and a vertex with no weight is not moved (a
rigid piece added with `addMesh` is such a piece). The skin matrix of a bone
is its posed world transform times its inverse bind matrix -- the inverse of
where it stood when the mesh was modelled. `setSkeleton` takes the rest pose
as the bind pose; `setInverseBindMatrices` gives them explicitly (the glTF
importer does). Up to 128 bones (`OkSkinnedItem::MAX_BONES`).

There is no upload of its own to remember: the item is uploaded with
`OkItem::upload()` like any other. Every time an item makes itself a new
vertex array (`upload`, `updateVertexData`) it calls the virtual hook
`_onVertexArrayCreated()`, and the skinned item uses it to point its joints
and weights in the new array -- GL often hands the new array the old one's
name, so comparing names could not tell.

Skinning runs in the engine's own vertex stages (`world.vert.glsl` and
`shadow.vert.glsl`): the item points its joints and weights at attribute
locations 8 and 9 and sends `skinMatrices[]` around its draw, so a skinned
item is lit, textured, tinted, previewed and shadowed like any other.
`skinPositions` works the same sum out on the CPU, for measuring a posed mesh
without drawing it (`skinPoint` for one vertex). Both round a joint to the
nearest bone and clamp it into range, the CPU to the matrices it is given, so
the two never disagree about a vertex. The bounding sphere is the bind pose's.

For a tool that reads the mesh back without a copy of its own, an item
exposes what it stores: `getVertexData()` (eight floats a vertex,
`getVertexFloatCount()` of them), `getIndexData()` (`getIndexCount()`
indices) and `getRangeTextureName(range)`, the texture-cache name a material
range is drawn from.

### Objects on bones

```cpp
body->attachToBone(sword, "handslot.r", false);
```

The object becomes a child of the item placed by the bone's transform, and
follows it on every `setPose`. `false` drops the bone's scale, so a prop
modelled in scene units keeps its size on a rig whose bones carry an
armature's scale. The object is not owned. `detachFromBone` puts it back on
its own position, rotation and scale.

Any `OkObject` can be placed by a matrix this way: `setLocalMatrix` /
`clearLocalMatrix`, and `isPlacedByMatrix()` says whether the object or one
of its ancestors is. While a matrix is set its position, rotation and scale
are kept but not read.

### Where an object is

`getPosition()` and `getRotation()` answer in world coordinates, and the
answer is the matrix the object is drawn with (`getTransformMatrix()`,
parent times child): the position is its column 3, the rotation its basis
with the scale taken out, read back as Euler angles by
`OkRotation::fromMatrix`. That holds for any parent -- turned, scaled or
placed by a matrix -- so a prop on a bone, or a camera on a rig, reports
where it is drawn. An object with no parent and no matrix answers with its
own position and angles, unchanged. The rotation of a matrix with shear (a
non-uniform scale under a turned parent) is the nearest pure rotation, and a
mirror is dropped: Euler angles cannot hold either.

`setPosition`, `setRotation` and `move` stay local. Their world
counterparts take a world value back through the parent:
`setWorldPosition` through the inverse of the parent's whole transform,
`setWorldRotation` through the parent's world rotation, and
`moveInWorld(dx, dy, dz)` moves `getPosition()` by exactly that much.
Unparented, each is its local twin, to the bit. `setWorldRotation` is exact
under a chain scaled alike on every axis; under an uneven scale the drawn
axes are sheared and only approximately the ones asked for. On an object
placed by its own matrix they set the values the matrix hides, as the local
setters do.

What reads a world value and writes one back uses them: a camera's
`look()` (yaw and pitch worked in the world, roll kept), the inspection
camera's zoom, pan, orbit and view distance, the spectator camera's flight,
the ground and pan controllers' steps and facing, a billboard's facing and
camera offset, the following cameras' placement (third-person, top-down and
fixed: each puts itself where it would be unparented), the skybox's dome and
sun disc (never parented today: the skybox owns them and keeps them out of
any tree, so for them world and local are the same), and the MCP `view`
tool's `x`, `y`, `z`. So a camera on a
turned rig turns the way the mouse says, and a view passed back to `view`
is the same view. `look()` on a camera placed by a local matrix logs a
warning and does nothing: its angles are not read.
