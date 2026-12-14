#include <Animation/Graph/AnimationBuiltinGraph.h>

#include <Animation/Graph/AnimGraph.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Animation/Core/AnimationBoneContainer.h>

namespace PigeonEngine
{

	namespace
	{
		BOOL32 AreBoneNamesEqual(const TArray<EString>& InLeft, const TArray<EString>& InRight)
		{
			if (InLeft.Num() != InRight.Num())
			{
				return FALSE;
			}
			for (INT32 Index = 0; Index < InLeft.Num(); Index++)
			{
				if (InLeft[Index] != InRight[Index])
				{
					return FALSE;
				}
			}
			return TRUE;
		}
	}

	BOOL32 FAnimationBuiltinGraph::IsReady() const
	{
		return bConfigured;
	}

	void FAnimationBuiltinGraph::Reset()
	{
		Graph.Reset();
		bConfigured = FALSE;
		BoundAnimation = nullptr;
		bLayerConfigured = FALSE;
		bAdditiveConfigured = FALSE;
		bAimConfigured = FALSE;
		bIKConfigured = FALSE;
		SourcePoseIndex = -1;
		BaseCurrentPoseIndex = -1;
		BasePreviousPoseIndex = -1;
		BaseCrossFadePoseIndex = -1;
		BaseInertializedPoseIndex = -1;
		BaseBlendSpacePoseIndex = -1;
		BaseSourcePoseIndex = -1;
		LayerPoseIndex = -1;
		AdditivePoseIndex = -1;
		AimPoseIndex = -1;
		SlotPoseIndex = -1;
		IKPoseIndex = -1;
		OutputPoseIndex = -1;
		ConfiguredLayerClip = EString();
		ConfiguredLayerMask.Empty();
		ConfiguredLayerLoopMode = ANIMATION_LOOP_REPEAT;
		ConfiguredLayerPlayRate = 1.0f;
		ConfiguredAdditiveClip = EString();
		ConfiguredAdditiveReference = EString();
		ConfiguredAdditiveMask.Empty();
		ConfiguredAdditivePlayRate = 1.0f;
		ConfiguredAimBone = EString();
		ConfiguredAimChainLength = 0;
		SingleInputScratch.Empty();
	}

