#include "AnimGraphAsset.h"

#include <IO/FileHelper.h>
#include <Animation/Graph/AnimationStateMachineJson.h>
#include <Animation/Graph/AnimationStateMachine.h>
#include <AnimationAsset/AnimationAsset.h>
#include <AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <AnimRetargetAsset/AnimRetargetAsset.h>
#include <MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Animation/Graph/AnimationGraphCompileService.h>
#include <RapidJson/Headers/JsonObject.h>
#if ENGINE_EDITOR_ONLY
#include <Development/EditorLogManager.h>
#endif

namespace PigeonEngine
{
	namespace
	{
		constexpr UINT32 MaxAnimGraphJsonLength = 16u * 1024u * 1024u;

		void AddDependencyIssue(TArray<FAnimGraphDependencyIssue>& OutIssues
			, const EAnimGraphDependencyIssueKind InKind, const EString& InMessage
			, const EString& InGraphName, const EString& InNodeName = EString()
			, const EString& InStateName = EString(), const EString& InAssetName = EString()
			, const EString& InMachineName = EString())
		{
			FAnimGraphDependencyIssue Issue;
			Issue.Kind = InKind;
			Issue.Message = InMessage;
			Issue.GraphName = InGraphName;
			Issue.NodeName = InNodeName;
			Issue.StateName = InStateName;
			Issue.AssetName = InAssetName;
			Issue.MachineName = InMachineName;
			OutIssues.Add(Issue);
		}

		struct FJsonObjectArrayGuard
		{
			explicit FJsonObjectArrayGuard(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FJsonObjectArrayGuard()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
				Objects.Empty();
			}
			TArray<CJsonObject*>& Objects;
		};

		EAnimationLoopMode ParseLoopMode(const EString& InText)
		{
			if ((InText == EString("Once")) || (InText == EString("ONCE")) || (InText == EString("once")))
			{
				return ANIMATION_LOOP_ONCE;
			}
			if ((InText == EString("PingPong")) || (InText == EString("PINGPONG")) || (InText == EString("pingpong")))
			{
				return ANIMATION_LOOP_PINGPONG;
			}
			if ((InText == EString("Clamp")) || (InText == EString("CLAMP")) || (InText == EString("clamp")))
			{
				return ANIMATION_LOOP_CLAMP;
			}
			return ANIMATION_LOOP_REPEAT;
		}

		EAnimParameterValueType ParseParameterType(const EString& InText)
		{
			if ((InText == EString("float")) || (InText == EString("Float")) || (InText == EString("FLOAT")))
			{
				return EAnimParameterValueType::Float;
			}
			if ((InText == EString("bool")) || (InText == EString("Bool")) || (InText == EString("BOOL")))
			{
				return EAnimParameterValueType::Bool;
			}
			if ((InText == EString("trigger")) || (InText == EString("Trigger")) || (InText == EString("TRIGGER")))
			{
				return EAnimParameterValueType::Trigger;
			}
			if ((InText == EString("vector")) || (InText == EString("Vector")))
			{
				return EAnimParameterValueType::Vector;
			}
			if ((InText == EString("enum")) || (InText == EString("Enum")) || (InText == EString("int")))
			{
				return EAnimParameterValueType::Enum;
			}
			return EAnimParameterValueType::Count;
		}

		EAnimGraphNodeType ParseNodeType(const EString& InText)
		{
			if (InText == EString("Sequence"))
			{
				return EAnimGraphNodeType::Sequence;
			}
			if (InText == EString("BlendList"))
			{
				return EAnimGraphNodeType::BlendList;
			}
			if (InText == EString("BlendSpace"))
			{
				return EAnimGraphNodeType::BlendSpace;
			}
			if (InText == EString("Layer"))
			{
				return EAnimGraphNodeType::Layer;
			}
			if (InText == EString("Additive"))
			{
				return EAnimGraphNodeType::Additive;
			}
			if (InText == EString("AimOffset"))
			{
				return EAnimGraphNodeType::AimOffset;
			}
			if (InText == EString("Output"))
			{
				return EAnimGraphNodeType::Output;
			}
			if ((InText == EString("CachedPoseSave")) || (InText == EString("CachedPose Save")))
			{
				return EAnimGraphNodeType::CachedPoseSave;
			}
			if ((InText == EString("CachedPoseRestore")) || (InText == EString("CachedPose Restore")))
			{
				return EAnimGraphNodeType::CachedPoseRestore;
			}
			if ((InText == EString("StateMachine")) || (InText == EString("State Machine")))
			{
				return EAnimGraphNodeType::StateMachine;
			}
			if ((InText == EString("SubGraph")) || (InText == EString("Sub Graph")))
			{
				return EAnimGraphNodeType::SubGraph;
			}
			if (InText == EString("Slot"))
			{
				return EAnimGraphNodeType::Slot;
			}
			if ((InText == EString("TwoBoneIK")) || (InText == EString("Two Bone IK")))
			{
				return EAnimGraphNodeType::TwoBoneIK;
			}
			if ((InText == EString("FABRIK")) || (InText == EString("Fabrik")))
			{
				return EAnimGraphNodeType::FABRIK;
			}
			if (InText == EString("Curve"))
			{
				return EAnimGraphNodeType::Curve;
			}
			if ((InText == EString("Retarget")) || (InText == EString("Retarget Pose")))
			{
				return EAnimGraphNodeType::Retarget;
			}
			if ((InText == EString("RetargetPose")) || (InText == EString("Retarget Pose Input")))
			{
				return EAnimGraphNodeType::RetargetPose;
			}
			if ((InText == EString("MotionMatching")) || (InText == EString("Motion Matching")))
			{
				return EAnimGraphNodeType::MotionMatching;
			}
			return EAnimGraphNodeType::Count;
		}
	}

