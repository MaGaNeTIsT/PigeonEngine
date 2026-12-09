#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	class ESkeletonAnimation;
	class ESkeletonBinding;
	struct ESkeletonAnimationClip;

	/*
	* Bone semantics for one skeleton. Profiles are optional: an explicit BoneMap always
	* wins, while profiles let the editor auto-map two rigs that use different names for the
	* same joints (pelvis/hips, upperarm_l/LeftArm, ...).
	*/
	struct FAnimRetargetProfileBone
	{
	public:
		EString	BoneName;
		EString	Semantic;
	};

	struct FAnimRetargetProfileChain
	{
	public:
		EString			Name;
		TArray<EString>	BoneNames;
	};

	struct FAnimRetargetProfile
	{
	public:
		EString						SkeletonName;
		TArray<FAnimRetargetProfileBone>	Bones;
		TArray<FAnimRetargetProfileChain>	Chains;

		void Reset();
	};

	/*
	* A retarget pose is a complete local-space reference pose for one skeleton. Only the
	* bones that differ from the skeleton bind pose are stored, so an untouched asset is small
	* and a captured pose stays readable.
	*/
	struct FAnimRetargetPoseBone
	{
	public:
		EString			BoneName;
		EBoneTransform	Transform;
	};

	struct FAnimRetargetPose
	{
	public:
		EString						SkeletonName;
		TArray<FAnimRetargetPoseBone>	Bones;

		void Reset();
		// Fills OutPose from the skeleton bind pose and applies every override. Bones that no
		// longer exist are reported through OutWarnings when the caller supplies a list.
		BOOL32 BuildPose(const ESkeleton& InSkeleton, TArray<EBoneTransform>& OutPose
			, TArray<EString>* OutWarnings = nullptr) const;
		// Stores only bones that differ from the skeleton bind pose. InPose must be indexed by
		// skeleton bone index. Returns FALSE when the pose size does not match the skeleton.
		BOOL32 CaptureFromPose(const ESkeleton& InSkeleton, const TArray<EBoneTransform>& InPose
			, FLOAT InTolerance = 1.0e-4f);
	};

	struct FAnimRetargetBoneMapEntry
	{
	public:
		EString	SourceBoneName;
		EString	TargetBoneName;
	};

	/*
	* The parsed retarget asset. The JSON text is the authoring source; this object validates
	* the mapping and stores the reference poses used by the offline baker.
	*
	* RootMotionScale 0 means "derive from the reference proportions"; a positive value is an
	* explicit multiplier. This keeps the default useful for two rigs with different heights
	* while still allowing art-directed scaling.
	*/
	class EAnimRetarget : public EObjectBase, public EResourceInterface
	{
		CLASS_VIRTUAL_NOCOPY_BODY(EAnimRetarget)

	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;

	public:
		void	Reset();
		BOOL32	IsValid() const;
		PE_NODISCARD BOOL32 HasCompleteAdditiveSettings() const;

	public:
		EString		Name;
		EString		SourceSkeletonName;
		EString		TargetSkeletonName;
		FAnimRetargetProfile	SourceProfile;
		FAnimRetargetProfile	TargetProfile;
		FAnimRetargetPose		SourceRetargetPose;
		FAnimRetargetPose		TargetRetargetPose;
		TArray<FAnimRetargetBoneMapEntry>	BoneMap;
		BOOL32		bRetargetRootMotion = TRUE;
		/*
		* The target bone that carries root translation. Empty uses the target skeleton's
		* parentless root. UE4/UE5 Mannequin skeletons keep their animated root on a child
		* named "root"; naming it here applies the scaled source delta to that bone instead of
		* the synthetic RootNode, which keeps the target's native root-motion axis and basis.
		*/
		EString		TargetRootMotionBoneName;
		FLOAT		RootMotionScale = 0.0f;
		/*
		* Rotation that maps the source component-space root displacement into the target
		* component basis. Identity keeps rigs that already share a basis (UE Mannequin).
		* Goblin uses X+90 so its source -Z-up/Z-forward root motion becomes +Y-up/-Z-forward.
		*/
		Quaternion	ComponentBasis = Quaternion::Identity();
		// Target bones that should follow the source component-space position instead of
		// keeping their target reference translation. Needed by rigs whose IK foot targets
		// are parented to the root instead of the corresponding lower-leg bone.
		TArray<EString>	ComponentPositionBones;
		/*
		* Additive source clips are retargeted against a static reference pose at time 0 and
		* baked as a target full pose plus a copied target base clip. The existing Additive
		* node then computes and applies the delta; the runtime Retarget source node rejects
		* additive assets because it has no ApplyAdditive stage.
		*/
		BOOL32		bAdditive = FALSE;
		// When true, the additive reference clips follow the main clip time instead of the
		// default static time-0 reference pose. The consuming Additive node must set
		// SyncReference as well.
		BOOL32		bSyncReferenceTime = FALSE;
		EString		SourceReferenceClipName;
		EString		TargetReferenceAnimationAssetName;
		EString		TargetReferenceClipName;
		EString		SourceJson;
	};

	/*
	* Runtime retarget solve shared by the editor preview and the offline baker.
	*
	* The solve works in component space with the engine's row-vector convention:
	* Component = Local * ParentComponent. For every mapped bone the source rotation delta
	* from its reference pose is applied to the target reference rotation. Non-root target
	* positions keep the target reference local translation, which preserves the target
	* skeleton's bone lengths; the root carries the scaled source translation delta so root
	* motion survives the bake.
	*/
	class FAnimRetargeter
	{
	public:
		BOOL32	Build(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const EAnimRetarget& InDefinition, EString& OutError
			, TArray<EString>* OutWarnings = nullptr);
		void	Reset();
		PE_NODISCARD BOOL32 IsValid() const;

		// InSourcePose is indexed by source skeleton bone. OutTargetPose is sized to the
		// target skeleton and starts from the target reference pose.
		BOOL32	RetargetPose(const TArray<EBoneTransform>& InSourcePose
			, TArray<EBoneTransform>& OutTargetPose) const;

		/*
		* Additive solve: source and target reference poses are the static reference clips at
		* time 0. The output is a full target pose; subtracting the target reference pose gives
		* the target-space additive delta.
		*/
		BOOL32	RetargetPoseAdditive(const TArray<EBoneTransform>& InSourcePose
			, const TArray<EBoneTransform>& InSourceReferencePose
			, const TArray<EBoneTransform>& InTargetReferencePose
			, TArray<EBoneTransform>& OutTargetPose) const;

		PE_NODISCARD FLOAT GetAutoRootMotionScale() const;
		PE_NODISCARD FLOAT GetEffectiveRootMotionScale() const;
		PE_NODISCARD INT32 GetTargetRootMotionBoneIndex() const { return m_TargetRootIndex; }
		// Rotation that maps source component-space root displacement into the target
		// component basis. Derived from the two reference root rotations.
		PE_NODISCARD const Quaternion& GetSourceToTargetBasis() const { return m_SourceToTargetBasis; }
		PE_NODISCARD const TArray<FAnimRetargetBoneMapEntry>& GetBoneMap() const;
		PE_NODISCARD const TArray<INT32>& GetTargetHierarchyOrder() const;

		/*
		* Editor helper. Matches profile semantics first, then normalised names, then exact
		* names, and finally maps the source root to the target root when nothing else did.
		* The result is a starting point; callers should let the user review it.
		*/
		static BOOL32 BuildAutoBoneMap(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const FAnimRetargetProfile& InSourceProfile, const FAnimRetargetProfile& InTargetProfile
			, TArray<FAnimRetargetBoneMapEntry>& OutBoneMap, EString& OutError);

		// Exposed for the editor's profile helper and tests. Returns an empty string when the
		// name does not match a known humanoid semantic.
		PE_NODISCARD static EString GetHumanoidSemantic(const EString& InBoneName);

	private:
		struct FBinding
		{
			INT32	SourceBoneIndex = -1;
			INT32	TargetBoneIndex = -1;
			BOOL32	bRoot = FALSE;
			BOOL32	bComponentPosition = FALSE;
		};

	private:
		BOOL32	BuildReferencePoses(const EAnimRetarget& InDefinition, EString& OutError
			, TArray<EString>* OutWarnings);
		BOOL32	BuildBindings(const EAnimRetarget& InDefinition, EString& OutError
			, TArray<EString>* OutWarnings);
		void	ComputeReferenceComponents();
		void	ComputeExtents();
		BOOL32	BuildHierarchyOrder(const ESkeleton& InSkeleton, TArray<INT32>& OutOrder
			, EString& OutError) const;
		void	ComputePoseComponents(const ESkeleton& InSkeleton, const TArray<INT32>& InOrder
			, const TArray<EBoneTransform>& InPose, TArray<Matrix4x4>& OutComponents) const;
		void	ComputeReferenceRotations(const TArray<Matrix4x4>& InComponents
			, TArray<Quaternion>& OutRotations) const;
		BOOL32	RetargetPoseInternal(const TArray<EBoneTransform>& InSourcePose
			, const TArray<EBoneTransform>& InSourceReferencePose
			, const TArray<EBoneTransform>& InTargetReferencePose
			, const TArray<Matrix4x4>& InSourceComponents
			, const TArray<Matrix4x4>& InSourceReferenceComponents
			, const TArray<Matrix4x4>& InTargetReferenceComponents
			, const TArray<Quaternion>& InSourceReferenceRotations
			, const TArray<Quaternion>& InTargetReferenceRotations
			, BOOL32 bInAdditive, TArray<EBoneTransform>& OutTargetPose) const;
		PE_NODISCARD static Vector3 GetMatrixPosition(const Matrix4x4& InMatrix);
		// Component-space height of the humanoid pelvis above the skeleton root. Falls back
		// to the full component extent when the skeleton has no recognizable pelvis/root.
		PE_NODISCARD static FLOAT ComputeReferenceHeight(const ESkeleton& InSkeleton
			, const TArray<Matrix4x4>& InComponents);

	private:
		const ESkeleton*	m_SourceSkeleton = nullptr;
		const ESkeleton*	m_TargetSkeleton = nullptr;
		BOOL32				m_bValid = FALSE;
		BOOL32				m_bRetargetRootMotion = TRUE;

		TArray<EBoneTransform>	m_SourceReferencePose;
		TArray<EBoneTransform>	m_TargetReferencePose;
		TArray<Matrix4x4>		m_SourceReferenceComponents;
		TArray<Matrix4x4>		m_TargetReferenceComponents;
		TArray<Quaternion>		m_SourceReferenceRotations;
		TArray<Quaternion>		m_TargetReferenceRotations;
		TArray<INT32>			m_SourceOrder;
		TArray<INT32>			m_TargetOrder;
		TArray<FBinding>		m_Bindings;
		// Target bone index -> binding index, or -1. Built once with the bindings.
		TArray<INT32>			m_BindingByTarget;
		// Per-frame solve scratch, reused across evaluations. A retargeter is owned by one
		// node/component and is not evaluated concurrently with itself.
		mutable TArray<Matrix4x4>	m_SourceComponentsScratch;
		mutable TArray<Quaternion>	m_SourceComponentRotationsScratch;
		mutable TArray<Matrix4x4>	m_TargetComponentsScratch;
		mutable TArray<Quaternion>	m_TargetComponentRotationsScratch;
		mutable TArray<Vector3>		m_TargetComponentScalesScratch;
		TArray<FAnimRetargetBoneMapEntry>	m_BoneMap;
		INT32					m_SourceRootIndex = -1;
		INT32					m_TargetRootIndex = -1;
		Quaternion				m_SourceToTargetBasis = Quaternion::Identity();
		FLOAT					m_AutoRootMotionScale = 1.0f;
		FLOAT					m_EffectiveRootMotionScale = 1.0f;
	};

	struct FAnimRetargetBakeOptions
	{
	public:
		EString				OutputAssetName;
		// Empty means every clip in the source asset.
		TArray<EString>		ClipNames;
		FLOAT				SampleRate = 30.0f;
		BOOL32				bReduceKeys = TRUE;
		BOOL32				bCopyNotifies = TRUE;
		BOOL32				bCopyFloatCurves = TRUE;
		BOOL32				bCopyTags = TRUE;
		BOOL32				bOverwrite = FALSE;
	};

	struct FAnimRetargetBakeResult
	{
	public:
		const class ESkeletonAnimationAsset*	Asset = nullptr;
		INT32										ClipCount = 0;
		INT32										KeyCount = 0;
		// Stable fingerprint of the definition, skeletons, source clips and options. BakeAndSave
		// writes it as a sidecar stamp so the demo can invalidate target-native MM bakes.
		UINT64										Fingerprint = 0u;
		// Additive bake copies the target reference clip into the output asset so the
		// existing Additive node can use it as the reference pose.
		EString										ReferenceClipName;
		INT32										ReferenceClipCount = 0;
		TArray<EString>							Warnings;
	};

	/*
	* Fingerprint of every input that can change an offline retarget bake. It only hashes
	* stable content (JSON, skeleton bones, clip identity/keys and options), so the value can
	* be compared across process restarts.
	*/
	UINT64 ComputeRetargetBakeFingerprint(const EAnimRetarget& InDefinition
		, const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
		, const ESkeletonAnimation& InSourceAnimation
		, const FAnimRetargetBakeOptions& InOptions
		, const ESkeletonAnimation* InTargetReferenceAnimation = nullptr);

	/*
	* Offline bake: samples a source animation asset, retargets every frame and writes a
	* target-skeleton animation resource. BakeResource keeps everything in memory for the
	* editor preview; BakeAndSave also publishes the PAsset.
	*/
	class FAnimRetargetBaker
	{
	public:
		BOOL32	BakeResource(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const EAnimRetarget& InDefinition, const ESkeletonAnimation& InSourceAnimation
			, const FAnimRetargetBakeOptions& InOptions, ESkeletonAnimation*& OutResource
			, FAnimRetargetBakeResult& OutResult, EString& OutError
			, const ESkeletonAnimation* InTargetReferenceAnimation = nullptr);
#if ENGINE_EDITOR_ONLY
		BOOL32	BakeAndSave(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const EAnimRetarget& InDefinition, const ESkeletonAnimation& InSourceAnimation
			, const FAnimRetargetBakeOptions& InOptions, FAnimRetargetBakeResult& OutResult
			, EString& OutError);
#endif

	private:
		BOOL32	BuildTargetClip(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const FAnimRetargeter& InRetargeter, const ESkeletonAnimation& InSourceAnimation
			, const ESkeletonAnimationClip& InSourceClip, INT32 InSourceClipIndex
			, const FAnimRetargetBakeOptions& InOptions, ESkeletonAnimationClip& OutClip
			, INT32& OutKeyCount, TArray<EString>& OutWarnings
			, const ESkeletonAnimationClip* InSourceReferenceClip = nullptr
			, const ESkeletonAnimationClip* InTargetReferenceClip = nullptr
			, const ESkeletonBinding* InTargetReferenceBinding = nullptr
			, INT32 InSourceReferenceClipIndex = -1, INT32 InTargetReferenceClipIndex = -1
			, BOOL32 bInSyncReferenceTime = FALSE) const;
	};

}
