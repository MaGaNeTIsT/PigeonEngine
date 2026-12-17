#pragma once

#include <Animation/Graph/AnimationGraph.h>

namespace PigeonEngine
{

	class EAnimationClipPlayer;
	class ESkeletonBinding;

	/*
	* Samples one clip player into its output pose. The player and the binding are owned by the
	* anim instance; the node holds references so switching clips or rebinding the skeleton does
	* not require rebuilding the graph.
	*/
	class FAnimNode_SequencePlayer : public FAnimNode
	{
	public:
		void Initialize(EAnimationClipPlayer& InPlayer, const ESkeletonBinding& InBinding);
		// Optional component-space pose rebase for an outgoing clip during a reference-transfer
		// crossfade. Null keeps the sampled pose unchanged.
		void SetPoseRebaseTransform(const Matrix4x4* InTransform) const;
		virtual void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override;
		virtual BOOL32 SupportsPhaseSync() const override;
		virtual FLOAT GetPhaseDurationSeconds() const override;
		virtual FLOAT GetNormalizedPhase() const override;
		virtual void SetNormalizedPhase(FLOAT InPhase) override;

	private:
		EAnimationClipPlayer*		Player = nullptr;
		const ESkeletonBinding*		Binding = nullptr;
		mutable const Matrix4x4*	PoseRebaseTransform = nullptr;
	};

	/*
	* Two-input crossfade. Weight 0 keeps input A, weight 1 keeps input B; the middle blends
	* position/scale with Lerp and rotation with SLerp, which is the policy the old hardcoded
	* crossfade used.
	*/
	class FAnimNode_BlendList : public FAnimNode
	{
	public:
		void SetInputPoseIndices(INT32 InPoseIndexA, INT32 InPoseIndexB);
		void SetWeight(FLOAT InWeight);
		PE_NODISCARD FLOAT GetWeight() const;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		INT32	PoseIndexA = -1;
		INT32	PoseIndexB = -1;
		FLOAT	Weight = 1.0f;
	};

	/*
	* Applies the instance-owned base-clip inertialization to the current clip pose. Advance
	* owns the blend clock and snapshots the source/target poses; Evaluate only reads the
	* helper, so the pose stage stays free of state mutation.
	*/
	class FAnimNode_InertializedPose : public FAnimNode
	{
	public:
		void SetInputPoseIndex(INT32 InPoseIndex);
		void SetInertialization(const FAnimInertializationBlend* InBlend);
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		INT32								InputPoseIndex = -1;
		const FAnimInertializationBlend*	Inertialization = nullptr;
	};

	/*
	* Copies a pose produced outside this graph (the compiled AnimGraph runtime) into a pose
	* slot, so the fixed Slot/IK pipeline can consume it without sharing a pose pool.
	*/
	class FAnimNode_ExternalPose : public FAnimNode
	{
	public:
		// The pointer is per-frame evaluation scratch, so a const pose builder may update it.
		void SetExternalPose(const FAnimPose* InPose) const;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		mutable const FAnimPose* ExternalPose = nullptr;
	};

	/*
	* Copies the selected pose into the graph's output slot. The montage stack and root motion
	* then deform that output pose before it reaches the component's bone pool.
	*/
	class FAnimNode_Output : public FAnimNode
	{
	public:
		void SetInputPoseIndex(INT32 InPoseIndex);
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		INT32 InputPoseIndex = -1;
	};

}