	EAnimGraphAsset::EAnimGraphAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
		, const EString& InDebugName
#endif
	) : TBaseAsset<EAnimGraph>(InAssetPath, InAssetName
#if ENGINE_EDITOR_ONLY
		, InDebugName
#endif
	)
	{
	}

	EAnimGraphAsset::~EAnimGraphAsset()
	{
	}

	BOOL32 EAnimGraphAsset::InitResource()
	{
		if (IsInitialized())
		{
			return TRUE;
		}
		bIsInitialized = TRUE;
		return TRUE;
	}

	EAnimGraphManager::EAnimGraphManager()
	{
	}

	EAnimGraphManager::~EAnimGraphManager()
	{
	}

	void EAnimGraphManager::Initialize()
	{
		EAnimGraphCompileService::Get().Initialize();
	}

	void EAnimGraphManager::ShutDown()
	{
		EAnimGraphCompileService::Get().Shutdown();
		ReleaseAllAssets();
	}

	void EAnimGraphManager::Uninit()
	{
		EAnimGraphCompileService::Get().Shutdown();
		ReleaseAllAssets();
	}

	void EAnimGraphManager::ReleaseAllAssets()
	{
		ClearAnimGraphs();
	}

	void EAnimGraphManager::ClearAnimGraphs()
	{
		AnimGraphAssetManager.Clear();
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 EAnimGraphManager::ImportAnimGraph(const EString& InAssetName, const EString& InJsonFullPathName
		, const EString& InSavePath)
	{
		EString JsonText;
		if (!(EFileHelper::ReadFileAsString(InJsonFullPathName, JsonText)))
		{
			PE_LOG_WARN(EString("AnimGraph importer could not read '") + InJsonFullPathName + EString("'."));
			return FALSE;
		}

		EAnimGraph TempGraph;
		EString Error;
		if (!BuildAnimGraph(TempGraph, JsonText, Error, TRUE))
		{
			PE_LOG_WARN(EString("AnimGraph importer rejected '") + InJsonFullPathName + EString("': ") + Error);
			return FALSE;
		}
		if (TempGraph.Name.Length() <= 0u)
		{
			TempGraph.Name = InAssetName;
		}
		return SaveAnimGraphResource(InSavePath, InAssetName, JsonText);
	}
	BOOL32 EAnimGraphManager::CreateAnimGraphAsset(const EString& InAssetName, const EString& InJsonText
		, const EString& InSavePath, EString& OutError)
	{
		OutError = EString();
		const EAnimGraphAsset* ExistingAsset = nullptr;
		if (LoadAnimGraphAsset(InSavePath, InAssetName, ExistingAsset))
		{
			OutError = EString("AnimGraph asset already exists: ") + InAssetName;
			return FALSE;
		}
		EAnimGraph* TempGraph = BuildTransientAnimGraph(InJsonText, OutError, TRUE);
		if (!TempGraph)
		{
			return FALSE;
		}
		delete TempGraph;
		if (!SaveAnimGraphResource(InSavePath, InAssetName, InJsonText))
		{
			OutError = EString("Could not write AnimGraph asset: ") + InAssetName;
			return FALSE;
		}
		const EAnimGraphAsset* CreatedAsset = nullptr;
		if ((!LoadAnimGraphAsset(InSavePath, InAssetName, CreatedAsset)) || (!CreatedAsset))
		{
			OutError = EString("Could not publish AnimGraph asset: ") + InAssetName;
			return FALSE;
		}
		return TRUE;
	}

#endif

	BOOL32 EAnimGraphManager::ValidateGraphDependencies(const EAnimGraph* InGraph
		, TArray<FAnimGraphDependencyIssue>& OutIssues)
	{
		OutIssues.Empty();
		if (!InGraph)
		{
			AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::SUBGRAPH
				, EString("AnimGraph dependency check needs a graph."), EString());
			return FALSE;
		}
		TArray<const EAnimGraph*> Stack;
		CollectGraphDependencyIssues(InGraph, Stack, OutIssues);
		return ((OutIssues.Num() <= 0) ? TRUE : FALSE);
	}

	BOOL32 EAnimGraphManager::ValidateGraphDependencies(const EAnimGraph* InGraph, EString& OutError)
	{
		OutError = EString();
		TArray<FAnimGraphDependencyIssue> Issues;
		if (ValidateGraphDependencies(InGraph, Issues))
		{
			return TRUE;
		}
		if (Issues.Num() > 0)
		{
			OutError = Issues[0].Message;
		}
		return FALSE;
	}

	void EAnimGraphManager::CollectGraphDependencyIssues(const EAnimGraph* InGraph
		, TArray<const EAnimGraph*>& InOutStack, TArray<FAnimGraphDependencyIssue>& OutIssues)
	{
		if (!InGraph)
		{
			return;
		}
		for (INT32 StackIndex = 0; StackIndex < InOutStack.Num(); StackIndex++)
		{
			if (InOutStack[StackIndex] == InGraph)
			{
				AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::CYCLE
					, EString("AnimGraph dependency cycle: ") + InGraph->Name, InGraph->Name);
				return;
			}
		}
		if (InOutStack.Num() >= 16)
		{
			AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::DEPTH
				, EString("AnimGraph dependency depth exceeded: ") + InGraph->Name, InGraph->Name);
			return;
		}

		InOutStack.Add(InGraph);
		for (INT32 NodeIndex = 0; NodeIndex < InGraph->Nodes.Num(); NodeIndex++)
		{
			const EAnimGraphNode& Node = InGraph->Nodes[NodeIndex];
			if ((Node.Type == EAnimGraphNodeType::Sequence) || (Node.Type == EAnimGraphNodeType::Layer)
				|| (Node.Type == EAnimGraphNodeType::Additive))
			{
				const ESkeletonAnimationAsset* AnimationAsset = nullptr;
				if (Node.AnimationAssetName.Length() > 0u)
				{
					if (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
						EBaseSettings::ENGINE_ANIMATION_PATH, Node.AnimationAssetName, AnimationAsset, TRUE)
						|| (!AnimationAsset))
					{
						AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ANIMATION
							, EString("AnimGraph node animation asset missing: ") + Node.AnimationAssetName
								+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
							, InGraph->Name, Node.Name, EString(), Node.AnimationAssetName);
						AnimationAsset = nullptr;
					}
				}
				if ((Node.Type == EAnimGraphNodeType::Additive) && (Node.ReferenceClipName.Length() > 0u))
				{
					if (!AnimationAsset)
					{
						AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ADDITIVE_REFERENCE
							, EString("AnimGraph additive node has a reference clip but no animation asset: ")
								+ Node.ReferenceClipName + EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
							, InGraph->Name, Node.Name, EString(), Node.AnimationAssetName);
					}
					else if (AnimationAsset->GetStoragedResource())
					{
						const ESkeletonAnimationClip* ReferenceClip
							= AnimationAsset->GetStoragedResource()->GetAnimationClip(Node.ReferenceClipName);
						if (!ReferenceClip)
						{
							AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ADDITIVE_REFERENCE
								, EString("AnimGraph additive reference clip missing: ") + Node.ReferenceClipName
									+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
								, InGraph->Name, Node.Name, EString(), Node.AnimationAssetName);
						}
						else
						{
							BOOL32 bSyncTagged = FALSE;
							for (INT32 TagIndex = 0; TagIndex < ReferenceClip->Tags.Num(); TagIndex++)
							{
								if (ReferenceClip->Tags[TagIndex] == EString(RetargetSyncReferenceTimeClipTag))
								{
									bSyncTagged = TRUE;
									break;
								}
							}
							if ((bSyncTagged != FALSE) && (Node.bSyncReference == FALSE))
							{
								AddDependencyIssue(OutIssues
									, EAnimGraphDependencyIssueKind::ADDITIVE_REFERENCE
									, EString("AnimGraph additive reference clip '") + Node.ReferenceClipName
										+ EString("' was baked with Sync Reference Time; enable Sync Reference on node '")
										+ Node.Name + EString("' (graph ") + InGraph->Name + EString(").")
									, InGraph->Name, Node.Name, EString(), Node.AnimationAssetName);
							}
						}
					}
				}
			}
			else if (Node.Type == EAnimGraphNodeType::BlendSpace)
			{
				const EAnimBlendSpaceAsset* BlendSpaceAsset = nullptr;
				if (!EAnimBlendSpaceManager::GetManagerSingleton()->LoadBlendSpaceAsset(
					EBaseSettings::ENGINE_BLEND_SPACE_PATH, Node.BlendSpaceName, BlendSpaceAsset)
					|| (!BlendSpaceAsset))
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::BLEND_SPACE
						, EString("AnimGraph node blend space missing: ") + Node.BlendSpaceName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.BlendSpaceName);
				}
			}
			else if (Node.Type == EAnimGraphNodeType::Retarget)
			{
				const EAnimRetargetAsset* RetargetAsset = nullptr;
				if (!EAnimRetargetManager::GetManagerSingleton()->LoadRetargetAsset(
					EBaseSettings::ENGINE_RETARGET_PATH, Node.RetargetAssetName, RetargetAsset)
					|| (!RetargetAsset))
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::RETARGET
						, EString("AnimGraph retarget asset missing: ") + Node.RetargetAssetName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.RetargetAssetName);
				}
				else if ((RetargetAsset->GetStoragedResource())
					&& (RetargetAsset->GetStoragedResource()->bAdditive != FALSE))
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::RETARGET
						, EString("Additive RetargetAsset cannot be used by a Retarget source node; bake it and use an Additive node: ")
							+ Node.RetargetAssetName + EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.RetargetAssetName);
				}
				const ESkeletonAnimationAsset* SourceAnimation = nullptr;
				if (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, Node.SourceAnimationAssetName, SourceAnimation, TRUE)
					|| (!SourceAnimation) || (!SourceAnimation->GetStoragedResource()))
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ANIMATION
						, EString("AnimGraph retarget source animation missing: ") + Node.SourceAnimationAssetName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.SourceAnimationAssetName);
				}
				else
				{
					const ESkeletonAnimation* SourceResource = SourceAnimation->GetStoragedResource();
					if (!SourceResource->GetAnimationClip(Node.ClipName))
					{
						AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ANIMATION
							, EString("AnimGraph retarget source clip missing: ") + Node.ClipName
								+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
							, InGraph->Name, Node.Name, EString(), Node.SourceAnimationAssetName);
					}
					const EString SourceSkeletonName = ((Node.SourceSkeletonName.Length() > 0u)
						? Node.SourceSkeletonName : SourceResource->GetSkeletonName());
					const ESkeletonAsset* SourceSkeletonAsset = nullptr;
					if ((SourceSkeletonName.Length() <= 0u)
						|| (!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
							EBaseSettings::ENGINE_SKELETON_PATH, SourceSkeletonName, SourceSkeletonAsset, TRUE))
						|| (!SourceSkeletonAsset))
					{
						AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::RETARGET
							, EString("AnimGraph retarget source skeleton missing: ") + SourceSkeletonName
								+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
							, InGraph->Name, Node.Name, EString(), SourceSkeletonName);
					}
				}
			}
			else if (Node.Type == EAnimGraphNodeType::RetargetPose)
			{
				const EAnimRetargetAsset* RetargetAsset = nullptr;
				EString SourceSkeletonName = Node.SourceSkeletonName;
				if (!EAnimRetargetManager::GetManagerSingleton()->LoadRetargetAsset(
					EBaseSettings::ENGINE_RETARGET_PATH, Node.RetargetAssetName, RetargetAsset)
					|| (!RetargetAsset) || (!RetargetAsset->GetStoragedResource()))
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::RETARGET
						, EString("AnimGraph retarget pose asset missing: ") + Node.RetargetAssetName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.RetargetAssetName);
				}
				else
				{
					const EAnimRetarget* Retarget = RetargetAsset->GetStoragedResource();
					if (Retarget->bAdditive != FALSE)
					{
						AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::RETARGET
							, EString("Additive RetargetAsset cannot be used by a RetargetPose node; bake it and use an Additive node: ")
								+ Node.RetargetAssetName + EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
							, InGraph->Name, Node.Name, EString(), Node.RetargetAssetName);
					}
					if ((SourceSkeletonName.Length() <= 0u) && (Retarget->SourceSkeletonName.Length() > 0u))
					{
						SourceSkeletonName = Retarget->SourceSkeletonName;
					}
				}
				const ESkeletonAsset* SourceSkeletonAsset = nullptr;
				if ((SourceSkeletonName.Length() <= 0u)
					|| (!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
						EBaseSettings::ENGINE_SKELETON_PATH, SourceSkeletonName, SourceSkeletonAsset, TRUE))
					|| (!SourceSkeletonAsset))
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::RETARGET
						, EString("AnimGraph retarget pose source skeleton missing: ") + SourceSkeletonName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), SourceSkeletonName);
				}
			}
			else if (Node.Type == EAnimGraphNodeType::MotionMatching)
			{
				const EMotionDatabaseAsset* DatabaseAsset = nullptr;
				if (!EMotionDatabaseManager::GetManagerSingleton()->LoadMotionDatabaseAsset(
					EBaseSettings::ENGINE_MOTION_DATABASE_PATH, Node.MotionDatabaseName, DatabaseAsset)
					|| (!DatabaseAsset) || (!DatabaseAsset->GetStoragedResource()))
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ANIMATION
						, EString("AnimGraph motion database missing: ") + Node.MotionDatabaseName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.MotionDatabaseName);
				}
				else
				{
					const EAnimMotionDatabase* Database = DatabaseAsset->GetStoragedResource();
					for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
					{
						const ESkeletonAnimationAsset* SourceAnimation = nullptr;
						if (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
							EBaseSettings::ENGINE_ANIMATION_PATH, Database->Clips[ClipIndex].AnimationAssetName
							, SourceAnimation, TRUE) || (!SourceAnimation)
							|| (!SourceAnimation->GetStoragedResource()))
						{
							AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ANIMATION
								, EString("AnimGraph motion database animation missing: ")
									+ Database->Clips[ClipIndex].AnimationAssetName
									+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
								, InGraph->Name, Node.Name, EString()
								, Database->Clips[ClipIndex].AnimationAssetName);
						}
						else if (!SourceAnimation->GetStoragedResource()->GetAnimationClip(
							Database->Clips[ClipIndex].ClipName))
						{
							AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::ANIMATION
								, EString("AnimGraph motion database clip missing: ")
									+ Database->Clips[ClipIndex].ClipName
									+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
								, InGraph->Name, Node.Name, EString()
								, Database->Clips[ClipIndex].AnimationAssetName);
						}
					}
				}
			}
			else if (Node.Type == EAnimGraphNodeType::SubGraph)
			{
				const EAnimGraph* ChildGraph = InGraph->FindSubGraph(Node.SubGraphAssetName);
				const EAnimGraphAsset* ChildAsset = nullptr;
				if ((!ChildGraph) && (Node.SubGraphAssetName.Length() > 0u)
					&& (LoadAnimGraphAsset(EBaseSettings::ENGINE_ANIM_GRAPH_PATH
						, Node.SubGraphAssetName, ChildAsset)) && (ChildAsset))
				{
					ChildGraph = ChildAsset->GetStoragedResource();
				}
				if (!ChildGraph)
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::SUBGRAPH
						, EString("AnimGraph subgraph missing: ") + Node.SubGraphAssetName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.SubGraphAssetName);
				}
				else
				{
					CollectGraphDependencyIssues(ChildGraph, InOutStack, OutIssues);
				}
			}
			else if (Node.Type == EAnimGraphNodeType::StateMachine)
			{
				const EAnimStateMachine* Machine = InGraph->FindStateMachine(Node.StateMachineAssetName);
				if (!Machine)
				{
					AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::STATE_MACHINE
						, EString("AnimGraph inline state machine missing: ") + Node.StateMachineAssetName
							+ EString(" (") + InGraph->Name + EString(".") + Node.Name + EString(")")
						, InGraph->Name, Node.Name, EString(), Node.StateMachineAssetName, Node.StateMachineAssetName);
					continue;
				}
				for (INT32 StateIndex = 0; StateIndex < Machine->States.Num(); StateIndex++)
				{
					const EAnimStateMachineState& State = Machine->States[StateIndex];
					if (State.AnimationAssetName.Length() > 0u)
					{
						const ESkeletonAnimationAsset* StateAnimation = nullptr;
						if (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
							EBaseSettings::ENGINE_ANIMATION_PATH, State.AnimationAssetName, StateAnimation, TRUE)
							|| (!StateAnimation))
						{
							AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::STATE_ANIMATION
								, EString("State machine state animation asset missing: ")
									+ State.AnimationAssetName + EString(" (") + Machine->Name
									+ EString(".") + State.Name + EString(")")
								, InGraph->Name, Node.Name, State.Name, State.AnimationAssetName, Machine->Name);
						}
					}
					if (State.AnimGraphName.Length() <= 0u)
					{
						continue;
					}
					const EAnimGraph* StateGraph = InGraph->FindSubGraph(State.AnimGraphName);
					const EAnimGraphAsset* StateAsset = nullptr;
					if ((!StateGraph) && (LoadAnimGraphAsset(EBaseSettings::ENGINE_ANIM_GRAPH_PATH
						, State.AnimGraphName, StateAsset)) && (StateAsset))
					{
						StateGraph = StateAsset->GetStoragedResource();
					}
					if (!StateGraph)
					{
						AddDependencyIssue(OutIssues, EAnimGraphDependencyIssueKind::STATE_GRAPH
							, EString("State machine state graph missing: ") + State.AnimGraphName
								+ EString(" (") + Machine->Name + EString(".") + State.Name + EString(")")
							, InGraph->Name, Node.Name, State.Name, State.AnimGraphName, Machine->Name);
						continue;
					}
					CollectGraphDependencyIssues(StateGraph, InOutStack, OutIssues);
				}
			}
		}
		InOutStack.RemoveAt(InOutStack.Num() - 1);
	}

	const EAnimGraphAsset* EAnimGraphManager::FindAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		return AnimGraphAssetManager.Find(FullPathName);
	}

	BOOL32 EAnimGraphManager::LoadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimGraphAsset*& OutAsset)
	{
		OutAsset = nullptr;
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EAnimGraphAsset* CachedAsset = AnimGraphAssetManager.Find(FullPathName))
		{
			OutAsset = CachedAsset;
			return TRUE;
		}

		EString Error;
		EAnimGraph* LoadedResource = LoadAnimGraphResource(InLoadPath, InLoadName, Error);