	BOOL32 FAnimationBuiltinGraph::EnsureConfigured(const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const FBoneContainer* InBoneContainer, FAnimMontageStack* InMontageStack
		, const FAnimGraphExternalContext* InExternalContext)
	{
		if ((!InSkeleton) || (!InBinding) || (!InBinding->IsValid()) || (!InParameters))
		{
			Reset();
			return FALSE;
		}
		const FBoneContainer* NewContainer = ((InBoneContainer) && (InBoneContainer->IsValid()))
			? InBoneContainer : nullptr;
		const UINT32 NewVersion = (NewContainer ? NewContainer->GetVersion() : 0u);
		const ESkeletonAnimation* NewAnimation = (InBinding ? InBinding->GetAnimation() : nullptr);
		if ((bConfigured) && (Skeleton == InSkeleton) && (Binding == InBinding)
			&& (BoundAnimation == NewAnimation) && (Parameters == InParameters)
			&& (MontageStack == InMontageStack) && (ExternalContext == InExternalContext))
		{
			if ((BoneContainer != NewContainer) || (BoneContainerVersion != NewVersion))
			{
				BoneContainer = NewContainer;
				BoneContainerVersion = NewVersion;
				// A compact-pose bone count change resizes every graph pose slot. Nodes that
				// compiled weights or stored the old container version need a rebuild; clip
				// players keep their playback state so a LOD change does not restart layers.
				Graph.SetBoneNum((NewContainer ? NewContainer->GetBoneNum() : InSkeleton->GetBoneCount()));
				LayerNode.SetBoneContainer(NewContainer);
				AdditiveNode.SetBoneContainer(NewContainer);
				if (bAimConfigured != FALSE)
				{
					bAimConfigured = ((AimNode.Configure(AimConfig, Skeleton, Binding, Parameters
						, NewAnimation, NewContainer) != FALSE) ? TRUE : FALSE);
					if (bAimConfigured != FALSE)
					{
						AimNode.SetPoseIndex(AimPoseIndex);
					}
				}
				if (!OutputNode.Configure(OutputConfig, Skeleton, Binding, Parameters
					, NewAnimation, NewContainer))
				{
					bConfigured = FALSE;
					return FALSE;
				}
				OutputNode.SetPoseIndex(OutputPoseIndex);
				OutputNode.SetEnabled(TRUE);
			}
			return TRUE;
		}

		Reset();
		Skeleton = InSkeleton;
		Binding = InBinding;
		BoundAnimation = NewAnimation;
		Parameters = InParameters;
		BoneContainer = NewContainer;
		BoneContainerVersion = NewVersion;
		MontageStack = InMontageStack;
		ExternalContext = InExternalContext;

		Graph.SetBoneNum((BoneContainer ? BoneContainer->GetBoneNum() : InSkeleton->GetBoneCount()));
		SourcePoseIndex = Graph.AllocatePose();
		BaseCurrentPoseIndex = Graph.AllocatePose();
		BasePreviousPoseIndex = Graph.AllocatePose();
		BaseCrossFadePoseIndex = Graph.AllocatePose();
		BaseInertializedPoseIndex = Graph.AllocatePose();
		BaseBlendSpacePoseIndex = Graph.AllocatePose();
		BaseSourcePoseIndex = BaseCurrentPoseIndex;
		LayerPoseIndex = Graph.AllocatePose();
		AdditivePoseIndex = Graph.AllocatePose();
		AimPoseIndex = Graph.AllocatePose();
		SlotPoseIndex = Graph.AllocatePose();
		IKPoseIndex = Graph.AllocatePose();
		OutputPoseIndex = Graph.AllocatePose();

		LayerConfig = EAnimGraphNode();
		LayerConfig.Name = EString(PE_TEXT("BuiltinLayer"));
		LayerConfig.Type = EAnimGraphNodeType::Layer;
		AdditiveConfig = EAnimGraphNode();
		AdditiveConfig.Name = EString(PE_TEXT("BuiltinAdditive"));
		AdditiveConfig.Type = EAnimGraphNodeType::Additive;
		AimConfig = EAnimGraphNode();
		AimConfig.Name = EString(PE_TEXT("BuiltinAim"));
		AimConfig.Type = EAnimGraphNodeType::AimOffset;
		IKConfig = EAnimGraphNode();
		IKConfig.Name = EString(PE_TEXT("BuiltinIK"));
		IKConfig.Type = EAnimGraphNodeType::TwoBoneIK;
		IKConfig.Weight = 1.0f;
		OutputConfig = EAnimGraphNode();
		OutputConfig.Name = EString(PE_TEXT("BuiltinOutput"));
		OutputConfig.Type = EAnimGraphNodeType::Output;

		SourceNode.SetPoseIndex(SourcePoseIndex);
		SourceNode.SetEnabled(FALSE);
		BaseCurrentNode.SetPoseIndex(BaseCurrentPoseIndex);
		BaseCurrentNode.SetEnabled(FALSE);
		BasePreviousNode.SetPoseIndex(BasePreviousPoseIndex);
		BasePreviousNode.SetEnabled(FALSE);
		BaseCrossFadeNode.SetPoseIndex(BaseCrossFadePoseIndex);
		BaseCrossFadeNode.SetInputPoseIndices(BasePreviousPoseIndex, BaseCurrentPoseIndex);
		BaseCrossFadeNode.SetWeight(1.0f);
		BaseCrossFadeNode.SetEnabled(FALSE);
		BaseInertializedNode.SetPoseIndex(BaseInertializedPoseIndex);
		BaseInertializedNode.SetInputPoseIndex(BaseCurrentPoseIndex);
		BaseInertializedNode.SetEnabled(FALSE);
		BaseBlendSpaceNode.SetPoseIndex(BaseBlendSpacePoseIndex);
		BaseBlendSpaceNode.SetEnabled(FALSE);
		LayerNode.SetPoseIndex(LayerPoseIndex);
		LayerNode.SetEnabled(FALSE);
		AdditiveNode.SetPoseIndex(AdditivePoseIndex);
		AdditiveNode.SetEnabled(FALSE);
		AimNode.SetPoseIndex(AimPoseIndex);
		AimNode.SetEnabled(FALSE);
		SlotNode.SetPoseIndex(SlotPoseIndex);
		SlotNode.SetEnabled(FALSE);
		IKNode.SetPoseIndex(IKPoseIndex);
		IKNode.SetEnabled(FALSE);
		OutputNode.SetPoseIndex(OutputPoseIndex);
		OutputNode.SetEnabled(FALSE);

		SlotNode.Configure(InMontageStack, EString());
		IKNode.Configure(IKConfig, Skeleton, Parameters, ExternalContext);
		bIKConfigured = TRUE;
		if (!OutputNode.Configure(OutputConfig, Skeleton, Binding, Parameters
			, Binding->GetAnimation(), BoneContainer))
		{
			bConfigured = FALSE;
			return FALSE;
		}
		OutputNode.SetPoseIndex(OutputPoseIndex);
		OutputNode.SetEnabled(TRUE);

		Graph.AddNode(&BaseCurrentNode);
		Graph.AddNode(&BasePreviousNode);
		Graph.AddNode(&BaseCrossFadeNode);
		Graph.AddNode(&BaseInertializedNode);
		Graph.AddNode(&BaseBlendSpaceNode);
		Graph.AddNode(&LayerNode);
		Graph.AddNode(&AdditiveNode);
		Graph.AddNode(&AimNode);
		Graph.AddNode(&SlotNode);
		Graph.AddNode(&IKNode);
		Graph.AddNode(&OutputNode);
		Graph.SetOutputPoseIndex(OutputPoseIndex);
		bConfigured = TRUE;
		return TRUE;
	}

