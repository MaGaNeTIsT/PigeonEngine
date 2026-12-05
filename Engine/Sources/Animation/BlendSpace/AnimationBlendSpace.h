#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

namespace PigeonEngine
{

	/*
	* One authored point in a blend space. The animation asset is optional: an empty name
	* means the blend space's default animation asset, which is the common case for clips
	* that were imported from one FBX. Samples that point at their own asset let one blend
	* space combine clips that live in different assets, such as one reaction FBX per
	* direction.
	*/
	struct EAnimBlendSpaceSample
	{
	public:
		EString	AnimationAssetName;
		EString	ClipName;
		FLOAT	X = 0.0f;
		FLOAT	Y = 0.0f;
	};

	/*
	* The parsed, runtime form of a blend space asset. The JSON text is the authoring source;
	* this object validates the sample layout once so the evaluator only reads numbers.
	*
	* An empty AxisYName makes the space one-dimensional and only X is used. A two-dimensional
	* space blends every sample by inverse squared distance, which is smooth for the small
	* sample sets the first version targets (typically a ring of directions). Triangulated
	* weights can replace the weight function without changing the node or asset format.
	*/
	class EAnimBlendSpace : public EObjectBase, public EResourceInterface
	{
		CLASS_VIRTUAL_NOCOPY_BODY(EAnimBlendSpace)

	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;

	public:
		EString							Name;
		EString							SkeletonName;
		EString							AnimationAssetName;
		EString							AxisXName;
		// Empty means a 1D blend space.
		EString							AxisYName;
		FLOAT							MinX = -1.0f;
		FLOAT							MaxX = 1.0f;
		FLOAT							MinY = -1.0f;
		FLOAT							MaxY = 1.0f;
		BOOL32							bSyncPhases = TRUE;
		// Optional named float curve whose key times act as gait/event sync markers. When
		// empty, phase sync falls back to normalized clip time. SyncCurveNames is an
		// ordered group list; the first curve with markers on the leader is used.
		EString							SyncCurveName;
		TArray<EString>					SyncCurveNames;
		TArray<EAnimBlendSpaceSample>	Samples;
		EString							SourceJson;

	public:
		void	Reset();
		BOOL32	IsValid() const;
		PE_NODISCARD BOOL32 Is2D() const;
		// The asset a sample resolves against: its own name, or the blend space default.
		PE_NODISCARD const EString& GetSampleAnimationAssetName(INT32 InSampleIndex) const;
		PE_NODISCARD FLOAT ClampAxisX(FLOAT InX) const;
		PE_NODISCARD FLOAT ClampAxisY(FLOAT InY) const;
		PE_NODISCARD INT32 FindSample(const EString& InAnimationAssetName, const EString& InClipName) const;
	};

}
