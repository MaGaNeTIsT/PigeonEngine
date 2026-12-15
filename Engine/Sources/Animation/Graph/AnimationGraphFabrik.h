#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/IK/AnimationFabrik.h>

namespace PigeonEngine
{

	/*
	* Applies the FABRIK chain solve to an already-built pose. Compact poses are solved in
	* compact space and only chain rotations are written back.
	*/
	BOOL32 ApplyFabrikToPose(const FAnimEvaluateContext& InContext
		, const FFabrikSettings& InSettings, FLOAT InWeight, FAnimPose& InOutPose);

	class FAnimNode_Fabrik : public FAnimNode
	{
	public:
		void SetInputPoseIndex(INT32 InPoseIndex);
		PE_NODISCARD INT32 GetInputPoseIndex() const;
		void SetSettings(const FFabrikSettings& InSettings, FLOAT InWeight);
		// Per-frame overrides keep the authored chain intact and avoid copying its array.
		void SetRuntimeTarget(const Vector3& InTargetLocation, const Vector3& InPoleLocation
			, BOOL32 InIsUsePole, FLOAT InWeight);
		PE_NODISCARD BOOL32 HasValidSettings() const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		FFabrikSettings	Settings;
		FLOAT			Weight = 0.0f;
		INT32			InputPoseIndex = -1;
	};

}