	void FAnimationBuiltinGraph::UpdateLayer(const FAnimBuiltinGraphSettings& InSettings)
	{
		if ((!bLayerConfigured) || (ConfiguredLayerClip != InSettings.LayerClipName)
			|| (ConfiguredLayerLoopMode != InSettings.LayerLoopMode)
			|| (AreBoneNamesEqual(ConfiguredLayerMask, InSettings.LayerBoneNames) == FALSE))
		{
			bLayerConfigured = FALSE;
			if ((InSettings.LayerClipName.Length() > 0u) && (InSettings.bLayerActive != FALSE))
			{
				LayerConfig.ClipName = InSettings.LayerClipName;
				LayerConfig.LoopMode = InSettings.LayerLoopMode;
				LayerConfig.PlayRate = InSettings.LayerPlayRate;
				LayerConfig.Weight = InSettings.LayerWeight;
				LayerConfig.BoneMask = InSettings.LayerBoneNames;
				if (LayerNode.Configure(LayerConfig, Skeleton, Binding, Parameters
					, Binding->GetAnimation(), BoneContainer))
				{
					LayerNode.SetPoseIndex(LayerPoseIndex);
					ConfiguredLayerClip = InSettings.LayerClipName;
					ConfiguredLayerMask = InSettings.LayerBoneNames;
					ConfiguredLayerLoopMode = InSettings.LayerLoopMode;
					ConfiguredLayerPlayRate = InSettings.LayerPlayRate;
					bLayerConfigured = TRUE;
				}
			}
		}
		if (bLayerConfigured)
		{
			LayerConfig.Weight = InSettings.LayerWeight;
			if (ConfiguredLayerPlayRate != InSettings.LayerPlayRate)
			{
				LayerNode.SetPlayRate(InSettings.LayerPlayRate);
				ConfiguredLayerPlayRate = InSettings.LayerPlayRate;
			}
			LayerNode.SetEnabled((InSettings.bLayerActive != FALSE) ? TRUE : FALSE);
		}
		else
		{
			LayerNode.SetEnabled(FALSE);
		}
	}

	void FAnimationBuiltinGraph::UpdateAdditive(const FAnimBuiltinGraphSettings& InSettings)
	{
		if ((!bAdditiveConfigured) || (ConfiguredAdditiveClip != InSettings.AdditiveClipName)
			|| (ConfiguredAdditiveReference != InSettings.AdditiveReferenceClipName)
			|| (AreBoneNamesEqual(ConfiguredAdditiveMask, InSettings.AdditiveBoneNames) == FALSE))
		{
			bAdditiveConfigured = FALSE;
			if ((InSettings.AdditiveClipName.Length() > 0u) && (InSettings.bAdditiveActive != FALSE))
			{
				AdditiveConfig.ClipName = InSettings.AdditiveClipName;
				AdditiveConfig.ReferenceClipName = InSettings.AdditiveReferenceClipName;
				AdditiveConfig.bSyncReference = FALSE;
				AdditiveConfig.LoopMode = ANIMATION_LOOP_REPEAT;
				AdditiveConfig.PlayRate = InSettings.AdditivePlayRate;
				AdditiveConfig.Weight = InSettings.AdditiveWeight;
				AdditiveConfig.BoneMask = InSettings.AdditiveBoneNames;
				if (AdditiveNode.Configure(AdditiveConfig, Skeleton, Binding, Parameters
					, Binding->GetAnimation(), BoneContainer))
				{
					AdditiveNode.SetPoseIndex(AdditivePoseIndex);
					ConfiguredAdditiveClip = InSettings.AdditiveClipName;
					ConfiguredAdditiveReference = InSettings.AdditiveReferenceClipName;
					ConfiguredAdditiveMask = InSettings.AdditiveBoneNames;
					ConfiguredAdditivePlayRate = InSettings.AdditivePlayRate;
					bAdditiveConfigured = TRUE;
				}
			}
		}
		if (bAdditiveConfigured)
		{
			AdditiveConfig.Weight = InSettings.AdditiveWeight;
			if (ConfiguredAdditivePlayRate != InSettings.AdditivePlayRate)
			{
				AdditiveNode.SetPlayRate(InSettings.AdditivePlayRate);
				ConfiguredAdditivePlayRate = InSettings.AdditivePlayRate;
			}
			AdditiveNode.SetEnabled((InSettings.bAdditiveActive != FALSE) ? TRUE : FALSE);
		}
		else
		{
			AdditiveNode.SetEnabled(FALSE);
		}
	}

