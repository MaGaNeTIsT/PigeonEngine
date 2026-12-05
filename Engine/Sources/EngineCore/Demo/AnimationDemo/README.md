# Animation Demo

The review level is `Assets/Levels/AnimationDemo.PLevel`. Open it from the editor Level
panel, or launch with:

```bash
PIGEON_START_LEVEL=AnimationDemo ./PigeonEngine.exe
```

The `Animation Demo` window opens on the first tick. It lists the feature probes; the same
selection is driven by the keyboard:

| Input | Action |
|---|---|
| `1`..`9`, `0` | select one of the first ten probes |
| `Tab` | next probe (cycles all probes) |
| Probe combo / Prev / Next | select any probe by its full label |
| `Space` | feature action (switch clip, hit, play montage, ...) |
| Up/Down | primary value (speed/weight/blend X) |
| Left/Right | secondary value (blend Y/aim) |
| PageUp/PageDown | additive weight |
| `P` | pause/resume the selected feature |
| `R` | reset the selected feature |
| `F9` | toggle the 150-character stress crowd |

The window defaults to `680x820` and keeps the probe selector at the top. Stress controls and
runtime diagnostics are collapsible below the selected probe. If a persisted ImGui layout is too
narrow or off-screen, the panel shows `Reset window size`; an undocked panel is also clamped back
into the main viewport. Selecting the director or a probe in the World Details panel exposes an
`Animation Demo` section with an `Open Animation Demo` shortcut. The window remains a global
editor review surface (not a level-owned component), because the probe collection, keyboard focus
and docking/persistence are managed by `EEditorWindowRegistry`.

## Features

| # | Actor | What it shows |
|---|---|---|
| 1 | `AnimDemo_ClipSwitch` | clip A/B/C playback with crossfade; auto toggles every 2s |
| 2 | `AnimDemo_Locomotion` | speed-driven idle/walk/run clip switching and play rate |
| 3 | `AnimDemo_StateMachine` | `Boss_StateMachine` parameters, Idle/IdleAlt/Hit transitions; Hit uses a clip from another animation asset |
| 4 | `AnimDemo_BlendSpace` | `Boss_HitBlendSpace` 2D hit reaction blending |
| 5 | `AnimDemo_AnimGraph` | `Boss_AnimGraph` HitWeight/HitX/HitY/aim parameters, plus `CurveYaw` driven by the idle breath curve |
| 6 | `AnimDemo_Montage` | `Boss_AnimationDemo_Montage` sections with crossfades + slot notifies; `AttackPower` curve and the last gameplay event are shown |
| 7 | `AnimDemo_Layers` | absolute layer, additive layer, procedural aim |
| 8 | `AnimDemo_IK` | two-bone right-arm IK target |
| 9 | `AnimDemo_Curves` | `Boss_Idle_Breath` from the sidecar drives aim |
| 10 | `AnimDemo_MoveGraph` | controllable character: `Boss_LocomotionAnimGraph` blends Idle with a directional Walk/Run blend space; clip `Sync` curves align the samples |
| 11 | `AnimDemo_RootMotion` | `Boss_Walk_F_RM`/`Boss_Run_F_RM` displace the actor through the clip's root bone; auto walk/run loop |
| 12 | `AnimDemo_RootMotionAttack` | root-motion attack clips drive a one-shot displacement |
| 13 | `AnimDemo_LODSweep` | cycles bone LOD levels 0/3/6/9/12 every 2s and logs active/total bones |
| 14 | `AnimDemo_Retarget` | Goblin retarget review with torso-height diagnostics |
| 15 | `AnimDemo_UEFNMannequin` | UEFN Mannequin source review; auto-cycles the merged `UEFN_DemoAnimSet` |
| 16 | `AnimDemo_UEFNToUE5Manny` | UEFN pose -> `RetargetPose` graph -> UE5 Manny skeleton |
| 17 | `AnimDemo_UEFNMotionMatching` | UEFN source-native MM graph on `UEFN_Mannequin_Mesh/Skeleton` |
| 18 | `AnimDemo_UEFNToBoss` | UEFN pose -> `RetargetPose` graph -> Boss UE4 Mannequin skeleton |
| 19 | `AnimDemo_UEFNToGoblin` | UEFN pose -> `RetargetPose` graph -> Goblin skeleton |
| 20 | `AnimDemo_UE5MannyMotionMatching` | target-native MM on the retargeted `UEFN_MM_UE5Manny` clips |
| 21 | `AnimDemo_BossMotionMatching` | target-native MM on the retargeted `UEFN_MM_Boss` clips |
| 22 | `AnimDemo_GoblinMotionMatching` | target-native MM on the retargeted `UEFN_MM_Goblin` clips |

