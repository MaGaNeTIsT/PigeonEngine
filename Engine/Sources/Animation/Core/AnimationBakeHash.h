#pragma once

#include <CoreMinimal.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <AnimationAsset/AnimationAsset.h>
#include <cstring>

namespace PigeonEngine
{

	/*
	* Small FNV-1a helpers shared by the editor/runtime bake fingerprints. The hash only
	* covers stable content (strings, clip ids, options); resource addresses are mixed by
	* callers that use the hash for an in-process cache only.
	*/
	namespace EAnimationBakeHash
	{
		constexpr UINT64 OffsetBasis = 14695981039346656037ull;
		constexpr UINT64 Prime = 1099511628211ull;

		inline void HashBytes(UINT64& InOutHash, const void* InData, SIZE_T InSize)
		{
			const UINT8* Bytes = static_cast<const UINT8*>(InData);
			for (SIZE_T Index = 0u; Index < InSize; Index++)
			{
				InOutHash ^= static_cast<UINT64>(Bytes[Index]);
				InOutHash *= Prime;
			}
		}

		inline void HashString(UINT64& InOutHash, const EString& InText)
		{
			// Length-prefix variable-length strings so "ab"+"c" cannot collide with
			// "a"+"bc" when several fields are hashed back to back.
			const UINT32 Length = static_cast<UINT32>(InText.Length());
			HashBytes(InOutHash, &Length, sizeof(Length));
			HashBytes(InOutHash, *InText, static_cast<SIZE_T>(Length));
		}

		inline void HashU32(UINT64& InOutHash, UINT32 InValue)
		{
			HashBytes(InOutHash, &InValue, sizeof(InValue));
		}

		inline void HashU64(UINT64& InOutHash, UINT64 InValue)
		{
			HashBytes(InOutHash, &InValue, sizeof(InValue));
		}

		inline void HashFloat(UINT64& InOutHash, FLOAT InValue)
		{
			UINT32 Bits = 0u;
			std::memcpy(&Bits, &InValue, sizeof(Bits));
			HashU32(InOutHash, Bits);
		}

		inline void HashVector3(UINT64& InOutHash, const Vector3& InValue)
		{
			HashFloat(InOutHash, InValue.x);
			HashFloat(InOutHash, InValue.y);
			HashFloat(InOutHash, InValue.z);
		}

		inline void HashQuaternion(UINT64& InOutHash, const Quaternion& InValue)
		{
			HashFloat(InOutHash, InValue.x);
			HashFloat(InOutHash, InValue.y);
			HashFloat(InOutHash, InValue.z);
			HashFloat(InOutHash, InValue.w);
		}

