#pragma once

#include <CoreMinimal.h>

#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <Base/Delegate/Delegate.h>
#include <Animation/Core/AnimEvaluation.h>
#include <Animation/Core/AnimationRootMotion.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Graph/AnimationGraphNodes.h>
#include <Animation/Graph/AnimationGraphAimOffset.h>
#include <Animation/Graph/AnimationGraphBlendSpace.h>
#include <Animation/Graph/AnimationGraphLayers.h>
#include <Animation/Graph/AnimationGraphSlot.h>
#include <Animation/Graph/AnimationGraphStateMachine.h>
#include <Animation/Graph/AnimationGraphTwoBoneIK.h>
#include <Animation/Runtime/AnimationInstanceProxy.h>
#include <Animation/Runtime/AnimAssetHolderTracker.h>
#include <Animation/Runtime/AnimNotifyDispatcher.h>
#include <Animation/Runtime/AnimRootMotionController.h>
#include <Animation/Runtime/AnimMontageController.h>
#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Graph/AnimationBuiltinGraph.h>
#include <Animation/MotionMatching/AnimationTrajectory.h>

namespace PigeonEngine
{

	class PSkeletalMeshComponent;
	class IAnimWorldQuery;
	class ESkeleton;
	class ESkeletonBoneMemoryPool;
	class ESkeletonAnimationAsset;
	class EAnimBlendSpace;
	class EAnimGraph;
	class EAnimStateMachineInstance;
	class EAnimMontage;
	class EAnimMontageInstance;
	class EAnimRetarget;
	struct ESkeletonAnimationClip;

	/*
	* The runtime animation evaluation core.
	*
	* It owns the binding between the component's skeleton and one animation asset, plus the
	* clip player that writes into the component's bone pool. Game code drives it through
	* the owning PSkeletalMeshComponent; a game-specific subclass can add animation logic
	* without the component having to know about it.
	*
	* Evaluation happens on the game thread from PSkeletalMeshComponent::TickRenderImpl,
	* before the component sends its render state, so the pose the render thread receives is
	* the pose produced this frame rather than the previous one.
	*/
	class EAnimInstance
	{
	public:
		// Gameplay-facing animation events. Instant notifies report Instant; state notifies
		// report Begin/Tick/End while their window is active. The event is a snapshot, so a
		// listener may store it without touching the live notify array.
		TDelegateBroadcast<void (const FAnimNotifyEvent&, EAnimNotifyPhase)> OnAnimNotify;
		// Montage lifecycle. BlendingOut fires once when a layer starts its blend-out;
		// Ended fires when it leaves the stack. bInterrupted distinguishes Stop/PlayMontage
		// replacement from a natural one-shot completion.
		TDelegateBroadcast<void (const EAnimMontage*, BOOL32)> OnMontageBlendingOut;
		TDelegateBroadcast<void (const EAnimMontage*, BOOL32)> OnMontageEnded;

		EAnimInstance();
		virtual ~EAnimInstance();
		EAnimInstance(const EAnimInstance&) = delete;
		EAnimInstance(EAnimInstance&&) = delete;
		EAnimInstance& operator=(const EAnimInstance&) = delete;
		EAnimInstance& operator=(EAnimInstance&&) = delete;

		void SetSkeletalMeshComponent(PSkeletalMeshComponent* InComponent);
		PE_NODISCARD PSkeletalMeshComponent* GetSkeletalMeshComponent() const;
		// Optional physics-backed queries used by foot placement. The component injects itself.
		void SetWorldQuery(const IAnimWorldQuery* InQuery);

		/*
		* Stores the asset and binds it against the component's current skeleton. Returns
		* FALSE when either side is not loaded yet or when no curve could be bound; the
		* asset is still remembered so a later skeleton change can retry the bind.
		*/
		BOOL32 SetAnimationAsset(const ESkeletonAnimationAsset* InAnimationAsset);
		PE_NODISCARD const ESkeletonAnimationAsset* GetAnimationAsset() const;

		/*
		* InFadeSeconds blends from the clip that is currently playing to the new one. Zero
		* switches immediately; a positive value keeps the previous player alive and blends
		* its pose out over that time.
		*/
		BOOL32 Play(const EString& InClipName, BOOL32 bInLoop = TRUE, FLOAT InPlayRate = 1.0f, FLOAT InFadeSeconds = 0.0f);
		BOOL32 Play(INT32 InClipIndex, BOOL32 bInLoop = TRUE, FLOAT InPlayRate = 1.0f, FLOAT InFadeSeconds = 0.0f);
		// Exact loop mode; used by graph state machines so PINGPONG/CLAMP survive a transition.
		BOOL32 Play(const EString& InClipName, EAnimationLoopMode InLoopMode, FLOAT InPlayRate = 1.0f, FLOAT InFadeSeconds = 0.0f);
		void Pause();
		void Resume();
		void Stop();

