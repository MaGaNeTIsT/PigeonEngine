#include <Animation/BlendSpace/AnimationBlendSpace.h>

namespace PigeonEngine
{

	EAnimBlendSpace::EAnimBlendSpace()
	{
	}

	EAnimBlendSpace::~EAnimBlendSpace()
	{
	}

	BOOL32 EAnimBlendSpace::IsResourceValid() const
	{
		return IsValid();
	}

	BOOL32 EAnimBlendSpace::InitResource()
	{
		return TRUE;
	}

	void EAnimBlendSpace::ReleaseResource()
	{
		Reset();
	}

	void EAnimBlendSpace::Reset()
	{
		Name = EString();
		SkeletonName = EString();
		AnimationAssetName = EString();
		AxisXName = EString();
		AxisYName = EString();
		MinX = -1.0f;
		MaxX = 1.0f;
		MinY = -1.0f;
		MaxY = 1.0f;
		bSyncPhases = TRUE;
		SyncCurveName = EString();
		SyncCurveNames.Empty();
		Samples.Empty();
		SourceJson = EString();
	}

	BOOL32 EAnimBlendSpace::IsValid() const
	{
		if (Samples.Num() <= 0)
		{
			return FALSE;
		}
		if ((!EMath::IsFinite(MinX)) || (!EMath::IsFinite(MaxX)) || (MaxX <= MinX))
		{
			return FALSE;
		}
		const BOOL32 bTwoDimensional = Is2D();
		if ((bTwoDimensional) && ((!EMath::IsFinite(MinY)) || (!EMath::IsFinite(MaxY)) || (MaxY <= MinY)))
		{
			return FALSE;
		}

		constexpr FLOAT RangeTolerance = 1.0e-4f;
		constexpr FLOAT PositionTolerance = 1.0e-6f;
		for (INT32 SampleIndex = 0; SampleIndex < Samples.Num(); SampleIndex++)
		{
			const EAnimBlendSpaceSample& Sample = Samples[SampleIndex];
			if ((Sample.ClipName.Length() <= 0u) || (GetSampleAnimationAssetName(SampleIndex).Length() <= 0u))
			{
				return FALSE;
			}
			if ((!EMath::IsFinite(Sample.X)) || (Sample.X < (MinX - RangeTolerance)) || (Sample.X > (MaxX + RangeTolerance)))
			{
				return FALSE;
			}
			if ((bTwoDimensional)
				&& ((!EMath::IsFinite(Sample.Y)) || (Sample.Y < (MinY - RangeTolerance)) || (Sample.Y > (MaxY + RangeTolerance))))
			{
				return FALSE;
			}
			// Two samples at the same point make the blend weights ambiguous. A 1D space
			// compares X only, a 2D space compares both axes.
			for (INT32 PreviousIndex = 0; PreviousIndex < SampleIndex; PreviousIndex++)
			{
				const EAnimBlendSpaceSample& Previous = Samples[PreviousIndex];
				if (EMath::Abs(Previous.X - Sample.X) > PositionTolerance)
				{
					continue;
				}
				if ((!bTwoDimensional) || (EMath::Abs(Previous.Y - Sample.Y) <= PositionTolerance))
				{
					return FALSE;
				}
			}
		}
		return TRUE;
	}

	BOOL32 EAnimBlendSpace::Is2D() const
	{
		return ((AxisYName.Length() > 0u) ? TRUE : FALSE);
	}

	const EString& EAnimBlendSpace::GetSampleAnimationAssetName(INT32 InSampleIndex) const
	{
		if ((InSampleIndex >= 0) && (InSampleIndex < Samples.Num())
			&& (Samples[InSampleIndex].AnimationAssetName.Length() > 0u))
		{
			return Samples[InSampleIndex].AnimationAssetName;
		}
		return AnimationAssetName;
	}

	FLOAT EAnimBlendSpace::ClampAxisX(FLOAT InX) const
	{
		if (!EMath::IsFinite(InX))
		{
			return MinX;
		}
		return EMath::Clamp(InX, MinX, MaxX);
	}

	FLOAT EAnimBlendSpace::ClampAxisY(FLOAT InY) const
	{
		if (!EMath::IsFinite(InY))
		{
			return MinY;
		}
		return EMath::Clamp(InY, MinY, MaxY);
	}

	INT32 EAnimBlendSpace::FindSample(const EString& InAnimationAssetName, const EString& InClipName) const
	{
		for (INT32 SampleIndex = 0; SampleIndex < Samples.Num(); SampleIndex++)
		{
			if ((Samples[SampleIndex].ClipName == InClipName)
				&& (GetSampleAnimationAssetName(SampleIndex) == InAnimationAssetName))
			{
				return SampleIndex;
			}
		}
		return -1;
	}

}
