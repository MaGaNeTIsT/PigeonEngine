#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{

	// Clip tag written by an additive retarget bake when Sync Reference Time generated a
	// time-varying target reference clip. An Additive node consuming that reference must set
	// SyncReference so the reference is sampled at the same playhead time as the output clip.
	constexpr const CHAR* RetargetSyncReferenceTimeClipTag = "RetargetSyncReferenceTime";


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
		* parentless root; naming a child root bone applies the scaled source delta to that
		* bone instead of the synthetic root node, keeping the target's native root-motion
		* axis and basis.
		*/
		EString		TargetRootMotionBoneName;
		FLOAT		RootMotionScale = 0.0f;
		/*
		* Rotation that maps the source component-space root displacement into the target
		* component basis. Identity keeps rigs that already share a basis; rigs with a
		* different up/forward layout set the rotation from source axes to target axes.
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

}