		void SetPlayRate(FLOAT InPlayRate);
		// Animation bone LOD: inactive bones keep their bind transform and skip curve sampling.
		void SetAnimationBoneLODDepth(INT32 InDepth);
		PE_NODISCARD INT32 GetAnimationBoneLODDepth() const;
		PE_NODISCARD FLOAT GetPlayRate() const;
		// Convenience form: TRUE maps to REPEAT, FALSE maps to ONCE.
		void SetLoop(BOOL32 bInLoop);
		void SetLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD EAnimationLoopMode GetLoopMode() const;
		PE_NODISCARD BOOL32 IsLooping() const;
		void SetPositionSeconds(FLOAT InPositionSeconds);
		PE_NODISCARD FLOAT GetPositionSeconds() const;

		PE_NODISCARD BOOL32 IsPlaying() const;
		PE_NODISCARD const ESkeletonAnimationClip* GetCurrentClip() const;
		PE_NODISCARD INT32 GetCurrentClipIndex() const;
		// Reads a named float curve from the final pose (after graph/layers/slot/IK).
		PE_NODISCARD FLOAT GetCurveValue(const EString& InName) const;

		// Base clip transition START
	public:
		/*
		* When enabled, Play(fade) snapshots the outgoing pose and decays its offset from the
		* incoming clip instead of linearly crossfading. Off by default so existing content
		* keeps its authored blend; the component property forwards to this flag.
		*/
		void SetBaseClipInertializationEnabled(BOOL32 bInEnabled);
		PE_NODISCARD BOOL32 IsBaseClipInertializationEnabled() const;
		PE_NODISCARD BOOL32 IsBaseClipInertializing() const;
		PE_NODISCARD FLOAT GetBaseClipInertializationAlpha() const;
		// Base clip transition END

		// Blend space START
	public:
		/*
		* Binds a 1D/2D blend space as the base pose source. Its samples may reference clips
		* from different animation assets; each asset is loaded here and kept alive by the
		* instance for as long as the blend space is bound.
		*
		* A blend space and an AnimGraph both drive the base pose, so setting one clears the
		* other. Returns FALSE when the skeleton or any sample asset/clip is unavailable.
		*/
		BOOL32 SetBlendSpace(const EAnimBlendSpace* InBlendSpace);
		void ClearBlendSpace();
		PE_NODISCARD const EAnimBlendSpace* GetBlendSpace() const;
		PE_NODISCARD BOOL32 HasBlendSpace() const;
		// Axis-space position; values outside the authored range clamp.
		void SetBlendSpacePosition(FLOAT InX, FLOAT InY);
		PE_NODISCARD FLOAT GetBlendSpacePositionX() const;
		PE_NODISCARD FLOAT GetBlendSpacePositionY() const;
		void SetBlendSpaceSyncPhases(BOOL32 bInEnabled);
		PE_NODISCARD BOOL32 IsBlendSpaceSyncPhasesEnabled() const;
		// Blend space END

		// Animation layer START
	public:
		/*
		* One absolute layer clip blended into the base pose through a bone mask. The clip is
		* resolved against the component's bound animation asset (same rule as the state machine).
		* An empty mask means the full body; a mask with no matching bone fails the bind.
		*
		* The layer sits before the montage slot, so a montage can still override it. This is a
		* runtime API; authored layer settings belong to the graph asset/editor.
		*/
		BOOL32 SetAnimationLayer(const EString& InClipName, const TArray<EString>& InBoneNames
			, FLOAT InWeight = 1.0f, EAnimationLoopMode InLoopMode = ANIMATION_LOOP_REPEAT);
		void ClearAnimationLayer();
		void SetAnimationLayerWeight(FLOAT InWeight);
		PE_NODISCARD BOOL32 HasAnimationLayer() const;
		PE_NODISCARD FLOAT GetAnimationLayerWeight() const;

