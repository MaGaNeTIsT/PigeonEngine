# Animation Demo

The review level is `Assets/Levels/AnimationDemo.PLevel`. Open it from the editor Level
panel, or launch with:

```bash
PIGEON_START_LEVEL=AnimationDemo ./PigeonEngine.exe
```

The `Animation Demo` window opens on the first tick. It lists the 17 feature probes in
label order; the same selection is driven by the keyboard:

| Input | Action |
|---|---|
| `1`..`9`, `0` | select one of the first ten probes |
| `Tab` | next probe (cycles all 17 probes) |
| Search box / probe groups / Prev / Next | filter by label, ProbeId or mode and select any probe |
| `Space` | feature action (switch clip, hit, play montage, ...) |
| Up/Down | primary value (speed/weight/blend X) |
| Left/Right | secondary value (blend Y/aim) |
| PageUp/PageDown | additive weight |
| `P` | pause/resume the selected feature |
| `R` | reset the selected feature |
| `F9` | toggle the 150-character stress crowd |

The window defaults to `680x820` and keeps the probe selector at the top. The selector has a
case-insensitive search box (label, ProbeId or mode name) and groups the probes into collapsible
`Basics`, `Graph / Blend`, `Montage / Layers / IK / Curves`, `Root Motion / LOD` and `Retarget`
sections; clicking an entry selects it through the director, and the current probe stays visible
even when it does not match the filter. Selected-probe summary, Controls, Stress test, Motion
Matching stress and Runtime diagnostics are collapsible, and closed sections do not build their
controls. `Reset window size` restores `680x820`; `Reset layout` also clear the search/group
state and re-centers an undocked window on the main work area. Narrow layouts wrap the hint text
instead of clipping it. The panel is clamped into the main viewport only while docked or on the
main viewport; detached platform windows follow the normal multi-monitor fit rules. Selecting the
director or a probe in the World Details panel exposes an `Animation Demo` section with an
`Open Animation Demo` shortcut. The window remains a global editor review surface (not a
level-owned component), because the probe collection, keyboard focus and docking/persistence are
managed by `EEditorWindowRegistry`.

## Actor roles and structure

Every actor in the level belongs to one of three categories. Only **probe actors** carry a
`PAnimationDemoComponent` and appear in the panel.

### Probe actors

Probe actors use the fixed name prefix `AnimDemo_Probe_<Feature>` and the fixed hierarchy:

```text
PActor AnimDemo_Probe_<Feature>          untracked top-level world actor, root scale (1,1,1)
└─ PSceneComponent (root)                logical world location and heading; faces +Z
   ├─ PSkeletalMeshComponent             one direct child; local location (0,0,0)
   └─ PAnimationDemoComponent (sibling)  non-scene data component; ParentComponentIndex 0
```

- The actor root is the logical/gameplay transform. Manual movement, root motion, reset, camera
  following and IK target placement read and update the actor root in world space. Probes are
  not parented to another gameplay actor.
- The skeletal mesh is always a direct child of the root at local location `(0,0,0)`. Its local
  rotation and scale are **asset display calibration only**; they never carry gameplay motion.
- All probes sharing a mesh/skeleton pair must use the same calibration:
  - `MaleMannequin_Mesh` / `MaleMannequin_Skeleton`: rotation identity, scale `(100,100,100)`
    (the GLB source is authored in smaller units; see `Assets/EngineModels/SceneModels/MaleMannequin/README.md`).
  - `Goblin_Male_Mesh` / `Goblin_Male_Skeleton`: rotation identity, scale `(1,1,1)`. Both
    skeletons share the same raw component axes (Y-up, left on `+X`), so Goblin uses no extra
    yaw calibration relative to the Mannequin probes.
- Do not move the mesh calibration onto the actor root and do not collapse the root and mesh
  into one component: actor root units and heading stay independent of asset source units and
  axis conventions.
- Probe roots sit on a uniform four-column XZ grid inside the physics floor (`X = -480/-160/
  160/480`; `Z = -640/-320/0/320/640`, spacing 320). Moving probes use the front row (`Z = -640`)
  so their reset paths stay on the floor. All probe roots keep rotation identity and scale 1.

Each probe has reflected configuration fields `Label`, `ProbeId`, `Mode`, and optional mode
data. `ProbeId` is the stable identity used by links such as `RetargetSourceProbeId`; `Label`
is the display title (`N. Name`) and is also the deterministic panel order.

### Director

`AnimDemo_Director` is a control actor, not a probe:

```text
PActor AnimDemo_Director
└─ PSceneComponent (root)
   └─ PAnimationDemoDirectorComponent
```

