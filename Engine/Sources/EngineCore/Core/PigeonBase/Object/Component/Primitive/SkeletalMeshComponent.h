#pragma once

#include <CoreMinimal.h>
#include "MeshComponent.h"
#include <Animation/Core/AnimationBoneLOD.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <Animation/Runtime/AnimWorldQuery.h>
#include <Animation/Core/AnimationTypes.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	class EMesh;
	class ESkinnedMesh;
	class ESkinnedMeshAsset;
	class ESkeletonAsset;
	class ESkeletonAnimationAsset;
	class ESkeletonAnimation;
	class EAnimRetarget;
	class EAnimInstance;
	class EAnimBlendSpace;
	class EAnimGraph;
	class EAnimStateMachine;
	class EAnimStateMachineInstance;
	class EAnimMontage;
	class EAnimMontageInstance;
	class PWorld;
	struct FAnimPose;
	struct FAnimAdvanceResult;
	struct FAnimRootMotionDelta;
	struct FMotionMatchingIntent;
	enum EAnimationLoopMode : UINT8;

	/*
	* Pure classification helpers for multi-level bone LOD. Kept outside the component so
	* tests can verify hysteresis without a world/controller.
	*/
	namespace EAnimationBoneLOD
	{
		// InDistanceSquared < 0 means "no controller"; returns level 0 in that case.
		INT32	ResolveLevel(const TArray<FLOAT>& InDistances, FLOAT InDistanceSquared
			, FLOAT InHysteresis, INT32 InCurrentLevel);
		// Clamps the level to the depth table; empty depths use the legacy near/far pair.
		INT32	ResolveDepth(const TArray<INT32>& InDepths, INT32 InLevel
			, INT32 InLegacyNearDepth, INT32 InLegacyFarDepth);
	}

	/*
	* A skinned mesh primitive. Its material slots and its mesh handle live on the mesh base;
	* what is left here is the mesh and skeleton handles, the bone pool the animation writes
	* into, and the reporting that turns those into a snapshot.
	*/
	class PSkeletalMeshComponent : public PMeshComponent, public IAnimWorldQuery
	{

		CLASS_VIRTUAL_NOCOPY_BODY(PSkeletalMeshComponent)

	public:
		// IAnimWorldQuery: ground raycast for motion-matching foot placement.
		PE_NODISCARD virtual BOOL32 RaycastGround(const Vector3& InOrigin
			, const Vector3& InDirection, FLOAT InMaxDistance, FAnimWorldRayHit& OutHit) const override;

		const ESkinnedMeshAsset*        GetMeshAsset() const;
		const ESkeletonAsset*           GetSkeletonAsset() const;
		// File/UI names: the loaded asset's name, or the last requested name while the
		// asynchronous load is pending. Saving a freshly loaded level must not lose them.
		PE_NODISCARD const EString&     GetMeshAssetName() const;
		PE_NODISCARD const EString&     GetSkeletonAssetName() const;
		void                            SetMeshAsset(const ESkinnedMeshAsset* InMeshAsset);
		void                            SetSkeletonAsset(const ESkeletonAsset* InSkeletonAsset);
		const ESkeletonBoneMemoryPool&  GetBoneMemoryPool() const;
		ESkeletonBoneMemoryPool&        GetBoneMemoryPool();
		/*
		* Current-pose component-local AABB for editor bounds/picking. Skinning the mesh
		* bind bound per bone keeps the box centered/oriented with the rendered pose instead
		* of with the static bind AABB when a non-root motion bone moves the actor.
		*/
		PE_NODISCARD virtual const EBoundAABB GetComponentBound() const override;
		// Call this after writing the bone matrices, which is what the animation update does.
		// Nothing else can see that they moved, so without this call the render side keeps the
		// previous pose.
		void                            MarkBoneMemoryPoolDirty();
		// Profiles only: returns how many components advanced their animation since the last
		// call and resets the count. EMainManager::Update publishes it once per frame.
		PE_NODISCARD static UINT32      ConsumeAnimatedCharacterNum();
		/*
		* Game thread: binds a skinned mesh and its skeleton to this component without waiting for them.
		* Both are asked for now - an already loaded pair is applied before this call returns - and the
		* binding is retried every frame until both exist, because the mesh's skin stream is indexed
		* against the skeleton and a half applied pair could not be drawn anyway. The bone pool is
		* rebuilt from the skeleton by SetSkeletonAsset, which is why the mesh goes in first.
		*/
		void                            RequestSkeletalMeshAssets(const EString& InMeshAssetName, const EString& InSkeletonAssetName
			, const FAssetImportSource* InImportSource = nullptr);
		// Drops the mesh/skeleton pair and returns the component to an empty skinned primitive.
		void                            ClearSkeletalMeshAssets();

		// Animation START
	public:
		PE_NODISCARD const ESkeletonAnimationAsset* GetAnimationAsset() const;
		PE_NODISCARD EAnimInstance*                 GetAnimInstance() const;
		// Gameplay animation-event subscription. Handle 0 means there is no anim instance.
		FDelegateHandle                             AddAnimNotifyListener(const TFunction<void(const FAnimNotifyEvent&, EAnimNotifyPhase)>& InListener);
		BOOL32                                      RemoveAnimNotifyListener(const FDelegateHandle& InHandle);
		// 0 means "advance on every animation tick". A positive value accumulates delta and
		// advances at that frequency, which is the first animation-LOD knob.
		void                                        SetAnimationUpdateRate(FLOAT InRateHz);
		PE_NODISCARD FLOAT                          GetAnimationUpdateRate() const;
		// Distance-based update-rate LOD. Distance 0 disables it; beyond the distance the
		// effective rate is clamped to the LOD rate.
		void                                        SetAnimationLODDistance(FLOAT InDistance);
		PE_NODISCARD FLOAT                          GetAnimationLODDistance() const;
		void                                        SetAnimationLODRate(FLOAT InRateHz);
		PE_NODISCARD FLOAT                          GetAnimationLODRate() const;
		// Animation bone LOD level: 0 keeps every bone, higher levels progressively remove
		// outer bone layers, and level 12 reaches the skeleton core. The implementation maps
		// the level to a hierarchy-depth threshold; this is the public authoring value.
		void                                        SetAnimationBoneLODLevel(INT32 InLevel);
		PE_NODISCARD INT32                          GetAnimationBoneLODLevel() const;
		// Compatibility aliases: the old "Depth" names now take/return an LOD level.
		void                                        SetAnimationBoneLODDepth(INT32 InLevel);
		PE_NODISCARD INT32                          GetAnimationBoneLODDepth() const;
		// Distance-based bone LOD. Beyond this distance, AnimationBoneLODFarLevel replaces the
		// authored near level. Distance 0 disables the switch.
		void                                        SetAnimationBoneLODDistance(FLOAT InDistance);
		PE_NODISCARD FLOAT                          GetAnimationBoneLODDistance() const;
		void                                        SetAnimationBoneLODFarLevel(INT32 InLevel);
		PE_NODISCARD INT32                          GetAnimationBoneLODFarLevel() const;
		void                                        SetAnimationBoneLODFarDepth(INT32 InLevel);
		PE_NODISCARD INT32                          GetAnimationBoneLODFarDepth() const;
		/*
		* N-level distance bone LOD. Distances are ascending boundaries between distance levels;
		* Levels has distances.Num() + 1 entries and each entry is an animation LOD level.
		* Empty arrays fall back to the near/far fields above.
		*/
		void                                        SetAnimationBoneLODDistances(const TArray<FLOAT>& InDistances);
		PE_NODISCARD TArray<FLOAT>                  GetAnimationBoneLODDistances() const;
		void                                        SetAnimationBoneLODLevels(const TArray<INT32>& InLevels);
		PE_NODISCARD TArray<INT32>                  GetAnimationBoneLODLevels() const;
		void                                        SetAnimationBoneLODDepths(const TArray<INT32>& InLevels);
		PE_NODISCARD TArray<INT32>                  GetAnimationBoneLODDepths() const;
		void                                        SetAnimationBoneLODHysteresis(FLOAT InHysteresis);
		PE_NODISCARD FLOAT                          GetAnimationBoneLODHysteresis() const;
		// Distance LOD tier currently selected by the controller distance (0..N).
		PE_NODISCARD INT32                          GetCurrentAnimationBoneLODDistanceLevel() const;
		PE_NODISCARD INT32                          GetCurrentAnimationBoneLODLevel() const;
		// Effective hierarchy-depth threshold derived from the current animation LOD level.
		PE_NODISCARD INT32                          GetEffectiveAnimationBoneLODDepth() const;
		PE_NODISCARD INT32                          GetMaxAnimationBoneDepth() const;
		PE_NODISCARD INT32                          GetMaxAnimationBoneLODLevel() const;
		PE_NODISCARD INT32                          GetAnimationBoneCount() const;
		PE_NODISCARD INT32                          GetActiveAnimationBoneCount() const;
		PE_NODISCARD FLOAT                          GetEffectiveAnimationUpdateRate() const;
		// Interpolate between the last two low-rate poses for the render snapshot. Disabling
		// this gives the cheaper hold-last-pose behavior.
		void                                        SetInterpolateAnimationUpdates(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32                         IsInterpolatingAnimationUpdates() const;
		/*
		* Game thread: binds an already loaded animation asset to this component's skeleton.
		* Returns FALSE when either side is not loaded or no curve could be bound; the asset
		* is still remembered, so a later skeleton change retries the bind.
		*/
		BOOL32                                      SetAnimationAsset(const ESkeletonAnimationAsset* InAnimationAsset);
		/*
		* Game thread: asks the animation manager for an asset without waiting. The request
		* is retried every frame until the asset and this component's skeleton are both
		* present, then the asset is applied. InImportSource is the editor fallback that
		* imports the raw FBX when the PAsset is not on disk yet.
		*
		* bInAutoPlayFirstClip plays clip 0 once the bind succeeds, which is what a demo or
		* a simple prop wants. A caller that selects its clip by name passes FALSE and calls
		* PlayAnimation after the asset arrives.
		*/
		void                                        RequestAnimationAsset(const EString& InAnimationAssetName
			, const FAssetImportSource* InImportSource = nullptr, BOOL32 bInAutoPlayFirstClip = FALSE);

		// InFadeSeconds blends from the clip that is currently playing to the new one.
		// Zero switches immediately; a positive value crossfades over that many seconds.
		BOOL32                                      PlayAnimation(const EString& InClipName, BOOL32 InIsLoop = TRUE, FLOAT InPlayRate = 1.0f, FLOAT InFadeSeconds = 0.0f);
		BOOL32                                      PlayAnimation(INT32 InClipIndex, BOOL32 InIsLoop = TRUE, FLOAT InPlayRate = 1.0f, FLOAT InFadeSeconds = 0.0f);
		/*
		* Request a named animation asset and, once it is bound, play the named clip with the
		* exact loop mode. The deferred step runs from TickRender after the actor joined the
		* scene, which is what a level loader needs: during property reading nothing is loaded.
		*/
		void                                        RequestAnimation(const EString& InAnimationAssetName, const EString& InClipName
			, EAnimationLoopMode InLoopMode = ANIMATION_LOOP_REPEAT, FLOAT InPlayRate = 1.0f);
		// Name/playback state for files and UI: live values while playing, the last requested
		// values while the asset is still loading.
		PE_NODISCARD EString                        GetAnimationAssetName() const;
		PE_NODISCARD EString                        GetAnimationClipName() const;
		PE_NODISCARD EAnimationLoopMode             GetAnimationRequestedLoopMode() const;
		PE_NODISCARD FLOAT                          GetAnimationPlayRate() const;
		// Named float curve from the final evaluated pose; 0 when the curve is absent.
		PE_NODISCARD FLOAT                          GetAnimationCurveValue(const EString& InName) const;
		void                                        PauseAnimation();
		void                                        ResumeAnimation();
		void                                        StopAnimation();
		void                                        SetAnimationPlayRate(FLOAT InPlayRate);
		// Convenience form: TRUE maps to REPEAT, FALSE maps to ONCE.
		void                                        SetAnimationLoop(BOOL32 InIsLoop);
		void                                        SetAnimationLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD EAnimationLoopMode             GetAnimationLoopMode() const;
		void                                        SetAnimationPositionSeconds(FLOAT InPositionSeconds);
		// Animation END

		// State machine START
	public:
		// Binds an already parsed state machine. Its clip names are resolved against the
		// animation asset currently bound to this component.
		// Serialized asset reference: waits for the state machine PAsset, the component's
		// skeleton and its animation asset, then binds the instance. An empty name clears it.
		// State machine END

		// Blend space START
	public:
		/*
		* Binds an already loaded 1D/2D blend space. Its samples may reference clips from
		* different animation assets; Setting a blend space releases the state machine and the
		* single-clip base, because all three write the same base pose.
		*/
		BOOL32                                      SetBlendSpace(const EAnimBlendSpace* InBlendSpace);
		void                                        ClearBlendSpace();
		PE_NODISCARD const EAnimBlendSpace*         GetBlendSpace() const;
		// Serialized asset reference: loads the blend space, imports its sources on demand in
		// the editor, then binds it once the skeleton is available. An empty name clears it.
		void                                        RequestBlendSpace(const EString& InBlendSpaceAssetName);
		PE_NODISCARD EString                        GetBlendSpaceAssetName() const;
		// Runtime axis position. The authored values are applied again after a deferred bind.
		void                                        SetBlendSpacePosition(FLOAT InX, FLOAT InY);
		PE_NODISCARD FLOAT                          GetBlendSpacePositionX() const;
		PE_NODISCARD FLOAT                          GetBlendSpacePositionY() const;
		void                                        SetBlendSpaceSyncPhases(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32                         IsBlendSpaceSyncPhasesEnabled() const;
		// Blend space END

		// Animation layers START
	public:
		/*
		* Runtime layer APIs. Clips resolve against the component's bound animation asset, like
		* the state machine. Absolute layers blend their pose through a bone mask; additive
		* layers add the source-minus-reference delta. Both sit before the montage slot, so a
		* montage still wins. Authored layer settings will move to the graph asset/editor.
		*/
		BOOL32                                      SetAnimationLayer(const EString& InClipName
			, const TArray<EString>& InBoneNames, FLOAT InWeight = 1.0f
			, EAnimationLoopMode InLoopMode = ANIMATION_LOOP_REPEAT);
		void                                        ClearAnimationLayer();
		void                                        SetAnimationLayerWeight(FLOAT InWeight);
		PE_NODISCARD BOOL32                         HasAnimationLayer() const;

		BOOL32                                      SetAdditiveAnimationLayer(const EString& InClipName
			, const EString& InReferenceClipName, const TArray<EString>& InBoneNames
			, FLOAT InWeight = 1.0f);
		void                                        ClearAdditiveAnimationLayer();
		void                                        SetAdditiveAnimationLayerWeight(FLOAT InWeight);
		PE_NODISCARD BOOL32                         HasAdditiveAnimationLayer() const;

		// Parameter-driven procedural aim offset. Angles are degrees; the chain is the parent
		// chain of AimOffsetBone up to AimOffsetChainLength bones.
		void                                        SetAimOffsetEnabled(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32                         IsAimOffsetEnabled() const;
		void                                        SetAimOffsetWeight(FLOAT InWeight);
		PE_NODISCARD FLOAT                          GetAimOffsetWeight() const;
		void                                        SetAimOffsetAngles(FLOAT InYawDegrees, FLOAT InPitchDegrees);
		PE_NODISCARD FLOAT                          GetAimOffsetYaw() const;
		PE_NODISCARD FLOAT                          GetAimOffsetPitch() const;
		void                                        SetAimOffsetBone(const EString& InBoneName);
		PE_NODISCARD EString                        GetAimOffsetBone() const;
		void                                        SetAimOffsetChainLength(INT32 InLength);
		PE_NODISCARD INT32                          GetAimOffsetChainLength() const;
		// Animation layers END

		// Anim graph START
	public:
		BOOL32                                      SetAnimGraph(const EAnimGraph* InAnimGraph);
		void                                        ClearAnimGraph();
		PE_NODISCARD const EAnimGraph*              GetAnimGraph() const;
		// Serialized graph reference. Waits for the graph PAsset, the component skeleton and
		// (when the graph names one) the animation asset before compiling the runtime nodes.
		void                                        RequestAnimGraph(const EString& InAnimGraphAssetName);
		PE_NODISCARD EString                        GetAnimGraphAssetName() const;
		// Pose-input Retarget: forwards a full source-skeleton pose to the anim instance's
		// RetargetPose nodes. The instance copies it, so the source buffer may be reused.
		BOOL32                                      SetRetargetSourcePose(const ESkeleton* InSkeleton, const FAnimPose& InPose);
		void                                        ClearRetargetSourcePose();
#if ENGINE_EDITOR_ONLY
		// Preview-only graph asset overrides. Apply before SetAnimGraph and clear after the
		// graph has been built; they only live in the instance's runtime override tables.
		void                                        SetPreviewSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton);
		void                                        SetPreviewRetargetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget);
		void                                        SetPreviewAnimationOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation);
		void                                        ClearPreviewGraphOverrides();
#endif
		// Motion Matching trajectory input in component-local space. Re-call each frame to
		// refresh the future 0.2/0.4/0.6s samples.
		BOOL32                                      SetMotionMatchingInput(const Vector3& InDesiredVelocityLocal
			, FLOAT InDesiredYawRate = 0.0f);
		// Converts a world-space velocity into component-local animation space (applying the
		// component's world rotation and scale) before feeding the Motion Matching query.
		BOOL32                                      SetMotionMatchingInputFromWorldVelocity(
			const Vector3& InDesiredVelocityWorld, FLOAT InDesiredYawRate = 0.0f);
		// Authored skeletal rigs face -Z in component space; this returns that facing through
		// the component's world transform (including any display calibration rotation).
		PE_NODISCARD Vector3                        GetAnimationForwardVector() const;
		void                                        ClearMotionMatchingInput();
		PE_NODISCARD BOOL32                         HasMotionMatchingInput() const;
		void                                        SetMotionMatchingIntent(const FMotionMatchingIntent& InIntent);
		void                                        ClearMotionMatchingIntent();
		// Anim graph END

		// Animation parameters START
	public:
		// Runtime-only parameter values. They are compiled from the bound state machine asset;
		// calls return FALSE when no state machine is bound or the name/type does not exist.
		BOOL32                                      SetAnimationFloat(const EString& InName, FLOAT InValue);
		BOOL32                                      SetAnimationBool(const EString& InName, BOOL32 InValue);
		BOOL32                                      SetAnimationTrigger(const EString& InName);
		BOOL32                                      SetAnimationVector(const EString& InName, const Vector3& InValue);
		BOOL32                                      SetAnimationEnum(const EString& InName, INT32 InValue);
		PE_NODISCARD FLOAT                          GetAnimationFloat(const EString& InName) const;
		PE_NODISCARD Vector3                        GetAnimationVector(const EString& InName) const;
		PE_NODISCARD INT32                          GetAnimationEnum(const EString& InName) const;
		PE_NODISCARD BOOL32                         GetAnimationBool(const EString& InName) const;
		// Animation parameters END

		// Two-Bone IK START
	public:
		BOOL32                                      IsTwoBoneIKEnabled() const;
		void                                        SetTwoBoneIKEnabled(BOOL32 InIsEnabled);
		PE_NODISCARD FLOAT                          GetTwoBoneIKWeight() const;
		void                                        SetTwoBoneIKWeight(FLOAT InWeight);
		PE_NODISCARD EString                        GetTwoBoneIKUpperBone() const;
		PE_NODISCARD EString                        GetTwoBoneIKLowerBone() const;
		PE_NODISCARD EString                        GetTwoBoneIKEndBone() const;
		void                                        SetTwoBoneIKUpperBone(const EString& InBoneName);
		void                                        SetTwoBoneIKLowerBone(const EString& InBoneName);
		void                                        SetTwoBoneIKEndBone(const EString& InBoneName);
		PE_NODISCARD Vector3                        GetTwoBoneIKTarget() const;
		PE_NODISCARD Vector3                        GetTwoBoneIKPole() const;
		void                                        SetTwoBoneIKTarget(const Vector3& InWorldLocation);
		void                                        SetTwoBoneIKPole(const Vector3& InWorldLocation);
		// Two-Bone IK END

		// Montage START
	public:
		BOOL32                                      PlayMontage(const EAnimMontage* InMontage
			, const EString& InSectionName = EString(), FLOAT InPlayRate = 1.0f);
		void                                        StopMontage(FLOAT InBlendOutSeconds = -1.0f);
		void                                        StopMontage(const EString& InSlotName, FLOAT InBlendOutSeconds = -1.0f);
		void                                        PauseMontage();
		void                                        PauseMontage(const EString& InSlotName);
		void                                        ResumeMontage();
		void                                        ResumeMontage(const EString& InSlotName);
		void                                        SetMontagePositionSeconds(FLOAT InPositionSeconds);
		void                                        SetMontagePlayRate(FLOAT InPlayRate);
		void                                        SetMontageLoopMode(EAnimationLoopMode InLoopMode);
		PE_NODISCARD BOOL32                         IsMontagePlaying() const;
		PE_NODISCARD BOOL32                         IsMontagePlaying(const EString& InSlotName) const;
		PE_NODISCARD EAnimMontageInstance*          GetMontageInstance() const;
		PE_NODISCARD EAnimMontageInstance*          GetMontageInstanceBySlot(const EString& InSlotName) const;
		PE_NODISCARD INT32                          GetMontageInstanceCount() const;
		PE_NODISCARD EAnimMontageInstance*          GetMontageInstanceAt(INT32 InIndex) const;
		// Montage END

		// Root motion START
	public:
		void                                        SetRootMotionEnabled(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32                         IsRootMotionEnabled() const;
		// Base clip transition: authored opt-in for inertialized Play(fade) blending.
		void                                        SetBaseClipInertializationEnabled(BOOL32 InIsEnabled);
		PE_NODISCARD BOOL32                         IsBaseClipInertializationEnabled() const;
		// Root motion END

	protected:
		void                            RebuildBoneLODTables();
		void                            ResetBoneLODRuntimeState();
		// Material requests need the vertex axis of this concrete mesh layout.
		virtual BOOL32 ResolveMaterialVertexAxis(EShaderVertexFactoryType& OutVertexFactory, EShaderVertexProfile& OutProfile) const override;
		const ESkinnedMeshAsset*        MeshAsset;
		const ESkeletonAsset*           SkeletonAsset;
		EAnimInstance*                  AnimInstance;
		ESkeletonBoneMemoryPool         BoneMemoryPool;
		struct FBoneBindBoundCacheEntry
		{
			EBoundAABB	BindBound;
			Matrix4x4	InverseBind;
			BOOL32		bHasBindBound = FALSE;
		};
		mutable const ESkinnedMesh*					BindBoundCacheMesh = nullptr;
		mutable const ESkeleton*					BindBoundCacheSkeleton = nullptr;
		mutable TArray<FBoneBindBoundCacheEntry>	BindBoundCache;
		void BuildBoneBindBoundCache() const;
		// Kept separately from the loaded assets because asset loading is asynchronous.
		EString                         RequestedMeshAssetName;
		EString                         RequestedSkeletonAssetName;
		EString                         RequestedAnimationAssetName;
		EString                         RequestedAnimationClipName;
		EAnimationLoopMode              RequestedAnimationLoopMode = ANIMATION_LOOP_REPEAT;
		FLOAT                           RequestedAnimationPlayRate = 1.0f;
		// State machine asset name as stored in the level, plus the last name that actually
		// bound. Binding the same machine twice would restart its instance on every property
		// application, so the two are compared.
		// Blend space asset/state while the deferred load is pending. The position and sync
		// flag are stored here as well so saving before the asset arrives keeps them.
		EString                         RequestedBlendSpaceAssetName;
		EString                         BoundBlendSpaceAssetName;
		BOOL32                          bBlendSpaceImportAttempted = FALSE;
		BOOL32                          bBlendSpaceLoadRequested = FALSE;
		INT32                           BlendSpaceLoadWaitFrames = 0;
		TArray<EString>                 BlendSpaceSampleImportAttempted;
		EString                         RequestedAnimGraphAssetName;
		EString                         BoundAnimGraphAssetName;
		BOOL32                          bAnimGraphImportAttempted = FALSE;
		BOOL32                          bAnimGraphLoadRequested = FALSE;
		INT32                           AnimGraphLoadWaitFrames = 0;
		// The graph's clip source is requested once per graph request; the deferred step keeps
		// retrying every frame, so an unguarded RequestAnimationAsset would enqueue duplicates.
		BOOL32                          bAnimGraphAnimationAssetRequested = FALSE;
		FLOAT                           RequestedBlendSpaceX = 0.0f;
		FLOAT                           RequestedBlendSpaceY = 0.0f;
		BOOL32                          bRequestedBlendSpaceSync = TRUE;
		// Animation update-rate LOD: 0 = every animation tick, otherwise advance in accumulated
		// steps and hold the last pose between them.
		FLOAT                           AnimationUpdateRate = 0.0f;
		FLOAT                           AnimationLODDistance = 0.0f;
		FLOAT                           AnimationLODRate = 15.0f;
		INT32                           AnimationBoneLODLevel = 0;
		FLOAT                           AnimationBoneLODDistance = 0.0f;
		INT32                           AnimationBoneLODFarLevel = 8;
		TArray<FLOAT>                   AnimationBoneLODDistances;
		TArray<INT32>                   AnimationBoneLODLevels;
		FLOAT                           AnimationBoneLODHysteresis = 0.0f;
		INT32                           CurrentAnimationBoneLODDistanceLevel = 0;
		INT32                           LastEffectiveAnimationBoneLODDepth = -1;
		// Authored LOD level for the distance tier used this frame; GetCurrentAnimationBoneLODLevel
		// returns this, not the distance tier index.
		INT32                           LastCurrentAnimationBoneLODLevel = 0;
		// Cached effective table; rebuilt by the setters so the animation tick does not
		// allocate while resolving a level.
		TArray<FLOAT>                   RuntimeBoneLODDistances;
		TArray<INT32>                   RuntimeBoneLODDepths;
		FLOAT                           AnimationUpdateAccumulator = 0.0f;
		FLOAT                           LastEffectiveAnimationRate = 0.0f;
		BOOL32                          bAnimationUpdatePending = TRUE;
		BOOL32                          bInterpolateAnimationUpdates = TRUE;
		BOOL32                          bHasAnimationPoseHistory = FALSE;
		BOOL32                          bParallelEvaluationPending = FALSE;
		BOOL32                          bParallelInterpolation = FALSE;
		BOOL32                          bParallelHadHistory = FALSE;
		BOOL32                          bAnimationPoseHistoryCompact = FALSE;
		UINT32                          AnimationPoseContainerVersion = 0u;
		INT32                           AnimationPoseBoneNum = 0;
		TArray<EBoneTransform>          PreviousAnimationPose;
		TArray<EBoneTransform>          CurrentAnimationPose;
		TArray<EBoneTransform>          InterpolatedAnimationPose;

		// What this primitive reports to the render tier START
	public:
		// The name the render side builds this component's proxy under. It has to match the one
		// RSkeletalMeshSceneProxy registers itself with.
		PE_NODISCARD virtual const EName& GetRenderProxyTypeName() const override;
		// The mesh base reports the mesh and the material slots; a skinned primitive adds its
		// skeleton.
		virtual void CollectRenderAssets(FPrimitiveRenderAssetReport& InOutReport) const override;
		// The base fills identity, transform, flags and the two reports. A skinned primitive
		// adds the one thing that is neither an asset nor a shader value: where its bones are.
		PE_NODISCARD virtual BOOL32 BuildRenderSnapshot(FPrimitiveRenderSnapshot& OutSnapshot) const override;
		// What this primitive reports to the render tier END

	protected:
		// Pushes the stored position/sync flags into a freshly bound blend space.
		void ApplyBlendSpaceState();
		// Returns FALSE when the new capture cannot interpolate against the stored history
		// (container version or compact/dense mode changed).
		BOOL32 CaptureAnimationPoseSnapshot();
		void ApplyInterpolatedAnimationPose(FLOAT InAlpha);
		virtual void TickRenderImpl() override;
		/*
		* Animation runs in its own world phase, not from TickRenderImpl. Registering on scene
		* entry means the pose advances even when the owning actor is not tickable (a decorative
		* prop) and even when the render tree is clean (a paused player resumed this frame).
		*/
		virtual void BeginAddedToScene(PWorld* World) override;
		virtual void RemovedFromScene() override;
		virtual void HandleAnimationTick(FLOAT deltaTime) override;
		// Parallel evaluation handshake: the worker only builds the pose; completion commits
		// side effects and writes snapshots on the game thread.
		static void ParallelAnimationCommitCallback(void* InContext, EAnimInstance* InInstance
			, const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated);
		void FinishParallelAnimationEvaluation(EAnimInstance* InInstance
			, const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated);
		void WaitForAnimationEvaluation() const;

		// Render proxy functions START
	public:
		virtual void                CreateRenderState() override;
		virtual void                DestroyRenderState() override;
		virtual void                SendUpdateRenderState() override;
		// Render proxy functions END
	};

};