#if ENGINE_EDITOR_ONLY
		if (!LoadedResource)
		{
			FAssetImportSource ImportSource;
			if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIM_GRAPH, InLoadName, ImportSource))
			{
				const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				if (ImportAnimGraph(InLoadName, JsonPath, InLoadPath))
				{
					LoadedResource = LoadAnimGraphResource(InLoadPath, InLoadName, Error);
				}
			}
		}
#endif
		if ((!LoadedResource) || (!LoadedResource->IsResourceValid()))
		{
			delete LoadedResource;
			return FALSE;
		}

		EAnimGraphAsset* NewAsset = new EAnimGraphAsset(InLoadPath, InLoadName
#if ENGINE_EDITOR_ONLY
			, InLoadName
#endif
		);
		if (!(NewAsset->StorageResourceInternal([LoadedResource]() -> EAnimGraph*
			{
				return LoadedResource;
			})))
		{
			delete NewAsset;
			return FALSE;
		}
		if (!(NewAsset->InitResource()))
		{
			delete NewAsset;
			return FALSE;
		}
		if (AnimGraphAssetManager.Add(FullPathName, NewAsset, TRUE) == 0u)
		{
			delete NewAsset;
			return FALSE;
		}
		OutAsset = NewAsset;
		EAnimGraphCompileService::Get().Request(NewAsset->GetStoragedResource());
		return TRUE;
	}

	BOOL32 EAnimGraphManager::RequireLoadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimGraphAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (EAnimGraphAsset* CachedAsset = AnimGraphAssetManager.Find(FullPathName))
		{
			OutAsset = CachedAsset;
			return TRUE;
		}
		OutAsset = nullptr;
		EAssetLoadManager::GetManagerSingleton()->RequestLoad(
			MakeAssetLoadRequestKey(PE_TEXT("AnimGraph"), FullPathName),
			[InLoadPath, InLoadName]() -> BOOL32
			{
				const EAnimGraphAsset* LoadedAsset = nullptr;
				return EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(InLoadPath, InLoadName, LoadedAsset);
			},
			static_cast<EAssetLoadCompleteType&&>(InOnLoadComplete));
		return FALSE;
	}

	EAnimGraph* EAnimGraphManager::BuildTransientAnimGraph(const EString& InJsonText, EString& OutError
		, BOOL32 bValidate)
	{
		EAnimGraph* Graph = new EAnimGraph();
		if (!BuildAnimGraph(*Graph, InJsonText, OutError, bValidate))
		{
			delete Graph;
			return nullptr;
		}
		return Graph;
	}

	void EAnimGraphManager::GetLoadedAssets(TArray<const EAnimGraphAsset*>& OutAssets)
	{
		OutAssets.Empty();
		TArray<EAnimGraphAsset*> LoadedAssets;
		AnimGraphAssetManager.GenerateValueArray(LoadedAssets);
		for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
		{
			if (LoadedAssets[AssetIndex])
			{
				OutAssets.Add(LoadedAssets[AssetIndex]);
			}
		}
	}

