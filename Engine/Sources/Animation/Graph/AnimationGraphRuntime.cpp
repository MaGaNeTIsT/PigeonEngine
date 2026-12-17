#include <Animation/Graph/AnimationGraphRuntime.h>

#include <Animation/Core/AnimationBoneMask.h>
#include <Animation/Graph/AnimationGraphRetarget.h>
#include <Animation/Graph/AnimationGraphSlot.h>
#include <Animation/Graph/AnimationGraphStateMachine.h>
#include <Animation/Graph/AnimationGraphTwoBoneIK.h>
#include <Animation/Graph/AnimationGraphCompilePlan.h>
#include <Animation/Graph/AnimationGraphCompileService.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/MotionMatching/MotionDatabase.h>

#include <cmath>

#include <AnimationAsset/AnimationAsset.h>
#include <AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <AnimRetargetAsset/AnimRetargetAsset.h>
#include <MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>
#include <cfloat>
#include <Development/EditorLogManager.h>
#include <IO/FileHelper.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{
	namespace
	{
		// Recursive graph builds (Graph -> StateMachine -> Graph) run on the animation thread.
		// The stack catches direct/indirect asset cycles before they recurse without bound.
		// Fixed storage avoids thread_local TArray destructors running after the allocator or
		// graph object it references has already been torn down.
		constexpr INT32 GGraphBuildMaxDepth = 16;
		struct FFixedGraphStack
		{
		public:
			PE_NODISCARD INT32 Num() const
			{
				return Count;
			}
			PE_NODISCARD const EAnimGraph* operator[](INT32 InIndex) const
			{
				return ((InIndex >= 0) && (InIndex < Count)) ? Items[InIndex] : nullptr;
			}
			void Push(const EAnimGraph* InGraph)
			{
				if (Count < GGraphBuildMaxDepth)
				{
					Items[Count++] = InGraph;
				}
			}
			void Pop()
			{
				if (Count > 0)
				{
					Items[--Count] = nullptr;
				}
			}
		private:
			const EAnimGraph*	Items[GGraphBuildMaxDepth] = {};
			INT32				Count = 0;
		};
		thread_local FFixedGraphStack GGraphUpdateStack;
		// Half the L1 distance between normalized BlendList weight vectors needed to start a
		// transient. 0.5 is a full binary switch; smaller edits stay on the linear blend path.
		constexpr FLOAT GBlendListInertiaWeightDelta = 0.5f;
		constexpr FLOAT GBlendListActiveWeight = 1.0e-5f;

		struct FGraphUpdateStackScope final
		{
		public:
			explicit FGraphUpdateStackScope(const EAnimGraph* InGraph) : Graph(InGraph)
			{
				GGraphUpdateStack.Push(InGraph);
			}
			~FGraphUpdateStackScope()
			{
				GGraphUpdateStack.Pop();
			}
			const EAnimGraph* Graph = nullptr;
		};

		BOOL32 AreSkeletonsCompatible(const ESkeleton* InA, const ESkeleton* InB)
		{
			if ((!InA) || (!InB))
			{
				return FALSE;
			}
			if (InA == InB)
			{
				return TRUE;
			}
			const EString NameA = InA->GetSkeletonName();
			const EString NameB = InB->GetSkeletonName();
			return (((NameA.Length() > 0u) && (NameA == NameB)) ? TRUE : FALSE);
		}

		void AddPoseWeight(TArray<FLOAT>& InOutPoseWeights, INT32 InPoseIndex, FLOAT InWeight)
		{
			if ((InPoseIndex < 0) || (InWeight <= 0.0f))
			{
				return;
			}
			// The array is indexed by pose slot; the notify walk pre-sizes it to the pool.
			if (InPoseIndex >= InOutPoseWeights.Num())
			{
				const INT32 OldNum = InOutPoseWeights.Num();
				InOutPoseWeights.SetNum(InPoseIndex + 1);
				for (INT32 Index = OldNum; Index < InOutPoseWeights.Num(); Index++)
				{
					InOutPoseWeights[Index] = 0.0f;
				}
			}
			InOutPoseWeights[InPoseIndex] = EMath::Max(InOutPoseWeights[InPoseIndex], InWeight);
		}

	BOOL32 GetInputPose(const TArray<FAnimPose>* InPoses, const TArray<INT32>& InInputIndices
			, INT32 InInputIndex, const FAnimPose*& OutPose)
		{
			OutPose = nullptr;
			if ((!InPoses) || (InInputIndex < 0) || (InInputIndex >= InInputIndices.Num()))
			{
				return FALSE;
			}
			const INT32 PoseIndex = InInputIndices[InInputIndex];
			if ((PoseIndex < 0) || (PoseIndex >= InPoses->Num()))
			{
				return FALSE;
			}
			OutPose = &(*InPoses)[PoseIndex];
			return TRUE;
		}

	}

	void FAnimNode_GraphSlot::Configure(FAnimMontageStack* InStack, const EString& InSlotName)
	{
		Stack = InStack;
		SlotName = InSlotName;
	}

	void FAnimNode_GraphSlot::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	void FAnimNode_GraphSlot::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (Stack)
		{
			Stack->Evaluate(InContext, InputPoseIndex, SlotName, OutPose);
			return;
		}
		if ((InContext.Poses) && (InputPoseIndex >= 0) && (InputPoseIndex < InContext.Poses->Num()))
		{
			OutPose.CopyFrom((*InContext.Poses)[InputPoseIndex]);
		}
		else
		{
			OutPose.Reset(0);
		}
	}

	BOOL32 FAnimNode_GraphSlot::UsesSlotNode() const
	{
		return TRUE;
	}

	void FAnimNode_GraphSlot::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphTwoBoneIK::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const FAnimParameterBlock* InParameters, const FAnimGraphExternalContext* InContext)
	{
		ExternalContext = InContext;
		Parameters = InParameters;
		NodeWeight = InNode.Weight;
		WeightParameterIndex = -1;
		TargetParameterIndex = -1;
		PoleParameterIndex = -1;
		bHasAuthoredSettings = FALSE;
		if (Parameters)
		{
			if (InNode.WeightParameter.Length() > 0u)
			{
				WeightParameterIndex = Parameters->FindIndex(InNode.WeightParameter);
			}
			if (InNode.TargetParameter.Length() > 0u)
			{
				TargetParameterIndex = Parameters->FindIndex(InNode.TargetParameter);
			}
			if (InNode.PoleParameter.Length() > 0u)
			{
				PoleParameterIndex = Parameters->FindIndex(InNode.PoleParameter);
			}
		}
		if ((InSkeleton) && (InNode.BoneName.Length() > 0u))
		{
			USHORT EndIndex = 0u;
			if (InSkeleton->GetBoneMapping().FindValue(InNode.BoneName, EndIndex))
			{
				const TArray<EBoneData>& Bones = InSkeleton->GetBonePart();
				const SHORT LowerIndex = ((EndIndex < Bones.Num()) ? Bones[EndIndex].Parent : -2);
				const SHORT UpperIndex = ((LowerIndex >= 0) && (LowerIndex < Bones.Num()))
					? Bones[LowerIndex].Parent : -2;
				if ((UpperIndex >= 0) && (LowerIndex >= 0))
				{
					AuthoredSettings.UpperBoneIndex = UpperIndex;
					AuthoredSettings.LowerBoneIndex = LowerIndex;
					AuthoredSettings.EndBoneIndex = EndIndex;
					bHasAuthoredSettings = TRUE;
				}
			}
		}
	}

	void FAnimNode_GraphTwoBoneIK::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
		IKNode.SetInputPoseIndex(InPoseIndex);
	}

	void FAnimNode_GraphTwoBoneIK::Update(const FAnimUpdateContext& InContext)
	{
		(void)InContext;
		IKNode.SetInputPoseIndex(InputPoseIndex);
		FLOAT NodeWeightValue = NodeWeight;
		if ((WeightParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(WeightParameterIndex) == EAnimParameterValueType::Float))
		{
			NodeWeightValue = Parameters->GetFloat(WeightParameterIndex);
		}
		if ((bHasAuthoredSettings != FALSE) && (TargetParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(TargetParameterIndex) == EAnimParameterValueType::Vector))
		{
			Settings = AuthoredSettings;
			Settings.TargetLocation = Parameters->GetVector(TargetParameterIndex);
			if ((PoleParameterIndex >= 0) && (Parameters)
				&& (Parameters->GetType(PoleParameterIndex) == EAnimParameterValueType::Vector))
			{
				Settings.PoleLocation = Parameters->GetVector(PoleParameterIndex);
				Settings.bUsePole = TRUE;
			}
			Weight = EMath::Clamp(NodeWeightValue, 0.0f, 1.0f);
			bSettingsValid = TRUE;
			IKNode.SetSettings(Settings, Weight);
			IKNode.SetEnabled(TRUE);
			return;
		}
		if ((ExternalContext) && (ExternalContext->bTwoBoneIKValid))
		{
			Settings = ExternalContext->TwoBoneIKSettings;
			Weight = ExternalContext->TwoBoneIKWeight * EMath::Clamp(NodeWeightValue, 0.0f, 1.0f);
			bSettingsValid = TRUE;
			IKNode.SetSettings(Settings, Weight);
			IKNode.SetEnabled(TRUE);
			return;
		}
		bSettingsValid = FALSE;
		IKNode.SetEnabled(FALSE);
	}

	void FAnimNode_GraphTwoBoneIK::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		IKNode.Evaluate(InContext, OutPose);
	}

	BOOL32 FAnimNode_GraphTwoBoneIK::UsesIKNode() const
	{
		return TRUE;
	}

	void FAnimNode_GraphTwoBoneIK::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphFabrik::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const FAnimParameterBlock* InParameters)
	{
		Parameters = InParameters;
		NodeWeight = InNode.Weight;
		WeightParameterIndex = -1;
		TargetParameterIndex = -1;
		PoleParameterIndex = -1;
		bHasAuthoredSettings = FALSE;
		FabrikNode.SetSettings(FFabrikSettings(), 0.0f);
		FFabrikSettings Settings;
		Settings.Iterations = EMath::Clamp(InNode.FabrikIterations, 1, 32);
		Settings.Tolerance = EMath::Max(InNode.FabrikTolerance, 0.0f);
		if (Parameters)
		{
			if (InNode.WeightParameter.Length() > 0u)
			{
				WeightParameterIndex = Parameters->FindIndex(InNode.WeightParameter);
			}
			if (InNode.TargetParameter.Length() > 0u)
			{
				TargetParameterIndex = Parameters->FindIndex(InNode.TargetParameter);
			}
			if (InNode.PoleParameter.Length() > 0u)
			{
				PoleParameterIndex = Parameters->FindIndex(InNode.PoleParameter);
			}
		}
		if ((!InSkeleton) || (InNode.BoneName.Length() <= 0u)
			|| (InNode.ChainLength < 2) || (InNode.ChainLength > 16))
		{
			return;
		}
		USHORT EndIndex = 0u;
		if (!InSkeleton->GetBoneMapping().FindValue(InNode.BoneName, EndIndex))
		{
			return;
		}
		const TArray<EBoneData>& Bones = InSkeleton->GetBonePart();
		if (EndIndex >= Bones.Num())
		{
			return;
		}
		TArray<INT32> Chain;
		Chain.SetNum(InNode.ChainLength);
		INT32 CurrentIndex = static_cast<INT32>(EndIndex);
		for (INT32 JointIndex = InNode.ChainLength - 1; JointIndex >= 0; JointIndex--)
		{
			if ((CurrentIndex < 0) || (CurrentIndex >= Bones.Num()))
			{
				return;
			}
			Chain[JointIndex] = CurrentIndex;
			if (JointIndex > 0)
			{
				CurrentIndex = Bones[CurrentIndex].Parent;
				if (CurrentIndex < 0)
				{
					return;
				}
			}
		}
		bHasAuthoredSettings = TRUE;
		Settings.ChainBoneIndices = Chain;
		FabrikNode.SetSettings(Settings, 0.0f);
	}

	void FAnimNode_GraphFabrik::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
		FabrikNode.SetInputPoseIndex(InPoseIndex);
	}

	void FAnimNode_GraphFabrik::Update(const FAnimUpdateContext& InContext)
	{
		(void)InContext;
		FabrikNode.SetInputPoseIndex(InputPoseIndex);
		if (bHasAuthoredSettings == FALSE)
		{
			FabrikNode.SetRuntimeTarget(Vector3::Zero(), Vector3::Zero(), FALSE, 0.0f);
			return;
		}
		FLOAT NodeWeightValue = NodeWeight;
		if ((WeightParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(WeightParameterIndex) == EAnimParameterValueType::Float))
		{
			NodeWeightValue = Parameters->GetFloat(WeightParameterIndex);
		}
		Vector3 TargetLocation = Vector3::Zero();
		if ((TargetParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(TargetParameterIndex) == EAnimParameterValueType::Vector))
		{
			TargetLocation = Parameters->GetVector(TargetParameterIndex);
		}
		else
		{
			NodeWeightValue = 0.0f;
		}
		Vector3 PoleLocation = Vector3::Zero();
		BOOL32 bUsePole = FALSE;
		if ((PoleParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(PoleParameterIndex) == EAnimParameterValueType::Vector))
		{
			PoleLocation = Parameters->GetVector(PoleParameterIndex);
			bUsePole = TRUE;
		}
		Weight = EMath::Clamp(NodeWeightValue, 0.0f, 1.0f);
		FabrikNode.SetRuntimeTarget(TargetLocation, PoleLocation, bUsePole, Weight);
		FabrikNode.SetEnabled(TRUE);
	}

	void FAnimNode_GraphFabrik::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		FabrikNode.Evaluate(InContext, OutPose);
	}

	BOOL32 FAnimNode_GraphFabrik::UsesIKNode() const
	{
		return bHasAuthoredSettings;
	}

	void FAnimNode_GraphFabrik::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphCurve::Configure(const EAnimGraphNode& InNode, const FAnimParameterBlock* InParameters)
	{
		Parameters = InParameters;
		CurveName = InNode.CurveName;
		bSetMode = (InNode.CurveMode == EString(PE_TEXT("Set"))) ? TRUE : FALSE;
		Value = InNode.CurveValue;
		Scale = InNode.CurveScale;
		Offset = InNode.CurveOffset;
		ParameterIndex = -1;
		if ((Parameters) && (InNode.CurveParameter.Length() > 0u))
		{
			ParameterIndex = Parameters->FindIndex(InNode.CurveParameter);
		}
	}

	void FAnimNode_GraphCurve::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	void FAnimNode_GraphCurve::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphCurve::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((InContext.Poses) && (InputPoseIndex >= 0) && (InputPoseIndex < InContext.Poses->Num()))
		{
			OutPose.CopyFrom((*InContext.Poses)[InputPoseIndex]);
		}
		else
		{
			OutPose.Reset(0);
		}
		if (CurveName.IsValid() == FALSE)
		{
			return;
		}
		if (bSetMode != FALSE)
		{
			FLOAT CurveValue = Value;
			if ((ParameterIndex >= 0) && (Parameters))
			{
				CurveValue = Parameters->GetFloat(ParameterIndex);
			}
			EAnimCurveMath::SetValue(OutPose.Curves, CurveName, (CurveValue * Scale) + Offset);
			return;
		}
		if ((ParameterIndex < 0) || (!InContext.ParameterWrites))
		{
			return;
		}
		FAnimCurveParameterWrite Write;
		Write.ParameterIndex = ParameterIndex;
		Write.Value = (EAnimCurveMath::FindValue(OutPose.Curves, CurveName, Value) * Scale) + Offset;
		InContext.ParameterWrites->Add(Write);
	}

	void FAnimGraphRuntime::SetAnimationAssetOverride(const EString& InAssetName
		, const ESkeletonAnimation* InAnimation)
	{
		if ((InAssetName.Length() <= 0u) || (!InAnimation))
		{
			return;
		}
		AnimationOverrides.Add(InAssetName, InAnimation);
	}

	void FAnimGraphRuntime::SetStateMachineOverride(const EString& InAssetName, const EAnimStateMachine* InMachine)
	{
		if ((InAssetName.Length() > 0u) && (InMachine))
		{
			StateMachineOverrides.Add(InAssetName, InMachine);
		}
	}

	void FAnimGraphRuntime::SetSubGraphOverride(const EString& InAssetName, const EAnimGraph* InGraph)
	{
		if ((InAssetName.Length() > 0u) && (InGraph))
		{
			SubGraphOverrides.Add(InAssetName, InGraph);
		}
	}

	void FAnimGraphRuntime::SetSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton)
	{
		if ((InSkeletonName.Length() > 0u) && (InSkeleton))
		{
			SkeletonOverrides.Add(InSkeletonName, InSkeleton);
		}
	}

	void FAnimGraphRuntime::SetRetargetAssetOverride(const EString& InAssetName
		, const EAnimRetarget* InRetarget)
	{
		if ((InAssetName.Length() > 0u) && (InRetarget))
		{
			RetargetOverrides.Add(InAssetName, InRetarget);
		}
	}

	void FAnimGraphRuntime::SetMotionDatabaseOverride(const EString& InAssetName
		, const EAnimMotionDatabase* InDatabase)
	{
		if ((InAssetName.Length() > 0u) && (InDatabase))
		{
			MotionDatabaseOverrides.Add(InAssetName, InDatabase);
		}
	}

	void FAnimGraphRuntime::ClearOverrides()
	{
		AnimationOverrides.Empty();
		StateMachineOverrides.Empty();
		SubGraphOverrides.Empty();
		SkeletonOverrides.Empty();
		RetargetOverrides.Empty();
		MotionDatabaseOverrides.Empty();
	}

	void FAnimGraphRuntime::Clear()
	{
		Graph.Reset();
		Nodes.Empty();
		OwnedAssetNodes.Empty();
		AnimationAssets.Empty();
		BlendSpaceAssets.Empty();
		GraphAssets.Empty();
		SkeletonAssets.Empty();
		RetargetAssets.Empty();
		MotionDatabaseAssets.Empty();
		LastMotionDatabaseCatalogVersion = 0u;
		FirstMotionMatchingNode = nullptr;
		RootGraphLease.reset();
		GraphAssetLeases.Empty();
		BlendSpaceAssetLeases.Empty();
		RetargetAssetLeases.Empty();
		MotionDatabaseAssetLeases.Empty();
		SkeletonAssetLeases.Empty();
		AnimationAssetLeases.Empty();
		CompiledCurveBindings.Empty();
		PoseCache.Empty();
		GraphAsset = nullptr;
		OwnerGraph = nullptr;
		ExternalContext = nullptr;
		bHasSlotNode = FALSE;
		Skeleton = nullptr;
		Binding = nullptr;
		BoneContainer = nullptr;
		BoneContainerVersion = 0u;
		Parameters = nullptr;
	}

	BOOL32 FAnimGraphRuntime::AcquireRefreshedMotionDatabaseAsset(const EString& InAssetName
		, const EMotionDatabaseAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		if (InAssetName.Length() <= 0u)
		{
			OutError = EString(PE_TEXT("Motion database asset name is empty."));
			return FALSE;
		}
		const EMotionDatabaseAsset* Asset = nullptr;
		TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>> Lease;
		if ((!EMotionDatabaseManager::GetManagerSingleton()->AcquireMotionDatabaseAsset(
			EBaseSettings::ENGINE_MOTION_DATABASE_PATH, InAssetName, Asset, Lease))
			|| (!Asset) || (!Asset->GetStoragedResource()))
		{
			OutError = EString(PE_TEXT("Motion database asset could not be loaded: ")) + InAssetName;
			return FALSE;
		}
		BOOL32 bKept = FALSE;
		for (INT32 AssetIndex = 0; AssetIndex < MotionDatabaseAssets.Num(); AssetIndex++)
		{
			if (MotionDatabaseAssets[AssetIndex] == Asset)
			{
				bKept = TRUE;
				break;
			}
		}
		if (bKept == FALSE)
		{
			MotionDatabaseAssets.Add(Asset);
			if (Lease)
			{
				MotionDatabaseAssetLeases.Add(
					static_cast<TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>>&&>(Lease));
			}
		}
		OutAsset = Asset;
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::AcquireRefreshedAnimationResource(const EString& InAssetName
		, const ESkeletonAnimation*& OutAnimation, EString& OutError)
	{
		OutAnimation = nullptr;
		OutError = EString();
		if (InAssetName.Length() <= 0u)
		{
			OutError = EString(PE_TEXT("Animation asset name is empty."));
			return FALSE;
		}
		const ESkeletonAnimationAsset* Asset = nullptr;
		TUniquePtr<FAnimationAssetLease> Lease;
		BOOL32 bLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
			EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, Asset, Lease);
#if ENGINE_EDITOR_ONLY
		if (!bLoaded)
		{
			const EString AssetPath = EString(EBaseSettings::ENGINE_ANIMATION_PATH)
				+ InAssetName + EString(PE_TEXT(".PAsset"));
			if (!EFileHelper::IsFileExists(AssetPath))
			{
				FAssetImportSource ImportSource;
				if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, InAssetName, ImportSource))
				{
					const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
						+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
					if (EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
						InAssetName, JsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
						, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
						, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
						, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
						, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
					{
						bLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
							EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, Asset, Lease);
					}
				}
			}
		}
