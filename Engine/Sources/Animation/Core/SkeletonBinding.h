#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonAnimation;
	struct ESkeletonAnimationClip;

	/*
	* The runtime link between one skeleton and one animation asset.
	*
	* An animation asset authors its curves by bone name, while the sampler writes into a
	* bone-indexed pose buffer. Resolving those names on every frame would put a hash lookup
	* on every curve of every character; this object resolves them once, when the pair is
	* bound, and keeps one index array per clip.
	*
	* A curve whose bone does not exist in the target skeleton is stored as -1 and skipped
	* by the player. That makes a partial or slightly different skeleton usable instead of
	* failing the whole animation, and the missing count is kept for the editor and for the
	* warning emitted at bind time.
	*/
	/* Cached root motion source chain for one clip. Built once when the skeleton and
	* animation pair is bound so runtime sampling does not resolve bone or curve names. */
	struct FClipRootMotionBinding
	{
	public:
		BOOL32			bValid = FALSE;
		INT32			SourceBoneIndex = -1;
		// Source bone followed by its ancestors up to the skeleton root. ChainCurveIndices
		// is parallel: the clip curve driving the bone in this chain, or -1 for bind default.
		TArray<SHORT>	ChainBoneIndices;
		TArray<INT32>	ChainCurveIndices;
		// Component-space rigid reference at clip time zero, used as the root motion origin.
		Vector3			ReferencePosition = Vector3::Zero();
		Quaternion		ReferenceRotation = Quaternion::Identity();
	};

	class ESkeletonBinding
	{
	public:
		/*
		* Resolves every curve of every clip against InSkeleton. Returns FALSE when either
		* side is invalid or when no curve at all could be bound, in which case the binding
		* is left empty.
		*/
		BOOL32 Bind(const ESkeleton* InSkeleton, const ESkeletonAnimation* InAnimation);
		void Unbind();

		PE_NODISCARD BOOL32 IsValid() const;
		/*
		* Animation bone LOD: bones deeper than InDepth keep their skeleton bind transform and
		* their curves are not sampled. 0 means every bone is active. The threshold is a bone
		* hierarchy depth, not a count; the root is depth 0.
		*/
		void SetBoneLODDepth(INT32 InDepth);
		PE_NODISCARD INT32 GetBoneLODDepth() const;
		PE_NODISCARD BOOL32 IsBoneActive(INT32 InSkeletonBoneIndex) const;
		// Empty means every bone is active (depth 0). The container builder treats an empty
		// mask as the full skeleton, so this is also the LOD-disabled case.
		PE_NODISCARD const TArray<BOOL32>& GetBoneActiveMask() const;
		PE_NODISCARD const ESkeleton* GetSkeleton() const;
		PE_NODISCARD const ESkeletonAnimation* GetAnimation() const;
		PE_NODISCARD INT32 GetMissingBoneNum() const;

		/*
		* The skeleton bone index driven by InCurveIndex of the clip at InClipIndex, or -1
		* when that curve has no matching bone. Both indices are the same indices the
		* animation asset itself uses, so a player can keep a clip index and a curve loop.
		*/
		PE_NODISCARD INT32 GetBoneIndex(INT32 InClipIndex, INT32 InCurveIndex) const;

		// Root motion metadata is resolved against this binding's skeleton and animation.
		PE_NODISCARD BOOL32 HasClipRootMotion(INT32 InClipIndex) const;
		PE_NODISCARD INT32 GetClipRootMotionBoneIndex(INT32 InClipIndex) const;
		PE_NODISCARD BOOL32 GetClipRootMotionReference(INT32 InClipIndex, Vector3& OutPosition
			, Quaternion& OutRotation) const;
		/* Samples the configured source bone's component-space rigid transform at a clip
		* key time (ticks, clamped to the clip). Independent of the active LOD bone mask. */
		PE_NODISCARD BOOL32 SampleClipRootMotionBoneTransform(INT32 InClipIndex, FLOAT InKeyTime
			, Vector3& OutPosition, Quaternion& OutRotation) const;

	private:
		void RebuildBoneDepths();
		void RebuildBoneLODMask();

	private:
		const ESkeleton*			Skeleton = nullptr;
		const ESkeletonAnimation*	Animation = nullptr;
		// One array per clip, parallel to ESkeletonAnimationClip::AnimationCurves.
		TArray<TArray<INT32>>		ClipCurveBoneIndices;
		// Hierarchy depth per skeleton bone, built once when the binding binds.
		TArray<INT32>				BoneDepths;
		// One entry per clip; valid only for clips with an enabled root motion profile.
		TArray<FClipRootMotionBinding>	ClipRootMotions;
		// Parallel to the skeleton's bones; empty means every bone is active.
		TArray<BOOL32>				BoneActive;
		INT32						BoneLODDepth = 0;
		INT32						MissingBoneNum = 0;
	};

}