	void FAnimationBuiltinGraph::UpdateAim(const FAnimBuiltinGraphSettings& InSettings)
	{
		if ((!bAimConfigured) || (ConfiguredAimBone != InSettings.AimBoneName)
			|| (ConfiguredAimChainLength != InSettings.AimChainLength))
		{
			bAimConfigured = FALSE;
			if ((InSettings.AimBoneName.Length() > 0u) && (InSettings.bAimActive != FALSE))
			{
				AimConfig.BoneName = InSettings.AimBoneName;
				AimConfig.ChainLength = InSettings.AimChainLength;
				AimConfig.Weight = InSettings.AimWeight;
				AimConfig.Yaw = InSettings.AimYaw;
				AimConfig.Pitch = InSettings.AimPitch;
				if (AimNode.Configure(AimConfig, Skeleton, Binding, Parameters
					, Binding->GetAnimation(), BoneContainer))
				{
					AimNode.SetPoseIndex(AimPoseIndex);
					ConfiguredAimBone = InSettings.AimBoneName;
					ConfiguredAimChainLength = InSettings.AimChainLength;
					bAimConfigured = TRUE;
				}
			}
		}
		if (bAimConfigured)
		{
			AimConfig.Yaw = InSettings.AimYaw;
			AimConfig.Pitch = InSettings.AimPitch;
			AimConfig.Weight = InSettings.AimWeight;
			AimNode.SetEnabled((InSettings.bAimActive != FALSE) ? TRUE : FALSE);
		}
		else
		{
			AimNode.SetEnabled(FALSE);
		}
	}

	void FAnimationBuiltinGraph::UpdateChain()
	{
		INT32 CurrentPoseIndex = BaseSourcePoseIndex;
		if (LayerNode.IsEnabled())
		{
			SingleInputScratch.SetNum(1);
			SingleInputScratch[0] = CurrentPoseIndex;
			LayerNode.SetInputPoseIndices(SingleInputScratch);
			CurrentPoseIndex = LayerPoseIndex;
		}
		if (AdditiveNode.IsEnabled())
		{
			SingleInputScratch.SetNum(1);
			SingleInputScratch[0] = CurrentPoseIndex;
			AdditiveNode.SetInputPoseIndices(SingleInputScratch);
			CurrentPoseIndex = AdditivePoseIndex;
		}
		if (AimNode.IsEnabled())
		{
			SingleInputScratch.SetNum(1);
			SingleInputScratch[0] = CurrentPoseIndex;
			AimNode.SetInputPoseIndices(SingleInputScratch);
			CurrentPoseIndex = AimPoseIndex;
		}
		if (SlotNode.IsEnabled())
		{
			SlotNode.SetInputPoseIndex(CurrentPoseIndex);
			CurrentPoseIndex = SlotPoseIndex;
		}
		if (IKNode.IsEnabled())
		{
			IKNode.SetInputPoseIndex(CurrentPoseIndex);
			CurrentPoseIndex = IKPoseIndex;
		}
		OutputNode.SetEnabled(TRUE);
		SingleInputScratch.SetNum(1);
		SingleInputScratch[0] = CurrentPoseIndex;
		OutputNode.SetInputPoseIndices(SingleInputScratch);
	}

