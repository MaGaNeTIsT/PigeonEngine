#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/IK/AnimationTwoBoneIK.h>

namespace PigeonEngine
{

	/*
	* Applies the analytic two-bone solve to an already-built pose. Shared by the graph IK node
	* and Motion Matching's foot lock so both use the same compact/dense handling. Returns FALSE
	* when the chain is invalid or the end effector cannot be solved.
	*/
	BOOL32 ApplyTwoBoneIKToPose(const FAnimEvaluateContext& InContext
		, const FTwoBoneIKSettings& InSettings, FLOAT InWeight, FAnimPose& InOutPose);

	/*
	* Two-bone IK node. It deforms the incoming pose in component-local space and writes the
	* result to its output pose; Advance fills Settings with component-local targets, so
	* Evaluate never needs the component/actor/world.
	*/
	class FAnimNode_TwoBoneIK : public FAnimNode
	{
	public:
		void SetInputPoseIndex(INT32 InPoseIndex);
		PE_NODISCARD INT32 GetInputPoseIndex() const;
		void SetSettings(const FTwoBoneIKSettings& InSettings, FLOAT InWeight);
		PE_NODISCARD BOOL32 HasValidSettings() const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		FTwoBoneIKSettings	Settings;
		FLOAT				Weight = 0.0f;
		INT32				InputPoseIndex = -1;
	};

}