It intentionally has no skeletal mesh component. It owns probe discovery/validation, keyboard
selection, panel state, `RetargetPose` source-pose injection and transient stress spawning.

### Environment actors

`AnimDemo_Env_SkyLight`, `AnimDemo_Env_Plane`, `AnimDemo_Env_PhysicsFloor` and
`AnimDemo_Env_DirectionalLight` provide lighting, review floor and collision. They carry no
`PAnimationDemoComponent` and are not probes. On `AnimDemo_Env_PhysicsFloor`, the step mesh is
a direct child of the root and the floor/step physics components are non-scene components.

### Validation and discovery

`AnimationDemoProbeSetup.h/.cpp` is the shared source for Director and panel discovery, label
ordering and structure checks. `PAnimationDemoDirectorComponent::Refresh()` validates the
probe set and logs each issue once:

- top-level actor, root scale `(1,1,1)`, exactly one direct-child skeletal mesh, mesh local
  location zero, matching calibration for probes sharing a mesh/skeleton;
- non-empty unique `ProbeId`, unique contiguous `N.` labels, unique modes;
- `RetargetSourceProbeId` resolves to another probe's `ProbeId`.

`PAnimationDemoComponent` resolves and caches its root and mesh once in `Init()` and exposes
`IsProbeSetupValid()`/`GetProbeSetupIssue()`. If the actor was created manually without running
the level validator, calling `Init()` logs one explicit probe-setup warning instead of silently
picking an arbitrary mesh.

## Probe list

Modes are unique per probe: `ClipSwitch=0`, `Locomotion=1`, `StateMachine=2`, `BlendSpace=3`,
`AnimGraph=4`, `Montage=5`, `Layers=6`, `IK=7`, `Curves=8`, `MovingGraph=9`, `RootMotion=10`,
`RootMotionAttack=11`, `LODSweep=12`, `Retarget=13`, `SourceReview=14`, `RetargetPose=15`,
`MotionMatching=16`. Use `PIGEON_ANIM_DEMO_MODE=<0..16>` to select one probe by its unique mode.

| # | Actor | Label | ProbeId | Mode | What it shows |
|---:|---|---|---|---:|---|
| 1 | `AnimDemo_Probe_ClipSwitch` | 1. Clip Switch | `ClipSwitch` | 0 | `MaleMannequin_RestPoseAndIdles` clips A/B/C (`Idle`, `Idle Fold Arms`, `Idle Look Around`) with crossfade; auto toggles every 2s; base inertialization toggle |
| 2 | `AnimDemo_Probe_Locomotion` | 2. Locomotion | `Locomotion` | 1 | `MaleMannequin_Movement` clip switching (`Walk`, `Jog Forward`, `Sprint`) by speed with play rate |
| 3 | `AnimDemo_Probe_StateMachine` | 3. State Machine | `StateMachine` | 2 | `MaleMannequin_StateMachine`: Idle/Walk/Jog/Sprint/Hit parameters and inertialized transitions |
| 4 | `AnimDemo_Probe_BlendSpace` | 4. Blend Space | `BlendSpace` | 3 | `MaleMannequin_HitBlendSpace` 2D hit-reaction blending; Hit X/Y controls |
| 5 | `AnimDemo_Probe_AnimGraph` | 5. Anim Graph | `AnimGraph` | 4 | `MaleMannequin_AnimGraph`: HitWeight/HitX/HitY/AimYaw/AimPitch, `CurveYaw` from the authored `Breath` curve |
| 6 | `AnimDemo_Probe_Montage` | 6. Montage | `Montage` | 5 | `MaleMannequin_ActionAndInteractions` base clip `Bandage` + `MaleMannequin_ActionMontage`: section buttons/auto cycle are read from `EAnimMontage::Sections` (currently Bandage/Drink/Interact), crossfades, notifies, configured curve value |
| 7 | `AnimDemo_Probe_Layers` | 7. Layers + Aim | `Layers` | 6 | absolute layer (`Idle Fold Arms`), additive layer (`Idle Tired` relative to `Idle`) and procedural aim yaw/pitch |
| 8 | `AnimDemo_Probe_IK` | 8. Two-Bone IK | `IK` | 7 | two-bone IK on `upperarm_r -> lowerarm_r -> hand_r` with adjustable target offset |
| 9 | `AnimDemo_Probe_Curves` | 9. Float Curves | `Curves` | 8 | authored `Breath` curve from `MaleMannequin_RestPoseAndIdles` `Idle` drives procedural aim |
| 10 | `AnimDemo_Probe_MoveGraph` | 10. Move (AnimGraph) | `MovingGraph` | 9 | `MaleMannequin_LocomotionAnimGraph`: Moving/Right/Forward drive the directional locomotion blend space; manual arrow movement |
| 11 | `AnimDemo_Probe_RootMotion` | 11. Root Motion | `RootMotion` | 10 | `MaleMannequin_Movement` clips `Dodge Left Root Motion` / `Roll Root Motion`; root motion profile from clip metadata; auto alternates every 4s |
| 12 | `AnimDemo_Probe_RootMotionAttack` | 12. Root Motion Attack | `RootMotionAttack` | 11 | `MaleMannequin_Combat` clip `Sword Upper Cut Root Motion`; root motion profile from clip metadata; one-shot displacement, auto retriggers every 5s |
| 13 | `AnimDemo_Probe_LODSweep` | 13. LOD / Compact Sweep | `LODSweep` | 12 | `Walk` with bone LOD levels 0/3/6/9/12 every 2s and active/total bone logging |
| 14 | `AnimDemo_Probe_Retarget` | 14. Retarget (Goblin) | `Retarget` | 13 | `Goblin_Male_Mesh/Skeleton` + `Goblin_RetargetGraph`: Male Mannequin locomotion retargeted to the Goblin rig |
| 15 | `AnimDemo_Probe_SourceReview` | 15. Source Review | `SourceReview` | 14 | `MaleMannequin_RestPoseAndIdles` clips auto-cycle every 2s; serves as the source pose for RetargetPose |
| 16 | `AnimDemo_Probe_MotionMatching` | 16. MM (Root Motion) | `MotionMatching` | 16 | `MaleMannequin_RootMotionMotionGraph` + `MaleMannequin_RootMotionMotionDB`: graph-driven Motion Matching with root motion; turn/stop exercise and speed ladder |
| 17 | `AnimDemo_Probe_RetargetPoseGoblin` | 17. Retarget Pose (Goblin) | `RetargetPoseGoblin` | 15 | `MaleMannequin_To_Goblin_RetargetPoseGraph`; `RetargetSourceProbeId=SourceReview` injects probe 15's full local pose into the Goblin rig |