		/*
		* One additive layer. The source clip is sampled and its per-bone difference against
		* ReferenceClipName (or the bind pose when the reference is empty) is added to the base
		* through a bone mask. The reference clip is sampled at time zero, so it can be a single
		* authored reference pose.
		*/
		BOOL32 SetAdditiveAnimationLayer(const EString& InClipName, const EString& InReferenceClipName
			, const TArray<EString>& InBoneNames, FLOAT InWeight = 1.0f);
		void ClearAdditiveAnimationLayer();
		void SetAdditiveAnimationLayerWeight(FLOAT InWeight);
		PE_NODISCARD BOOL32 HasAdditiveAnimationLayer() const;
		PE_NODISCARD FLOAT GetAdditiveAnimationLayerWeight() const;

		/*
		* Procedural aim layer: rotates the parent chain of AimOffsetBone around component-space
		* yaw (up) and pitch (right). Yaw/pitch are degrees and are distributed evenly over the
		* chain, root first. It is independent of clips; authored additive aim poses can later
		* feed the additive layer instead.
		*/
		void SetAimOffsetEnabled(BOOL32 bInEnabled);
		PE_NODISCARD BOOL32 IsAimOffsetEnabled() const;
		void SetAimOffsetWeight(FLOAT InWeight);
		PE_NODISCARD FLOAT GetAimOffsetWeight() const;
		void SetAimOffsetAngles(FLOAT InYawDegrees, FLOAT InPitchDegrees);
		PE_NODISCARD FLOAT GetAimOffsetYaw() const;
		PE_NODISCARD FLOAT GetAimOffsetPitch() const;
		void SetAimOffsetBone(const EString& InBoneName);
		PE_NODISCARD EString GetAimOffsetBone() const;
		void SetAimOffsetChainLength(INT32 InLength);
		PE_NODISCARD INT32 GetAimOffsetChainLength() const;
		// Animation layer END

		// AnimGraph START
	public:
		/*
		* Routes the fixed downstream stages (layer, additive, aim, slot, IK, output) through the
		* built-in typed graph. The base clip/crossfade/inertialization and blend space stay on
		* the fixed path. Toggle before playback; a data-driven AnimGraph takes precedence.
		*/
		void SetBuiltinGraphEnabled(BOOL32 bInEnabled);
		PE_NODISCARD BOOL32 IsBuiltinGraphEnabled() const;
		/*
		* Binds a data-driven graph as the base pose producer. The graph owns base, layers,
		* additivity and aim; setting it clears the blend space and fixed layer APIs. Montage
		* Slot and Two-Bone IK still run after the graph output unless the graph itself has
		* Slot/IK nodes.
		*
		* Graph parameters initialize the shared block, so SetFloat/SetBool/SetTrigger drive
		* node weights and blend-space sample positions.
		*/
		BOOL32 SetAnimGraph(const EAnimGraph* InAnimGraph);
		void ClearAnimGraph();
		PE_NODISCARD const EAnimGraph* GetAnimGraph() const;
		PE_NODISCARD BOOL32 HasAnimGraph() const;
		PE_NODISCARD EAnimStateMachineInstance* GetGraphStateMachineInstance() const;
		/*
		* Pose-input Retarget. Supplies one full source-skeleton local pose that RetargetPose
		* nodes consume on the next Advance/Update. The pose is copied, so the caller may
		* release or reuse its buffer after this call. The skeleton must match the
		* RetargetAsset's source skeleton; compact poses are not accepted.
		*/
		void SetRetargetSourcePose(const ESkeleton* InSkeleton, const FAnimPose& InPose);
		void ClearRetargetSourcePose();
		PE_NODISCARD BOOL32 HasRetargetSourcePose() const;
#if ENGINE_EDITOR_ONLY
		/*
		* Preview-only asset overrides for a transient AnimGraph. They feed the same
		* FAnimGraphRuntime override tables the sanity tests use, so an editor can preview a
		* draft RetargetAsset/skeleton/animation that is not in an asset manager. The caller
		* must apply them before SetAnimGraph and clear them after the graph is built.
		*/
		void SetPreviewSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton);
		void SetPreviewRetargetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget);
		void SetPreviewAnimationOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation);
		void ClearPreviewGraphOverrides();
