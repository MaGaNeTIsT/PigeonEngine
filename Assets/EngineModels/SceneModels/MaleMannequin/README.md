# Male Mannequin CC0 animation sources

This folder is the animation source for the CC0 Male Mannequin review content. All
files are registered through `Assets/AssetSources.json`; the importer consumes the
GLB directly, so no generated `.PAsset` belongs in this folder.

## Sources and licenses

- `Male mannequin-*.glb` (Movement, Combat, ActionAndInteractions, JumpAndTraversal,
  CreatureMovement, RestPoseAndIdles, Other, EmotesAndReactions): Quaternius
  Universal Animation Library, CC0 1.0. See `License.txt`.
- `Male mannequin-Poses.glb`: MakeHuman system poses retargeted onto the same
  Quaternius UAL skeleton, CC0 1.0. Per-pose provenance (source URL, author,
  archive hash) is recorded in `MakeHumanPoses.json`.

`License.txt` and `MakeHumanPoses.json` are the audit record for the source data;
do not replace them with a generic license note.

## Shared rig

All nine GLBs contain the same 70-node / 65-joint Y-up skeleton (`root`, `pelvis`,
`spine_01..03`, `neck_01`, `Head`, clavicles/arms/hands/fingers, thighs/calves/feet/
balls), two skinned meshes (`Mannequin_1`, `Mannequin_2`) and no textures. The
imported skeleton asset is `MaleMannequin_Skeleton`; animation clips bind by bone
name. In component space the raw skeletal rig faces `-Z` (left on `+X`); use
`PSkeletalMeshComponent::GetAnimationForwardVector()` when converting gameplay
forward intent into animation-local Motion Matching input.

The GLB is authored in metres (about 1.83 units tall), while the engine levels use
centimetres. The Demo/AnimationDemo skeletal components therefore carry a uniform
scale of `100`, and `EAnimInstance::ApplyRootMotionDelta` multiplies the authored
delta by the component world scale so root-motion travel stays consistent with the
rendered mesh. Editor preview auto-framing hides this difference; a raw scale of 1
makes the character effectively invisible in a normal level.

## Clip layout

Each GLB is imported as one multi-clip animation asset with its authored clip names:

| Asset | Source file | Clips |
|---|---|---:|
| `MaleMannequin_Movement` | `Male mannequin-Movement.glb` | 59 |
| `MaleMannequin_Combat` | `Male mannequin-Combat.glb` | 70 |
| `MaleMannequin_ActionAndInteractions` | `Male mannequin-ActionAndIneractions.glb` | 42 |
| `MaleMannequin_JumpAndTraversal` | `Male mannequin-JumpAndTraversal.glb` | 36 |
| `MaleMannequin_CreatureMovement` | `Male mannequin-Creature Movement.glb` | 20 |
| `MaleMannequin_RestPoseAndIdles` | `Male mannequin-RestPoseAndIdles.glb` | 17 |
| `MaleMannequin_Other` | `Male mannequin-Other.glb` | 10 |
| `MaleMannequin_EmotesAndReactions` | `Male mannequin-EmotesAndReactions.glb` | 6 |
| `MaleMannequin_Poses` | `Male mannequin-Poses.glb` | 99 |

The source filename `ActionAndIneractions.glb` keeps its original spelling; the
output asset uses the corrected name.

## Root motion

The authored `root` node is constant in every clip. Clips named `... Root Motion`
carry their translation/rotation on `pelvis`. Each source that contains them has a
`.rootmotion.json` sidecar next to the `.glb` (`Male mannequin-Movement.rootmotion.json`,
`Male mannequin-Combat.rootmotion.json`, `Male mannequin-JumpAndTraversal.rootmotion.json`).
The sidecar enables a per-clip root motion profile with source bone `pelvis`,
`GroundPlane` translation and `Yaw` rotation around component `+Y`; in-place clips are
not listed and stay root-motion disabled. The importer stores this profile in the clip
PAsset. Do not assume `root` carries the displacement, and do not enable root motion on
in-place clips because their pelvis sway/bob is authored pose motion.
