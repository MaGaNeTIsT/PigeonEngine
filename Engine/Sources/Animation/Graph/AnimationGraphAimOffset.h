#pragma once

#include <Animation/Graph/AnimationGraph.h>

namespace PigeonEngine
{

	/*
	* A procedural aim layer: rotates a root-to-tip bone chain around component-space yaw
	* (up axis) and pitch (right axis). BoneWeights distribute the authored angles across the
	* chain; the evaluation applies them in chain order so each child sees its parent's new
	* rotation.
	*
	* This is the parameter-driven aim offset. Authored additive aim poses can later feed the
	* same ApplyAdditive node; the runtime interface here does not depend on any clip.
	*/
	struct FAimOffsetSettings
	{
	public:
		// Root first, tip last. Weights are parallel and are expected to sum to one.
		TArray<INT32>	BoneIndices;
		TArray<FLOAT>	BoneWeights;
		FLOAT			YawDegrees = 0.0f;
		FLOAT			PitchDegrees = 0.0f;
		Vector3			UpAxis = Vector3::YVector();
		Vector3			RightAxis = Vector3::XVector();
	};

	class FAnimNode_AimOffset : public FAnimNode
	{
	public:
		void SetInputPoseIndex(INT32 InPoseIndex);
		void SetSettings(const FAimOffsetSettings& InSettings, FLOAT InWeight);
		void SetWeight(FLOAT InWeight);
		// Per-frame values; keeps the resolved chain arrays untouched.
		void SetAngles(FLOAT InYawDegrees, FLOAT InPitchDegrees);
		PE_NODISCARD BOOL32 HasValidSettings() const;
		PE_NODISCARD FLOAT GetWeight() const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		INT32				InputPoseIndex = -1;
		FAimOffsetSettings	Settings;
		FLOAT				Weight = 1.0f;
	};

}