	BOOL32 FAnimationBuiltinGraph::Update(FLOAT InDeltaSeconds, const FAnimBuiltinGraphSettings& InSettings
		, const ESkeleton* InSkeleton, const ESkeletonBinding* InBinding
		, FAnimParameterBlock* InParameters, const FBoneContainer* InBoneContainer
		, FAnimMontageStack* InMontageStack, const FAnimGraphExternalContext* InExternalContext)
	{
		if (!EnsureConfigured(InSkeleton, InBinding, InParameters, InBoneContainer
			, InMontageStack, InExternalContext))
		{
			return FALSE;
		}
		if (!bConfigured)
		{
			return FALSE;
		}
		FAnimUpdateContext UpdateContext;
		UpdateContext.DeltaSeconds = InDeltaSeconds;
		UpdateContext.CrossFadeWeight = InSettings.BaseCrossFadeWeight;
		UpdateContext.bCrossFading = InSettings.bBaseCrossFading;

		const BOOL32 bBaseBlendSpace = ((InSettings.bBaseBlendSpaceActive != FALSE)
			&& (InSettings.BaseBlendSpaceNode != nullptr)) ? TRUE : FALSE;
		const BOOL32 bBaseInertializing = ((InSettings.bBaseInertializing != FALSE)
			&& (bBaseBlendSpace == FALSE)) ? TRUE : FALSE;
		const BOOL32 bBaseCrossFading = ((InSettings.bBaseCrossFading != FALSE)
			&& (bBaseBlendSpace == FALSE) && (bBaseInertializing == FALSE)) ? TRUE : FALSE;
		BaseCurrentNode.SetSource(InSettings.BaseCurrentNode);
		BasePreviousNode.SetSource(InSettings.BasePreviousNode);
		BaseBlendSpaceNode.SetSource(InSettings.BaseBlendSpaceNode);
		BaseCrossFadeNode.SetWeight(InSettings.BaseCrossFadeWeight);
		BaseInertializedNode.SetInertialization(InSettings.BaseInertia);
		BaseCurrentNode.SetEnabled(((bBaseBlendSpace == FALSE) && (InSettings.BaseCurrentNode != nullptr)) ? TRUE : FALSE);
		BasePreviousNode.SetEnabled(((bBaseBlendSpace == FALSE) && (bBaseCrossFading != FALSE)
			&& (InSettings.BasePreviousNode != nullptr)) ? TRUE : FALSE);
		BaseCrossFadeNode.SetEnabled(((bBaseBlendSpace == FALSE) && (bBaseCrossFading != FALSE)) ? TRUE : FALSE);
		BaseInertializedNode.SetEnabled(((bBaseBlendSpace == FALSE) && (bBaseInertializing != FALSE)
			&& (InSettings.BaseInertia != nullptr)) ? TRUE : FALSE);
		BaseBlendSpaceNode.SetEnabled(((bBaseBlendSpace != FALSE) && (bBaseInertializing == FALSE)
			&& (bBaseCrossFading == FALSE)) ? TRUE : FALSE);
		if (bBaseBlendSpace != FALSE)
		{
			InSettings.BaseBlendSpaceNode->Update(UpdateContext);
		}
		BaseSourcePoseIndex = (bBaseBlendSpace != FALSE) ? BaseBlendSpacePoseIndex
			: ((bBaseInertializing != FALSE) ? BaseInertializedPoseIndex
				: ((bBaseCrossFading != FALSE) ? BaseCrossFadePoseIndex : BaseCurrentPoseIndex));
		UpdateLayer(InSettings);
		UpdateAdditive(InSettings);
		UpdateAim(InSettings);
		SlotNode.SetEnabled(((InSettings.bSlotActive != FALSE) && (MontageStack)) ? TRUE : FALSE);
		IKNode.SetEnabled(((InSettings.bIKActive != FALSE) && (ExternalContext)
			&& (ExternalContext->bTwoBoneIKValid != FALSE)) ? TRUE : FALSE);
		if (!bIKConfigured)
		{
			IKNode.SetEnabled(FALSE);
		}
		UpdateChain();
		Graph.Update(UpdateContext);
		return TRUE;
	}

	FAnimPose* FAnimationBuiltinGraph::Evaluate(const FAnimEvaluateContext& InContext, const FAnimPose& InBasePose) const
	{
		if (!bConfigured)
		{
			return nullptr;
		}
		(void)InBasePose;
		FAnimPose& OutputPose = Graph.Evaluate(InContext);
		return &OutputPose;
	}

}
