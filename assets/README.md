# Asset library

## Concept studies

| Study | Files | Status |
| --- | --- | --- |
| [Timber Wolf study 01](concepts/timberwolf-study-01/) | [Image](concepts/timberwolf-study-01/concept.png), [modeling brief](concepts/timberwolf-study-01/MODELING-BRIEF.txt), [generation prompt](concepts/timberwolf-study-01/GENERATION-PROMPT.txt) | Appearance and modeling reference for the playable Timber Wolf. The current chassis uses posed, section-tagged hit geometry. |

![Timber Wolf proportion study](concepts/timberwolf-study-01/concept.png)

The modeling brief contains the component breakdown, editable dimensions, joint
and damage-region guidance, acceptance criteria, and researched sourcing options.
The prompt records how the concept image was generated with the built-in image tool.

The playable Timber Wolf has an articulated lower chassis, independent torso and weapon arms, and measured firing tips for the fitted loadout. The Blender file includes the reference sheet and the gameplay volumes. [Blender scene](../ArtSource/Chassis/TimberWolf.blend) · [glTF model](../ArtSource/Chassis/Switchyard.glb) · [Chassis layout](../Source/MechPrototype/ChassisModel.h) · [In-game preview](previews/timberwolf-range.jpg)

## Workflow

1. Use a concept study to agree on silhouette and visual direction.
2. Build an editable 3D blockout with separate components and deliberate pivots.
3. Define and validate hit geometry independently of visual detail.
4. Add a rig, movement checks, materials, and engine exports after the blockout
   and component-hit behavior have been reviewed.

Keep each study's image, prompt, and brief together in a versioned folder under
`concepts/`. Preserve earlier studies when iterating. Add source meshes, exports,
and textures in appropriately named folders when those deliverables exist.

The concept sheet has view inconsistencies documented in its modeling brief. The runtime uses separate chassis measurements, fitted mount transforms and posed surface geometry. The proposed cross-chassis hitbox balance study comes after more mechs are imported. [Runtime mounts](../Source/MechPrototype/TimberWolfMounts.h) · [Master TODO](../MASTER_TODO.MD.txt)