The review opens on the first `MovingGraph` probe (`AnimDemo_Probe_MoveGraph`). Focus the scene
viewport and use Up/Down to move, Left/Right to turn, and either hold Shift or tick the panel's
`Run` box to run. `Moving` blends Idle with the directional walk/run blend space; `Right` and
`Forward` select the graph samples.

### Motion Matching probe

`AnimDemo_Probe_MotionMatching` uses distinct mode `MotionMatching` (`16`) with
`MotionMatchingGraph: MaleMannequin_RootMotionMotionGraph`. It starts
the Motion Matching graph in `ApplyInitialState`, runs the turn/stop exercise, and cycles
idle/roll/idle plus in-place `Turn180 Right/Left Root Motion` transitions through the configured
speed fields. The panel shows the selected clip, frame/timing, search diagnostics, top candidates,
foot contact/lock/placement and trajectory input. World-space movement intent follows the
authoritative skeletal rig forward (`GetAnimationForwardVector`, `-Z` in component space before
the mesh calibration) and is converted into animation-local units with the component rotation and
scale before querying. `PIGEON_ANIM_MM_FORWARD=1` enables auto-forward without holding arrow keys;
`PIGEON_ANIM_MM_SPEED_LADDER=1` enables the speed ladder. `PIGEON_ANIM_MOTION_MATCHING=1` selects
the MotionMatching probe automatically when the initially selected probe has no MotionMatching
graph.
In Motion Matching mode, turning is always sent to the search as `DesiredYawRate` (both in place
and while moving); the selected clip's root rotation owns the actor heading. Completed one-shot
clips hand off to a looping clip (or Idle in this database) instead of chaining or restarting
themselves. At clip switches the root-relative reference offset is transferred through one
horizontal/yaw root-motion delta with the outgoing pose rebased to the incoming frame, and the
handoff frame is chosen by actual pose distance inside the looping clip so the character does
not slide or snap when a one-shot ends.

All probe components wait for their skeleton/graph/animation assets to finish asynchronous
binding before running controls, auto-demo actions or movement updates. Panel parameter widgets
are only shown when the bound graph exposes that parameter (for example `Moving/Right/Forward`
are not present on the MotionMatching graph), and `RootMotion` probes quietly retry their asset
bind while the skeleton resource is still resolving, so the review panel does not show stale
`Parameter not available` / `Root motion asset did not bind` errors.

### Root motion probes

