#include <Animation/Core/AnimationPose.h>

#include <Animation/Core/AnimationBoneContainer.h>

namespace PigeonEngine
{

	namespace
	{
		constexpr FLOAT InertializationPi = 3.14159265358979323846f;

		void QuaternionToShortestAxisAngle(const Quaternion& InRotation
			, Vector3& OutAxis, FLOAT& OutAngle)
		{
			Quaternion Rotation = Quaternion::Normalize(InRotation);
			if (Rotation.w < 0.0f)
			{
				Rotation = Quaternion(-Rotation.x, -Rotation.y, -Rotation.z, -Rotation.w);
			}
			const FLOAT W = EMath::Clamp(Rotation.w, -1.0f, 1.0f);
			OutAngle = 2.0f * EMath::ACos(W);
			const FLOAT SinHalf = EMath::Sqrt(EMath::Max(0.0f, 1.0f - (W * W)));
			OutAxis = ((SinHalf > 1.0e-5f)
				? Vector3(Rotation.x / SinHalf, Rotation.y / SinHalf, Rotation.z / SinHalf)
				: Vector3::Zero());
		}

		Quaternion MakeShortestAxisAngle(const Vector3& InAxis, FLOAT InAngle)
		{
			const FLOAT TwoPi = 2.0f * InertializationPi;
			FLOAT Angle = EMath::FMod(InAngle, TwoPi);
			Vector3 Axis = InAxis;
			if (Angle < 0.0f)
			{
				Angle += TwoPi;
			}
			if (Angle > InertializationPi)
			{
				Angle = TwoPi - Angle;
				Axis = Vector3(-Axis.x, -Axis.y, -Axis.z);
			}
			if ((Angle <= 1.0e-5f) || (Axis.Length() <= 1.0e-5f))
			{
				return Quaternion::Identity();
			}
			return MakeQuaternion(Vector3::Normalize(Axis), Angle);
		}
	}

