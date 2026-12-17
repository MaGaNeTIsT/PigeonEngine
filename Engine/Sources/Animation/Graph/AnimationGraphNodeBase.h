#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Core/AnimationParameters.h>
#include <Animation/Core/SkeletonBinding.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonAnimation;
	struct ESkeletonAnimationClip;
	class EAnimBlendSpace;
	struct EAnimGraphNode;

	/*
	* Shared state for compiled graph nodes. Per-type nodes derive from this and keep only the
	* players/masks/counters their behavior needs. The base owns authored-node access, pose
	* input wiring and the parameter/clip helpers every graph node shares.
	*/
	class FAnimNode_GraphBase : public FAnimNode
	{
	public:
		virtual BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation = nullptr
			, const FBoneContainer* InBoneContainer = nullptr) = 0;
		// Only BlendSpace graph nodes bind an external blend-space asset.
		virtual BOOL32 BindBlendSpace(const EAnimBlendSpace* InBlendSpace
			, const TArray<const ESkeletonAnimation*>& InSampleAnimations)
		{
			(void)InBlendSpace;
			(void)InSampleAnimations;
			return FALSE;
		}
		virtual void SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices);
		void SetInputNodes(const TArray<FAnimNode*>& InInputNodes);
		virtual void ResolveInputNodes(const TMap<INT32, FAnimNode*>& InPoseToNode) override;
		virtual void AppendRootMotionExcludedBones(const ESkeleton* InSkeleton
			, const FBoneContainer* InBoneContainer, TArray<INT32>& InOutPoseIndices) const override;
		virtual const EAnimGraphNode* GetAuthoredNode() const override
		{
			return Node;
		}
		// Default: follow the first pose input; composite nodes override with their active branch.
		virtual const ESkeletonAnimationClip* GetRootMotionClip() const override;
		virtual const TArray<INT32>* GetInputPoseIndicesPtr() const override
		{
			return &InputPoseIndices;
		}
		// Default graph semantics: a node's weight flows to every pose input it consumes.
		virtual void DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const override;

	protected:
		BOOL32 ConfigureCommon(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
			, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
			, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer);
		BOOL32 ResolveFloatParameter(const EString& InName, INT32& OutIndex) const;
		PE_NODISCARD FLOAT GetParameterFloat(INT32 InParameterIndex, FLOAT InFallback) const;
		PE_NODISCARD FLOAT GetWeight() const;
		BOOL32 ResolveClip(const EString& InClipName, const ESkeletonAnimationClip*& OutClip
			, INT32& OutClipIndex) const;
		void ClearCommonState();

	protected:
		const EAnimGraphNode*	Node = nullptr;
		const ESkeleton*		Skeleton = nullptr;
		const ESkeletonBinding*	Binding = nullptr;
		// Set when the node names a different animation asset than the graph; the node then
		// resolves and samples its clip through this binding.
		TUniquePtr<ESkeletonBinding> OwnedBinding;
		const FBoneContainer*	BoneContainer = nullptr;
		UINT32					BoneContainerVersion = 0u;
		INT32					BoneLODDepth = 0;
		FAnimParameterBlock*	Parameters = nullptr;
		TArray<INT32>			InputPoseIndices;
		TArray<FAnimNode*>		InputNodes;
		INT32					WeightParameterIndex = -1;
	};

}
