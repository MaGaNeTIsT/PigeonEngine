#pragma once

#include <CoreMinimal.h>

#include <Animation/Core/AnimationTypes.h>

namespace PigeonEngine
{

	/*
	* Animation evaluation thread contract.
	*
	* EAnimInstance::Update is three stages, and the stage a piece of work belongs to decides
	* whether it can ever move to a worker:
	*
	*   Advance (game thread)
	*     State machine, clip/montage clocks and weights, early-out. This is also the only stage
	*     that may gather game-world inputs: IK targets, ground ray results, gameplay
	*     parameters, anything that needs the component, the actor or the world. Query here and
	*     hand the result to the pose stage as read-only data.
	*
	*   EvaluatePose (worker-safe)
	*     Sampling, crossfade, montage blending, IK solving, bone-to-root matrices. It may read
	*     immutable assets, the binding and the players, and write the passed bone pool plus the
	*     instance's own scratch buffers. It must not touch the component, the actor, the world,
	*     the render queues or a notify callback; a parallel dispatch has no way to serialize
	*     those.
	*
	*   CommitSideEffects (game thread)
	*     Every observable effect: root motion on the actor/component, notify dispatch, montage
	*     section transitions, retiring finished layers, dirty flags.
	*
	* Rules for new evaluation code (IK, layered graphs, procedural bones):
	*   - Put world queries and parameter reads in Advance; put the solve in EvaluatePose.
	*   - Keep per-instance scratch alive across frames; do not add a global mutable cache.
	*   - Treat assets as read-only while evaluating; editor in-place edits (notify refresh,
	*     state machine / montage rebuild) must happen outside evaluation.
	*   - Anything a player or a listener can observe belongs in CommitSideEffects.
	*
	* When to add worker threads: only after a representative scene shows
	* GameThread.Anim's per-frame total above roughly 30% of the frame budget while the render
	* thread is not the limiter. Until then, reduce the work or fix the render side first; the
	* split above is what keeps that future change local.
	*/

	/*
	* The state Advance leaves behind for this frame's pose build.
	*
	* Advance is the half of EAnimInstance::Update that moves time: the state machine, the clip
	* players and the montage weights. Everything here is plain data so the pose half
	* (EvaluatePose) can be handed to a worker later without giving it access to the component,
	* the actor or the world.
	*
	* bDefaultPoseOnly is the fallback path: the asset and the skeleton did not bind, so the
	* pose is just the skeleton's default pose. It still needs a pose write when something asked
	* for one (a stop, an asset swap), which is what bShouldEvaluate reports.
	*/
	struct FAnimAdvanceResult
	{
	public:
		BOOL32	bShouldEvaluate			= FALSE;
		BOOL32	bDefaultPoseOnly		= FALSE;
		BOOL32	bAdvancing				= FALSE;
		BOOL32	bPreviousAdvancing		= FALSE;
		BOOL32	bCrossFading			= FALSE;
		// The base clip transition uses the inertial offset instead of the linear crossfade.
		BOOL32	bBaseClipInertializing	= FALSE;
		// The base pose comes from a blend space instead of the single-clip players.
		BOOL32	bBlendSpaceActive		= FALSE;
		// The base/layer/additive/aim stages are produced by the compiled AnimGraph.
		BOOL32	bAnimGraphActive		= FALSE;
		// Layered/additive/aim stages that EvaluatePose must wire into the graph.
		BOOL32	bAnimationLayerActive	= FALSE;
		BOOL32	bAdditiveLayerActive	= FALSE;
		BOOL32	bAimOffsetActive		= FALSE;
		BOOL32	bMontageActive			= FALSE;
		BOOL32	bMontageTransitionPending	= FALSE;
		// The fixed downstream stages (layer/additive/aim/slot/IK/output) are produced by the
		// built-in typed graph mirroring the fixed pipeline.
		BOOL32	bBuiltinGraphActive		= FALSE;
		FLOAT	DeltaSeconds			= 0.0f;
		// 0 = previous clip only, 1 = current clip only. Advance owns the clock; the pose stage
		// only consumes the value, so a worker never has to mutate crossfade state.
		FLOAT	CrossFadeWeight			= 1.0f;
	};

}	// namespace PigeonEngine