	void FAnimPose::Reset(INT32 InBoneNum)
	{
		const INT32 BoneNum = EMath::Max(InBoneNum, 0);
		LocalTransforms.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			LocalTransforms[BoneIndex] = EBoneTransform::Identity();
		}
		Curves.SetNum(0);
		RootMotion = FAnimRootMotionDelta();
		bValid = FALSE;
	}

	void FAnimPose::ResetToDefault(const ESkeleton& InSkeleton)
	{
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		const INT32 BoneNum = Bones.Num();
		LocalTransforms.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const EBoneData& Bone = Bones[BoneIndex];
			LocalTransforms[BoneIndex].Position = Bone.DefaultPosition;
			LocalTransforms[BoneIndex].Rotation = Bone.DefaultRotation;
			LocalTransforms[BoneIndex].Scaling = Bone.DefaultScaling;
		}
		Curves.SetNum(0);
		RootMotion = FAnimRootMotionDelta();
		bValid = TRUE;
	}

	void FAnimPose::ResetToDefault(const ESkeleton& InSkeleton, const FBoneContainer& InBoneContainer)
	{
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		const INT32 BoneNum = InBoneContainer.GetBoneNum();
		LocalTransforms.SetNum(BoneNum);
		for (INT32 CompactIndex = 0; CompactIndex < BoneNum; CompactIndex++)
		{
			const INT32 SkeletonIndex = InBoneContainer.GetSkeletonBoneIndex(CompactIndex);
			if ((SkeletonIndex >= 0) && (SkeletonIndex < Bones.Num()))
			{
				const EBoneData& Bone = Bones[SkeletonIndex];
				LocalTransforms[CompactIndex].Position = Bone.DefaultPosition;
				LocalTransforms[CompactIndex].Rotation = Bone.DefaultRotation;
				LocalTransforms[CompactIndex].Scaling = Bone.DefaultScaling;
			}
			else
			{
				LocalTransforms[CompactIndex] = EBoneTransform::Identity();
			}
		}
		Curves.SetNum(0);
		RootMotion = FAnimRootMotionDelta();
		bValid = TRUE;
	}

	void FAnimPose::CopyFrom(const FAnimPose& InOther)
	{
		// SetNum + element copy keeps the destination's capacity, which matters because the
		// graph output node copies a pose every frame.
		LocalTransforms.SetNum(InOther.LocalTransforms.Num());
		for (INT32 BoneIndex = 0; BoneIndex < InOther.LocalTransforms.Num(); BoneIndex++)
		{
			LocalTransforms[BoneIndex] = InOther.LocalTransforms[BoneIndex];
		}
		Curves.SetNum(InOther.Curves.Num());
		for (INT32 CurveIndex = 0; CurveIndex < InOther.Curves.Num(); CurveIndex++)
		{
			Curves[CurveIndex] = InOther.Curves[CurveIndex];
		}
		RootMotion = InOther.RootMotion;
		bValid = InOther.bValid;
	}

	void FAnimInertializationBlend::Reset()
	{
		bActive = FALSE;
		Duration = 0.0f;
		Elapsed = 0.0f;
		// SetNum(0) keeps capacity; Reset runs on every transition, not every frame, but the
		// buffers are sized to the full skeleton and reallocating them is still avoidable.
		PositionOffset.SetNum(0);
		ScalingOffset.SetNum(0);
		RotationDelta.SetNum(0);
		PositionVelocity.SetNum(0);
		ScalingVelocity.SetNum(0);
		AngularVelocity.SetNum(0);
		ExcludedBones.SetNum(0);
	}

	void FAnimInertializationBlend::Begin(const FAnimPose& InSource, const FAnimPose& InTarget
		, const TArray<EBoneTransform>& InSourceVelocity, FLOAT InDuration
		, const TArray<INT32>* InExcludedBoneIndices
		, const TArray<Vector3>* InSourceAngularVelocity)
	{
		Reset();
		if ((InDuration <= 1.0e-5f) || (!InSource.bValid) || (!InTarget.bValid)
			|| (InSource.LocalTransforms.Num() <= 0)
			|| (InSource.LocalTransforms.Num() != InTarget.LocalTransforms.Num()))
		{
			return;
		}
		if ((InSourceVelocity.Num() > 0) && (InSourceVelocity.Num() != InSource.LocalTransforms.Num()))
		{
			return;
		}
		if ((InSourceAngularVelocity) && (InSourceAngularVelocity->Num() > 0)
			&& (InSourceAngularVelocity->Num() != InSource.LocalTransforms.Num()))
		{
			return;
		}
		Duration = InDuration;
		Elapsed = 0.0f;
		const INT32 BoneNum = InSource.LocalTransforms.Num();
		PositionOffset.SetNum(BoneNum);
		ScalingOffset.SetNum(BoneNum);
		RotationDelta.SetNum(BoneNum);
		PositionVelocity.SetNum(BoneNum);
		ScalingVelocity.SetNum(BoneNum);
		AngularVelocity.SetNum(BoneNum);
		ExcludedBones.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const EBoneTransform& Source = InSource.LocalTransforms[BoneIndex];
			const EBoneTransform& Target = InTarget.LocalTransforms[BoneIndex];
			PositionOffset[BoneIndex] = Source.Position - Target.Position;
			ScalingOffset[BoneIndex] = Source.Scaling - Target.Scaling;
			Vector3 RotationAxis = Vector3::Zero();
			FLOAT RotationAngle = 0.0f;
			QuaternionToShortestAxisAngle(Quaternion::MultiplyQuaternion(
				Quaternion::Inverse(Target.Rotation), Source.Rotation), RotationAxis, RotationAngle);
			RotationDelta[BoneIndex] = RotationAxis * RotationAngle;

			PositionVelocity[BoneIndex] = Vector3::Zero();
			ScalingVelocity[BoneIndex] = Vector3::Zero();
			if (BoneIndex < InSourceVelocity.Num())
			{
				PositionVelocity[BoneIndex] = InSourceVelocity[BoneIndex].Position;
				ScalingVelocity[BoneIndex] = InSourceVelocity[BoneIndex].Scaling;
			}
			AngularVelocity[BoneIndex] = ((InSourceAngularVelocity)
				&& (BoneIndex < InSourceAngularVelocity->Num()))
				? (*InSourceAngularVelocity)[BoneIndex] : Vector3::Zero();
			ExcludedBones[BoneIndex] = FALSE;
		}
		if (InExcludedBoneIndices)
		{
			for (INT32 Index = 0; Index < InExcludedBoneIndices->Num(); Index++)
			{
				const INT32 BoneIndex = (*InExcludedBoneIndices)[Index];
				if ((BoneIndex >= 0) && (BoneIndex < ExcludedBones.Num()))
				{
					ExcludedBones[BoneIndex] = TRUE;
				}
			}
		}
		bActive = TRUE;
	}

	void FAnimInertializationBlend::Advance(FLOAT InDeltaSeconds)
	{
		if (bActive == FALSE)
		{
			return;
		}
		Elapsed += EMath::Max(InDeltaSeconds, 0.0f);
		if (Elapsed >= Duration)
		{
			Elapsed = Duration;
			bActive = FALSE;
		}
	}

	void FAnimInertializationBlend::Apply(const FAnimPose& InTargetCurrent, FAnimPose& OutPose) const
	{
		if ((bActive == FALSE) || (PositionOffset.Num() != InTargetCurrent.LocalTransforms.Num())
			|| (RotationDelta.Num() != PositionOffset.Num()))
		{
			OutPose.CopyFrom(InTargetCurrent);
			return;
		}
		const FLOAT Alpha = GetAlpha();
		const FLOAT PositionBasis = ((2.0f * Alpha - 3.0f) * Alpha * Alpha) + 1.0f;
		const FLOAT VelocityBasis = ((Alpha - 2.0f) * Alpha + 1.0f) * Alpha;
		const FLOAT VelocityScale = Duration * VelocityBasis;
		OutPose.LocalTransforms.SetNum(InTargetCurrent.LocalTransforms.Num());
		for (INT32 BoneIndex = 0; BoneIndex < InTargetCurrent.LocalTransforms.Num(); BoneIndex++)
		{
			const EBoneTransform& Target = InTargetCurrent.LocalTransforms[BoneIndex];
			EBoneTransform& Out = OutPose.LocalTransforms[BoneIndex];
			if ((BoneIndex < ExcludedBones.Num()) && (ExcludedBones[BoneIndex] != FALSE))
			{
				Out = Target;
				continue;
			}
			Out.Position = Target.Position
				+ (PositionOffset[BoneIndex] * PositionBasis)
				+ (PositionVelocity[BoneIndex] * VelocityScale);
			Out.Scaling = Target.Scaling
				+ (ScalingOffset[BoneIndex] * PositionBasis)
				+ (ScalingVelocity[BoneIndex] * VelocityScale);

			const Vector3 Theta = (RotationDelta[BoneIndex] * PositionBasis)
				+ (AngularVelocity[BoneIndex] * VelocityScale);
			const FLOAT ThetaLength = Theta.Length();
			if (ThetaLength > 1.0e-5f)
			{
				const Quaternion RotationOffset = MakeShortestAxisAngle(Theta / ThetaLength, ThetaLength);
				Out.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					Target.Rotation, RotationOffset));
			}
			else
			{
				Out.Rotation = Target.Rotation;
			}
		}
		// Curves and root motion follow the target: gameplay curves should not be smeared by
		// a pose transition, and root motion must stay authoritative.
		OutPose.Curves.SetNum(InTargetCurrent.Curves.Num());
		for (INT32 CurveIndex = 0; CurveIndex < InTargetCurrent.Curves.Num(); CurveIndex++)
		{
			OutPose.Curves[CurveIndex] = InTargetCurrent.Curves[CurveIndex];
		}
		OutPose.RootMotion = InTargetCurrent.RootMotion;
		OutPose.bValid = InTargetCurrent.bValid;
	}

	BOOL32 FAnimInertializationBlend::IsActive() const
	{
		return bActive;
	}

	FLOAT FAnimInertializationBlend::GetAlpha() const
	{
		if ((bActive == FALSE) || (Duration <= 1.0e-5f))
		{
			return 1.0f;
		}
		return EMath::Clamp(Elapsed / Duration, 0.0f, 1.0f);
	}

	void FAnimMultiPoseInertializationBlend::Reset()
	{
		bActive = FALSE;
		Duration = 0.0f;
		Elapsed = 0.0f;
		Sources.SetNum(0);
		ExcludedBones.SetNum(0);
		SourceByInput.SetNum(0);
		AccumulatedScratch.SetNum(0);
	}

	void FAnimMultiPoseInertializationBlend::Begin(const TArray<FAnimInertializationSource>& InSources
		, FLOAT InDuration, const TArray<INT32>* InExcludedBoneIndices)
	{
		Reset();
		if (InDuration <= 1.0e-5f)
		{
			return;
		}
		INT32 BoneNum = -1;
		INT32 MaxInputIndex = -1;
		for (INT32 SourceIndex = 0; SourceIndex < InSources.Num(); SourceIndex++)
		{
			const FAnimInertializationSource& Source = InSources[SourceIndex];
			if ((Source.InputIndex < 0) || (Source.Weight <= 1.0e-5f) || (Source.Pose.Num() <= 0))
			{
				continue;
			}
			if ((BoneNum >= 0) && (Source.Pose.Num() != BoneNum))
			{
				continue;
			}
			if ((Source.Velocity.Num() > 0) && (Source.Velocity.Num() != Source.Pose.Num()))
			{
				continue;
			}
			if ((Source.AngularVelocity.Num() > 0) && (Source.AngularVelocity.Num() != Source.Pose.Num()))
			{
				continue;
			}
			BoneNum = Source.Pose.Num();
			MaxInputIndex = EMath::Max(MaxInputIndex, Source.InputIndex);
			Sources.Add(Source);
		}
		if (Sources.Num() <= 0)
		{
			return;
		}
		Duration = InDuration;
		Elapsed = 0.0f;
		ExcludedBones.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < ExcludedBones.Num(); BoneIndex++)
		{
			ExcludedBones[BoneIndex] = FALSE;
		}
		if (InExcludedBoneIndices)
		{
			for (INT32 Index = 0; Index < InExcludedBoneIndices->Num(); Index++)
			{
				const INT32 BoneIndex = (*InExcludedBoneIndices)[Index];
				if ((BoneIndex >= 0) && (BoneIndex < ExcludedBones.Num()))
				{
					ExcludedBones[BoneIndex] = TRUE;
				}
			}
		}
		// Resolve input -> source once; Apply runs every frame until the blend expires.
		SourceByInput.SetNum(MaxInputIndex + 1);
		for (INT32 InputIndex = 0; InputIndex < SourceByInput.Num(); InputIndex++)
		{
			SourceByInput[InputIndex] = -1;
		}
		for (INT32 SourceIndex = 0; SourceIndex < Sources.Num(); SourceIndex++)
		{
			const INT32 InputIndex = Sources[SourceIndex].InputIndex;
			if ((InputIndex >= 0) && (InputIndex < SourceByInput.Num()))
			{
				SourceByInput[InputIndex] = SourceIndex;
			}
		}
		bActive = TRUE;
	}

	void FAnimMultiPoseInertializationBlend::Advance(FLOAT InDeltaSeconds)
	{
		if (bActive == FALSE)
		{
			return;
		}
		Elapsed += EMath::Max(InDeltaSeconds, 0.0f);
		if (Elapsed >= Duration)
		{
			Elapsed = Duration;
			bActive = FALSE;
		}
	}

	BOOL32 FAnimMultiPoseInertializationBlend::IsActive() const
	{
		return bActive;
	}

	FLOAT FAnimMultiPoseInertializationBlend::GetAlpha() const
	{
		if ((bActive == FALSE) || (Duration <= 1.0e-5f))
		{
			return 1.0f;
		}
		return EMath::Clamp(Elapsed / Duration, 0.0f, 1.0f);
	}

	FLOAT FAnimMultiPoseInertializationBlend::GetSourceNotifyWeight() const
	{
		if ((bActive == FALSE) || (Duration <= 1.0e-5f))
		{
			return 0.0f;
		}
		return 1.0f - GetAlpha();
	}

	void FAnimMultiPoseInertializationBlend::Apply(const TArray<const FAnimPose*>& InCurrentPoses
		, const TArray<FLOAT>& InCurrentWeights, const FAnimPose& InTarget, FAnimPose& OutPose) const
	{
		OutPose.CopyFrom(InTarget);
		if ((bActive == FALSE) || (InTarget.bValid == FALSE) || (Sources.Num() <= 0)
			|| (InTarget.LocalTransforms.Num() <= 0))
		{
			return;
		}
		const INT32 BoneNum = InTarget.LocalTransforms.Num();
		const FLOAT Alpha = GetAlpha();
		const FLOAT PositionBasis = ((2.0f * Alpha - 3.0f) * Alpha * Alpha) + 1.0f;
		const FLOAT VelocityBasis = ((Alpha - 2.0f) * Alpha + 1.0f) * Alpha;
		const FLOAT VelocityScale = Duration * VelocityBasis;
		// Index source snapshots by input so current inputs that were inactive before the
		// transition still blend from their own pose with a zero source weight. The mapping was
		// prepared by Begin.
		AccumulatedScratch.SetNum(BoneNum);
		FLOAT TotalWeight = 0.0f;
		BOOL32 bHasInput = FALSE;
		for (INT32 InputIndex = 0; InputIndex < InCurrentPoses.Num(); InputIndex++)
		{
			const FAnimPose* CurrentPose = InCurrentPoses[InputIndex];
			if ((!CurrentPose) || (CurrentPose->bValid == FALSE)
				|| (CurrentPose->LocalTransforms.Num() != BoneNum))
			{
				continue;
			}
			const FLOAT CurrentWeight = ((InputIndex < InCurrentWeights.Num())
				? InCurrentWeights[InputIndex] : 0.0f);
			const FAnimInertializationSource* Source = nullptr;
			if ((InputIndex < SourceByInput.Num()) && (SourceByInput[InputIndex] >= 0)
				&& (SourceByInput[InputIndex] < Sources.Num()))
			{
				Source = &Sources[SourceByInput[InputIndex]];
			}
			const FLOAT SourceWeight = ((Source) ? Source->Weight : 0.0f);
			const BOOL32 bSourcePoseValid = ((Source) && (Source->Pose.Num() == BoneNum)) ? TRUE : FALSE;
			const FLOAT SourcePoseWeight = SourceWeight * PositionBasis;
			const FLOAT BlendWeight = CurrentWeight * (1.0f - PositionBasis) + SourcePoseWeight;
			if (BlendWeight <= 1.0e-5f)
			{
				continue;
			}
			const FLOAT NewTotalWeight = TotalWeight + BlendWeight;
			const FLOAT BlendAlpha = ((NewTotalWeight > 1.0e-5f)
				? (BlendWeight / NewTotalWeight) : 1.0f);
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const EBoneTransform& Current = CurrentPose->LocalTransforms[BoneIndex];
				const EBoneTransform& SourceTransform = ((bSourcePoseValid != FALSE)
					? Source->Pose[BoneIndex] : Current);
				Vector3 PositionVelocity = Vector3::Zero();
				Vector3 ScalingVelocity = Vector3::Zero();
				Vector3 AngularVelocity = Vector3::Zero();
				if ((bSourcePoseValid != FALSE) && (BoneIndex < Source->Velocity.Num()))
				{
					PositionVelocity = Source->Velocity[BoneIndex].Position;
					ScalingVelocity = Source->Velocity[BoneIndex].Scaling;
				}
				if ((bSourcePoseValid != FALSE) && (BoneIndex < Source->AngularVelocity.Num()))
				{
					AngularVelocity = Source->AngularVelocity[BoneIndex];
				}
				EBoneTransform Inertial;
				Inertial.Position = Current.Position + (SourceTransform.Position - Current.Position) * PositionBasis
					+ PositionVelocity * VelocityScale;
				Inertial.Scaling = Current.Scaling + (SourceTransform.Scaling - Current.Scaling) * PositionBasis
					+ ScalingVelocity * VelocityScale;
				Vector3 RotationAxis = Vector3::Zero();
				FLOAT RotationAngle = 0.0f;
				QuaternionToShortestAxisAngle(Quaternion::MultiplyQuaternion(
					Quaternion::Inverse(Current.Rotation), SourceTransform.Rotation)
					, RotationAxis, RotationAngle);
				const Vector3 Theta = RotationAxis * (RotationAngle * PositionBasis)
					+ AngularVelocity * VelocityScale;
				const FLOAT ThetaLength = Theta.Length();
				if (ThetaLength > 1.0e-5f)
				{
					const Quaternion RotationOffset = MakeShortestAxisAngle(Theta / ThetaLength, ThetaLength);
					Inertial.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
						Current.Rotation, RotationOffset));
				}
				else
				{
					Inertial.Rotation = Current.Rotation;
				}
				if (bHasInput == FALSE)
				{
					AccumulatedScratch[BoneIndex] = Inertial;
				}
				else
				{
					EBoneTransform& Out = AccumulatedScratch[BoneIndex];
					Out.Position = Vector3::Lerp(Out.Position, Inertial.Position, BlendAlpha);
					Out.Rotation = Quaternion::SLerp(Out.Rotation, Inertial.Rotation, BlendAlpha);
					Out.Scaling = Vector3::Lerp(Out.Scaling, Inertial.Scaling, BlendAlpha);
				}
			}
			TotalWeight = NewTotalWeight;
			bHasInput = TRUE;
		}
		if (bHasInput == FALSE)
		{
			return;
		}
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			if ((BoneIndex < ExcludedBones.Num()) && (ExcludedBones[BoneIndex] != FALSE))
			{
				OutPose.LocalTransforms[BoneIndex] = InTarget.LocalTransforms[BoneIndex];
			}
			else
			{
				OutPose.LocalTransforms[BoneIndex] = AccumulatedScratch[BoneIndex];
			}
		}
	}

	INT32 FAnimPose::GetBoneNum() const
	{
		return LocalTransforms.Num();
	}

	namespace
	{
		PE_NODISCARD BOOL32 AreCurvesStrictlySorted(const TArray<FAnimCurveValue>& InCurves)
		{
			for (INT32 CurveIndex = 1; CurveIndex < InCurves.Num(); CurveIndex++)
			{
				if (!(InCurves[CurveIndex - 1].Name < InCurves[CurveIndex].Name))
				{
					return FALSE;
				}
			}
			return TRUE;
		}

		PE_NODISCARD INT32 FindCurveIndex(const TArray<FAnimCurveValue>& InCurves, const EName& InName)
		{
			for (INT32 CurveIndex = 0; CurveIndex < InCurves.Num(); CurveIndex++)
			{
				if (InCurves[CurveIndex].Name == InName)
				{
					return CurveIndex;
				}
			}
			return -1;
		}

		PE_NODISCARD INT32 FindCurveIndexSorted(const TArray<FAnimCurveValue>& InCurves, const EName& InName)
		{
			INT32 Low = 0;
			INT32 High = InCurves.Num() - 1;
			while (Low <= High)
			{
				const INT32 Mid = (Low + High) / 2;
				const EName& MidName = InCurves[Mid].Name;
				if (MidName == InName)
				{
					return Mid;
				}
				if (MidName < InName)
				{
					Low = Mid + 1;
				}
				else
				{
					High = Mid - 1;
				}
			}
			return -1;
		}

		PE_NODISCARD INT32 FindCurveInsertIndexSorted(const TArray<FAnimCurveValue>& InCurves, const EName& InName)
		{
			INT32 Low = 0;
			INT32 High = InCurves.Num();
			while (Low < High)
			{
				const INT32 Mid = (Low + High) / 2;
				if (InCurves[Mid].Name < InName)
				{
					Low = Mid + 1;
				}
				else
				{
					High = Mid;
				}
			}
			return Low;
		}

		// TArray::operator= frees and reallocates; curves are blended every frame, so copy into
		// the existing buffer instead.
		void CopyCurvesPreservingCapacity(const TArray<FAnimCurveValue>& In
			, TArray<FAnimCurveValue>& Out)
		{
			if (&In == &Out)
			{
				return;
			}
			Out.SetNum(In.Num());
			for (INT32 CurveIndex = 0; CurveIndex < In.Num(); CurveIndex++)
			{
				Out[CurveIndex] = In[CurveIndex];
			}
		}

		void AddScaledCurves(const TArray<FAnimCurveValue>& In, FLOAT InScale
			, TArray<FAnimCurveValue>& InOut)
		{
			for (INT32 CurveIndex = 0; CurveIndex < In.Num(); CurveIndex++)
			{
				const FAnimCurveValue& Curve = In[CurveIndex];
				const INT32 ExistingIndex = FindCurveIndex(InOut, Curve.Name);
				if (ExistingIndex >= 0)
				{
					InOut[ExistingIndex].Value += Curve.Value * InScale;
					continue;
				}
				FAnimCurveValue Added;
				Added.Name = Curve.Name;
				Added.Value = Curve.Value * InScale;
				InOut.Add(Added);
			}
		}
	}

	namespace EAnimCurveMath
	{
		FLOAT FindValue(const TArray<FAnimCurveValue>& InCurves, const EName& InName, FLOAT InDefault)
		{
			const INT32 CurveIndex = (AreCurvesStrictlySorted(InCurves) != FALSE)
				? FindCurveIndexSorted(InCurves, InName) : FindCurveIndex(InCurves, InName);
			return ((CurveIndex >= 0) ? InCurves[CurveIndex].Value : InDefault);
		}

		void Blend(const TArray<FAnimCurveValue>& InA, const TArray<FAnimCurveValue>& InB
			, FLOAT InWeight, TArray<FAnimCurveValue>& Out)
		{
			const FLOAT Weight = EMath::Clamp(InWeight, 0.0f, 1.0f);
			if (&Out == &InA)
			{
				// Out aliasing A is the common montage case: scale A in place, then merge B.
				if (&Out == &InB)
				{
					return;
				}
				if (Weight <= 0.0f)
				{
					return;
				}
				if (Weight >= 1.0f)
				{
					CopyCurvesPreservingCapacity(InB, Out);
					return;
				}
				for (INT32 CurveIndex = 0; CurveIndex < Out.Num(); CurveIndex++)
				{
					Out[CurveIndex].Value *= (1.0f - Weight);
				}
				AddScaledCurves(InB, Weight, Out);
				return;
			}
			if (&Out == &InB)
			{
				// Out aliasing B must be scaled before A is merged into it.
				if (Weight >= 1.0f)
				{
					return;
				}
				if (Weight <= 0.0f)
				{
					CopyCurvesPreservingCapacity(InA, Out);
					return;
				}
				for (INT32 CurveIndex = 0; CurveIndex < Out.Num(); CurveIndex++)
				{
					Out[CurveIndex].Value *= Weight;
				}
				AddScaledCurves(InA, 1.0f - Weight, Out);
				return;
			}
			if (Weight <= 0.0f)
			{
				CopyCurvesPreservingCapacity(InA, Out);
				return;
			}
			if (Weight >= 1.0f)
			{
				CopyCurvesPreservingCapacity(InB, Out);
				return;
			}

			if ((AreCurvesStrictlySorted(InA) != FALSE) && (AreCurvesStrictlySorted(InB) != FALSE))
			{
				Out.SetNum(0);
				Out.Reserve(InA.Num() + InB.Num());
				INT32 IndexA = 0;
				INT32 IndexB = 0;
				while ((IndexA < InA.Num()) || (IndexB < InB.Num()))
				{
					if ((IndexB >= InB.Num())
						|| ((IndexA < InA.Num()) && (InA[IndexA].Name < InB[IndexB].Name)))
					{
						FAnimCurveValue Value = InA[IndexA];
						Value.Value *= (1.0f - Weight);
						Out.Add(Value);
						IndexA++;
					}
					else if ((IndexA >= InA.Num()) || (InB[IndexB].Name < InA[IndexA].Name))
					{
						FAnimCurveValue Value = InB[IndexB];
						Value.Value *= Weight;
						Out.Add(Value);
						IndexB++;
					}
					else
					{
						FAnimCurveValue Value = InA[IndexA];
						Value.Value = (InA[IndexA].Value * (1.0f - Weight)) + (InB[IndexB].Value * Weight);
						Out.Add(Value);
						IndexA++;
						IndexB++;
					}
				}
				return;
			}
			Out.SetNum(InA.Num());
			for (INT32 CurveIndex = 0; CurveIndex < InA.Num(); CurveIndex++)
			{
				Out[CurveIndex].Name = InA[CurveIndex].Name;
				Out[CurveIndex].Value = InA[CurveIndex].Value * (1.0f - Weight);
			}
			AddScaledCurves(InB, Weight, Out);
		}

		void Accumulate(TArray<FAnimCurveValue>& InOut, const TArray<FAnimCurveValue>& In
			, FLOAT InScale)
		{
			if ((&InOut != &In) && (AreCurvesStrictlySorted(InOut) != FALSE)
				&& (AreCurvesStrictlySorted(In) != FALSE))
			{
				const INT32 OutNum = InOut.Num();
				INT32 ExtraCount = 0;
				{
					INT32 IndexOut = 0;
					INT32 IndexIn = 0;
					while (IndexIn < In.Num())
					{
						if ((IndexOut < OutNum) && (InOut[IndexOut].Name < In[IndexIn].Name))
						{
							IndexOut++;
						}
						else if ((IndexOut < OutNum) && (InOut[IndexOut].Name == In[IndexIn].Name))
						{
							IndexOut++;
							IndexIn++;
						}
						else
						{
							ExtraCount++;
							IndexIn++;
						}
					}
				}
				if (ExtraCount <= 0)
				{
					for (INT32 CurveIndex = 0; CurveIndex < In.Num(); CurveIndex++)
					{
						const INT32 ExistingIndex = FindCurveIndexSorted(InOut, In[CurveIndex].Name);
						if (ExistingIndex >= 0)
						{
							InOut[ExistingIndex].Value += In[CurveIndex].Value * InScale;
						}
					}
					return;
				}
				const INT32 NewNum = OutNum + ExtraCount;
				InOut.SetNum(NewNum);
				INT32 IndexOut = OutNum - 1;
				INT32 IndexIn = In.Num() - 1;
				INT32 WriteIndex = NewNum - 1;
				while (IndexIn >= 0)
				{
					if ((IndexOut >= 0) && (In[IndexIn].Name < InOut[IndexOut].Name))
					{
						InOut[WriteIndex] = InOut[IndexOut];
						IndexOut--;
						WriteIndex--;
					}
					else if ((IndexOut >= 0) && (InOut[IndexOut].Name == In[IndexIn].Name))
					{
						FAnimCurveValue Merged = InOut[IndexOut];
						Merged.Value += In[IndexIn].Value * InScale;
						InOut[WriteIndex] = Merged;
						IndexOut--;
						IndexIn--;
						WriteIndex--;
					}
					else
					{
						FAnimCurveValue Added = In[IndexIn];
						Added.Value *= InScale;
						InOut[WriteIndex] = Added;
						IndexIn--;
						WriteIndex--;
					}
				}
				while (IndexOut >= 0)
				{
					InOut[WriteIndex] = InOut[IndexOut];
					IndexOut--;
					WriteIndex--;
				}
				return;
			}
			for (INT32 CurveIndex = 0; CurveIndex < In.Num(); CurveIndex++)
			{
				const FAnimCurveValue& Curve = In[CurveIndex];
				const INT32 ExistingIndex = FindCurveIndex(InOut, Curve.Name);
				if (ExistingIndex >= 0)
				{
					InOut[ExistingIndex].Value += Curve.Value * InScale;
					continue;
				}
				FAnimCurveValue Added;
				Added.Name = Curve.Name;
				Added.Value = Curve.Value * InScale;
				InOut.Add(Added);
			}
		}

		void SetValue(TArray<FAnimCurveValue>& InOut, const EName& InName, FLOAT InValue)
		{
			const BOOL32 bSorted = AreCurvesStrictlySorted(InOut);
			if (bSorted != FALSE)
			{
				const INT32 ExistingIndex = FindCurveIndexSorted(InOut, InName);
				if (ExistingIndex >= 0)
				{
					InOut[ExistingIndex].Value = InValue;
					return;
				}
				const INT32 InsertIndex = FindCurveInsertIndexSorted(InOut, InName);
				FAnimCurveValue Value;
				Value.Name = InName;
				Value.Value = InValue;
				InOut.Add(Value);
				for (INT32 MoveIndex = InOut.Num() - 1; MoveIndex > InsertIndex; MoveIndex--)
				{
					InOut[MoveIndex] = InOut[MoveIndex - 1];
				}
				InOut[InsertIndex] = Value;
				return;
			}
			for (INT32 CurveIndex = 0; CurveIndex < InOut.Num(); CurveIndex++)
			{
				if (InOut[CurveIndex].Name == InName)
				{
					InOut[CurveIndex].Value = InValue;
					return;
				}
			}
			FAnimCurveValue Value;
			Value.Name = InName;
			Value.Value = InValue;
			InOut.Add(Value);
		}
	}

}
