#pragma once

#include <Animation/Retarget/AnimRetargetAsset.h>

namespace PigeonEngine
{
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

}