#if ENGINE_EDITOR_ONLY
	BOOL32 EAnimGraphManager::ReloadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimGraphAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);

		EString LoadError;
		EAnimGraph* LoadedResource = LoadAnimGraphResource(InLoadPath, InLoadName, LoadError);
		if ((!LoadedResource) || (!LoadedResource->IsResourceValid()))
		{
			delete LoadedResource;
			OutError = (LoadError.Length() > 0u)
				? LoadError
				: (EString(PE_TEXT("Failed to load AnimGraph from disk: ")) + FullPathName);
			return FALSE;
		}

		EAnimGraphAsset* FreshAsset = new EAnimGraphAsset(InLoadPath, InLoadName, InLoadName);
		if (!(FreshAsset->StorageResourceInternal([LoadedResource]() -> EAnimGraph*
			{
				return LoadedResource;
			})))
		{
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to build reloaded AnimGraph asset: ")) + FullPathName;
			return FALSE;
		}
		if (!(FreshAsset->InitResource()))
		{
			delete FreshAsset;
			OutError = EString(PE_TEXT("AnimGraph asset has no valid resource: ")) + FullPathName;
			return FALSE;
		}

		EAnimGraphAsset* OldAsset = AnimGraphAssetManager.Detach(FullPathName);
		if (AnimGraphAssetManager.Add(FullPathName, FreshAsset, FALSE) == 0u)
		{
			if (OldAsset && (AnimGraphAssetManager.Add(FullPathName, OldAsset, FALSE) == 0u))
			{
				AnimGraphAssetManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to publish reloaded AnimGraph asset: ")) + FullPathName;
			return FALSE;
		}
		if ((OldAsset) && (OldAsset->GetStoragedResource()))
		{
			EAnimGraphCompileService::Get().Forget(OldAsset->GetStoragedResource());
		}
		AnimGraphAssetManager.RetireDetached(OldAsset);
		if ((FreshAsset) && (FreshAsset->GetStoragedResource()))
		{
			EAnimGraphCompileService::Get().Request(FreshAsset->GetStoragedResource());
		}
		OutAsset = FreshAsset;
		return TRUE;
	}

	BOOL32 EAnimGraphManager::ApplyAnimGraphAsset(const EAnimGraphAsset* InAsset, const EString& InJsonText
		, const EAnimGraphAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishAnimGraphAsset(InAsset, InJsonText, FALSE, OutAsset, OutError);
	}

	BOOL32 EAnimGraphManager::SaveAnimGraphAssetCopyOnWrite(const EAnimGraphAsset* InAsset
		, const EString& InJsonText, const EAnimGraphAsset*& OutAsset, EString& OutError)
	{
		return BuildAndPublishAnimGraphAsset(InAsset, InJsonText, TRUE, OutAsset, OutError);
	}

	BOOL32 EAnimGraphManager::SaveAnimGraphAsset(const EAnimGraphAsset* InAsset, const EString& InJsonText
		, EString& OutError)
	{
		const EAnimGraphAsset* PublishedAsset = nullptr;
		return SaveAnimGraphAssetCopyOnWrite(InAsset, InJsonText, PublishedAsset, OutError);
	}

	BOOL32 EAnimGraphManager::BuildAndPublishAnimGraphAsset(const EAnimGraphAsset* InAsset
		, const EString& InJsonText, BOOL32 bInSaveToDisk
		, const EAnimGraphAsset*& OutAsset, EString& OutError)
	{
		OutAsset = nullptr;
		OutError = EString();
		if (!InAsset)
		{
			OutError = EString("Null AnimGraph asset.");
			return FALSE;
		}

		EAnimGraph* NewResource = new EAnimGraph();
		if (!BuildAnimGraph(*NewResource, InJsonText, OutError, TRUE))
		{
			delete NewResource;
			return FALSE;
		}
		if (NewResource->Name.Length() <= 0u)
		{
			NewResource->Name = InAsset->GetAssetName();
		}

		EAnimGraphAsset* FreshAsset = new EAnimGraphAsset(InAsset->GetAssetPath(), InAsset->GetAssetName()
			, InAsset->GetAssetName());
		if (!(FreshAsset->StorageResourceInternal([NewResource]() -> EAnimGraph*
			{
				return NewResource;
			})))
		{
			delete NewResource;
			delete FreshAsset;
			OutError = EString("Failed to build the new AnimGraph resource.");
			return FALSE;
		}
		if (!(FreshAsset->InitResource()))
		{
			delete FreshAsset;
			OutError = EString("AnimGraph resource did not initialize.");
			return FALSE;
		}
		if (bInSaveToDisk != FALSE)
		{
			if (!SaveAnimGraphResource(FreshAsset->GetAssetPath(), FreshAsset->GetAssetName(), InJsonText))
			{
				delete FreshAsset;
				OutError = EString(PE_TEXT("Failed to write AnimGraph asset: "))
					+ InAsset->GetAssetPath() + InAsset->GetAssetName();
				return FALSE;
			}
		}

		const EString FullPathName = FreshAsset->GetAssetFullPathName();
		EAnimGraphAsset* OldAsset = AnimGraphAssetManager.Detach(FullPathName);
		if (AnimGraphAssetManager.Add(FullPathName, FreshAsset, FALSE) == 0u)
		{
			if (OldAsset && (AnimGraphAssetManager.Add(FullPathName, OldAsset, FALSE) == 0u))
			{
				AnimGraphAssetManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to publish AnimGraph asset: ")) + FullPathName;
			return FALSE;
		}
		if ((OldAsset) && (OldAsset->GetStoragedResource()))
		{
			EAnimGraphCompileService::Get().Forget(OldAsset->GetStoragedResource());
		}
		AnimGraphAssetManager.RetireDetached(OldAsset);
		if ((FreshAsset) && (FreshAsset->GetStoragedResource()))
		{
			EAnimGraphCompileService::Get().Request(FreshAsset->GetStoragedResource());
		}
		OutAsset = FreshAsset;
		return TRUE;
	}
#endif

	EAnimGraphAsset* EAnimGraphManager::LoadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName)
	{
		const EAnimGraphAsset* LoadedAsset = nullptr;
		if (!LoadAnimGraphAsset(InLoadPath, InLoadName, LoadedAsset))
		{
			return nullptr;
		}
		return const_cast<EAnimGraphAsset*>(LoadedAsset);
	}

	EAnimGraph* EAnimGraphManager::LoadAnimGraphResource(const EString& InLoadPath, const EString& InLoadName
		, EString& OutError)
	{
		OutError = EString();
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		void* ReadFileMem = nullptr;
		ULONG ReadFileSize = 0u;
		if (!(EFileHelper::ReadFileAsBinary(FullPathName, ReadFileMem, ReadFileSize)) || (!ReadFileMem))
		{
			OutError = EString("Could not read AnimGraph PAsset '") + FullPathName + EString("'.");
			return nullptr;
		}

		const BYTE* Cursor = static_cast<const BYTE*>(ReadFileMem);
		LONGLONG Remaining = static_cast<LONGLONG>(ReadFileSize);
		if (Remaining < static_cast<LONGLONG>(sizeof(UINT32) * 2u))
		{
			OutError = EString("AnimGraph PAsset header is truncated.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}

		const UINT32 AssetType = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if (AssetType != static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_GRAPH))
		{
			OutError = EString("Asset is not an animation graph.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}

		const UINT32 JsonLength = *reinterpret_cast<const UINT32*>(Cursor);
		Cursor += sizeof(UINT32);
		Remaining -= sizeof(UINT32);
		if ((JsonLength == 0u) || (JsonLength > MaxAnimGraphJsonLength)
			|| (Remaining < static_cast<LONGLONG>(JsonLength)))
		{
			OutError = EString("AnimGraph JSON length is invalid.");
			delete[] static_cast<CHAR*>(ReadFileMem);
			return nullptr;
		}

		TArray<CHAR> JsonBuffer;
		JsonBuffer.SetNum(static_cast<INT32>(JsonLength) + 1);
		::memcpy_s(JsonBuffer.GetData(), JsonLength, Cursor, JsonLength);
		JsonBuffer[static_cast<INT32>(JsonLength)] = '\0';
		const EString JsonText(JsonBuffer.GetData());
		delete[] static_cast<CHAR*>(ReadFileMem);

		EAnimGraph* LoadedResource = new EAnimGraph();
		if (!BuildAnimGraph(*LoadedResource, JsonText, OutError, TRUE))
		{
			delete LoadedResource;
			return nullptr;
		}
		if (LoadedResource->Name.Length() <= 0u)
		{
			LoadedResource->Name = InLoadName;
		}
		return LoadedResource;
	}

	BOOL32 EAnimGraphManager::SaveAnimGraphResource(const EString& InSavePath, const EString& InSaveName
		, const EString& InJsonText)
	{
		const EString FullPathName = MakeAssetFullPathName(InSavePath, InSaveName);
		const UINT32 JsonLength = static_cast<UINT32>(InJsonText.Length() + 1u);
		const ULONG OutputSize = sizeof(UINT32) + sizeof(UINT32) + JsonLength;
		BYTE* OutputMem = new BYTE[OutputSize];

		BYTE* Cursor = OutputMem;
		*reinterpret_cast<UINT32*>(Cursor) = static_cast<UINT32>(EAssetType::ASSET_TYPE_ANIM_GRAPH);
		Cursor += sizeof(UINT32);
		*reinterpret_cast<UINT32*>(Cursor) = JsonLength;
		Cursor += sizeof(UINT32);
		::memcpy_s(Cursor, JsonLength, *InJsonText, JsonLength);

		const BOOL32 Result = EFileHelper::SaveBytesToFileAtomic(FullPathName, OutputMem, OutputSize);
		delete[] OutputMem;
		return Result;
	}

	BOOL32 EAnimGraphManager::BuildAnimGraph(EAnimGraph& OutGraph, const EString& InJsonText
		, EString& OutError, BOOL32 bValidate)
	{
		OutGraph.Reset();
		OutError = EString();
		if (InJsonText.Length() <= 0u)
		{
			OutError = EString("AnimGraph JSON is empty.");
			return FALSE;
		}

		CJsonObject Root(*InJsonText);
		if (!Root.IsValid())
		{
			OutError = EString("AnimGraph JSON is not a valid object.");
			return FALSE;
		}

		Root.GetStringField(PE_TEXT("Name"), OutGraph.Name);
		Root.GetStringField(PE_TEXT("Skeleton"), OutGraph.SkeletonName);
		Root.GetStringField(PE_TEXT("Animation"), OutGraph.AnimationAssetName);

		{
			TArray<CJsonObject*> ParameterObjects;
			Root.GetObjectArrayField(PE_TEXT("Parameters"), ParameterObjects);
			FJsonObjectArrayGuard ParameterGuard(ParameterObjects);
			for (INT32 ParameterIndex = 0; ParameterIndex < ParameterObjects.Num(); ParameterIndex++)
			{
				CJsonObject* ParameterObject = ParameterObjects[ParameterIndex];
				if (!ParameterObject)
				{
					continue;
				}
				FAnimParameterInit Parameter;
				ParameterObject->GetStringField(PE_TEXT("Name"), Parameter.Name);
				EString TypeText;
				ParameterObject->GetStringField(PE_TEXT("Type"), TypeText);
				Parameter.Type = ParseParameterType(TypeText);
				if (Parameter.Type == EAnimParameterValueType::Count)
				{
					OutError = EString("AnimGraph parameter type is invalid: ") + Parameter.Name;
					return FALSE;
				}
				if (Parameter.Type == EAnimParameterValueType::Float)
				{
					FLOAT DefaultValue = 0.0f;
					if (ParameterObject->GetFloatField(PE_TEXT("Default"), DefaultValue))
					{
						Parameter.DefaultFloat = DefaultValue;
					}
				}
				else if (Parameter.Type == EAnimParameterValueType::Bool)
				{
					BOOL8 DefaultValue = FALSE;
					if (ParameterObject->GetBoolField(PE_TEXT("Default"), DefaultValue))
					{
						Parameter.DefaultBool = DefaultValue;
					}
				}
				else if (Parameter.Type == EAnimParameterValueType::Vector)
				{
					TArray<FLOAT> DefaultVector;
					if ((ParameterObject->GetFloatArrayField(PE_TEXT("Default"), DefaultVector))
						&& (DefaultVector.Num() >= 3))
					{
						Parameter.DefaultVector = Vector3(DefaultVector[0], DefaultVector[1], DefaultVector[2]);
					}
				}
				else if (Parameter.Type == EAnimParameterValueType::Enum)
				{
					INT32 DefaultValue = 0;
					if (ParameterObject->GetIntField(PE_TEXT("Default"), DefaultValue))
					{
						Parameter.DefaultEnum = DefaultValue;
					}
				}
				OutGraph.Parameters.Add(Parameter);
			}
		}

		{
			TArray<CJsonObject*> BindingObjects;
			Root.GetObjectArrayField(PE_TEXT("CurveBindings"), BindingObjects);
			FJsonObjectArrayGuard BindingGuard(BindingObjects);
			for (INT32 BindingIndex = 0; BindingIndex < BindingObjects.Num(); BindingIndex++)
			{
				CJsonObject* BindingObject = BindingObjects[BindingIndex];
				if (!BindingObject)
				{
					continue;
				}
				EAnimGraphCurveBinding Binding;
				BindingObject->GetStringField(PE_TEXT("Parameter"), Binding.ParameterName);
				EString BindingCurveName;
				BindingObject->GetStringField(PE_TEXT("Curve"), BindingCurveName);
				Binding.CurveName = EName(BindingCurveName);
				FLOAT Scale = 1.0f;
				if (BindingObject->GetFloatField(PE_TEXT("Scale"), Scale))
				{
					Binding.Scale = Scale;
				}
				FLOAT Offset = 0.0f;
				if (BindingObject->GetFloatField(PE_TEXT("Offset"), Offset))
				{
					Binding.Offset = Offset;
				}
				OutGraph.CurveBindings.Add(Binding);
			}
		}

		{
			TArray<CJsonObject*> NodeObjects;
			if (!(Root.GetObjectArrayField(PE_TEXT("Nodes"), NodeObjects)))
			{
				for (INT32 NodeIndex = 0; NodeIndex < NodeObjects.Num(); NodeIndex++)
				{
					delete NodeObjects[NodeIndex];
				}
				OutError = EString("AnimGraph JSON has no nodes array.");
				return FALSE;
			}
			FJsonObjectArrayGuard NodeGuard(NodeObjects);
			for (INT32 NodeIndex = 0; NodeIndex < NodeObjects.Num(); NodeIndex++)
			{
				CJsonObject* NodeObject = NodeObjects[NodeIndex];
				if (!NodeObject)
				{
					continue;
				}
				EAnimGraphNode Node;
				NodeObject->GetStringField(PE_TEXT("Name"), Node.Name);
				EString TypeText;
				NodeObject->GetStringField(PE_TEXT("Type"), TypeText);
				Node.Type = ParseNodeType(TypeText);
				if (Node.Type == EAnimGraphNodeType::Count)
				{
					OutError = EString("AnimGraph node type is invalid: ") + Node.Name;
					return FALSE;
				}
				NodeObject->GetStringArrayField(PE_TEXT("Inputs"), Node.InputNames);

				switch (Node.Type)
				{
				case EAnimGraphNodeType::Retarget:
				{
					NodeObject->GetStringField(PE_TEXT("Clip"), Node.ClipName);
					NodeObject->GetStringField(PE_TEXT("Retarget"), Node.RetargetAssetName);
					NodeObject->GetStringField(PE_TEXT("SourceSkeleton"), Node.SourceSkeletonName);
					NodeObject->GetStringField(PE_TEXT("SourceAnimation"), Node.SourceAnimationAssetName);
					EString LoopText;
					NodeObject->GetStringField(PE_TEXT("Loop"), LoopText);
					Node.LoopMode = ParseLoopMode(LoopText);
					FLOAT PlayRate = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Rate"), PlayRate))
					{
						Node.PlayRate = PlayRate;
					}
					break;
				}
				case EAnimGraphNodeType::RetargetPose:
				{
					NodeObject->GetStringField(PE_TEXT("Retarget"), Node.RetargetAssetName);
					NodeObject->GetStringField(PE_TEXT("SourceSkeleton"), Node.SourceSkeletonName);
					break;
				}
				case EAnimGraphNodeType::MotionMatching:
				{
					NodeObject->GetStringField(PE_TEXT("MotionDatabase"), Node.MotionDatabaseName);
					NodeObject->GetFloatField(PE_TEXT("BlendTime"), Node.BlendTime);
					NodeObject->GetFloatField(PE_TEXT("SearchInterval"), Node.SearchInterval);
					BOOL8 bDebugLog = FALSE;
					if (NodeObject->GetBoolField(PE_TEXT("DebugLog"), bDebugLog))
					{
						Node.bMotionMatchingDebugLog = (bDebugLog ? TRUE : FALSE);
					}
					break;
				}
				case EAnimGraphNodeType::Sequence:
				{
					NodeObject->GetStringField(PE_TEXT("Clip"), Node.ClipName);
					NodeObject->GetStringField(PE_TEXT("Animation"), Node.AnimationAssetName);
					EString LoopText;
					NodeObject->GetStringField(PE_TEXT("Loop"), LoopText);
					Node.LoopMode = ParseLoopMode(LoopText);
					FLOAT PlayRate = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Rate"), PlayRate))
					{
						Node.PlayRate = PlayRate;
					}
					break;
				}
				case EAnimGraphNodeType::BlendList:
				{
					FLOAT Weight = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Weight"), Weight))
					{
						Node.Weight = Weight;
					}
					NodeObject->GetStringField(PE_TEXT("WeightParameter"), Node.WeightParameter);
					NodeObject->GetFloatArrayField(PE_TEXT("InputWeights"), Node.InputWeights);
					NodeObject->GetStringArrayField(PE_TEXT("InputWeightParameters"), Node.InputWeightParameters);
					FLOAT BlendTime = Node.BlendTime;
					if (NodeObject->GetFloatField(PE_TEXT("BlendTime"), BlendTime))
					{
						Node.BlendTime = EMath::Max(BlendTime, 0.0f);
					}
					BOOL8 bInertialization = FALSE;
					NodeObject->GetBoolField(PE_TEXT("Inertialization"), bInertialization);
					Node.bBlendListInertialization = ((bInertialization != FALSE) ? TRUE : FALSE);
					BOOL8 bSyncPhases = FALSE;
					NodeObject->GetBoolField(PE_TEXT("SyncPhases"), bSyncPhases);
					Node.bBlendListPhaseSync = ((bSyncPhases != FALSE) ? TRUE : FALSE);
					break;
				}
				case EAnimGraphNodeType::BlendSpace:
				{
					NodeObject->GetStringField(PE_TEXT("BlendSpace"), Node.BlendSpaceName);
					FLOAT Value = 0.0f;
					if (NodeObject->GetFloatField(PE_TEXT("X"), Value))
					{
						Node.SampleX = Value;
					}
					if (NodeObject->GetFloatField(PE_TEXT("Y"), Value))
					{
						Node.SampleY = Value;
					}
					NodeObject->GetStringField(PE_TEXT("XParameter"), Node.SampleXParameter);
					NodeObject->GetStringField(PE_TEXT("YParameter"), Node.SampleYParameter);
					FLOAT BlendTime = Node.BlendTime;
					if (NodeObject->GetFloatField(PE_TEXT("BlendTime"), BlendTime))
					{
						Node.BlendTime = EMath::Max(BlendTime, 0.0f);
					}
					BOOL8 bInertialization = FALSE;
					NodeObject->GetBoolField(PE_TEXT("Inertialization"), bInertialization);
					Node.bBlendSpaceInertialization = ((bInertialization != FALSE) ? TRUE : FALSE);
					break;
				}
				case EAnimGraphNodeType::Layer:
				{
					NodeObject->GetStringField(PE_TEXT("Clip"), Node.ClipName);
					NodeObject->GetStringField(PE_TEXT("Animation"), Node.AnimationAssetName);
					EString LoopText;
					NodeObject->GetStringField(PE_TEXT("Loop"), LoopText);
					Node.LoopMode = ParseLoopMode(LoopText);
					FLOAT PlayRate = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Rate"), PlayRate))
					{
						Node.PlayRate = PlayRate;
					}
					FLOAT Weight = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Weight"), Weight))
					{
						Node.Weight = Weight;
					}
					NodeObject->GetStringField(PE_TEXT("WeightParameter"), Node.WeightParameter);
					NodeObject->GetStringArrayField(PE_TEXT("Mask"), Node.BoneMask);
					break;
				}
				case EAnimGraphNodeType::Additive:
				{
					NodeObject->GetStringField(PE_TEXT("Clip"), Node.ClipName);
					NodeObject->GetStringField(PE_TEXT("Animation"), Node.AnimationAssetName);
					NodeObject->GetStringField(PE_TEXT("Reference"), Node.ReferenceClipName);
					BOOL8 bSyncReference = FALSE;
					if (NodeObject->GetBoolField(PE_TEXT("SyncReference"), bSyncReference))
					{
						Node.bSyncReference = (bSyncReference ? TRUE : FALSE);
					}
					FLOAT Weight = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Weight"), Weight))
					{
						Node.Weight = Weight;
					}
					NodeObject->GetStringField(PE_TEXT("WeightParameter"), Node.WeightParameter);
					NodeObject->GetStringArrayField(PE_TEXT("Mask"), Node.BoneMask);
					break;
				}
				case EAnimGraphNodeType::AimOffset:
				{
					NodeObject->GetStringField(PE_TEXT("Bone"), Node.BoneName);
					INT32 ChainLength = 2;
					if (NodeObject->GetIntField(PE_TEXT("ChainLength"), ChainLength))
					{
						Node.ChainLength = ChainLength;
					}
					FLOAT Value = 0.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Yaw"), Value))
					{
						Node.Yaw = Value;
					}
					if (NodeObject->GetFloatField(PE_TEXT("Pitch"), Value))
					{
						Node.Pitch = Value;
					}
					FLOAT Weight = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Weight"), Weight))
					{
						Node.Weight = Weight;
					}
					NodeObject->GetStringField(PE_TEXT("WeightParameter"), Node.WeightParameter);
					NodeObject->GetStringField(PE_TEXT("YawParameter"), Node.YawParameter);
					NodeObject->GetStringField(PE_TEXT("PitchParameter"), Node.PitchParameter);
					break;
				}
				case EAnimGraphNodeType::Output:
					break;
				case EAnimGraphNodeType::CachedPoseSave:
				case EAnimGraphNodeType::CachedPoseRestore:
					NodeObject->GetStringField(PE_TEXT("Cache"), Node.CacheName);
					break;
				case EAnimGraphNodeType::StateMachine:
					NodeObject->GetStringField(PE_TEXT("StateMachine"), Node.StateMachineAssetName);
					break;
				case EAnimGraphNodeType::Slot:
					NodeObject->GetStringField(PE_TEXT("Slot"), Node.SlotName);
					break;
				case EAnimGraphNodeType::TwoBoneIK:
				{
					NodeObject->GetStringField(PE_TEXT("Bone"), Node.BoneName);
					INT32 ChainLength = 2;
					if (NodeObject->GetIntField(PE_TEXT("ChainLength"), ChainLength))
					{
						Node.ChainLength = ChainLength;
					}
					NodeObject->GetStringField(PE_TEXT("TargetParameter"), Node.TargetParameter);
					NodeObject->GetStringField(PE_TEXT("PoleParameter"), Node.PoleParameter);
					FLOAT Weight = 1.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Weight"), Weight))
					{
						Node.Weight = Weight;
					}
					NodeObject->GetStringField(PE_TEXT("WeightParameter"), Node.WeightParameter);
					break;
				}
				case EAnimGraphNodeType::FABRIK:
				{
					NodeObject->GetStringField(PE_TEXT("Bone"), Node.BoneName);
					INT32 ChainLength = Node.ChainLength;
					if (NodeObject->GetIntField(PE_TEXT("ChainLength"), ChainLength))
					{
						Node.ChainLength = ChainLength;
					}
					NodeObject->GetStringField(PE_TEXT("TargetParameter"), Node.TargetParameter);
					NodeObject->GetStringField(PE_TEXT("PoleParameter"), Node.PoleParameter);
					FLOAT Weight = Node.Weight;
					if (NodeObject->GetFloatField(PE_TEXT("Weight"), Weight))
					{
						Node.Weight = Weight;
					}
					NodeObject->GetStringField(PE_TEXT("WeightParameter"), Node.WeightParameter);
					INT32 Iterations = Node.FabrikIterations;
					if (NodeObject->GetIntField(PE_TEXT("Iterations"), Iterations))
					{
						Node.FabrikIterations = Iterations;
					}
					FLOAT Tolerance = Node.FabrikTolerance;
					if (NodeObject->GetFloatField(PE_TEXT("Tolerance"), Tolerance))
					{
						Node.FabrikTolerance = Tolerance;
					}
					break;
				}
				case EAnimGraphNodeType::Curve:
				{
					EString NodeCurveName;
					NodeObject->GetStringField(PE_TEXT("Curve"), NodeCurveName);
					Node.CurveName = EName(NodeCurveName);
					NodeObject->GetStringField(PE_TEXT("Parameter"), Node.CurveParameter);
					NodeObject->GetStringField(PE_TEXT("Mode"), Node.CurveMode);
					if (Node.CurveMode.Length() <= 0u)
					{
						Node.CurveMode = ((Node.CurveParameter.Length() > 0u) ? EString("Sample") : EString("Set"));
					}
					FLOAT Value = 0.0f;
					if (NodeObject->GetFloatField(PE_TEXT("Value"), Value))
					{
						Node.CurveValue = Value;
					}
					if (NodeObject->GetFloatField(PE_TEXT("Scale"), Value))
					{
						Node.CurveScale = Value;
					}
					if (NodeObject->GetFloatField(PE_TEXT("Offset"), Value))
					{
						Node.CurveOffset = Value;
					}
					break;
				}
				case EAnimGraphNodeType::SubGraph:
				{
					NodeObject->GetStringField(PE_TEXT("SubGraph"), Node.SubGraphAssetName);
					TArray<CJsonObject*> MappingObjects;
					NodeObject->GetObjectArrayField(PE_TEXT("ParameterMap"), MappingObjects);
					FJsonObjectArrayGuard MappingGuard(MappingObjects);
					for (INT32 MappingIndex = 0; MappingIndex < MappingObjects.Num(); MappingIndex++)
					{
						CJsonObject* MappingObject = MappingObjects[MappingIndex];
						if (!MappingObject)
						{
							continue;
						}
						FAnimGraphSubGraphParameter Mapping;
						MappingObject->GetStringField(PE_TEXT("Child"), Mapping.ChildName);
						MappingObject->GetStringField(PE_TEXT("Parent"), Mapping.ParentName);
						Node.SubGraphParameterMap.Add(Mapping);
					}
					break;
				}
				default:
					break;
				}
				OutGraph.Nodes.Add(Node);
			}
		}

		EString OutputName;
		Root.GetStringField(PE_TEXT("Output"), OutputName);
		if (OutputName.Length() > 0u)
		{
			for (INT32 NodeIndex = 0; NodeIndex < OutGraph.Nodes.Num(); NodeIndex++)
			{
				if ((OutGraph.Nodes[NodeIndex].Name == OutputName)
					&& (OutGraph.Nodes[NodeIndex].Type == EAnimGraphNodeType::Output))
				{
					OutGraph.OutputNodeIndex = NodeIndex;
					break;
				}
			}
			if (OutGraph.OutputNodeIndex < 0)
			{
				OutError = EString("AnimGraph output node was not found: ") + OutputName;
				return FALSE;
			}
		}

		{
			TArray<CJsonObject*> SubGraphObjects;
			Root.GetObjectArrayField(PE_TEXT("SubGraphs"), SubGraphObjects);
			FJsonObjectArrayGuard SubGraphGuard(SubGraphObjects);
			for (INT32 SubGraphIndex = 0; SubGraphIndex < SubGraphObjects.Num(); SubGraphIndex++)
			{
				CJsonObject* SubGraphObject = SubGraphObjects[SubGraphIndex];
				if (!SubGraphObject)
				{
					continue;
				}
				EAnimGraph* SubGraph = BuildTransientAnimGraph(SubGraphObject->ToString(), OutError, bValidate);
				if (!SubGraph)
				{
					return FALSE;
				}
				if ((SubGraph->SubGraphs.Num() > 0) || (SubGraph->StateMachines.Num() > 0))
				{
					OutError = EString("Inline SubGraphs cannot contain their own SubGraphs or StateMachines: ")
						+ SubGraph->Name;
					delete SubGraph;
					return FALSE;
				}
				OutGraph.SubGraphs.Add(TUniquePtr<EAnimGraph>(SubGraph));
			}
		}

		{
			TArray<CJsonObject*> MachineObjects;
			Root.GetObjectArrayField(PE_TEXT("StateMachines"), MachineObjects);
			FJsonObjectArrayGuard MachineGuard(MachineObjects);
			for (INT32 MachineIndex = 0; MachineIndex < MachineObjects.Num(); MachineIndex++)
			{
				CJsonObject* MachineObject = MachineObjects[MachineIndex];
				if (!MachineObject)
				{
					continue;
				}
				EAnimStateMachine* Machine = new EAnimStateMachine();
				if (!ParseStateMachineJson(*Machine, MachineObject->ToString(), OutError, bValidate))
				{
					delete Machine;
					return FALSE;
				}
				OutGraph.StateMachines.Add(TUniquePtr<EAnimStateMachine>(Machine));
			}
		}

		OutGraph.SourceJson = InJsonText;
		if (bValidate == FALSE)
		{
			// Editor draft: keep the parsed fields even when inputs/clips/parameters are not
			// valid yet. Build name lookups so the panels can navigate the loose graph.
			OutGraph.BuildIndexMaps();
			return TRUE;
		}
		if (!OutGraph.RebuildMappings())
		{
			OutError = EString("AnimGraph nodes, inputs, output or parameters are invalid.");
			return FALSE;
		}
		if (!OutGraph.IsValid())
		{
			OutError = EString("AnimGraph node fields or parameter references are invalid.");
			return FALSE;
		}
		return TRUE;
	}


	BOOL32 EAnimGraphManager::AcquireAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName
		, const EAnimGraphAsset*& OutAsset, TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>& OutLease)
	{
		OutAsset = nullptr;
		OutLease.reset();
		const EAnimGraphAsset* LoadedAsset = nullptr;
		if ((!LoadAnimGraphAsset(InLoadPath, InLoadName, LoadedAsset)) || (!LoadedAsset))
		{
			return FALSE;
		}
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		EAnimGraphAsset* RetainedAsset = AnimGraphAssetManager.FindAndRetain(FullPathName);
		if (!RetainedAsset)
		{
			return FALSE;
		}
		OutAsset = RetainedAsset;
		OutLease.reset(new TAssetLease<EAnimGraphAsset, EAnimGraphManager>(this, RetainedAsset));
		return TRUE;
	}

	BOOL32 EAnimGraphManager::RetainGraphResource(const EAnimGraph* InResource)
	{
		if (!InResource)
		{
			return FALSE;
		}
		TArray<EAnimGraphAsset*> Assets;
		AnimGraphAssetManager.GenerateValueArray(Assets);
		TArray<EAnimGraphAsset*> RetiredAssets;
		AnimGraphAssetManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			EAnimGraphAsset* Asset = Assets[Index];
			if ((Asset) && (Asset->GetStoragedResource() == InResource)
				&& (AnimGraphAssetManager.RetainAsset(Asset)))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	void EAnimGraphManager::ReleaseGraphResource(const EAnimGraph* InResource)
	{
		if (!InResource)
		{
			return;
		}
		TArray<EAnimGraphAsset*> Assets;
		AnimGraphAssetManager.GenerateValueArray(Assets);
		TArray<EAnimGraphAsset*> RetiredAssets;
		AnimGraphAssetManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			EAnimGraphAsset* Asset = Assets[Index];
			if ((Asset) && (Asset->GetStoragedResource() == InResource)
				&& (AnimGraphAssetManager.GetAssetRetainCount(Asset) > 0))
			{
				AnimGraphAssetManager.ReleaseAssetRetain(Asset);
				return;
			}
		}
	}

	BOOL32 EAnimGraphManager::AcquireAnimGraphLeaseByResource(const EAnimGraph* InResource
		, TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>& OutLease)
	{
		OutLease.reset();
		if (!InResource)
		{
			return FALSE;
		}
		TArray<EAnimGraphAsset*> Assets;
		AnimGraphAssetManager.GenerateValueArray(Assets);
		TArray<EAnimGraphAsset*> RetiredAssets;
		AnimGraphAssetManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			EAnimGraphAsset* Asset = Assets[Index];
			if ((Asset) && (Asset->GetStoragedResource() == InResource)
				&& (AnimGraphAssetManager.RetainAsset(Asset)))
			{
				OutLease.reset(new TAssetLease<EAnimGraphAsset, EAnimGraphManager>(this, Asset));
				return TRUE;
			}
		}
		return FALSE;
	}

	void EAnimGraphManager::ReleaseAssetRetain(EAnimGraphAsset* InAsset)
	{
		AnimGraphAssetManager.ReleaseAssetRetain(InAsset);
	}
}