		inline void HashSkeletonBakeInput(UINT64& InOutHash, const ESkeleton& InSkeleton)
		{
			HashString(InOutHash, InSkeleton.GetSkeletonName());
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			HashU32(InOutHash, static_cast<UINT32>(Bones.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				const EBoneData& Bone = Bones[BoneIndex];
				HashString(InOutHash, Bone.Name);
				HashU32(InOutHash, static_cast<UINT32>(Bone.Index));
				HashU32(InOutHash, static_cast<UINT32>(Bone.Parent));
				HashVector3(InOutHash, Bone.DefaultPosition);
				HashQuaternion(InOutHash, Bone.DefaultRotation);
				HashVector3(InOutHash, Bone.DefaultScaling);
			}
		}

		inline void HashAnimationCurveBakeInput(UINT64& InOutHash, const EBoneAnimationCurve& InCurve)
		{
			HashString(InOutHash, InCurve.BoneName);
			HashU32(InOutHash, static_cast<UINT32>(InCurve.PreState));
			HashU32(InOutHash, static_cast<UINT32>(InCurve.PostState));
			HashU32(InOutHash, static_cast<UINT32>(InCurve.PositionKeys.Num()));
			for (INT32 KeyIndex = 0; KeyIndex < InCurve.PositionKeys.Num(); KeyIndex++)
			{
				HashFloat(InOutHash, InCurve.PositionKeys[KeyIndex].Time);
				HashVector3(InOutHash, InCurve.PositionKeys[KeyIndex].Value);
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.RotationKeys.Num()));
			for (INT32 KeyIndex = 0; KeyIndex < InCurve.RotationKeys.Num(); KeyIndex++)
			{
				HashFloat(InOutHash, InCurve.RotationKeys[KeyIndex].Time);
				HashQuaternion(InOutHash, InCurve.RotationKeys[KeyIndex].Value);
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.ScalingKeys.Num()));
			for (INT32 KeyIndex = 0; KeyIndex < InCurve.ScalingKeys.Num(); KeyIndex++)
			{
				HashFloat(InOutHash, InCurve.ScalingKeys[KeyIndex].Time);
				HashVector3(InOutHash, InCurve.ScalingKeys[KeyIndex].Value);
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.CompressedPositionKeys.Num()));
			if (InCurve.CompressedPositionKeys.Num() > 0)
			{
				HashBytes(InOutHash, InCurve.CompressedPositionKeys.GetData()
					, static_cast<SIZE_T>(InCurve.CompressedPositionKeys.Num())
						* sizeof(EBoneAnimationCurve::FCompressedVectorKey));
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.CompressedRotationKeys.Num()));
			if (InCurve.CompressedRotationKeys.Num() > 0)
			{
				HashBytes(InOutHash, InCurve.CompressedRotationKeys.GetData()
					, static_cast<SIZE_T>(InCurve.CompressedRotationKeys.Num())
						* sizeof(EBoneAnimationCurve::FCompressedRotationKey));
			}
			HashU32(InOutHash, static_cast<UINT32>(InCurve.CompressedScalingKeys.Num()));
			if (InCurve.CompressedScalingKeys.Num() > 0)
			{
				HashBytes(InOutHash, InCurve.CompressedScalingKeys.GetData()
					, static_cast<SIZE_T>(InCurve.CompressedScalingKeys.Num())
						* sizeof(EBoneAnimationCurve::FCompressedVectorKey));
			}
			HashVector3(InOutHash, InCurve.PositionRangeMin);
			HashVector3(InOutHash, InCurve.PositionRangeMax);
			HashVector3(InOutHash, InCurve.ScalingRangeMin);
			HashVector3(InOutHash, InCurve.ScalingRangeMax);
		}

		inline void HashAnimationClipBakeInput(UINT64& InOutHash, const ESkeletonAnimationClip& InClip)
		{
			HashString(InOutHash, InClip.ClipName);
			HashU64(InOutHash, InClip.ClipId);
			HashFloat(InOutHash, InClip.Duration);
			HashFloat(InOutHash, InClip.TicksPerSecond);
			HashU32(InOutHash, static_cast<UINT32>(InClip.KeyStorage));
			HashU32(InOutHash, static_cast<UINT32>(InClip.AnimationCurves.Num()));
			for (INT32 CurveIndex = 0; CurveIndex < InClip.AnimationCurves.Num(); CurveIndex++)
			{
				HashAnimationCurveBakeInput(InOutHash, InClip.AnimationCurves[CurveIndex]);
			}
			HashU32(InOutHash, static_cast<UINT32>(InClip.FloatCurves.Num()));
			for (INT32 CurveIndex = 0; CurveIndex < InClip.FloatCurves.Num(); CurveIndex++)
			{
				const EFloatAnimationCurve& Curve = InClip.FloatCurves[CurveIndex];
				HashString(InOutHash, Curve.Name.ToString());
				HashU32(InOutHash, static_cast<UINT32>(Curve.Keys.Num()));
				for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
				{
					HashFloat(InOutHash, Curve.Keys[KeyIndex].Time);
					HashFloat(InOutHash, Curve.Keys[KeyIndex].Value);
				}
			}
			HashU32(InOutHash, static_cast<UINT32>(InClip.Notifies.Num()));
			for (INT32 NotifyIndex = 0; NotifyIndex < InClip.Notifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Notify = InClip.Notifies[NotifyIndex];
				HashString(InOutHash, Notify.NotifyName);
				HashString(InOutHash, Notify.NotifyClassName);
				HashString(InOutHash, Notify.NotifyAssetName);
				HashString(InOutHash, Notify.PayloadJson);
				HashFloat(InOutHash, Notify.Time);
				HashFloat(InOutHash, Notify.StateDuration);
				HashU32(InOutHash, static_cast<UINT32>(Notify.bIsState));
				HashU32(InOutHash, static_cast<UINT32>(Notify.bStateDurationOverride));
				HashU32(InOutHash, static_cast<UINT32>(Notify.bPayloadOverride));
			}
			HashU32(InOutHash, static_cast<UINT32>(InClip.Tags.Num()));
			for (INT32 TagIndex = 0; TagIndex < InClip.Tags.Num(); TagIndex++)
			{
				HashString(InOutHash, InClip.Tags[TagIndex]);
			}
		}
	}

}
