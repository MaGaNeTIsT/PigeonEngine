#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/IK/AnimationFabrik.h>

namespace PigeonEngine
{

	/*
	* Applies the FABRIK chain solve to an already-built pose. Compact poses expand to the
	* skeleton-sized dense pose for the solve and only chain rotations are written back.
	*/
	BOOL32 ApplyFabrikToPose(const FAnimEvaluateContext& InContext
		, const FFabrikSettings& InSettings, FLOAT InWeight, FAnimPose& InOutPose);

	class FAnimNode_Fabrik : public FAnimNode
	{
	public:
		void SetInputPoseIndex(INT32 InPoseIndex);
		PE_NODISCARD INT32 GetInputPoseIndex() const;
		void SetSettings(const FFabrikSettings& InSettings, FLOAT InWeight);
		PE_NODISCARD BOOL32 HasValidSettings() const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		FFabrikSettings	Settings;
		FLOAT			Weight = 0.0f;
		INT32			InputPoseIndex = -1;
	};

}