The review opens on the first `MovingGraph` probe. Focus the scene viewport and use Up/Down to move,
Left/Right to turn, and either hold Shift or tick the panel's `Run` box to run. `Moving`,
`Right` and `Forward` are graph parameters: turning in place selects `Walk_L`/`Walk_R`;
moving and turning together blends the side step in at half strength. The mesh actor was
exported facing the opposite direction from the engine's actor forward, so its skeletal mesh
carries an extra 180-degree yaw; without it the character moonwalks while moving forward.

The pack has no dedicated turn clips, so pivots reuse the in-place walk side steps. Adding
`Turn_L`/`Turn_R` FBX files and samples at `Right = -1/+1, Forward = 0` in
`Boss_LocomotionBlendSpace.json` upgrades the pivot without code changes. The review camera
keeps the level's initial heading and follows position only, so a turn in place stays
readable; uncheck `Follow camera` to keep the editor camera free.

The root-motion probe (11) plays a single `_RM` asset at a time, enables root motion on the
skeletal mesh, resolves the `root` bone by name, and lets the clip move the actor; there is
no manual displacement. `Auto demo` toggles walk/run every four seconds, and the probe loops
back to its start after 700 units so it stays on the floor. Its camera is left at the level
default; use `Tab` or the panel to select it and watch the character travel.

The UEFN review probe (15) plays the merged `UEFN_DemoAnimSet` and auto-advances one clip every
two seconds. Probes 16, 18 and 19 are `RetargetPose` consumers: the director injects probe 15's
full local pose into their graph each tick, so changing the source clip changes UE5 Manny, Boss
and Goblin together without baking a review clip per target. Their graphs are
`UEFN_To_*_RetargetPoseGraph`.

The UEFN motion-matching probe (17) binds the source-native `UEFN_MotionMatchingGraph` on
`UEFN_Mannequin_Mesh/Skeleton` and starts it during `ApplyInitialState`. `UEFN_LocomotionMotionDB`
uses the source clips directly (no retarget bake), `RootBone: root`, `TurnBone: root`, and 47
clips: idle, walk/run/sprint loops, directional Walk/Run starts, Sprint/Crouch starts,
Walk↔Run/Run↔Sprint transitions, stops, the eight Walk/Run turn clips, and crouch/jump/fall/land
clips. Every clip carries a `Role`
(Locomotion/Start/Stop/Transition/Turn/Crouch/Jump/Fall/Land/CrouchEnter/CrouchExit) and a
`Stance` (Standing/Crouching, or Any on stance transitions); the search only considers the role
family and stance matching the current speed/crouch/ground intent. Turn and one-shot clips are
marked `"Loop": false`; Start/Stop/Transition/Jump/Land/CrouchEnter/CrouchExit are committed
from their first frame and hand off when finished. The handoff frame forces
`Locomotion|Turn` (or `Crouch|Turn`, plus `CrouchEnter/CrouchExit` when the stance changed), so a
stop/transition whose sampled end speed is still non-zero cannot re-select its own one-shot role.
The probe is graph-only (empty component animation asset). `EAnimInstance::ComputeRootMotion`
now consumes the explicit `FAnimPose.RootMotion` before the legacy `Proxy.Binding` guard, so the
MM node's root delta reaches the actor without a base animation binding. `Run_Loop_F` moves
continuously and the auto-forward reset loops the probe.

