#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Graph/AnimationGraphNodeTypes.h>

#include <Animation/Graph/AnimationGraphRetarget.h>
#include <Animation/Graph/AnimationGraphSlot.h>
#include <Animation/Graph/AnimationGraphStateMachine.h>
#include <Animation/Graph/AnimationGraphTwoBoneIK.h>
#include <Animation/Graph/AnimationGraphCompilePlan.h>
#include <Animation/Graph/AnimationGraphCompileService.h>
#include <Animation/MotionMatching/MotionDatabase.h>

#include <AnimationAsset/AnimationAsset.h>
#include <AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <AnimRetargetAsset/AnimRetargetAsset.h>
#include <MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{

	namespace
	{
		constexpr INT32 GGraphBuildMaxDepth = 64;
		TArray<const EAnimGraph*> GGraphBuildStack;

		struct FGraphBuildStackScope final
		{
		public:
			explicit FGraphBuildStackScope(const EAnimGraph* InGraph) : Graph(InGraph)
			{
				if (GGraphBuildStack.Num() < GGraphBuildMaxDepth)
				{
					GGraphBuildStack.Add(InGraph);
				}
			}
			~FGraphBuildStackScope()
			{
				if (GGraphBuildStack.Num() > 0)
				{
					GGraphBuildStack.Pop();
				}
			}
			const EAnimGraph* Graph = nullptr;
		};
	}

	// Loads a node's source animation asset. Editor builds also import it from
	// AssetSources when the PAsset is not on disk yet, the same contract as the graph's
	// own animation and blend-space assets.
	static BOOL32 LoadNodeAnimationAsset(const EString& InAssetName, const ESkeletonAnimationAsset*& OutAsset
		, TUniquePtr<FAnimationAssetLease>& OutLease)
	{
		OutAsset = nullptr;
		OutLease.reset();
		if (InAssetName.Length() <= 0u)
		{
			return FALSE;
		}
		BOOL32 bLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
			EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, OutAsset, OutLease);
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
							EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, OutAsset, OutLease);
					}
				}
			}
		}