#endif
		if ((!bLoaded) || (!Asset) || (!Asset->GetStoragedResource()))
		{
			OutError = EString(PE_TEXT("Animation asset could not be loaded: ")) + InAssetName;
			return FALSE;
		}
		BOOL32 bKept = FALSE;
		for (INT32 AssetIndex = 0; AssetIndex < AnimationAssets.Num(); AssetIndex++)
		{
			if (AnimationAssets[AssetIndex] == Asset)
			{
				bKept = TRUE;
				break;
			}
		}
		if (bKept == FALSE)
		{
			AnimationAssets.Add(Asset);
			if (Lease)
			{
				AnimationAssetLeases.Add(
					static_cast<TUniquePtr<FAnimationAssetLease>&&>(Lease));
			}
		}
		OutAnimation = Asset->GetStoragedResource();
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::RefreshMotionDatabaseAssets(UINT32 InCatalogVersion)
	{
		if (InCatalogVersion == LastMotionDatabaseCatalogVersion)
		{
			return FALSE;
		}
		LastMotionDatabaseCatalogVersion = InCatalogVersion;
		BOOL32 bAnyRefreshed = FALSE;
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->RefreshMotionDatabaseAssets(*this
				, InCatalogVersion) != FALSE))
			{
				bAnyRefreshed = TRUE;
			}
		}
		return bAnyRefreshed;
	}

	void FAnimGraphRuntime::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		const FBoneContainer* NewContainer = ((InBoneContainer) && (InBoneContainer->IsValid()))
			? InBoneContainer : nullptr;
		const UINT32 NewVersion = (NewContainer ? NewContainer->GetVersion() : 0u);
		if ((BoneContainer == NewContainer) && (BoneContainerVersion == NewVersion))
		{
			return;
		}
		BoneContainer = NewContainer;
		BoneContainerVersion = NewVersion;
		// The cache is dense skeleton-space now, so a container swap does not invalidate it.
		// Clearing here produced a one-frame bind pose whenever the animation LOD changed.
		Graph.SetBoneNum(NewContainer ? NewContainer->GetBoneNum()
			: (Skeleton ? Skeleton->GetBoneCount() : 0));
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				Nodes[NodeIndex]->SetBoneContainer(NewContainer);
			}
		}
	}

	void FAnimGraphRuntime::SetBoneLODDepth(INT32 InDepth)
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				Nodes[NodeIndex]->SetBoneLODDepth(InDepth);
			}
		}
	}

	void FAnimGraphRuntime::Update(FLOAT InDeltaSeconds, BOOL32 bInRootMotionEnabled)
	{
		if (!IsBuilt())
		{
			return;
		}
		// A state graph that reaches the same graph again is a runtime reference cycle. The
		// Build stack handles compile recursion; this stack handles the recursive Update that
		// happens after a nested runtime is built.
		for (INT32 StackIndex = 0; StackIndex < GGraphUpdateStack.Num(); StackIndex++)
		{
			if (GGraphUpdateStack[StackIndex] == GraphAsset)
			{
				return;
			}
		}
		if (GGraphUpdateStack.Num() >= GGraphBuildMaxDepth)
		{
			return;
		}
		const UINT32 CatalogVersion = EMotionDatabaseManager::GetManagerSingleton()->GetCatalogVersion();
		if (CatalogVersion != LastMotionDatabaseCatalogVersion)
		{
			RefreshMotionDatabaseAssets(CatalogVersion);
		}
		FGraphUpdateStackScope UpdateScope(GraphAsset);
		FAnimUpdateContext UpdateContext;
		UpdateContext.DeltaSeconds = InDeltaSeconds;
		UpdateContext.bRootMotionEnabled = bInRootMotionEnabled;
		Graph.Update(UpdateContext);
	}

	const FAnimPose* FAnimGraphRuntime::Evaluate(const FBoneContainer* InBoneContainer
		, BOOL32 bApplyRootMotion) const
	{
		if (!IsBuilt())
		{
			return nullptr;
		}
		// Layer/Additive masks and scratch poses are compiled for the container that built the
		// runtime. A caller switching containers must call SetBoneContainer on the game thread
		// before Evaluate; Evaluate itself only reads the container and writes pose scratch.
		FAnimEvaluateContext EvaluateContext;
		EvaluateContext.Skeleton = Skeleton;
		EvaluateContext.Binding = Binding;
		EvaluateContext.BoneContainer = ((InBoneContainer) && (InBoneContainer->IsValid()))
			? InBoneContainer : nullptr;
		EvaluateContext.PoseCache = &PoseCache;
		EvaluateContext.bRootMotionEnabled = bApplyRootMotion;
		TArray<FAnimCurveParameterWrite> ParameterWrites;
		EvaluateContext.ParameterWrites = &ParameterWrites;
		const FAnimPose& Pose = Graph.Evaluate(EvaluateContext);
		if (Parameters)
		{
			for (INT32 WriteIndex = 0; WriteIndex < ParameterWrites.Num(); WriteIndex++)
			{
				const FAnimCurveParameterWrite& Write = ParameterWrites[WriteIndex];
				if ((Write.ParameterIndex >= 0)
					&& (Parameters->GetType(Write.ParameterIndex) == EAnimParameterValueType::Float))
				{
					Parameters->SetFloat(Write.ParameterIndex, Write.Value);
				}
			}
		}
		ApplyCurveParameters(Pose);
		return &Pose;
	}

	void FAnimGraphRuntime::ApplyCurveParameters(const FAnimPose& InPose) const
	{
		if (!Parameters)
		{
			return;
		}
		for (INT32 BindingIndex = 0; BindingIndex < CompiledCurveBindings.Num(); BindingIndex++)
		{
			const EAnimGraphCurveBinding& CurveBinding = CompiledCurveBindings[BindingIndex];
			const INT32 BlockParameterIndex = CurveBinding.ParameterIndex;
			if ((BlockParameterIndex < 0) || (CurveBinding.CurveName.IsValid() == FALSE))
			{
				continue;
			}
			// FLT_MAX marks a missing curve; a graph that names one keeps the previous value
			// until a pose actually carries it (for example before the clip has started).
			const FLOAT CurveValue = EAnimCurveMath::FindValue(InPose.Curves, CurveBinding.CurveName
				, FLT_MAX);
			if (CurveValue != FLT_MAX)
			{
				Parameters->SetFloat(BlockParameterIndex
					, CurveBinding.Offset + (CurveValue * CurveBinding.Scale));
			}
		}
	}

	BOOL32 FAnimGraphRuntime::IsBuilt() const
	{
		return (((GraphAsset != nullptr) && (Skeleton != nullptr) && (Nodes.Num() > 0)) ? TRUE : FALSE);
	}

	BOOL32 FAnimGraphRuntime::UsesSlotNode() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->UsesSlotNode()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	BOOL32 FAnimGraphRuntime::UsesIKNode() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->UsesIKNode()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	FAnimNode_GraphMotionMatching* FAnimGraphRuntime::GetFirstMotionMatchingNode() const
	{
		return FirstMotionMatchingNode;
	}

	const ESkeletonAnimationClip* FAnimGraphRuntime::GetRootMotionClip() const
	{
		const INT32 OutputPoseIndex = Graph.GetOutputPoseIndex();
		for (INT32 NodeIndex = Nodes.Num() - 1; NodeIndex >= 0; NodeIndex--)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->GetPoseIndex() == OutputPoseIndex))
			{
				if (const ESkeletonAnimationClip* OutputClip = Nodes[NodeIndex]->GetRootMotionClip())
				{
					return OutputClip;
				}
				break;
			}
		}
		for (INT32 NodeIndex = Nodes.Num() - 1; NodeIndex >= 0; NodeIndex--)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->GetRootMotionClip()))
			{
				return Nodes[NodeIndex]->GetRootMotionClip();
			}
		}
		return nullptr;
	}

	EAnimStateMachineInstance* FAnimGraphRuntime::GetFirstStateMachineInstance() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				if (EAnimStateMachineInstance* Instance = Nodes[NodeIndex]->GetStateMachineInstance())
				{
					return Instance;
				}
			}
		}
		return nullptr;
	}

	BOOL32 FAnimGraphRuntime::IsPlaying() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->IsPlaying()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	void FAnimGraphRuntime::GetNotifyPlayerRefs(TArray<FAnimNotifyPlayerRef>& OutPlayers, FLOAT InBaseWeight) const
	{
		// Flat pose-slot weights: no per-query map allocation or hashing.
		const INT32 PoseNum = Graph.GetPoses().Num();
		TArray<FLOAT>& PoseWeights = NotifyPoseWeightsScratch;
		PoseWeights.SetNum(PoseNum);
		for (INT32 PoseIndex = 0; PoseIndex < PoseNum; PoseIndex++)
		{
			PoseWeights[PoseIndex] = 0.0f;
		}
		AddPoseWeight(PoseWeights, Graph.GetOutputPoseIndex(), InBaseWeight);
		for (INT32 NodeIndex = Nodes.Num() - 1; NodeIndex >= 0; NodeIndex--)
		{
			FAnimNode* Node = Nodes[NodeIndex].get();
			if (!Node)
			{
				continue;
			}
			const INT32 NodePoseIndex = Node->GetPoseIndex();
			if ((NodePoseIndex < 0) || (NodePoseIndex >= PoseWeights.Num()))
			{
				continue;
			}
			const FLOAT Weight = PoseWeights[NodePoseIndex];
			if (Weight <= 1.0e-4f)
			{
				continue;
			}
			Node->CollectNotifyPlayers(Weight, OutPlayers);
			Node->DistributeNotifyWeight(Weight, PoseWeights);
			const EAnimGraphNode* Authored = Node->GetAuthoredNode();
			if ((Authored) && (Authored->Type == EAnimGraphNodeType::CachedPoseRestore)
				&& (Authored->CacheName.Length() > 0u))
			{
				// A Restore has no data input, so the Save branch would never receive notify
				// weight. Asset order must evaluate Save before Restore (otherwise the cache
				// misses), and the reverse walk reaches Restore before Save, so seeding the
				// Save inputs here propagates to the cached branch this same pass.
				for (INT32 SaveIndex = 0; SaveIndex < Nodes.Num(); SaveIndex++)
				{
					FAnimNode* SaveNode = Nodes[SaveIndex].get();
					if ((!SaveNode) || (SaveNode == Node))
					{
						continue;
					}
					const EAnimGraphNode* SaveAuthored = SaveNode->GetAuthoredNode();
					if ((!SaveAuthored) || (SaveAuthored->Type != EAnimGraphNodeType::CachedPoseSave)
						|| (SaveAuthored->CacheName != Authored->CacheName))
					{
						continue;
					}
					const TArray<INT32>* SaveInputs = SaveNode->GetInputPoseIndicesPtr();
					if (SaveInputs)
					{
						for (INT32 InputIndex = 0; InputIndex < SaveInputs->Num(); InputIndex++)
						{
							AddPoseWeight(PoseWeights, (*SaveInputs)[InputIndex], Weight);
						}
					}
				}
			}
		}
	}

	void FAnimGraphRuntime::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		// Appends: a state machine collects several runtimes (current and outgoing) into one list.
		TArray<FAnimNotifyPlayerRef>& Refs = NotifyPlayerRefsScratch;
		Refs.SetNum(0);
		GetNotifyPlayerRefs(Refs, 1.0f);
		for (INT32 RefIndex = 0; RefIndex < Refs.Num(); RefIndex++)
		{
			if ((Refs[RefIndex].Player) && (Refs[RefIndex].Weight > 1.0e-4f))
			{
				OutPlayers.Add(Refs[RefIndex].Player);
			}
		}
	}

	void FAnimGraphRuntime::Pause()
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->Pause();
		}
	}

	void FAnimGraphRuntime::Resume()
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->Resume();
		}
	}

	void FAnimGraphRuntime::Stop()
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->Stop();
		}
	}

	void FAnimGraphRuntime::SetPlayRate(FLOAT InPlayRate)
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->SetPlayRate(InPlayRate);
		}
	}

	void FAnimGraphRuntime::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->SetPositionSeconds(InPositionSeconds);
		}
	}

}