The probe enables `Turn/stop exercise`: a 5s forward, 3s turn (alternating right/left) and 5s stop
cycle. The component feeds `TurnInput * TurnRateDegrees` as the desired yaw rate and does not
rotate the actor directly while MM is on; the selected turn clip's root rotation owns the heading.
`Speed transition exercise` (panel toggle or `PIGEON_ANIM_MM_SPEED_LADDER=1`) cycles idle → walk
→ run → sprint → run → walk → stop using the probe's ladder speeds. The component feeds the
target speed directly to MM so the selected Start/Transition clip owns the acceleration ramp.
The panel shows roles, committed one-shot state and the best candidate's `turn`/`entry` cost terms.

`Auto demo` is enabled by default on most review probes; uncheck it to take manual control
(the movement probe is always manual, and probe 17 uses `Auto Move Forward` instead).

## Stress test

The panel's `Stress test: 150 characters` section spawns a transient crowd from the selected
probe's mesh, skeleton and animation clip (falling back to `Boss_DemoAnimSet` / `Boss_Idle`
for probes without a bound clip). `F9` toggles the same mode.

- Default layout: 15 columns x 10 rows, anchored behind the demo probes.
- Every actor gets its own `PSkeletalMeshComponent`; phase offsets desynchronize the clips.
- The panel applies update-rate, distance LOD, bone depth/far depth, hysteresis and
  interpolation per actor. `Row tiers` additionally lowers rate/depth for the back rows.
- The crowd is transient: it is not written to the level, is parented under the director, and
  `Disable & clear` destroys the whole subtree.
- Closing the panel does not clear the crowd; use `F9` or reopen the panel to disable it.

## Content

`Boss_DemoAnimSet` is built on the first editor/cook run by merging the single-clip
`Boss_*_InP` animation assets (`EAnimationManager::MergeAnimationAssets`). It contains the
idle, walk, run and attack clips used by the clip-switch/locomotion/layer/montage probes.
`Boss_LocomotionAnimGraph` + `Boss_LocomotionBlendSpace` are the graph-driven locomotion
used by the movement actor; they are normal JSON assets registered in `AssetSources.json`.
The blend space is directional: `Walk_F/B/L/R` sit on the four cardinal axes and `Run_F` is
at `Forward = 2`, so `Right`/`Forward` can select any of the five samples. Each locomotion
clip carries a `Sync` curve whose key times act as phase markers; `SyncCurve` in the blend
space JSON selects it, with normalized phase as the fallback.
The root-motion probe uses the separate `Boss_Walk_F_RM` and `Boss_Run_F_RM` assets from
`Assets/EngineModels/SceneModels/UnrealCharacter/RootMotion/Movement/`; they are ordinary
single-clip animation assets registered in `AssetSources.json`.
`UEFN_DemoAnimSet` is built from every registered `Animation` entry tagged `UEFN` under
`Assets/EngineModels/SceneModels/UnrealCharacter/UEFN/`. The curated source is the UEFN
Game Animation Sample export: 74 neutral clips covering stand/crouch idle, walk/run/sprint
loops and diagonals, starts/stops, turns, crouch transitions and jump start/fall/land. The
mesh is `UEFN_Mannequin_Mesh`; its skeleton is `UEFN_Mannequin_Skeleton` (91 imported nodes,
including UE5 twist/finger/IK helper bones). The source export has no textures/materials, so
the mesh renders with fallback materials.

`UEFN_LocomotionMotionDB` + `UEFN_MotionMatchingGraph` are the source-native MM pair used by
probe 17. It uses individual `UEFN_M_Neutral_*` clips, not the merged set, so the database
resolves the source skeleton directly and does not consume any Retarget bake.

`UEFN_MM`-tagged clips are baked by the editor-only `EnsureUefnRetargetBakes()` from the
`UEFNMannequin_To_*` retarget assets. Each target gets one target-native animation asset
(`UEFN_MM_UE5Manny`, `UEFN_MM_Boss`, `UEFN_MM_Goblin`, 47 clips each) and a matching DB/graph.
Probes 20/21/22 consume those assets directly; they are graph-only and use the target skeleton's
root motion. The bake pass verifies the expected clip set and rebuilds an existing output when
the `UEFN_MM` tags changed. The generated assets live under `Build/Temp`, are not committed, and
are rebuilt by ContentCook or the first editor run that loads the demo level.

