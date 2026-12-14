#pragma once

#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Graph/AnimationGraphNodeTypes.h>
#include <Animation/Graph/AnimationGraphNodes.h>
#include <Animation/Core/AnimationParameters.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonBinding;
	class ESkeletonAnimation;
	class FBoneContainer;

	/*
	* Runtime description of the fixed pipeline stages a built-in graph mirrors. Active flags
	* follow the instance predicates so a stage that is bypassed does not sample or write.
	*/
	struct FAnimBuiltinGraphSettings
	{
	public:
		BOOL32				bLayerActive = FALSE;
		EString				LayerClipName;
		TArray<EString>		LayerBoneNames;
		FLOAT				LayerWeight = 1.0f;
		FLOAT				LayerPlayRate = 1.0f;
		EAnimationLoopMode	LayerLoopMode = ANIMATION_LOOP_REPEAT;

		BOOL32				bAdditiveActive = FALSE;
		EString				AdditiveClipName;
		EString				AdditiveReferenceClipName;
		TArray<EString>		AdditiveBoneNames;
		FLOAT				AdditiveWeight = 1.0f;
		FLOAT				AdditivePlayRate = 1.0f;

		BOOL32				bAimActive = FALSE;
		EString				AimBoneName;
		INT32				AimChainLength = 2;
		FLOAT				AimWeight = 1.0f;
		FLOAT				AimYaw = 0.0f;
		FLOAT				AimPitch = 0.0f;

		BOOL32				bSlotActive = FALSE;
		BOOL32				bIKActive = FALSE;

		// Base-stage bindings owned by EAnimInstance/Proxy. BuiltinGraph reads the already
		// advanced base players/nodes and evaluates the base pose inside its own graph.
		BOOL32				bBaseBlendSpaceActive = FALSE;
		BOOL32				bBaseInertializing = FALSE;
		BOOL32				bBaseCrossFading = FALSE;
		FLOAT				BaseCrossFadeWeight = 1.0f;
		const FAnimNode*	BaseCurrentNode = nullptr;
		const FAnimNode*	BasePreviousNode = nullptr;
		FAnimNode*			BaseBlendSpaceNode = nullptr;
		FAnimInertializationBlend*	BaseInertia = nullptr;
	};

	class FAnimNode_BuiltinSourcePose final : public FAnimNode
	{
	public:
		void SetSource(const FAnimNode* InSource) { Source = InSource; }
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override
		{
			if (Source)
			{
				Source->Evaluate(InContext, OutPose);
			}
			else
			{
				OutPose.Reset(0);
			}
		}
	private:
		const FAnimNode* Source = nullptr;
	};

	/*
	* Typed graph nodes for the fixed pipeline's downstream stages. The base clip, base
	* crossfade/inertialization and blend space stay in the fixed graph for now; this graph
	* receives that base pose through an external-pose source and evaluates Layer, Additive,
	* AimOffset, Slot, TwoBoneIK and Output in order using the same node implementations as
	* data-driven graphs. Owned by EAnimInstance as a stable value member.
	*/
	class FAnimationBuiltinGraph
	{
	public:
		BOOL32 Update(FLOAT InDeltaSeconds, const FAnimBuiltinGraphSettings& InSettings
			, const ESkeleton* InSkeleton, const ESkeletonBinding* InBinding
			, FAnimParameterBlock* InParameters, const FBoneContainer* InBoneContainer
			, FAnimMontageStack* InMontageStack, const FAnimGraphExternalContext* InExternalContext);
		FAnimPose* Evaluate(const FAnimEvaluateContext& InContext, const FAnimPose& InBasePose) const;
		void Reset();
		PE_NODISCARD BOOL32 IsReady() const;

	private:
		BOOL32 EnsureConfigured(const ESkeleton* InSkeleton, const ESkeletonBinding* InBinding
			, FAnimParameterBlock* InParameters, const FBoneContainer* InBoneContainer
			, FAnimMontageStack* InMontageStack, const FAnimGraphExternalContext* InExternalContext);
		void UpdateLayer(const FAnimBuiltinGraphSettings& InSettings);
		void UpdateAdditive(const FAnimBuiltinGraphSettings& InSettings);
		void UpdateAim(const FAnimBuiltinGraphSettings& InSettings);
		void UpdateChain();

	private:
		EAnimGraphNode					LayerConfig;
		EAnimGraphNode					AdditiveConfig;
		EAnimGraphNode					AimConfig;
		EAnimGraphNode					IKConfig;
		EAnimGraphNode					OutputConfig;

		mutable FAnimGraphInstance		Graph;
		FAnimNode_ExternalPose			SourceNode;
		FAnimNode_BuiltinSourcePose		BaseCurrentNode;
		FAnimNode_BuiltinSourcePose		BasePreviousNode;
		FAnimNode_BuiltinSourcePose		BaseBlendSpaceNode;
		FAnimNode_BlendList			BaseCrossFadeNode;
		FAnimNode_InertializedPose		BaseInertializedNode;
		FAnimNode_GraphLayer			LayerNode;
		FAnimNode_GraphAdditive			AdditiveNode;
		FAnimNode_GraphAimOffset		AimNode;
		FAnimNode_GraphSlot				SlotNode;
		FAnimNode_GraphTwoBoneIK		IKNode;
		FAnimNode_GraphOutput			OutputNode;

		const ESkeleton*				Skeleton = nullptr;
		const ESkeletonBinding*			Binding = nullptr;
		// The animation the node players were resolved against. A binding can be rebound to
		// another animation asset through the same address, so pointer identity of Binding
		// alone cannot detect a clip source change.
		const ESkeletonAnimation*		BoundAnimation = nullptr;
		FAnimParameterBlock*			Parameters = nullptr;
		const FBoneContainer*			BoneContainer = nullptr;
		UINT32							BoneContainerVersion = 0u;
		FAnimMontageStack*				MontageStack = nullptr;
		const FAnimGraphExternalContext* ExternalContext = nullptr;

		INT32							SourcePoseIndex = -1;
		INT32							BaseCurrentPoseIndex = -1;
		INT32							BasePreviousPoseIndex = -1;
		INT32							BaseCrossFadePoseIndex = -1;
		INT32							BaseInertializedPoseIndex = -1;
		INT32							BaseBlendSpacePoseIndex = -1;
		INT32							BaseSourcePoseIndex = -1;
		INT32							LayerPoseIndex = -1;
		INT32							AdditivePoseIndex = -1;
		INT32							AimPoseIndex = -1;
		INT32							SlotPoseIndex = -1;
		INT32							IKPoseIndex = -1;
		INT32							OutputPoseIndex = -1;

		BOOL32							bConfigured = FALSE;
		BOOL32							bLayerConfigured = FALSE;
		BOOL32							bAdditiveConfigured = FALSE;
		BOOL32							bAimConfigured = FALSE;
		BOOL32							bIKConfigured = FALSE;

		EString							ConfiguredLayerClip;
		TArray<EString>					ConfiguredLayerMask;
		EAnimationLoopMode				ConfiguredLayerLoopMode = ANIMATION_LOOP_REPEAT;
		FLOAT							ConfiguredLayerPlayRate = 1.0f;
		EString							ConfiguredAdditiveClip;
		EString							ConfiguredAdditiveReference;
		TArray<EString>					ConfiguredAdditiveMask;
		FLOAT							ConfiguredAdditivePlayRate = 1.0f;
		EString							ConfiguredAimBone;
		INT32							ConfiguredAimChainLength = 0;

		TArray<INT32>					SingleInputScratch;
	};

}
