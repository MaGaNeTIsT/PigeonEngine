#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/SkeletonBinding.h>

namespace PigeonEngine
{

	class ESkeleton;

	/*
	* Blends a layer pose into a base pose through a per-bone mask.
	*
	* The node owns neither player: the graph builder wires two pose inputs, so the same node
	* serves an upper-body override, a full-body replacement and a cached pose. Empty mask
	* weights mean the layer is ignored; the caller only enables the node when the layer is
	* active, so a disabled node costs nothing.
	*/
	class FAnimNode_LayeredBlendPerBone : public FAnimNode
	{
	public:
		void SetInputPoseIndices(INT32 InBasePoseIndex, INT32 InLayerPoseIndex);
		void SetBoneWeights(const TArray<FLOAT>& InBoneWeights);
		void SetLayerWeight(FLOAT InWeight);
		PE_NODISCARD FLOAT GetLayerWeight() const;
		PE_NODISCARD BOOL32 HasBoneWeights() const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		INT32			BasePoseIndex = -1;
		INT32			LayerPoseIndex = -1;
		TArray<FLOAT>	BoneWeights;
		FLOAT			LayerWeight = 1.0f;
	};

	/*
	* Samples a source clip and a reference clip and writes their per-bone difference.
	*
	* The output pose stores deltas rather than absolute transforms: position/scale are
	* differences, rotation is the local delta `source * inverse(reference)`. An empty
	* reference clip means the skeleton's bind pose, which is the same reference the montage
	* additive sections use. FAnimNode_ApplyAdditive consumes this pose.
	*/
	class FAnimNode_AdditiveSequencePlayer : public FAnimNode
	{
	public:
		void Initialize(EAnimationClipPlayer& InSourcePlayer, EAnimationClipPlayer& InReferencePlayer
			, const ESkeletonBinding& InBinding);
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		EAnimationClipPlayer*		SourcePlayer = nullptr;
		EAnimationClipPlayer*		ReferencePlayer = nullptr;
		const ESkeletonBinding*		Binding = nullptr;
	};

	/*
	* Adds an additive delta pose to a base pose through a per-bone mask.
	*
	* Position/scale deltas scale linearly; the rotation delta is applied as an incremental
	* local rotation, so a missing additive or a zero weight leaves the base pose untouched.
	*/
	class FAnimNode_ApplyAdditive : public FAnimNode
	{
	public:
		void SetInputPoseIndices(INT32 InBasePoseIndex, INT32 InAdditivePoseIndex);
		void SetBoneWeights(const TArray<FLOAT>& InBoneWeights);
		void SetWeight(FLOAT InWeight);
		PE_NODISCARD FLOAT GetWeight() const;
		PE_NODISCARD BOOL32 HasBoneWeights() const;

		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;

	private:
		INT32			BasePoseIndex = -1;
		INT32			AdditivePoseIndex = -1;
		TArray<FLOAT>	BoneWeights;
		FLOAT			Weight = 1.0f;
	};

}