The target DB recipes mirror the source role schema: `TurnBone: root` for UE5Manny/Boss,
`TurnBone: RootNode` for Goblin, `TurnRate: 0.5`, `OneShotEntry: 100`, roles on every clip, and
`Loop:false` on the 8 turn/2 stop/9 start/4 transition clips. Goblin uses
`GroundAxisX: [1,0,0]`, `GroundAxisY: [0,0,1]` and `TurnUpAxis: [0,-1,0]` because its
retargeted Y-up rig has a -Z-forward / -Y-yaw component frame. The diagonal mesh workaround and
`DirectTurnWhileMoving` are gone; root motion owns the heading.

Goblin retarget assets use an explicit `ComponentBasis: [0.7071,0,0,0.7071]` (X+90) so the
source -Z-up/-Y-forward root motion is baked into the Goblin +Y-up/-Z-forward basis. They also
list `ComponentPositionBones: ["Foot.L","Foot.R"]`: the Goblin FBX parents its skinned feet to
the IK helper `Bone`, so the retarget bakes component-space foot positions from the source feet
instead of leaving the feet at the reference local translation. Review probes 14/19/22 use the
true 180-degree yaw `(0,1,0,0)` (not the old `(0,0,1,0)`, which is a Z roll).

The retarget assets under `Assets/Retargets/` map source `root` to the target's animated `root`
bone for UE4/UE5 Mannequin targets (`TargetRootMotionBone: root`) and to `RootNode` for Goblin.
Review probes 16/18/19 inject poses through `RetargetPose`; they do not consume the baked
root-motion database. Probe 17 uses the UEFN source skeleton and is graph-only; its explicit
RootMotion is consumed without a legacy base animation binding.

`Boss_AnimGraph` also binds `CurveYaw` to the `Boss_Idle_Breath` float curve (scale 24,
offset -12), so the idle pose drives a second head aim offset. The graph editor shows the
binding as read-only for now; author it in the graph JSON's `CurveBindings` array.

The Clip Editor's Curves tab now edits the named float curves: add/delete a curve, edit key
time/value, add a key at the playhead, then Save. Saving also writes the source FBX's
`.curves.json` when the asset is registered in `AssetSources.json`, so a later reimport keeps
the authored curve.
The source FBX files and their registry entries live under
`Assets/EngineModels/SceneModels/UnrealCharacter/InPlace/` and `AssetSources.json`.

New UEFN clips can be added by:

1. putting the FBX under `Assets/EngineModels/SceneModels/UnrealCharacter/UEFN/` and adding
   an `Animation` entry to `Assets/AssetSources.json` with `Tags: ["UEFN"]` (add `"UEFN_MM"`
   if the clip belongs in the target-native MM bake);
2. deleting `Build/Temp/AnimationAssets/UEFN_DemoAnimSet.PAsset` so the merged review set is
   rebuilt (and the `UEFN_MM_*` bakes if the MM tags changed);
3. optionally pointing `ClipA/B/C`, `LayerClip`, `AdditiveClip` or the montage JSON at the
   new clip names.

Boss clips still use the hand-written `EnsureDemoAnimationSet()` list; only the UEFN set is
registry/tag driven.

The demo montage is `Assets/EngineModels/SceneModels/UnrealCharacter/Boss_AnimationDemo_Montage.json`
and is imported on demand by the montage probe. It uses the `UpperBody` bone mask and has
Swing/Charged/Recover sections with Log notifies. Playing another section of the same
montage crossfades the old and new section poses over the target section's `BlendIn` time.
The attack source clips carry an `AttackPower` float curve through their `.curves.json`
sidecars; the montage panel shows the value recovered from the final pose while a section
plays. The demo also subscribes to `OnAnimNotify` and reports the last event name/phase/time,
which exercises the gameplay-facing instant and state notify callbacks.