#endif
		/*
		* Motion Matching trajectory input. The velocity and yaw rate are component-local; the
		* trajectory is a constant-velocity future extrapolation at 0.2/0.4/0.6s. Calling every
		* frame refreshes the version; Clear removes the input.
		*/
		void SetMotionMatchingInput(const Vector3& InDesiredVelocityLocal
			, FLOAT InDesiredYawRate = 0.0f);
		void ClearMotionMatchingInput();
		PE_NODISCARD BOOL32 HasMotionMatchingInput() const;
		// Gameplay intent for stance/air/landing-aware role selection.
		void SetMotionMatchingIntent(const FMotionMatchingIntent& InIntent);
		void ClearMotionMatchingIntent();
		PE_NODISCARD BOOL32 HasMotionMatchingIntent() const;
		PE_NODISCARD const FAnimTrajectory& GetMotionMatchingTrajectory() const;
		/*
		* Live search-weight override for tuning. The database recipe owns the shared defaults;
		* this copy is instance-local and is consumed by the next MotionMatching search.
		*/
		void SetMotionMatchingWeightOverride(const FMotionDatabaseFeatureWeights& InWeights);
		void ClearMotionMatchingWeightOverride();
		PE_NODISCARD BOOL32 HasMotionMatchingWeightOverride() const;
		// <0 restores the recipe; 0 disables foot lock; 1 uses the authored weight.
		void SetMotionMatchingFootLockWeight(FLOAT InWeight);
		void ClearMotionMatchingFootLockWeight();
		PE_NODISCARD BOOL32 HasMotionMatchingFootLockOverride() const;
		// Latest Motion Matching node state for editor diagnostics. FALSE when the current
		// graph has no MotionMatching node.
		PE_NODISCARD BOOL32 GetMotionMatchingDebugSnapshot(FMotionMatchingDebugSnapshot& OutSnapshot) const;
		// AnimGraph END

		// Runtime animation parameters START
	public:
		/*
		* Shared parameter block API. Parameters are compiled from the bound AnimGraph
		* (float/bool/trigger/vector/enum); calls are ignored when no graph is bound. Gameplay
		* and the editor preview use the same block, so a value set here is what transition
		* conditions and graph nodes read on the next Advance.
		*/
		BOOL32 SetFloat(const EString& InName, FLOAT InValue);
		BOOL32 SetBool(const EString& InName, BOOL32 InValue);
		BOOL32 SetTrigger(const EString& InName);
		BOOL32 SetVector(const EString& InName, const Vector3& InValue);
		BOOL32 SetEnum(const EString& InName, INT32 InValue);
		PE_NODISCARD FLOAT GetFloat(const EString& InName) const;
		PE_NODISCARD BOOL32 GetBool(const EString& InName) const;
		PE_NODISCARD Vector3 GetVector(const EString& InName) const;
		PE_NODISCARD INT32 GetEnum(const EString& InName) const;
		PE_NODISCARD BOOL32 HasAnimationParameters() const;
		PE_NODISCARD FAnimInstanceProxy& GetProxy();
		PE_NODISCARD const FAnimInstanceProxy& GetProxy() const;
		// Runtime animation parameters END

		// Two-Bone IK START
	public:
		void SetTwoBoneIKEnabled(BOOL32 bInEnabled);
		PE_NODISCARD BOOL32 IsTwoBoneIKEnabled() const;
		void SetTwoBoneIKWeight(FLOAT InWeight);
		PE_NODISCARD FLOAT GetTwoBoneIKWeight() const;
		void SetTwoBoneIKUpperBone(const EString& InBoneName);
		void SetTwoBoneIKLowerBone(const EString& InBoneName);
		void SetTwoBoneIKEndBone(const EString& InBoneName);
		PE_NODISCARD EString GetTwoBoneIKUpperBone() const;
		PE_NODISCARD EString GetTwoBoneIKLowerBone() const;
		PE_NODISCARD EString GetTwoBoneIKEndBone() const;
		// Targets are world-space; Advance converts them to component-local before evaluation.
		void SetTwoBoneIKTarget(const Vector3& InWorldLocation);
		void SetTwoBoneIKPole(const Vector3& InWorldLocation);
		PE_NODISCARD Vector3 GetTwoBoneIKTarget() const;
		PE_NODISCARD Vector3 GetTwoBoneIKPole() const;
		// Two-Bone IK END

		// Montage START
	public:
		/*
		* Plays one montage section over the current base pose. The section's clip is resolved
		* against the bound animation asset; its bone mask decides which bones the layer
		* writes. A previously active montage is replaced.
		*/
		BOOL32 PlayMontage(const EAnimMontage* InMontage, const EString& InSectionName = EString(), FLOAT InPlayRate = 1.0f);
		// Stops every active layer. Layers blend out over their section's configured time
		// unless InBlendOutSeconds is supplied.
		void StopMontage(FLOAT InBlendOutSeconds = -1.0f);
		// Stops only the layer currently playing InSlotName.
		void StopMontage(const EString& InSlotName, FLOAT InBlendOutSeconds = -1.0f);
		void PauseMontage();
		void PauseMontage(const EString& InSlotName);
		void ResumeMontage();
		void ResumeMontage(const EString& InSlotName);
		// Editor preview/seek helpers. Seeking closes active windows before moving the time,
		// so a scrub does not leave a Begin without its End behind.
		void SetMontagePositionSeconds(FLOAT InPositionSeconds);
		void SetMontagePlayRate(FLOAT InPlayRate);
		void SetMontageLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD BOOL32 IsMontagePlaying() const;
		PE_NODISCARD BOOL32 IsMontagePlaying(const EString& InSlotName) const;
		// Returns the lowest-priority active layer; useful for callers that only expect one.
		PE_NODISCARD EAnimMontageInstance* GetMontageInstance() const;
		PE_NODISCARD EAnimMontageInstance* GetMontageInstanceBySlot(const EString& InSlotName) const;
		PE_NODISCARD INT32 GetMontageInstanceCount() const;
		PE_NODISCARD EAnimMontageInstance* GetMontageInstanceAt(INT32 InIndex) const;
		// Montage END

		// Root motion START
	public:
		/*
		* Opt-in root motion. When enabled, the root bone's per-frame delta is applied to
		* the owner actor (or to this component when there is no owner), and the root bone
		* is reset to its bind transform so the mesh is not displaced twice.
		*/
		void SetRootMotionEnabled(BOOL32 bInEnabled);
		PE_NODISCARD BOOL32 IsRootMotionEnabled() const;
		void SetRootMotionBoneIndex(INT32 InBoneIndex);
		PE_NODISCARD INT32 GetRootMotionBoneIndex() const;
		/*
		* The last world-space root delta actually applied by ApplyRootMotionDelta. A movement
		* component consumes it by version so animation-driven translation can be forwarded to
		* its own physics body without double-applying it.
		*/
		PE_NODISCARD BOOL32 ConsumeAppliedRootMotionWorld(FAnimRootMotionDelta& OutDelta
			, UINT64& InOutConsumedVersion) const;
		// Root motion END

		/*
		* Rebuilds the binding after the component's skeleton changed. When the previously
		* playing clip still exists in the new binding, its position, rate, loop mode and
		* pause state are preserved; otherwise playback stops and the pose returns to the
		* skeleton's default.
		*/
		void OnSkeletonChanged();

		/*
		* Game thread, once per frame, before the component sends its render state.
		* Returns TRUE when the pose was written, which is the caller's signal to mark the
		* bone pool dirty. A paused player returns FALSE after its last pose was written,
		* so a stationary character does not resample its clip every frame.
		*
		* Virtual so a game-specific instance can inject logic before calling the base
		* implementation to advance and sample the clip.
		*/
		virtual BOOL32 Update(FLOAT InDeltaSeconds);

		/*
		* The three stages Update is composed of, exposed separately so the pose stage can
		* move to a worker without moving the gameplay side effects with it.
		*
	* Advance (game thread): runs the state machine, advances the clip and node clocks
	* (montage layers) and decides whether this frame needs a pose.
		*
		* EvaluatePose (worker-safe): builds the pose from the state Advance left behind. It
		* reads the binding, the assets and the players and writes only the passed bone pool
		* and per-instance scratch. It never touches the component's actor, the world or a
		* notify callback.
		*
		* CommitSideEffects (game thread): applies the root motion delta, dispatches the
		* frame's notifies, applies queued montage section transitions and retires finished
		* layers.
		*
		* AnimEvaluation.h holds the full thread/ownership contract these three stages follow,
		* including where future IK and layered-graph work belongs and when worker-based
		* evaluation may start.
		*/
		BOOL32 Advance(FLOAT InDeltaSeconds, FAnimAdvanceResult& OutAdvance);
		BOOL32 EvaluatePose(const FAnimAdvanceResult& InAdvance, const ESkeleton* InSkeleton
			, ESkeletonBoneMemoryPool& InOutBonePool, FAnimRootMotionDelta& OutRootMotionDelta) const;
		void CommitSideEffects(const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotionDelta);

	private:
		BOOL32 BindAnimation();
		// Rebuilds the compact pose domain from the binding's active mask and invalidates
		// pose-sized caches in the graph/blend space/montage nodes.
		void RebuildBoneContainer();
		void RecompileFixedBoneMasks();
		// Loads the sample assets and rebuilds the blend space node's players against the
		// component skeleton. Used by SetBlendSpace and OnSkeletonChanged.
		BOOL32 BindBlendSpace();
		// Resolve the stored layer names against the current binding. Used by the setters and
		// after an asset/skeleton change; a failure leaves the layer cleared.
		BOOL32 BindAnimationLayer();
		BOOL32 BindAdditiveAnimationLayer();
		// Compiles/recompiles the bound graph against the current skeleton/animation asset.
		BOOL32 BindAnimGraph();
		// Rebuilds the aim chain from AimOffsetBoneName and the skeleton's parent links.
		void ResolveAimOffsetChain();
		void UpdateAimOffsetSettings();
		PE_NODISCARD BOOL32 IsAnimationLayerActive() const;
		PE_NODISCARD BOOL32 IsAdditiveAnimationLayerActive() const;
		PE_NODISCARD BOOL32 IsAimOffsetActive() const;
		BOOL32 PlayInternal(INT32 InClipIndex, EAnimationLoopMode InLoopMode, FLOAT InPlayRate, FLOAT InFadeSeconds);
		void CancelCrossFade();
		// Samples the outgoing/target clip players and starts the base-clip inertial blend.
		BOOL32 BeginBaseClipInertialization(FLOAT InDeltaSeconds);
		void SampleBaseClipPose(const EAnimationClipPlayer& InPlayer, FAnimPose& OutPose);
		void SampleBaseClipPoseAtTime(const EAnimationClipPlayer& InPlayer, FLOAT InTimeSeconds
			, FAnimPose& OutPose);
		// Polls the animation catalog for a COW/reload replacement of the bound base asset and
		// rebinds it while preserving the current clip's playback state.
		BOOL32 RefreshAnimationAssetBinding();
		// Fires the notify events crossed by InPlayer's last Advance.
		void DispatchNotifies(const EAnimationClipPlayer& InPlayer);
		// Graph clip notifies are per-node players; this dispatches the ones that advanced
		// this frame and retires states for players the graph no longer owns.
		void DispatchGraphNotifies(FLOAT InDeltaSeconds);
		void ClearGraphNotifyStates();
		// Fires a montage layer's authored section events over the same time window.
		void DispatchMontageSectionNotifies(EAnimMontageInstance& InInstance);
		/*
		* Updates active state notifies by sampling the current playhead against each
		* event's [Time, Time + StateDuration) interval. Begin fires on entry, Tick on each
		* following advancing frame, End on exit or when the clip finishes. This works for
		* forward, reverse and looping playback and avoids a separate interval-crossing solver.
		*/
		void UpdateNotifyStates(TArray<FActiveAnimNotifyState>& InOutActive
			, const TArray<FAnimNotifyEvent>& InNotifies, const EAnimationClipPlayer& InPlayer
			, BOOL32 bInAdvanced, FLOAT InDeltaSeconds, BOOL32 bInAllowOpenNew = TRUE);
		void EndNotifyStates(TArray<FActiveAnimNotifyState>& InOutActive);
		// Ends active windows and drops every montage layer. Used by stop/asset/skeleton
		// transitions, not by a normal blend-out.
		void ClearAllMontages();
		// Rebuilds the set of animation resources this instance keeps alive. The manager uses
		// it only to decide whether a retired reload/COW copy can be released.
		void RefreshAnimationAssetHolders();
		void SortMontagesByLayerPriority();
		// Computes the frame's root delta from the pose and resets the root bone to its bind
		// transform. It does not touch the actor; CommitSideEffects applies the delta there.
		void ComputeRootMotion(FAnimPose& InOutPose, FLOAT InDeltaSeconds, FAnimRootMotionDelta& OutDelta);
		void ApplyRootMotionDelta(const FAnimRootMotionDelta& InDelta);
		void ResetRootMotionState();
		// A full-body (every bone weight 1), non-additive montage owns the rendered pose, so it
		// also owns root motion; the graph delta must not pre-empt it.
		PE_NODISCARD BOOL32 HasFullBodyMontage() const;
		PE_NODISCARD EAnimMontageInstance* FindFullBodyMontage() const;
		void ApplyDefaultPose(const ESkeleton* InSkeleton, TArray<EBoneTransform>& InOutPose) const;
		PE_NODISCARD INT32 GetAnimationClipNum() const;
		// Resolves the authored bone names against the current binding; missing names stay -1.
		void ResolveTwoBoneIKBones();
		// Converts the world targets to component-local and fills the IK node for this frame.
		void UpdateTwoBoneIKSettings();
		// Wires fixed/built-in graph node enables, weights and input pose indices. Runs on the
		// game thread in Advance so EvaluatePose only reads the wiring.
		void PreparePoseGraphWiring(const FAnimAdvanceResult& InAdvance);
		// Queries static ground under the previous pose's feet for Motion Matching placement.
		void UpdateFootGroundSamples();

	private:
		friend class FAnimRootMotionController;
		friend class FAnimMontageController;
		PSkeletalMeshComponent*			Component = nullptr;
		const IAnimWorldQuery*			WorldQuery = nullptr;
		const ESkeletonAnimationAsset*	AnimationAsset = nullptr;
		// Catalog tracking for automatic base-clip rebind. Empty when the asset is transient or
		// was not handed out by the manager.
		EString							AnimationAssetFullPath;
		UINT32							AnimationAssetPublishSerial = 0u;
		UINT32							LastAnimationCatalogVersion = 0u;
		// Binding, bone container, pose graph and the shared parameter block live here. The
		// proxy is a value member so its address (and the graph nodes' pointers into it) stays
		// stable for the lifetime of the instance.
		FAnimInstanceProxy				Proxy;
		EAnimationClipPlayer			ClipPlayer;
		// Active montage layers are owned by the Slot node. EAnimInstance keeps the notify and
		// section-transition orchestration; the node owns the layer state and evaluation.
		EAnimationClipPlayer			PreviousClipPlayer;
		FAnimNode_SequencePlayer		CurrentClipNode;
		FAnimNode_SequencePlayer		PreviousClipNode;
		FAnimNode_BlendList				CrossFadeNode;
		FAnimNode_InertializedPose		InertializedBaseNode;
		FAnimInertializationBlend		BaseClipInertia;
		FAnimPose						BaseClipInertiaSourcePose;
		FAnimPose						BaseClipInertiaTargetPose;
		BOOL32							bBaseClipInertializationEnabled = FALSE;
		BOOL32							bBaseClipInertiaPending = FALSE;
		FAnimNode_BlendSpace			BlendSpaceNode;
		EAnimationClipPlayer			LayerClipPlayer;
		FAnimNode_SequencePlayer		LayerClipNode;
		FAnimNode_LayeredBlendPerBone	LayeredBlendNode;
		EAnimationClipPlayer			AdditiveClipPlayer;
		EAnimationClipPlayer			AdditiveReferenceClipPlayer;
		FAnimNode_AdditiveSequencePlayer AdditiveSequenceNode;
		FAnimNode_ApplyAdditive			AdditiveApplyNode;
		FAnimNode_AimOffset				AimOffsetNode;
		FAnimNode_ExternalPose			ExternalPoseNode;
		FAnimGraphRuntime				AnimGraphRuntime;
		FAnimationBuiltinGraph			BuiltinGraph;
		BOOL32							bBuiltinGraphEnabled = FALSE;
		FAnimMontageController		MontageController;
		FAnimGraphExternalContext		GraphExternalContext;
		// Stable storage the external context points at for RetargetPose nodes. The version
		// changes whenever Set/ClearRetargetSourcePose is called.
		FAnimPose						GraphRetargetSourcePose;
		const ESkeleton*				GraphRetargetSourceSkeleton = nullptr;
		UINT32							GraphRetargetSourcePoseVersion = 0u;
		FAnimTrajectory					MotionMatchingTrajectory;
		BOOL32							bMotionMatchingInputValid = FALSE;
		FMotionDatabaseFeatureWeights	MotionMatchingWeightOverride;
		BOOL32							bMotionMatchingWeightOverrideValid = FALSE;
		FAnimNode_Slot					MontageSlotNode;
		FAnimNode_TwoBoneIK				TwoBoneIKNode;
		FAnimNode_Output				OutputNode;
		INT32							CurrentPoseIndex = -1;
		INT32							PreviousPoseIndex = -1;
		INT32							BlendPoseIndex = -1;
		INT32							InertializedBasePoseIndex = -1;
		INT32							BlendSpacePoseIndex = -1;
		INT32							LayerClipPoseIndex = -1;
		INT32							LayeredPoseIndex = -1;
		INT32							AdditivePoseIndex = -1;
		INT32							AdditiveAppliedPoseIndex = -1;
		INT32							AimPoseIndex = -1;
		INT32							ExternalPoseIndex = -1;
		INT32							MontageSlotPoseIndex = -1;
		INT32							IKPoseIndex = -1;
		INT32							OutputPoseIndex = -1;
		// Base pose source when a blend space is bound. The asset pointers keep the sample
		// animations alive for the node's bindings; the resource itself is owned by its manager.
		TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>> BaseBlendSpaceLease;
		const EAnimBlendSpace*			BlendSpace = nullptr;
		TArray<const ESkeletonAnimationAsset*> BlendSpaceAnimationAssets;
		// Resources this instance currently keeps alive; parallel to the manager's holder map.
		FAnimAssetHolderTracker		AssetHolderTracker;
		// Data-driven graph owns the base/layer/additive/aim stages while bound.
		const EAnimGraph*				AnimGraph = nullptr;
		// Monotonic generation bumped on bind/clear so re-entrant notify callbacks cannot
		// leave DispatchGraphNotifies iterating stale player pointers.
		UINT32							AnimGraphGeneration = 0u;
		// Runtime layer configuration. The clips resolve against the component's animation asset;
		// bone weights are compiled on bind and stay parallel to the skeleton's bone list.
		EString							LayerClipName;
		TArray<EString>					LayerBoneNames;
		TArray<FLOAT>					LayerBoneWeights;
		FLOAT							LayerWeight = 1.0f;
		FLOAT							LayerPlayRate = 1.0f;
		EAnimationLoopMode				LayerLoopMode = ANIMATION_LOOP_REPEAT;
		EString							AdditiveClipName;
		EString							AdditiveReferenceClipName;
		TArray<EString>					AdditiveBoneNames;
		TArray<FLOAT>					AdditiveBoneWeights;
		FLOAT							AdditiveWeight = 1.0f;
		FLOAT							AdditivePlayRate = 1.0f;
		// Procedural aim chain, resolved root first from AimOffsetBoneName.
		BOOL32							bAimOffsetEnabled = FALSE;
		FLOAT							AimOffsetWeight = 1.0f;
		FLOAT							AimOffsetYaw = 0.0f;
		FLOAT							AimOffsetPitch = 0.0f;
		EString							AimOffsetBoneName;
		INT32							AimOffsetChainLength = 2;
		TArray<INT32>					AimOffsetChain;
		TArray<FLOAT>					AimOffsetChainWeights;
		// Base-clip state windows; the dispatcher owns the containers and dispatch helpers.
		FAnimNotifyDispatcher			NotifyDispatcher;
		// Root-motion state (extraction, pending/applied delta, enabled/bone configuration).
		FAnimRootMotionController		RootMotionController;
		FLOAT							CrossFadeDuration = 0.0f;
		FLOAT							CrossFadeRemaining = 0.0f;
		// The last delta each player actually advanced by. The inertial velocity of the
		// outgoing base clip must divide by the interval that player moved over, not by the
		// current frame's delta (the outgoing player is already frozen by then).
		FLOAT							CurrentClipAdvanceDelta = 0.0f;
		FLOAT							PreviousClipAdvanceDelta = 0.0f;
		INT32							CurrentClipIndex = -1;
		// Two-bone IK authored state. Bone names are resolved to indices whenever the binding
		// changes, so the evaluation path never performs name lookups.
		BOOL32							bTwoBoneIKEnabled = FALSE;
		FLOAT							TwoBoneIKWeight = 1.0f;
		EString							TwoBoneIKUpperBoneName;
		EString							TwoBoneIKLowerBoneName;
		EString							TwoBoneIKEndBoneName;
		Vector3							TwoBoneIKTargetWorld = Vector3::Zero();
		Vector3							TwoBoneIKPoleWorld = Vector3::Zero();
		INT32							TwoBoneIKUpperBoneIndex = -1;
		INT32							TwoBoneIKLowerBoneIndex = -1;
		INT32							TwoBoneIKEndBoneIndex = -1;
		// Set by every call that changes what the pose should be: play, stop, seek, asset
		// change, skeleton change. Cleared once Update has written the pose.
		BOOL32							bPoseDirty = FALSE;
		INT32							AnimationBoneLODDepth = 0;
	};

}