#endif
		return ((bLoaded) && (OutAsset) && (OutAsset->GetStoragedResource())) ? TRUE : FALSE;
	}

	BOOL32 FAnimGraphRuntime::Build(const EAnimGraph* InGraph, const ESkeleton* InSkeleton
		, const ESkeletonBinding& InBinding, FAnimParameterBlock& InParameters, EString& OutError
		, const FBoneContainer* InBoneContainer, const TMap<EString, EString>* InParameterNameMap
		, const EAnimGraph* InOwnerGraph, const FAnimGraphExternalContext* InExternalContext)
	{
		OutError = EString();
		if ((!InGraph) || (!InSkeleton))
		{
			OutError = EString(PE_TEXT("AnimGraph resource or skeleton is invalid."));
			return FALSE;
		}

		TSharedPtr<const FAnimGraphCompilePlan> Plan;
		if ((!EAnimGraphCompileService::Get().TryGetPlan(InGraph, Plan)) || (!Plan) || (Plan->bValid == FALSE))
		{
			// The worker may not have finished yet; build the same plan synchronously so the
			// result never depends on worker timing.
			TSharedPtr<FAnimGraphCompilePlan> LocalPlan = EMemory::MakeShared<FAnimGraphCompilePlan>();
			EString PlanError;
			if ((!LocalPlan) || (!FAnimGraphCompilePlanBuilder::Build(InGraph, *LocalPlan, PlanError)))
			{
				OutError = ((PlanError.Length() > 0u) ? PlanError
					: EString(PE_TEXT("AnimGraph compile plan could not be built.")));
				return FALSE;
			}
			Plan = LocalPlan;
		}
		if ((!Plan) || (Plan->bValid == FALSE))
		{
			OutError = ((Plan && Plan->Error.Length() > 0u) ? Plan->Error
				: EString(PE_TEXT("AnimGraph compile plan is invalid.")));
			return FALSE;
		}

		Clear();
		if ((InGraph->OutputNodeIndex < 0) || (InGraph->OutputNodeIndex >= InGraph->Nodes.Num()))
		{
			OutError = EString(PE_TEXT("AnimGraph has no output node."));
			return FALSE;
		}

		if ((InParameters.GetNum() <= 0) && (InGraph->Parameters.Num() > 0))
		{
			PE_LOG_WARN(EString(PE_TEXT("AnimGraph '")) + InGraph->Name + EString(PE_TEXT("' declares "))
				+ ToString(InGraph->Parameters.Num())
				+ EString(PE_TEXT(" parameter(s) but the shared block is empty.")));
		}
		GraphAsset = InGraph;
		{
			TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>> RootLease;
			if (EAnimGraphManager::GetManagerSingleton()->AcquireAnimGraphLeaseByResource(InGraph, RootLease))
			{
				RootGraphLease = static_cast<TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>&&>(RootLease);
			}
		}
		OwnerGraph = (InOwnerGraph ? InOwnerGraph : InGraph);
		ExternalContext = InExternalContext;
		bHasSlotNode = FALSE;
		Skeleton = InSkeleton;
		Binding = &InBinding;
		BoneContainer = ((InBoneContainer) && (InBoneContainer->IsValid()) ? InBoneContainer : nullptr);
		BoneContainerVersion = (BoneContainer ? BoneContainer->GetVersion() : 0u);
		Parameters = &InParameters;
		PoseCache.Empty();
		Graph.SetBoneNum(BoneContainer ? BoneContainer->GetBoneNum() : InSkeleton->GetBoneCount());

		TArray<INT32> NodePoseIndices;
		INT32 OutputPoseIndex = -1;
		if (!CompilePlan(*Plan, EString(), InParameterNameMap, NodePoseIndices, OutputPoseIndex, OutError))
		{
			Clear();
			return FALSE;
		}
		if (OutputPoseIndex < 0)
		{
			OutError = EString(PE_TEXT("AnimGraph output node was not compiled."));
			Clear();
			return FALSE;
		}
		Graph.SetOutputPoseIndex(OutputPoseIndex);
		LastMotionDatabaseCatalogVersion = EMotionDatabaseManager::GetManagerSingleton()->GetCatalogVersion();
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::CompilePlan(const FAnimGraphCompilePlan& InPlan, const EString& InPrefix
		, const TMap<EString, EString>* InParameterNameMap
		, TArray<INT32>& OutNodePoseIndices, INT32& OutOutputPoseIndex, EString& OutError)
	{
		OutOutputPoseIndex = -1;
		if (!InPlan.RootGraph)
		{
			OutError = EString(PE_TEXT("AnimGraph compile plan has no root graph."));
			return FALSE;
		}
		for (INT32 StackIndex = 0; StackIndex < GGraphBuildStack.Num(); StackIndex++)
		{
			if (GGraphBuildStack[StackIndex] == InPlan.RootGraph)
			{
				OutError = EString(PE_TEXT("AnimGraph recursive asset cycle: ")) + InPlan.RootGraph->Name;
				return FALSE;
			}
		}
		if (GGraphBuildStack.Num() >= GGraphBuildMaxDepth)
		{
			OutError = EString(PE_TEXT("AnimGraph nesting depth exceeded: ")) + InPlan.RootGraph->Name;
			return FALSE;
		}
		FGraphBuildStackScope BuildScope(InPlan.RootGraph);

		// Flattened inline subgraphs share this runtime, so two Slot nodes may exist as long
		// as they address different stacks.
		TArray<EString> CompiledSlotNames;
		OutNodePoseIndices.SetNum(InPlan.Nodes.Num());
		for (INT32 NodeIndex = 0; NodeIndex < OutNodePoseIndices.Num(); NodeIndex++)
		{
			OutNodePoseIndices[NodeIndex] = -1;
		}

		// Curve bindings are resolved against the same root parameter block as the nodes.
		for (INT32 BindingIndex = 0; BindingIndex < InPlan.CurveBindings.Num(); BindingIndex++)
		{
			const FAnimGraphCompileCurveBinding& PlanBinding = InPlan.CurveBindings[BindingIndex];
			if ((PlanBinding.ScopeIndex < 0) || (PlanBinding.ScopeIndex >= InPlan.Scopes.Num()))
			{
				continue;
			}
			EAnimGraphCurveBinding CompiledBinding = PlanBinding.Binding;
			CompiledBinding.ParameterIndex = -1;
			const FAnimGraphCompileScope& Scope = InPlan.Scopes[PlanBinding.ScopeIndex];
			EString RootName = CompiledBinding.ParameterName;
			if (const EString* PlanName = Scope.ParameterToPlanRoot.FindValueAsPtr(RootName))
			{
				RootName = *PlanName;
			}
			if (InParameterNameMap)
			{
				if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
				{
					RootName = *OuterName;
				}
			}
			CompiledBinding.ParameterName = RootName;
			if ((!Parameters) || (CompiledBinding.CurveName.IsValid() == FALSE))
			{
				continue;
			}
			const INT32 ParameterIndex = Parameters->FindIndex(RootName);
			if ((ParameterIndex < 0) || (Parameters->GetType(ParameterIndex) != EAnimParameterValueType::Float))
			{
				continue;
			}
			CompiledBinding.ParameterIndex = ParameterIndex;
			CompiledCurveBindings.Add(CompiledBinding);
		}

		for (INT32 PlanIndex = 0; PlanIndex < InPlan.Nodes.Num(); PlanIndex++)
		{
			const FAnimGraphCompilePlanNode& PlanNode = InPlan.Nodes[PlanIndex];
			if ((PlanNode.ScopeIndex < 0) || (PlanNode.ScopeIndex >= InPlan.Scopes.Num()))
			{
				OutError = EString(PE_TEXT("AnimGraph compile plan node has an invalid scope."));
				return FALSE;
			}
			const FAnimGraphCompileScope& Scope = InPlan.Scopes[PlanNode.ScopeIndex];
			const EString NodePrefix = InPrefix + Scope.Prefix;

			auto MapParameterName = [&Scope, InParameterNameMap](EString& InName) -> void
			{
				if (InName.Length() <= 0u)
				{
					return;
				}
				EString RootName = InName;
				if (const EString* PlanName = Scope.ParameterToPlanRoot.FindValueAsPtr(RootName))
				{
					RootName = *PlanName;
				}
				if (InParameterNameMap)
				{
					if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
					{
						RootName = *OuterName;
					}
				}
				InName = RootName;
			};

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::ExternalSubGraph)
			{
				if (!PlanNode.SourceGraph)
				{
					OutError = EString(PE_TEXT("AnimGraph external SubGraph has no source graph."));
					return FALSE;
				}
				const EAnimGraph* ChildGraph = nullptr;
				if (!ResolveSubGraph(*PlanNode.SourceGraph, PlanNode.Node.SubGraphAssetName, ChildGraph, OutError))
				{
					return FALSE;
				}
				TMap<EString, EString> ChildParameterToRoot;
				if (!BuildChildParameterMapFromScope(*PlanNode.SourceGraph, PlanNode.Node, *ChildGraph
					, Scope.ParameterToPlanRoot, InParameterNameMap, ChildParameterToRoot, OutError))
				{
					return FALSE;
				}
				TSharedPtr<const FAnimGraphCompilePlan> ChildPlan;
				if ((!EAnimGraphCompileService::Get().TryGetPlan(ChildGraph, ChildPlan))
					|| (!ChildPlan) || (ChildPlan->bValid == FALSE))
				{
					TSharedPtr<FAnimGraphCompilePlan> LocalChildPlan = EMemory::MakeShared<FAnimGraphCompilePlan>();
					EString ChildPlanError;
					if ((!LocalChildPlan) || (!FAnimGraphCompilePlanBuilder::Build(ChildGraph, *LocalChildPlan, ChildPlanError)))
					{
						OutError = ((ChildPlanError.Length() > 0u) ? ChildPlanError
							: EString(PE_TEXT("AnimGraph external SubGraph plan could not be built.")));
						return FALSE;
					}
					ChildPlan = LocalChildPlan;
				}
				TArray<INT32> ChildNodePoseIndices;
				INT32 ChildOutputPoseIndex = -1;
				const EString ChildPrefix = NodePrefix + PlanNode.Node.Name + EString(PE_TEXT("/"));
				if (!CompilePlan(*ChildPlan, ChildPrefix, &ChildParameterToRoot
					, ChildNodePoseIndices, ChildOutputPoseIndex, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = ChildOutputPoseIndex;
				continue;
			}

			EAnimGraphNode RuntimeNode = PlanNode.Node;
			if (NodePrefix.Length() > 0u)
			{
				RuntimeNode.Name = NodePrefix + RuntimeNode.Name;
				if (RuntimeNode.CacheName.Length() > 0u)
				{
					RuntimeNode.CacheName = NodePrefix + RuntimeNode.CacheName;
				}
			}
			MapParameterName(RuntimeNode.WeightParameter);
			MapParameterName(RuntimeNode.TargetParameter);
			MapParameterName(RuntimeNode.PoleParameter);
			MapParameterName(RuntimeNode.CurveParameter);
			MapParameterName(RuntimeNode.SampleXParameter);
			MapParameterName(RuntimeNode.SampleYParameter);
			MapParameterName(RuntimeNode.YawParameter);
			MapParameterName(RuntimeNode.PitchParameter);
			for (INT32 WeightIndex = 0; WeightIndex < RuntimeNode.InputWeightParameters.Num(); WeightIndex++)
			{
				MapParameterName(RuntimeNode.InputWeightParameters[WeightIndex]);
			}

			TArray<INT32> InputPoseIndices;
			InputPoseIndices.SetNum(PlanNode.InputPlanIndices.Num());
			for (INT32 InputIndex = 0; InputIndex < PlanNode.InputPlanIndices.Num(); InputIndex++)
			{
				const INT32 InputPlanIndex = PlanNode.InputPlanIndices[InputIndex];
				if ((InputPlanIndex < 0) || (InputPlanIndex >= OutNodePoseIndices.Num())
					|| (OutNodePoseIndices[InputPlanIndex] < 0))
				{
					OutError = EString(PE_TEXT("AnimGraph input is not compiled before its consumer: ")) + RuntimeNode.Name;
					return FALSE;
				}
				InputPoseIndices[InputIndex] = OutNodePoseIndices[InputPlanIndex];
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Slot)
			{
				// Multiple slots are valid as long as they name different stacks; the same slot
				// twice would apply the shared montage stack twice.
				for (INT32 SlotIndex = 0; SlotIndex < CompiledSlotNames.Num(); SlotIndex++)
				{
					if (CompiledSlotNames[SlotIndex] == RuntimeNode.SlotName)
					{
						OutError = EString(PE_TEXT("AnimGraph has duplicate Slot node name: ")) + RuntimeNode.SlotName;
						return FALSE;
					}
				}
				CompiledSlotNames.Add(RuntimeNode.SlotName);
				TUniquePtr<FAnimNode_GraphSlot> NewNode = EMemory::MakeUnique<FAnimNode_GraphSlot>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph Slot node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure((ExternalContext ? ExternalContext->MontageStack : nullptr), RuntimeNode.SlotName);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				bHasSlotNode = TRUE;
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphSlot>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::TwoBoneIK)
			{
				TUniquePtr<FAnimNode_GraphTwoBoneIK> NewNode = EMemory::MakeUnique<FAnimNode_GraphTwoBoneIK>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph TwoBoneIK node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure(RuntimeNode, Skeleton, Parameters, ExternalContext);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphTwoBoneIK>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Fabrik)
			{
				TUniquePtr<FAnimNode_GraphFabrik> NewNode = EMemory::MakeUnique<FAnimNode_GraphFabrik>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph FABRIK node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure(RuntimeNode, Skeleton, Parameters);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphFabrik>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Curve)
			{
				TUniquePtr<FAnimNode_GraphCurve> NewNode = EMemory::MakeUnique<FAnimNode_GraphCurve>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph Curve node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure(RuntimeNode, Parameters);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphCurve>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Retarget)
			{
				if (!Skeleton)
				{
					OutError = EString(PE_TEXT("AnimGraph retarget node has no target skeleton: ")) + RuntimeNode.Name;
					return FALSE;
				}
				const ESkeletonAnimation* SourceAnimation = nullptr;
				if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(
					RuntimeNode.SourceAnimationAssetName))
				{
					SourceAnimation = *Override;
				}
				else
				{
					const ESkeletonAnimationAsset* SourceAnimationAsset = nullptr;
					TUniquePtr<FAnimationAssetLease> SourceAnimationLease;
					if (!LoadNodeAnimationAsset(RuntimeNode.SourceAnimationAssetName, SourceAnimationAsset
						, SourceAnimationLease) || (!SourceAnimationAsset))
					{
						OutError = EString(PE_TEXT("AnimGraph retarget source animation missing: "))
							+ RuntimeNode.SourceAnimationAssetName + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
						return FALSE;
					}
					AnimationAssets.Add(SourceAnimationAsset);
					if (SourceAnimationLease)
					{
						AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(SourceAnimationLease));
					}
					SourceAnimation = SourceAnimationAsset->GetStoragedResource();
				}
				if (!SourceAnimation)
				{
					OutError = EString(PE_TEXT("AnimGraph retarget source animation is invalid: "))
						+ RuntimeNode.SourceAnimationAssetName + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
					return FALSE;
				}
				EString SourceSkeletonName = RuntimeNode.SourceSkeletonName;
				if (SourceSkeletonName.Length() <= 0u)
				{
					SourceSkeletonName = SourceAnimation->GetSkeletonName();
				}
				const ESkeleton* SourceSkeleton = nullptr;
				if (!ResolveSkeletonResource(SourceSkeletonName, SourceSkeleton, OutError))
				{
					OutError = OutError + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
					return FALSE;
				}
				const EAnimRetarget* Retarget = nullptr;
				if (!ResolveRetargetResource(RuntimeNode.RetargetAssetName, Retarget, OutError))
				{
					OutError = OutError + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
					return FALSE;
				}
				TUniquePtr<FAnimNode_GraphRetarget> NewNode = EMemory::MakeUnique<FAnimNode_GraphRetarget>();
				if (!NewNode)
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph Retarget node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				if (!NewNode->Configure(RuntimeNode, SourceSkeleton, Skeleton, SourceAnimation, Retarget, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphRetarget>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::RetargetPose)
			{
				if (!Skeleton)
				{
					OutError = EString(PE_TEXT("AnimGraph retarget pose node has no target skeleton: ")) + RuntimeNode.Name;
					return FALSE;
				}
				const EAnimRetarget* Retarget = nullptr;
				if (!ResolveRetargetResource(RuntimeNode.RetargetAssetName, Retarget, OutError))
				{
					OutError = OutError + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
					return FALSE;
				}
				EString SourceSkeletonName = RuntimeNode.SourceSkeletonName;
				if (SourceSkeletonName.Length() <= 0u)
				{
					SourceSkeletonName = Retarget->SourceSkeletonName;
				}
				if (SourceSkeletonName.Length() <= 0u)
				{
					OutError = EString(PE_TEXT("AnimGraph retarget pose source skeleton is not named: "))
						+ RuntimeNode.Name;
					return FALSE;
				}
				const ESkeleton* SourceSkeleton = nullptr;
				if (!ResolveSkeletonResource(SourceSkeletonName, SourceSkeleton, OutError))
				{
					OutError = OutError + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
					return FALSE;
				}
				TUniquePtr<FAnimNode_GraphRetarget> NewNode = EMemory::MakeUnique<FAnimNode_GraphRetarget>();
				if (!NewNode)
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph RetargetPose node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				if (!NewNode->ConfigurePoseInput(RuntimeNode, SourceSkeleton, Skeleton, Retarget
					, ExternalContext, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphRetarget>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::MotionMatching)
			{
				if (!Skeleton)
				{
					OutError = EString(PE_TEXT("AnimGraph motion matching node has no target skeleton: "))
						+ RuntimeNode.Name;
					return FALSE;
				}
				const EAnimMotionDatabase* Database = nullptr;
				const EMotionDatabaseAsset* DatabaseAsset = nullptr;
				TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>> DatabaseLease;
				if (const EAnimMotionDatabase* const* Override
					= MotionDatabaseOverrides.FindValueAsPtr(RuntimeNode.MotionDatabaseName))
				{
					Database = *Override;
				}
				else
				{
					if (!EMotionDatabaseManager::GetManagerSingleton()->AcquireMotionDatabaseAsset(
						EBaseSettings::ENGINE_MOTION_DATABASE_PATH, RuntimeNode.MotionDatabaseName
						, DatabaseAsset, DatabaseLease)
						|| (!DatabaseAsset) || (!DatabaseAsset->GetStoragedResource()))
					{
						OutError = EString(PE_TEXT("AnimGraph motion database missing: "))
							+ RuntimeNode.MotionDatabaseName + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
						return FALSE;
					}
					MotionDatabaseAssets.Add(DatabaseAsset);
					if (DatabaseLease)
					{
						MotionDatabaseAssetLeases.Add(static_cast<TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>>&&>(DatabaseLease));
					}
					Database = DatabaseAsset->GetStoragedResource();
				}
				if (!Database)
				{
					OutError = EString(PE_TEXT("AnimGraph motion database is invalid: "))
						+ RuntimeNode.MotionDatabaseName + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
					return FALSE;
				}
				TArray<const ESkeletonAnimation*> Animations;
				Animations.SetNum(Database->Clips.Num());
				for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
				{
					const EString& AnimationName = Database->Clips[ClipIndex].AnimationAssetName;
					const ESkeletonAnimation* Animation = nullptr;
					if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(AnimationName))
					{
						Animation = *Override;
					}
					else
					{
						const ESkeletonAnimationAsset* AnimationAsset = nullptr;
						TUniquePtr<FAnimationAssetLease> AnimationLease;
						if (!LoadNodeAnimationAsset(AnimationName, AnimationAsset, AnimationLease)
							|| (!AnimationAsset) || (!AnimationAsset->GetStoragedResource()))
						{
							OutError = EString(PE_TEXT("AnimGraph motion database animation missing: "))
								+ AnimationName + EString(PE_TEXT(" (")) + RuntimeNode.Name + EString(PE_TEXT(")"));
							return FALSE;
						}
						AnimationAssets.Add(AnimationAsset);
						if (AnimationLease)
						{
							AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(AnimationLease));
						}
						Animation = AnimationAsset->GetStoragedResource();
					}
					Animations[ClipIndex] = Animation;
				}
				TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
				if (DatabaseAsset)
				{
					BOOL32 bBakedNow = FALSE;
					FLOAT BakedMilliseconds = 0.0f;
					if (!DatabaseAsset->AcquireBakedData(*Skeleton, Animations, SharedBakedData
						, bBakedNow, BakedMilliseconds, OutError))
					{
						return FALSE;
					}
					if (bBakedNow != FALSE)
					{
						PE_LOG_LOG(EString(PE_TEXT("[MotionMatching] baked database '"))
							+ RuntimeNode.MotionDatabaseName + EString(PE_TEXT("' frames="))
							+ EString::FromInt(SharedBakedData->Frames.Num()) + EString(PE_TEXT(" ms="))
							+ EString::FromFloat(BakedMilliseconds)
							+ EString(PE_TEXT(" (shared by every node using this asset).")));
					}
				}
				TUniquePtr<FAnimNode_GraphMotionMatching> NewNode
					= EMemory::MakeUnique<FAnimNode_GraphMotionMatching>();
				if (!NewNode)
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph MotionMatching node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				if (!NewNode->Configure(RuntimeNode, Skeleton, Database, Animations, BoneContainer
					, ExternalContext, SharedBakedData, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				if (!FirstMotionMatchingNode)
				{
					FirstMotionMatchingNode = NewNode.get();
				}
				TUniquePtr<FAnimNode> BaseNode = static_cast<TUniquePtr<FAnimNode_GraphMotionMatching>&&>(NewNode);
				Nodes.Add(static_cast<TUniquePtr<FAnimNode>&&>(BaseNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::StateMachine)
			{
				const EAnimStateMachine* Machine = (PlanNode.SourceGraph
					? PlanNode.SourceGraph->FindStateMachine(RuntimeNode.StateMachineAssetName) : nullptr);
				if ((!Machine) && (OwnerGraph) && (OwnerGraph != PlanNode.SourceGraph))
				{
					Machine = OwnerGraph->FindStateMachine(RuntimeNode.StateMachineAssetName);
				}
				if (const EAnimStateMachine* const* Override = StateMachineOverrides.FindValueAsPtr(RuntimeNode.StateMachineAssetName))
				{
					Machine = *Override;
				}
				if (!Machine)
				{
					OutError = EString(PE_TEXT("AnimGraph state machine asset missing: ")) + RuntimeNode.StateMachineAssetName;
					return FALSE;
				}

				TUniquePtr<FAnimNode_StateMachine> NewNode = EMemory::MakeUnique<FAnimNode_StateMachine>();
				if (!NewNode)
				{
					OutError = EString(PE_TEXT("Could not allocate an AnimGraph state machine node."));
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				TMap<EString, EString> MachineParameterMap;
				for (TMap<EString, EString>::TConstIterator It = Scope.ParameterToPlanRoot.Begin()
					; It != Scope.ParameterToPlanRoot.End(); ++It)
				{
					EString RootName = It->second;
					if (InParameterNameMap)
					{
						if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
						{
							RootName = *OuterName;
						}
					}
					MachineParameterMap.Add(It->first, RootName);
				}
				if (!NewNode->ConfigureGraphNode(Machine, Skeleton, Binding, Binding->GetAnimation()
					, *Parameters, BoneContainer
					, ((MachineParameterMap.Num() > 0) ? &MachineParameterMap : nullptr)
					, OwnerGraph, ExternalContext))
				{
					OutError = EString(PE_TEXT("AnimGraph state machine node did not configure: ")) + RuntimeNode.Name;
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				TUniquePtr<FAnimNode> BaseNode = static_cast<TUniquePtr<FAnimNode_StateMachine>&&>(NewNode);
				Nodes.Add(static_cast<TUniquePtr<FAnimNode>&&>(BaseNode));
				continue;
			}

			// Generic graph node. Keep the runtime copy because a SubGraph may have prefixed
			// names and parameter fields.
			TUniquePtr<EAnimGraphNode> OwnedNode = EMemory::MakeUnique<EAnimGraphNode>(RuntimeNode);
			if (!OwnedNode)
			{
				OutError = EString(PE_TEXT("Could not allocate an AnimGraph runtime node."));
				return FALSE;
			}
			OwnedAssetNodes.Add(static_cast<TUniquePtr<EAnimGraphNode>&&>(OwnedNode));
			const EAnimGraphNode* Node = OwnedAssetNodes[OwnedAssetNodes.Num() - 1].get();

			TUniquePtr<FAnimNode_GraphBase> NewNode;
			switch (RuntimeNode.Type)
			{
			case EAnimGraphNodeType::Sequence:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphSequence>();
				break;
			case EAnimGraphNodeType::BlendSpace:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphBlendSpace>();
				break;
			case EAnimGraphNodeType::BlendList:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphBlendList>();
				break;
			case EAnimGraphNodeType::Layer:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphLayer>();
				break;
			case EAnimGraphNodeType::Additive:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphAdditive>();
				break;
			case EAnimGraphNodeType::AimOffset:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphAimOffset>();
				break;
			case EAnimGraphNodeType::Output:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphOutput>();
				break;
			case EAnimGraphNodeType::CachedPoseSave:
			case EAnimGraphNodeType::CachedPoseRestore:
				NewNode = EMemory::MakeUnique<FAnimNode_GraphCachedPose>();
				break;
			default:
				OutError = EString(PE_TEXT("AnimGraph node type is not supported by the generic node factory: ")) + RuntimeNode.Name;
				return FALSE;
			}
			if (!NewNode)
			{
				OutError = EString(PE_TEXT("Could not allocate an AnimGraph node."));
				return FALSE;
			}
			const INT32 PoseIndex = Graph.AllocatePose();
			NewNode->SetPoseIndex(PoseIndex);

			const ESkeletonAnimation* NodeAnimation = Binding->GetAnimation();
			if (Node->AnimationAssetName.Length() > 0u)
			{
				if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(Node->AnimationAssetName))
				{
					NodeAnimation = *Override;
				}
				else
				{
					const ESkeletonAnimationAsset* NodeAsset = nullptr;
					TUniquePtr<FAnimationAssetLease> NodeAssetLease;
					if (!LoadNodeAnimationAsset(Node->AnimationAssetName, NodeAsset, NodeAssetLease))
					{
						OutError = EString(PE_TEXT("AnimGraph node animation asset missing: "))
							+ Node->AnimationAssetName + EString(PE_TEXT(" (")) + Node->Name + EString(PE_TEXT(")"));
						return FALSE;
					}
					BOOL32 bAssetKept = FALSE;
					for (INT32 LoadedIndex = 0; LoadedIndex < AnimationAssets.Num(); LoadedIndex++)
					{
						if (AnimationAssets[LoadedIndex] == NodeAsset)
						{
							bAssetKept = TRUE;
							break;
						}
					}
					if (!bAssetKept)
					{
						AnimationAssets.Add(NodeAsset);
						if (NodeAssetLease)
						{
							AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(NodeAssetLease));
						}
					}
					// A duplicate keeps the lease that first loaded the asset. The acquire above
					// bumped the refcount only for this scope, so the local lease releases it now.
					NodeAnimation = NodeAsset->GetStoragedResource();
				}
			}

			if (!NewNode->Configure(*Node, Skeleton, Binding, Parameters, NodeAnimation, BoneContainer))
			{
				OutError = EString(PE_TEXT("AnimGraph node did not configure: ")) + Node->Name;
				return FALSE;
			}
			NewNode->SetInputPoseIndices(InputPoseIndices);

			if (Node->Type == EAnimGraphNodeType::BlendSpace)
			{
				const EAnimBlendSpaceAsset* BlendSpaceAsset = nullptr;
				TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>> BlendSpaceLease;
				BOOL32 bBlendSpaceLoaded = EAnimBlendSpaceManager::GetManagerSingleton()->AcquireBlendSpaceAsset(
					EBaseSettings::ENGINE_BLEND_SPACE_PATH, Node->BlendSpaceName, BlendSpaceAsset, BlendSpaceLease);
#if ENGINE_EDITOR_ONLY
				if (!bBlendSpaceLoaded)
				{
					const EString BlendSpacePAssetPath = EString(EBaseSettings::ENGINE_BLEND_SPACE_PATH)
						+ Node->BlendSpaceName + EString(PE_TEXT(".PAsset"));
					if (!EFileHelper::IsFileExists(BlendSpacePAssetPath))
					{
						FAssetImportSource ImportSource;
						if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::BLEND_SPACE
							, Node->BlendSpaceName, ImportSource))
						{
							const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
								+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
							if (EAnimBlendSpaceManager::GetManagerSingleton()->ImportBlendSpace(
								Node->BlendSpaceName, JsonPath, EBaseSettings::ENGINE_BLEND_SPACE_PATH))
							{
								bBlendSpaceLoaded = EAnimBlendSpaceManager::GetManagerSingleton()->AcquireBlendSpaceAsset(
									EBaseSettings::ENGINE_BLEND_SPACE_PATH, Node->BlendSpaceName, BlendSpaceAsset, BlendSpaceLease);
							}
						}
					}
				}
#endif
				if ((!bBlendSpaceLoaded) || (!BlendSpaceAsset) || (!BlendSpaceAsset->GetStoragedResource()))
				{
					OutError = EString(PE_TEXT("AnimGraph blend space asset missing: ")) + Node->BlendSpaceName;
					return FALSE;
				}
				const EAnimBlendSpace* BlendSpace = BlendSpaceAsset->GetStoragedResource();
				TArray<const ESkeletonAnimation*> SampleAnimations;
				SampleAnimations.SetNum(BlendSpace->Samples.Num());
				for (INT32 SampleIndex = 0; SampleIndex < BlendSpace->Samples.Num(); SampleIndex++)
				{
					const EString& SampleAssetName = BlendSpace->GetSampleAnimationAssetName(SampleIndex);
					if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(SampleAssetName))
					{
						SampleAnimations[SampleIndex] = *Override;
						continue;
					}
					const ESkeletonAnimationAsset* SampleAsset = nullptr;
					for (INT32 LoadedIndex = 0; LoadedIndex < AnimationAssets.Num(); LoadedIndex++)
					{
						if (AnimationAssets[LoadedIndex]
							&& (AnimationAssets[LoadedIndex]->GetAssetName() == SampleAssetName))
						{
							SampleAsset = AnimationAssets[LoadedIndex];
							break;
						}
					}
					if (!SampleAsset)
					{
						TUniquePtr<FAnimationAssetLease> SampleAssetLease;
						BOOL32 bSampleLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
							EBaseSettings::ENGINE_ANIMATION_PATH, SampleAssetName, SampleAsset, SampleAssetLease);
#if ENGINE_EDITOR_ONLY
						if (!bSampleLoaded)
						{
							const EString SamplePAssetPath = EString(EBaseSettings::ENGINE_ANIMATION_PATH)
								+ SampleAssetName + EString(PE_TEXT(".PAsset"));
							if (!EFileHelper::IsFileExists(SamplePAssetPath))
							{
								FAssetImportSource ImportSource;
								if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION
									, SampleAssetName, ImportSource))
								{
									const EString AnimJsonPath = ImportSource.ImportPath + ImportSource.ImportName
										+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
									if (EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
										SampleAssetName, AnimJsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
										, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
										, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
										, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
										, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
									{
										bSampleLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
											EBaseSettings::ENGINE_ANIMATION_PATH, SampleAssetName, SampleAsset, SampleAssetLease);
									}
								}
							}
						}
#endif
						if ((!bSampleLoaded) || (!SampleAsset))
						{
							OutError = EString(PE_TEXT("AnimGraph blend space sample asset missing: ")) + SampleAssetName;
							return FALSE;
						}
						AnimationAssets.Add(SampleAsset);
						if (SampleAssetLease)
						{
							AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(SampleAssetLease));
						}
					}
					SampleAnimations[SampleIndex] = SampleAsset->GetStoragedResource();
				}
				if (!NewNode->BindBlendSpace(BlendSpace, SampleAnimations))
				{
					OutError = EString(PE_TEXT("AnimGraph blend space did not bind: ")) + Node->BlendSpaceName;
					return FALSE;
				}
				BlendSpaceAssets.Add(BlendSpaceAsset);
				if (BlendSpaceLease)
				{
					BlendSpaceAssetLeases.Add(static_cast<TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>>&&>(BlendSpaceLease));
				}
			}

			OutNodePoseIndices[PlanIndex] = PoseIndex;
			Graph.AddNode(NewNode.get());
			TUniquePtr<FAnimNode> BaseNode = static_cast<TUniquePtr<FAnimNode_GraphBase>&&>(NewNode);
			Nodes.Add(static_cast<TUniquePtr<FAnimNode>&&>(BaseNode));
		}

		// BlendList phase sync needs child-node pointers. Resolve them from the pose slots after
		// every node exists; children outside this runtime (external subgraphs) stay null.
		TMap<INT32, FAnimNode*> PoseToNode;
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->GetPoseIndex() >= 0))
			{
				PoseToNode.Add(Nodes[NodeIndex]->GetPoseIndex(), Nodes[NodeIndex].get());
			}
		}
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				Nodes[NodeIndex]->ResolveInputNodes(PoseToNode);
			}
		}

		if ((InPlan.OutputNodePlanIndex < 0) || (InPlan.OutputNodePlanIndex >= OutNodePoseIndices.Num())
			|| (OutNodePoseIndices[InPlan.OutputNodePlanIndex] < 0))
		{
			OutError = EString(PE_TEXT("AnimGraph output node was not compiled: ")) + InPlan.RootGraph->Name;
			return FALSE;
		}
		OutOutputPoseIndex = OutNodePoseIndices[InPlan.OutputNodePlanIndex];
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::ResolveSubGraph(const EAnimGraph& InCurrentGraph
		, const EString& InAssetName, const EAnimGraph*& OutGraph, EString& OutError)
	{
		OutGraph = nullptr;
		if (const EAnimGraph* LocalGraph = InCurrentGraph.FindSubGraph(InAssetName))
		{
			OutGraph = LocalGraph;
			return TRUE;
		}
		if ((OwnerGraph) && (OwnerGraph != &InCurrentGraph))
		{
			if (const EAnimGraph* LocalGraph = OwnerGraph->FindSubGraph(InAssetName))
			{
				OutGraph = LocalGraph;
				return TRUE;
			}
		}
		if (const EAnimGraph* const* Override = SubGraphOverrides.FindValueAsPtr(InAssetName))
		{
			OutGraph = *Override;
			return TRUE;
		}
		if (InAssetName.Length() > 0u)
		{
			const EAnimGraphAsset* ChildAsset = nullptr;
			TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>> ChildLease;
			if (EAnimGraphManager::GetManagerSingleton()->AcquireAnimGraphAsset(
				EBaseSettings::ENGINE_ANIM_GRAPH_PATH, InAssetName, ChildAsset, ChildLease)
				&& ChildAsset && ChildAsset->GetStoragedResource())
			{
				OutGraph = ChildAsset->GetStoragedResource();
				GraphAssets.Add(ChildAsset);
				if (ChildLease)
				{
					GraphAssetLeases.Add(static_cast<TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>&&>(ChildLease));
				}
			}
		}
		if (!OutGraph)
		{
			OutError = EString(PE_TEXT("AnimGraph subgraph asset missing: ")) + InAssetName;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::BuildChildParameterMapFromScope(const EAnimGraph& InParentGraph
		, const EAnimGraphNode& InSubGraphNode, const EAnimGraph& InChildGraph
		, const TMap<EString, EString>& InParentToPlanRoot
		, const TMap<EString, EString>* InParameterNameMap
		, TMap<EString, EString>& OutChildToRoot, EString& OutError) const
	{
		OutChildToRoot.Empty();
		for (INT32 MappingIndex = 0; MappingIndex < InSubGraphNode.SubGraphParameterMap.Num(); MappingIndex++)
		{
			const FAnimGraphSubGraphParameter& Mapping = InSubGraphNode.SubGraphParameterMap[MappingIndex];
			if (InChildGraph.FindParameter(Mapping.ChildName) < 0)
			{
				OutError = EString(PE_TEXT("SubGraph parameter map names a missing child parameter: "))
					+ InSubGraphNode.Name + EString(PE_TEXT(".")) + Mapping.ChildName;
				return FALSE;
			}
		}

		for (INT32 ParameterIndex = 0; ParameterIndex < InChildGraph.Parameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& ChildParameter = InChildGraph.Parameters[ParameterIndex];
			if (ChildParameter.Name.Length() <= 0u)
			{
				continue;
			}
			EString ParentName = ChildParameter.Name;
			for (INT32 MappingIndex = 0; MappingIndex < InSubGraphNode.SubGraphParameterMap.Num(); MappingIndex++)
			{
				const FAnimGraphSubGraphParameter& Mapping = InSubGraphNode.SubGraphParameterMap[MappingIndex];
				if (Mapping.ChildName == ChildParameter.Name)
				{
					ParentName = Mapping.ParentName;
					break;
				}
			}
			const INT32 ParentParameterIndex = InParentGraph.FindParameter(ParentName);
			if (ParentParameterIndex < 0)
			{
				OutError = EString(PE_TEXT("SubGraph parameter is missing in parent: "))
					+ ChildParameter.Name + EString(PE_TEXT(" -> ")) + ParentName
					+ EString(PE_TEXT(" (")) + InSubGraphNode.Name + EString(PE_TEXT(")"));
				return FALSE;
			}
			if (InParentGraph.Parameters[ParentParameterIndex].Type != ChildParameter.Type)
			{
				OutError = EString(PE_TEXT("SubGraph parameter type mismatch: "))
					+ ChildParameter.Name + EString(PE_TEXT(" -> ")) + ParentName
					+ EString(PE_TEXT(" (")) + InSubGraphNode.Name + EString(PE_TEXT(")"));
				return FALSE;
			}
			const EString* PlanRootName = InParentToPlanRoot.FindValueAsPtr(ParentName);
			if (!PlanRootName)
			{
				OutError = EString(PE_TEXT("SubGraph parameter is missing in the plan root: "))
					+ ParentName + EString(PE_TEXT(" (")) + InSubGraphNode.Name + EString(PE_TEXT(")"));
				return FALSE;
			}
			EString RootName = *PlanRootName;
			if (InParameterNameMap)
			{
				if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
				{
					RootName = *OuterName;
				}
			}
			OutChildToRoot.Add(ChildParameter.Name, RootName);
		}
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::ResolveSkeletonResource(const EString& InSkeletonName
		, const ESkeleton*& OutSkeleton, EString& OutError)
	{
		OutSkeleton = nullptr;
		if (InSkeletonName.Length() <= 0u)
		{
			OutError = EString(PE_TEXT("AnimGraph source skeleton is not named."));
			return FALSE;
		}
		if (const ESkeleton* const* Override = SkeletonOverrides.FindValueAsPtr(InSkeletonName))
		{
			OutSkeleton = *Override;
			return ((OutSkeleton) ? TRUE : FALSE);
		}
		const ESkeletonAsset* SkeletonAsset = nullptr;
		TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>> SkeletonLease;
		if (!ESkeletonAssetManager::GetManagerSingleton()->AcquireSkeletonAsset(
			EBaseSettings::ENGINE_SKELETON_PATH, InSkeletonName, SkeletonAsset, SkeletonLease)
			|| (!SkeletonAsset) || (!SkeletonAsset->GetStoragedResource()))
		{
			OutError = EString(PE_TEXT("AnimGraph source skeleton missing: ")) + InSkeletonName;
			return FALSE;
		}
		SkeletonAssets.Add(SkeletonAsset);
		if (SkeletonLease)
		{
			SkeletonAssetLeases.Add(static_cast<TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>>&&>(SkeletonLease));
		}
		OutSkeleton = SkeletonAsset->GetStoragedResource();
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::ResolveRetargetResource(const EString& InAssetName
		, const EAnimRetarget*& OutRetarget, EString& OutError)
	{
		OutRetarget = nullptr;
		if (InAssetName.Length() <= 0u)
		{
			OutError = EString(PE_TEXT("AnimGraph retarget asset is not named."));
			return FALSE;
		}
		if (const EAnimRetarget* const* Override = RetargetOverrides.FindValueAsPtr(InAssetName))
		{
			OutRetarget = *Override;
			return ((OutRetarget) ? TRUE : FALSE);
		}
		const EAnimRetargetAsset* RetargetAsset = nullptr;
		TUniquePtr<TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>> RetargetLease;
		if (!EAnimRetargetManager::GetManagerSingleton()->AcquireRetargetAsset(
			EBaseSettings::ENGINE_RETARGET_PATH, InAssetName, RetargetAsset, RetargetLease)
			|| (!RetargetAsset) || (!RetargetAsset->GetStoragedResource()))
		{
			OutError = EString(PE_TEXT("AnimGraph retarget asset missing: ")) + InAssetName;
			return FALSE;
		}
		RetargetAssets.Add(RetargetAsset);
		if (RetargetLease)
		{
			RetargetAssetLeases.Add(static_cast<TUniquePtr<TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>>&&>(RetargetLease));
		}
		OutRetarget = RetargetAsset->GetStoragedResource();
		return TRUE;
	}


}