The CC0 clips keep `root` constant and author motion on `pelvis`. A per-clip
`<source>.rootmotion.json` sidecar (imported into each `ESkeletonAnimationClip`) enables the
root motion profile only for authored `... Root Motion` clips: source bone `pelvis`,
`GroundPlane` translation and `Yaw` rotation around component `+Y`. In-place clips stay
disabled, so pelvis sway does not become locomotion. `ApplyRootMotionAsset` resolves the clip by
name and plays it one-shot; clip setup no longer selects a runtime root-motion bone or root lock.

For grounded profiles the actor root receives only the extracted ground-plane translation and
yaw (staying upright on the floor); vertical movement, pitch and roll remain in the
root-relative mesh pose, so the rendered mesh keeps the authored preview trajectory. The
generated clip metadata is loaded from `Build/Temp/AnimationAssets` and editor sessions
automatically re-import stale or missing animation PAssets from `Assets/AssetSources.json`.

Actor reset uses the probe's reflected `AutoForwardResetDistance` (default `700`; `0` disables
the reset); both the root-motion probes and the auto-forward/retarget review probes use this
value. Root-motion movement updates the actor root and the panel reports the live root-motion
distance.

### Montage, curves and notifies

`PAnimationDemoComponent::GetMontageSectionNames()` reads the loaded montage asset's section list,
so the panel buttons and the auto-demo cycle follow the authored content instead of hardcoded
section names. The selected probe's `CurveName` is sampled from the evaluated pose and shown in
the panel; notifies are subscribed through `AddAnimNotifyListener`, written to the Output Log,
and summarized as last event/phase/time in the Montage panel.

## Environment variables and acceptance

| Variable | Effect |
|---|---|
| `PIGEON_START_LEVEL=AnimationDemo` | start directly in the review level |
| `PIGEON_ANIM_DEMO_MODE=<0..16>` | select one probe by its unique mode |
| `PIGEON_ANIM_MOTION_MATCHING=1` | select/enable the Motion Matching probe if needed |
| `PIGEON_ANIM_STRESS=<1..300>` | spawn that many transient stress actors from the selected probe's donor content |
| `PIGEON_ANIM_MM_STRESS=<1..100>` | spawn graph-driven Motion Matching stress actors |
| `PIGEON_ANIM_MM_FORWARD=1` | run the Motion Matching turn/stop probe forward without arrow keys |
| `PIGEON_ANIM_MM_SPEED_LADDER=1` | run the automatic idle/walk/run/sprint/stop ladder |
| `PIGEON_ANIM_DEMO_ACCEPTANCE=1` | log the acceptance report after 3 seconds |

Acceptance run:

```bash
PIGEON_START_LEVEL=AnimationDemo PIGEON_ANIM_DEMO_ACCEPTANCE=1 ./PigeonEngine.exe
```

Expected acceptance line:

```text
AnimationDemo acceptance: probes=17 expectedProbes=17 setupErrors=0 uniqueModes=17/17 mmReady=1/1 rootMotionProbes=3 minRootMotion=... maxRootMotion=... result=PASS
```

`setupErrors` counts probe structure issues (unique IDs/modes, hierarchy, calibration, retarget
link). `uniqueModes` must equal the probe count because every probe owns a distinct mode.
`mmReady` counts live Motion Matching probes; at least one must configure a graph and every
configured probe must report a live node and current clip. `result=PASS` requires the complete 17-mode probe set, zero setup errors, all configured Motion Matching probes ready, and every root-motion/MM probe traveling with upright grounded actor roots.

## Stress test

The panel has two collapsible sections: `Stress test: <count> characters` (clip/stress LOD crowd,
default 150, `F9` toggles it) and `Motion Matching stress: <count> characters` (graph-driven
crowd, default 50). The crowd is transient and never written to the level.

- Stress actors use the standard probe hierarchy through
  `EAnimationDemoProbeSetup::CreateStandardSkeletalActor`: an unparented world actor with a
  unit-scale root and one direct-child skeletal mesh that copies the donor mesh's local
  calibration.
- Spawn locations are stored and compared in world space; reset/loop checks use
  `GetActorWorldLocation()` and reset unparented actors in place.
- Regular stress uses the selected probe's mesh/skeleton and animation asset. If the selected
  probe has no animation asset (for example a graph-only probe), the fallback only accepts an
  animation asset from another probe with the same skeleton asset name.
- Motion Matching stress prefers the selected probe's MotionMatching graph; if none is configured
  it only borrows a graph from a probe with the same skeleton.
- LOD/update-rate/bone-depth settings are applied per spawned actor; row tiers are optional.
  `Disable & clear` destroys every spawned actor through its saved handle.
