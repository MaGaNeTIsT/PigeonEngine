#include <Editor/AnimationEditorCore/AnimGraph/AnimGraphDocument.h>
#include <Animation/Graph/AnimationStateMachine.h>

#if ENGINE_EDITOR_ONLY

#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Editor/AnimationEditorCore/AnimGraph/StateMachineDocument.h>
#include <Development/EditorLogManager.h>
#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{
	namespace
	{
		struct FJsonObjectArrayOwner
		{
			explicit FJsonObjectArrayOwner(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FJsonObjectArrayOwner()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
				Objects.Empty();
			}
			TArray<CJsonObject*>& Objects;
		};

		EString GetJsonString(CJsonObject& InObject, const EString& InFieldName)
		{
			EString Value;
			InObject.GetStringField(InFieldName, Value);
			return Value;
		}

		const CHAR* GetNodeTypeText(const EAnimGraphNodeType InType)
		{
			switch (InType)
			{
			case EAnimGraphNodeType::Sequence:	return "Sequence";
			case EAnimGraphNodeType::BlendList:	return "BlendList";
			case EAnimGraphNodeType::BlendSpace:	return "BlendSpace";
			case EAnimGraphNodeType::Layer:		return "Layer";
			case EAnimGraphNodeType::Additive:	return "Additive";
			case EAnimGraphNodeType::AimOffset:	return "AimOffset";
			case EAnimGraphNodeType::Output:		return "Output";
			case EAnimGraphNodeType::CachedPoseSave:	return "CachedPoseSave";
			case EAnimGraphNodeType::CachedPoseRestore:	return "CachedPoseRestore";
			case EAnimGraphNodeType::StateMachine:	return "StateMachine";
			case EAnimGraphNodeType::SubGraph:	return "SubGraph";
			case EAnimGraphNodeType::Slot:	return "Slot";
			case EAnimGraphNodeType::TwoBoneIK:	return "TwoBoneIK";
			case EAnimGraphNodeType::FABRIK:	return "FABRIK";
			case EAnimGraphNodeType::Curve:	return "Curve";
			case EAnimGraphNodeType::Retarget:	return "Retarget";
			case EAnimGraphNodeType::RetargetPose:	return "RetargetPose";
			case EAnimGraphNodeType::MotionMatching:	return "MotionMatching";
			default:							return "Sequence";
			}
		}

		BOOL32 DraftHasNode(const EAnimGraph& InGraph, const EString& InName)
		{
			for (INT32 NodeIndex = 0; NodeIndex < InGraph.Nodes.Num(); NodeIndex++)
			{
				if (InGraph.Nodes[NodeIndex].Name == InName)
				{
					return TRUE;
				}
			}
			return FALSE;
		}

		BOOL32 DraftHasParameter(const EAnimGraph& InGraph, const EString& InName)
		{
			for (INT32 ParameterIndex = 0; ParameterIndex < InGraph.Parameters.Num(); ParameterIndex++)
			{
				if (InGraph.Parameters[ParameterIndex].Name == InName)
				{
					return TRUE;
				}
			}
			return FALSE;
		}

		EString GetNodeBaseName(const EAnimGraphNodeType InType)
		{
			switch (InType)
			{
			case EAnimGraphNodeType::Sequence:	return EString("Sequence");
			case EAnimGraphNodeType::BlendList:	return EString("BlendList");
			case EAnimGraphNodeType::BlendSpace:	return EString("BlendSpace");
			case EAnimGraphNodeType::Layer:		return EString("Layer");
			case EAnimGraphNodeType::Additive:	return EString("Additive");
			case EAnimGraphNodeType::AimOffset:	return EString("AimOffset");
			case EAnimGraphNodeType::CachedPoseSave:	return EString("CachedPoseSave");
			case EAnimGraphNodeType::CachedPoseRestore:	return EString("CachedPoseRestore");
			case EAnimGraphNodeType::StateMachine:	return EString("StateMachine");
			case EAnimGraphNodeType::SubGraph:	return EString("SubGraph");
			case EAnimGraphNodeType::Slot:	return EString("Slot");
			case EAnimGraphNodeType::TwoBoneIK:	return EString("TwoBoneIK");
			case EAnimGraphNodeType::FABRIK:	return EString("Fabrik");
			case EAnimGraphNodeType::Curve:	return EString("Curve");
			case EAnimGraphNodeType::Retarget:	return EString("Retarget");
			case EAnimGraphNodeType::RetargetPose:	return EString("RetargetPose");
			case EAnimGraphNodeType::MotionMatching:	return EString("MotionMatching");
			default:							return EString("Node");
			}
		}
	}

	BOOL32 FAnimGraphDocument::RebuildEmbeddedDocuments()
	{
		m_bSyncingEmbedded = TRUE;
		m_SubGraphDocuments.Empty();
		m_StateMachineDocuments.Empty();

		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			m_bSyncingEmbedded = FALSE;
			return TRUE;
		}
		auto OnChanged = [this]() -> void
		{
			OnEmbeddedDocumentChanged();
		};

		TArray<CJsonObject*> SubGraphObjects;
		Root.GetObjectArrayField(PE_TEXT("SubGraphs"), SubGraphObjects);
		{
			FJsonObjectArrayOwner Owner(SubGraphObjects);
			for (INT32 Index = 0; Index < SubGraphObjects.Num(); Index++)
			{
				CJsonObject* SubGraphObject = SubGraphObjects[Index];
				if (!SubGraphObject)
				{
					continue;
				}
				const EString SubGraphName = GetJsonString(*SubGraphObject, PE_TEXT("Name"));
				TUniquePtr<FAnimGraphDocument> Document = EMemory::MakeUnique<FAnimGraphDocument>();
				EString Error;
				if ((!Document) || (!Document->InitializeEmbedded(SubGraphName
					, SubGraphObject->ToString(), OnChanged, Error)))
				{
					m_bSyncingEmbedded = FALSE;
					return FALSE;
				}
				m_SubGraphDocuments.Add(static_cast<TUniquePtr<FAnimGraphDocument>&&>(Document));
			}
		}

		TArray<CJsonObject*> MachineObjects;
		Root.GetObjectArrayField(PE_TEXT("StateMachines"), MachineObjects);
		{
			FJsonObjectArrayOwner Owner(MachineObjects);
			for (INT32 Index = 0; Index < MachineObjects.Num(); Index++)
			{
				CJsonObject* MachineObject = MachineObjects[Index];
				if (!MachineObject)
				{
					continue;
				}
				const EString MachineName = GetJsonString(*MachineObject, PE_TEXT("Name"));
				TUniquePtr<FStateMachineDocument> Document = EMemory::MakeUnique<FStateMachineDocument>();
				EString Error;
				if ((!Document) || (!Document->InitializeEmbedded(MachineName
					, MachineObject->ToString(), OnChanged, Error)))
				{
					m_bSyncingEmbedded = FALSE;
					return FALSE;
				}
				Document->SetOwnerGraphProvider([this]() -> const EAnimGraph* { return m_DraftGraph; }
					, [this]() -> UINT64 { return m_DraftRevision; });
				m_StateMachineDocuments.Add(static_cast<TUniquePtr<FStateMachineDocument>&&>(Document));
			}
		}

		m_bSyncingEmbedded = FALSE;
		return TRUE;
	}

	void FAnimGraphDocument::OnEmbeddedDocumentChanged()
	{
		if (m_bSyncingEmbedded != FALSE)
		{
			return;
		}
		m_bSyncingEmbedded = TRUE;
		EString Error;
		const EString Json = BuildSerializedJson();
		CommitDraftJson(Json, Error);
		m_bSyncingEmbedded = FALSE;
		if (m_OnChanged)
		{
			m_OnChanged();
		}
	}

	INT32 FAnimGraphDocument::GetSubGraphNum()const
	{
		return m_SubGraphDocuments.Num();
	}

	INT32 FAnimGraphDocument::GetStateMachineNum()const
	{
		return m_StateMachineDocuments.Num();
	}

	EString FAnimGraphDocument::GetSubGraphName(INT32 InIndex)const
	{
		if ((InIndex < 0) || (InIndex >= m_SubGraphDocuments.Num()) || (!m_SubGraphDocuments[InIndex]))
		{
			return EString();
		}
		return m_SubGraphDocuments[InIndex]->AssetName;
	}

	EString FAnimGraphDocument::GetStateMachineName(INT32 InIndex)const
	{
		if ((InIndex < 0) || (InIndex >= m_StateMachineDocuments.Num()) || (!m_StateMachineDocuments[InIndex]))
		{
			return EString();
		}
		return m_StateMachineDocuments[InIndex]->AssetName;
	}

	FAnimGraphDocument* FAnimGraphDocument::GetSubGraphDocument(const EString& InName)
	{
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			if ((m_SubGraphDocuments[Index]) && (m_SubGraphDocuments[Index]->AssetName == InName))
			{
				return m_SubGraphDocuments[Index].get();
			}
		}
		return nullptr;
	}

	FStateMachineDocument* FAnimGraphDocument::GetStateMachineDocument(const EString& InName)
	{
		for (INT32 Index = 0; Index < m_StateMachineDocuments.Num(); Index++)
		{
			if ((m_StateMachineDocuments[Index]) && (m_StateMachineDocuments[Index]->AssetName == InName))
			{
				return m_StateMachineDocuments[Index].get();
			}
		}
		return nullptr;
	}

	BOOL32 FAnimGraphDocument::AddSubGraph(EString& OutName, EString& OutError)
	{
		OutName = EString("SubGraph");
		INT32 Suffix = 1;
		while ((GetSubGraphDocument(OutName)) || (GetStateMachineDocument(OutName)))
		{
			OutName = EString("SubGraph") + ToString(Suffix++);
		}

		CJsonObject Root;
		Root.SetStringField(PE_TEXT("Name"), OutName);
		Root.SetStringField(PE_TEXT("Animation"), (m_DraftGraph ? m_DraftGraph->AnimationAssetName : EString()));
		CJsonObject* SequenceNode = new CJsonObject();
		SequenceNode->SetStringField(PE_TEXT("Name"), EString("Sequence"));
		SequenceNode->SetStringField(PE_TEXT("Type"), EString("Sequence"));
		SequenceNode->SetStringField(PE_TEXT("Clip"), EString());
		CJsonObject* OutputNode = new CJsonObject();
		OutputNode->SetStringField(PE_TEXT("Name"), EString("Output"));
		OutputNode->SetStringField(PE_TEXT("Type"), EString("Output"));
		TArray<EString> OutputInputs;
		OutputInputs.Add(EString("Sequence"));
		OutputNode->SetStringArrayField(PE_TEXT("Inputs"), OutputInputs);
		TArray<CJsonObject*> Nodes;
		Nodes.Add(SequenceNode);
		Nodes.Add(OutputNode);
		{
			FJsonObjectArrayOwner Owner(Nodes);
			Root.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}
		Root.SetStringField(PE_TEXT("Output"), EString("Output"));

		TUniquePtr<FAnimGraphDocument> Document = EMemory::MakeUnique<FAnimGraphDocument>();
		EString Error;
		m_bSyncingEmbedded = TRUE;
		const BOOL32 bInitialized = ((Document) && (Document->InitializeEmbedded(OutName
			, Root.ToString(), [this]() -> void { OnEmbeddedDocumentChanged(); }, Error)));
		m_bSyncingEmbedded = FALSE;
		if (!bInitialized)
		{
			OutError = Error;
			return FALSE;
		}
		m_SubGraphDocuments.Add(static_cast<TUniquePtr<FAnimGraphDocument>&&>(Document));
		OnEmbeddedDocumentChanged();
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::AddStateMachine(EString& OutName, EString& OutError)
	{
		OutName = EString("StateMachine");
		INT32 Suffix = 1;
		while ((GetSubGraphDocument(OutName)) || (GetStateMachineDocument(OutName)))
		{
			OutName = EString("StateMachine") + ToString(Suffix++);
		}

		CJsonObject Root;
		Root.SetStringField(PE_TEXT("Name"), OutName);
		TArray<CJsonObject*> Parameters;
		{
			FJsonObjectArrayOwner Owner(Parameters);
			Root.SetObjectArrayField(PE_TEXT("Parameters"), Parameters);
		}
		CJsonObject* IdleState = new CJsonObject();
		IdleState->SetStringField(PE_TEXT("Name"), EString("Idle"));
		IdleState->SetStringField(PE_TEXT("Clip"), EString("Idle"));
		TArray<CJsonObject*> States;
		States.Add(IdleState);
		{
			FJsonObjectArrayOwner Owner(States);
			Root.SetObjectArrayField(PE_TEXT("States"), States);
		}
		TArray<CJsonObject*> Transitions;
		{
			FJsonObjectArrayOwner Owner(Transitions);
			Root.SetObjectArrayField(PE_TEXT("Transitions"), Transitions);
		}
		Root.SetStringField(PE_TEXT("Entry"), EString("Idle"));

		TUniquePtr<FStateMachineDocument> Document = EMemory::MakeUnique<FStateMachineDocument>();
		EString Error;
		m_bSyncingEmbedded = TRUE;
		const BOOL32 bInitialized = ((Document) && (Document->InitializeEmbedded(OutName
			, Root.ToString(), [this]() -> void { OnEmbeddedDocumentChanged(); }, Error)));
		m_bSyncingEmbedded = FALSE;
		if (!bInitialized)
		{
			OutError = Error;
			return FALSE;
		}
		Document->SetOwnerGraphProvider([this]() -> const EAnimGraph* { return m_DraftGraph; }
			, [this]() -> UINT64 { return m_DraftRevision; });
		m_StateMachineDocuments.Add(static_cast<TUniquePtr<FStateMachineDocument>&&>(Document));
		OnEmbeddedDocumentChanged();
		return TRUE;
	}

	INT32 FAnimGraphDocument::GetSubGraphUsageCount(const EString& InName)const
	{
		INT32 Count = 0;
		const EAnimGraph* Graph = m_DraftGraph;
		if (Graph)
		{
			for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
			{
				if ((Graph->Nodes[NodeIndex].Type == EAnimGraphNodeType::SubGraph)
					&& (Graph->Nodes[NodeIndex].SubGraphAssetName == InName))
				{
					Count++;
				}
			}
		}
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			const EAnimGraph* SubGraph = (m_SubGraphDocuments[Index] ? m_SubGraphDocuments[Index]->GetDraftGraph() : nullptr);
			if (!SubGraph)
			{
				continue;
			}
			for (INT32 NodeIndex = 0; NodeIndex < SubGraph->Nodes.Num(); NodeIndex++)
			{
				if ((SubGraph->Nodes[NodeIndex].Type == EAnimGraphNodeType::SubGraph)
					&& (SubGraph->Nodes[NodeIndex].SubGraphAssetName == InName))
				{
					Count++;
				}
			}
		}
		for (INT32 Index = 0; Index < m_StateMachineDocuments.Num(); Index++)
		{
			const EAnimStateMachine* Machine = (m_StateMachineDocuments[Index]
				? m_StateMachineDocuments[Index]->GetDraftMachine() : nullptr);
			if (!Machine)
			{
				continue;
			}
			for (INT32 StateIndex = 0; StateIndex < Machine->States.Num(); StateIndex++)
			{
				if (Machine->States[StateIndex].AnimGraphName == InName)
				{
					Count++;
				}
			}
		}
		return Count;
	}

	INT32 FAnimGraphDocument::GetStateMachineUsageCount(const EString& InName)const
	{
		INT32 Count = 0;
		const EAnimGraph* Graph = m_DraftGraph;
		if (Graph)
		{
			for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
			{
				if ((Graph->Nodes[NodeIndex].Type == EAnimGraphNodeType::StateMachine)
					&& (Graph->Nodes[NodeIndex].StateMachineAssetName == InName))
				{
					Count++;
				}
			}
		}
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			const EAnimGraph* SubGraph = (m_SubGraphDocuments[Index] ? m_SubGraphDocuments[Index]->GetDraftGraph() : nullptr);
			if (!SubGraph)
			{
				continue;
			}
			for (INT32 NodeIndex = 0; NodeIndex < SubGraph->Nodes.Num(); NodeIndex++)
			{
				if ((SubGraph->Nodes[NodeIndex].Type == EAnimGraphNodeType::StateMachine)
					&& (SubGraph->Nodes[NodeIndex].StateMachineAssetName == InName))
				{
					Count++;
				}
			}
		}
		return Count;
	}

	BOOL32 FAnimGraphDocument::DeleteSubGraph(const EString& InName, EString& OutError)
	{
		const INT32 UsageCount = GetSubGraphUsageCount(InName);
		if (UsageCount > 0)
		{
			OutError = EString("SubGraph is still referenced by ") + ToString(UsageCount) + EString(" node/state(s): ") + InName;
			return FALSE;
		}
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			if ((m_SubGraphDocuments[Index]) && (m_SubGraphDocuments[Index]->AssetName == InName))
			{
				m_SubGraphDocuments.RemoveAt(Index);
				OnEmbeddedDocumentChanged();
				return TRUE;
			}
		}
		OutError = EString("SubGraph was not found: ") + InName;
		return FALSE;
	}

	BOOL32 FAnimGraphDocument::DeleteStateMachine(const EString& InName, EString& OutError)
	{
		const INT32 UsageCount = GetStateMachineUsageCount(InName);
		if (UsageCount > 0)
		{
			OutError = EString("StateMachine is still referenced by ") + ToString(UsageCount) + EString(" node(s): ") + InName;
			return FALSE;
		}
		for (INT32 Index = 0; Index < m_StateMachineDocuments.Num(); Index++)
		{
			if ((m_StateMachineDocuments[Index]) && (m_StateMachineDocuments[Index]->AssetName == InName))
			{
				m_StateMachineDocuments.RemoveAt(Index);
				OnEmbeddedDocumentChanged();
				return TRUE;
			}
		}
		OutError = EString("StateMachine was not found: ") + InName;
		return FALSE;
	}

	BOOL32 FAnimGraphDocument::RenameSubGraph(const EString& InOldName, const EString& InNewName, EString& OutError)
	{
		if (InNewName.Length() <= 0u)
		{
			OutError = EString("SubGraph name cannot be empty.");
			return FALSE;
		}
		if (GetSubGraphDocument(InNewName))
		{
			OutError = EString("SubGraph name already exists: ") + InNewName;
			return FALSE;
		}
		FAnimGraphDocument* Document = GetSubGraphDocument(InOldName);
		if (!Document)
		{
			OutError = EString("SubGraph was not found: ") + InOldName;
			return FALSE;
		}
		CJsonObject SubGraphJson(Document->BuildSerializedJson());
		SubGraphJson.SetStringField(PE_TEXT("Name"), InNewName);
		EString Error;
		if (!Document->CommitSourceText(SubGraphJson.ToString(), Error))
		{
			OutError = Error;
			return FALSE;
		}
		Document->AssetName = InNewName;
		Document->DisplayName = InNewName;

		CJsonObject Root(BuildSerializedJson());
		TArray<CJsonObject*> Nodes;
		Root.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		{
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 Index = 0; Index < Nodes.Num(); Index++)
			{
				if ((Nodes[Index]) && (GetJsonString(*Nodes[Index], PE_TEXT("Type")) == EString("SubGraph"))
					&& (GetJsonString(*Nodes[Index], PE_TEXT("SubGraph")) == InOldName))
				{
					Nodes[Index]->SetStringField(PE_TEXT("SubGraph"), InNewName);
				}
			}
			Root.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}
		if (!CommitDraftJson(Root.ToString(), Error))
		{
			OutError = Error;
			return FALSE;
		}
		// State graph references live in inline machine documents; rewrite them while the
		// parent composition is paused.
		m_bSyncingEmbedded = TRUE;
		for (INT32 MachineIndex = 0; MachineIndex < m_StateMachineDocuments.Num(); MachineIndex++)
		{
			if (!m_StateMachineDocuments[MachineIndex])
			{
				continue;
			}
			CJsonObject MachineJson(m_StateMachineDocuments[MachineIndex]->BuildSerializedJson());
			TArray<CJsonObject*> States;
			MachineJson.GetObjectArrayField(PE_TEXT("States"), States);
			FJsonObjectArrayOwner StateOwner(States);
			BOOL32 bChanged = FALSE;
			for (INT32 StateIndex = 0; StateIndex < States.Num(); StateIndex++)
			{
				if ((States[StateIndex]) && (GetJsonString(*States[StateIndex], PE_TEXT("Graph")) == InOldName))
				{
					States[StateIndex]->SetStringField(PE_TEXT("Graph"), InNewName);
					bChanged = TRUE;
				}
			}
			if (bChanged != FALSE)
			{
				MachineJson.SetObjectArrayField(PE_TEXT("States"), States);
				EString StateError;
				m_StateMachineDocuments[MachineIndex]->CommitSourceText(MachineJson.ToString(), StateError);
			}
		}
		m_bSyncingEmbedded = FALSE;
		OnEmbeddedDocumentChanged();
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::RenameStateMachine(const EString& InOldName, const EString& InNewName, EString& OutError)
	{
		if (InNewName.Length() <= 0u)
		{
			OutError = EString("StateMachine name cannot be empty.");
			return FALSE;
		}
		if (GetStateMachineDocument(InNewName))
		{
			OutError = EString("StateMachine name already exists: ") + InNewName;
			return FALSE;
		}
		FStateMachineDocument* Document = GetStateMachineDocument(InOldName);
		if (!Document)
		{
			OutError = EString("StateMachine was not found: ") + InOldName;
			return FALSE;
		}
		CJsonObject MachineJson(Document->BuildSerializedJson());
		MachineJson.SetStringField(PE_TEXT("Name"), InNewName);
		EString Error;
		if (!Document->CommitSourceText(MachineJson.ToString(), Error))
		{
			OutError = Error;
			return FALSE;
		}
		Document->AssetName = InNewName;
		Document->DisplayName = InNewName;

		CJsonObject Root(BuildSerializedJson());
		TArray<CJsonObject*> Nodes;
		Root.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		{
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 Index = 0; Index < Nodes.Num(); Index++)
			{
				if ((Nodes[Index]) && (GetJsonString(*Nodes[Index], PE_TEXT("Type")) == EString("StateMachine"))
					&& (GetJsonString(*Nodes[Index], PE_TEXT("StateMachine")) == InOldName))
				{
					Nodes[Index]->SetStringField(PE_TEXT("StateMachine"), InNewName);
				}
			}
			Root.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}
		if (!CommitDraftJson(Root.ToString(), Error))
		{
			OutError = Error;
			return FALSE;
		}
		// StateMachine nodes inside inline SubGraphs may also reference this machine.
		m_bSyncingEmbedded = TRUE;
		for (INT32 SubGraphIndex = 0; SubGraphIndex < m_SubGraphDocuments.Num(); SubGraphIndex++)
		{
			if (!m_SubGraphDocuments[SubGraphIndex])
			{
				continue;
			}
			CJsonObject SubGraphJson(m_SubGraphDocuments[SubGraphIndex]->BuildSerializedJson());
			TArray<CJsonObject*> InlineNodes;
			SubGraphJson.GetObjectArrayField(PE_TEXT("Nodes"), InlineNodes);
			FJsonObjectArrayOwner NodeOwner(InlineNodes);
			BOOL32 bChanged = FALSE;
			for (INT32 NodeIndex = 0; NodeIndex < InlineNodes.Num(); NodeIndex++)
			{
				if ((InlineNodes[NodeIndex]) && (GetJsonString(*InlineNodes[NodeIndex], PE_TEXT("Type")) == EString("StateMachine"))
					&& (GetJsonString(*InlineNodes[NodeIndex], PE_TEXT("StateMachine")) == InOldName))
				{
					InlineNodes[NodeIndex]->SetStringField(PE_TEXT("StateMachine"), InNewName);
					bChanged = TRUE;
				}
			}
			if (bChanged != FALSE)
			{
				SubGraphJson.SetObjectArrayField(PE_TEXT("Nodes"), InlineNodes);
				EString NodeError;
				m_SubGraphDocuments[SubGraphIndex]->CommitSourceText(SubGraphJson.ToString(), NodeError);
			}
		}
		m_bSyncingEmbedded = FALSE;
		OnEmbeddedDocumentChanged();
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::CreateInlineStateMachineForNode(const EString& InNodeName
		, EString& OutMachineName, EString& OutError)
	{
		if (!m_DraftGraph)
		{
			OutError = EString("AnimGraph draft is not parsed.");
			return FALSE;
		}
		const INT32 NodeIndex = m_DraftGraph->FindNode(InNodeName);
		if ((NodeIndex < 0) || (NodeIndex >= m_DraftGraph->Nodes.Num())
			|| (m_DraftGraph->Nodes[NodeIndex].Type != EAnimGraphNodeType::StateMachine))
		{
			OutError = EString("StateMachine node was not found: ") + InNodeName;
			return FALSE;
		}
		OutMachineName = InNodeName + EString("Machine");
		INT32 Suffix = 1;
		while (GetStateMachineDocument(OutMachineName))
		{
			OutMachineName = InNodeName + EString("Machine") + ToString(Suffix++);
		}
		if (!AddStateMachine(OutMachineName, OutError))
		{
			return FALSE;
		}
		if (!SetNodeFieldString(InNodeName, EString("StateMachine"), OutMachineName, OutError))
		{
			EString CleanupError;
			(void)DeleteStateMachine(OutMachineName, CleanupError);
			return FALSE;
		}
		return TRUE;
	}

	FAnimGraphDocument::~FAnimGraphDocument()
	{
		if (m_ValidatedPreviewGraph)
		{
			delete m_ValidatedPreviewGraph;
			m_ValidatedPreviewGraph = nullptr;
		}
		ReleaseDraftGraph();
		for (INT32 Index = 0; Index < m_RetiredDraftGraphs.Num(); Index++)
		{
			delete m_RetiredDraftGraphs[Index];
		}
		m_RetiredDraftGraphs.Empty();
	}

	void FAnimGraphDocument::BeginFrame()
	{
		for (INT32 Index = 0; Index < m_RetiredDraftGraphs.Num(); Index++)
		{
			delete m_RetiredDraftGraphs[Index];
		}
		m_RetiredDraftGraphs.Empty();
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			if (m_SubGraphDocuments[Index])
			{
				m_SubGraphDocuments[Index]->BeginFrame();
			}
		}
		for (INT32 Index = 0; Index < m_StateMachineDocuments.Num(); Index++)
		{
			if (m_StateMachineDocuments[Index])
			{
				m_StateMachineDocuments[Index]->BeginFrame();
			}
		}
	}

	BOOL32 FAnimGraphDocument::Initialize(const EString& InAssetPath, const EString& InAssetName
		, const EAnimGraphAsset* InAsset, EString& OutError)
	{
		OutError = EString();
		if ((!InAsset) || (!InAsset->GetStoragedResource()))
		{
			OutError = EString("AnimGraph asset has no resource.");
			return FALSE;
		}
		m_GraphAsset = InAsset;
		PublishedAsset = InAsset;
		Kind = EAnimationDocumentKind::ANIM_GRAPH;
		AssetPath = InAssetPath;
		AssetDirectory = InAsset->GetAssetPath();
		AssetName = InAssetName;
		DisplayName = InAssetName;
		DraftJson = InAsset->GetStoragedResource()->SourceJson;
		BaselineJson = DraftJson;
		AppliedJson = DraftJson;
		LoadNodePositions();
		if (!CommitDraftJson(DraftJson, OutError))
		{
			return FALSE;
		}
		if (!RebuildEmbeddedDocuments())
		{
			return FALSE;
		}
		Selection.Clear();
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::InitializeEmbedded(const EString& InDocumentName, const EString& InJsonText
		, const TFunction<void()>& InOnChanged, EString& OutError)
	{
		OutError = EString();
		m_bEmbedded = TRUE;
		m_OnChanged = InOnChanged;
		m_GraphAsset = nullptr;
		Kind = EAnimationDocumentKind::ANIM_GRAPH;
		AssetPath = EString();
		AssetDirectory = EString();
		AssetName = InDocumentName;
		DisplayName = InDocumentName;
		PublishedAsset = nullptr;
		DraftJson = InJsonText;
		BaselineJson = InJsonText;
		AppliedJson = InJsonText;
		LastError = EString();
		LoadNodePositions();
		if (!CommitDraftJson(DraftJson, OutError))
		{
			return FALSE;
		}
		Selection.Clear();
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::IsEmbedded()const
	{
		return m_bEmbedded;
	}

	EAnimGraph* FAnimGraphDocument::GetDraftGraph()const
	{
		return m_DraftGraph;
	}

	const EAnimGraphAsset* FAnimGraphDocument::GetGraphAsset()const
	{
		return m_GraphAsset;
	}

	BOOL32 FAnimGraphDocument::IsDraftValid()const
	{
		return m_bDraftValid;
	}

	UINT64 FAnimGraphDocument::GetDraftRevision()const
	{
		return m_DraftRevision;
	}

	const EAnimGraph* FAnimGraphDocument::GetValidatedPreviewGraph()const
	{
		if (m_bDraftValid == FALSE)
		{
			return nullptr;
		}
		if (!m_ValidatedPreviewGraph)
		{
			EString Error;
			m_ValidatedPreviewGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(
				DraftJson, Error, TRUE);
		}
		return m_ValidatedPreviewGraph;
	}

	EString FAnimGraphDocument::ComposeEmbeddedJson()const
	{
		return BuildSerializedJson();
	}

	EString FAnimGraphDocument::BuildSerializedJson()const
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			return DraftJson;
		}
		WriteNodePositionsToJson(Root);

		TArray<CJsonObject*> SubGraphObjects;
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			if ((m_SubGraphDocuments[Index]) && (!m_SubGraphDocuments[Index]->IsEmbedded() ? FALSE : TRUE))
			{
				SubGraphObjects.Add(new CJsonObject(m_SubGraphDocuments[Index]->BuildSerializedJson()));
			}
		}
		{
			FJsonObjectArrayOwner Owner(SubGraphObjects);
			Root.SetObjectArrayField(PE_TEXT("SubGraphs"), SubGraphObjects);
		}

		TArray<CJsonObject*> MachineObjects;
		for (INT32 Index = 0; Index < m_StateMachineDocuments.Num(); Index++)
		{
			if (m_StateMachineDocuments[Index])
			{
				MachineObjects.Add(new CJsonObject(m_StateMachineDocuments[Index]->BuildSerializedJson()));
			}
		}
		{
			FJsonObjectArrayOwner Owner(MachineObjects);
			Root.SetObjectArrayField(PE_TEXT("StateMachines"), MachineObjects);
		}
		return Root.ToString();
	}

	BOOL32 FAnimGraphDocument::CommitSourceText(const EString& InJsonText, EString& OutError)
	{
		if (!CommitDraftJson(InJsonText, OutError))
		{
			return FALSE;
		}
		LoadNodePositions();
		return RebuildEmbeddedDocuments();
	}

	BOOL32 FAnimGraphDocument::CommitDraftJson(const EString& InJsonText, EString& OutError)
	{
		OutError = EString();
		EString ParseError;
		EAnimGraph* LooseGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(
			InJsonText, ParseError, FALSE);
		if (!LooseGraph)
		{
			OutError = ParseError;
			LastError = OutError;
			return FALSE;
		}

		if (m_DraftGraph)
		{
			// Keep the previous draft alive until the next BeginFrame; the panel may still
			// hold node pointers from an earlier widget in the same ImGui pass.
			m_RetiredDraftGraphs.Add(m_DraftGraph);
		}
		m_DraftGraph = LooseGraph;
		DraftJson = InJsonText;
		m_DependencyIssues.Empty();
		m_DraftRevision += 1u;
		if (m_ValidatedPreviewGraph)
		{
			delete m_ValidatedPreviewGraph;
			m_ValidatedPreviewGraph = nullptr;
		}
		RebuildValidatedGraph(OutError);
		LastError = ((m_bDraftValid != FALSE) ? EString() : OutError);
		RebuildDiagnostics();
		if ((m_bEmbedded != FALSE) && (!m_bSyncingEmbedded) && (m_OnChanged))
		{
			m_OnChanged();
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::RebuildValidatedGraph(EString& OutError)
	{
		m_bDraftValid = FALSE;
		m_ValidationError = EString();
		EString Error;
		EAnimGraph* Validated = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(
			DraftJson, Error, TRUE);
		if (!Validated)
		{
			m_ValidationError = Error;
			OutError = Error;
			return FALSE;
		}
		delete Validated;
		m_bDraftValid = TRUE;
		return TRUE;
	}

	void FAnimGraphDocument::ReleaseDraftGraph()
	{
		if (m_DraftGraph)
		{
			delete m_DraftGraph;
			m_DraftGraph = nullptr;
		}
	}

	BOOL32 FAnimGraphDocument::MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError)
	{
		CJsonObject Root(BuildSerializedJson());
		if (!Root.IsValid())
		{
			OutError = EString("AnimGraph JSON cannot be parsed.");
			LastError = OutError;
			return FALSE;
		}
		InMutator(Root);
		return CommitDraftJson(Root.ToString(), OutError);
	}

	BOOL32 FAnimGraphDocument::AddNode(EAnimGraphNodeType InType, const ImVec2& InPosition
		, EString& OutNodeName, EString& OutError)
	{
		if (InType == EAnimGraphNodeType::Output)
		{
			OutError = EString("An AnimGraph has exactly one Output node.");
			return FALSE;
		}
		if (!m_DraftGraph)
		{
			OutError = EString("AnimGraph draft is not parsed.");
			return FALSE;
		}

		const EString BaseName = GetNodeBaseName(InType);
		OutNodeName = MakeUniqueNodeName(BaseName);
		const EString CurrentSource = GetOutputSourceName();
		return MutateJson([this, InType, &InPosition, &OutNodeName, &CurrentSource](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			CJsonObject* NewNode = new CJsonObject();
			NewNode->SetStringField(PE_TEXT("Name"), OutNodeName);
			NewNode->SetStringField(PE_TEXT("Type"), EString(GetNodeTypeText(InType)));
			NewNode->SetFloatField(PE_TEXT("NodeX"), InPosition.x);
			NewNode->SetFloatField(PE_TEXT("NodeY"), InPosition.y);

			TArray<EString> Inputs;
			switch (InType)
			{
			case EAnimGraphNodeType::BlendList:
				NewNode->SetFloatField(PE_TEXT("Weight"), 1.0f);
				NewNode->SetBoolField(PE_TEXT("Inertialization"), FALSE);
				NewNode->SetFloatField(PE_TEXT("BlendTime"), 0.2f);
				Inputs.Add(EString());
				Inputs.Add(EString());
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::Layer:
				NewNode->SetStringField(PE_TEXT("Clip"), EString());
				NewNode->SetFloatField(PE_TEXT("Weight"), 1.0f);
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::Additive:
				NewNode->SetStringField(PE_TEXT("Clip"), EString());
				NewNode->SetStringField(PE_TEXT("Reference"), EString());
				NewNode->SetBoolField(PE_TEXT("SyncReference"), FALSE);
				NewNode->SetFloatField(PE_TEXT("Weight"), 1.0f);
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::AimOffset:
				NewNode->SetStringField(PE_TEXT("Bone"), EString());
				NewNode->SetIntField(PE_TEXT("ChainLength"), 2);
				NewNode->SetFloatField(PE_TEXT("Yaw"), 0.0f);
				NewNode->SetFloatField(PE_TEXT("Pitch"), 0.0f);
				NewNode->SetFloatField(PE_TEXT("Weight"), 1.0f);
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::Sequence:
				NewNode->SetStringField(PE_TEXT("Clip"), EString());
				NewNode->SetStringField(PE_TEXT("Loop"), EString("Repeat"));
				NewNode->SetFloatField(PE_TEXT("Rate"), 1.0f);
				break;
			case EAnimGraphNodeType::BlendSpace:
				NewNode->SetStringField(PE_TEXT("BlendSpace"), EString());
				NewNode->SetFloatField(PE_TEXT("X"), 0.0f);
				NewNode->SetFloatField(PE_TEXT("Y"), 0.0f);
				break;
			case EAnimGraphNodeType::CachedPoseSave:
				NewNode->SetStringField(PE_TEXT("Cache"), OutNodeName);
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::CachedPoseRestore:
				NewNode->SetStringField(PE_TEXT("Cache"), OutNodeName);
				break;
			case EAnimGraphNodeType::StateMachine:
				NewNode->SetStringField(PE_TEXT("StateMachine"), EString());
				break;
			case EAnimGraphNodeType::SubGraph:
				NewNode->SetStringField(PE_TEXT("SubGraph"), EString());
				break;
			case EAnimGraphNodeType::Slot:
				NewNode->SetStringField(PE_TEXT("Slot"), EString());
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::TwoBoneIK:
				NewNode->SetFloatField(PE_TEXT("Weight"), 1.0f);
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::FABRIK:
				NewNode->SetStringField(PE_TEXT("Bone"), EString());
				NewNode->SetIntField(PE_TEXT("ChainLength"), 4);
				NewNode->SetIntField(PE_TEXT("Iterations"), 8);
				NewNode->SetFloatField(PE_TEXT("Tolerance"), 1.0f);
				NewNode->SetFloatField(PE_TEXT("Weight"), 1.0f);
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::Curve:
				NewNode->SetStringField(PE_TEXT("Curve"), EString());
				NewNode->SetStringField(PE_TEXT("Mode"), EString("Sample"));
				NewNode->SetFloatField(PE_TEXT("Scale"), 1.0f);
				NewNode->SetFloatField(PE_TEXT("Offset"), 0.0f);
				Inputs.Add(CurrentSource);
				NewNode->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				break;
			case EAnimGraphNodeType::Retarget:
				NewNode->SetStringField(PE_TEXT("Clip"), EString());
				NewNode->SetStringField(PE_TEXT("Retarget"), EString());
				NewNode->SetStringField(PE_TEXT("SourceSkeleton"), EString());
				NewNode->SetStringField(PE_TEXT("SourceAnimation"), EString());
				NewNode->SetStringField(PE_TEXT("Loop"), EString("Repeat"));
				NewNode->SetFloatField(PE_TEXT("Rate"), 1.0f);
				break;
			case EAnimGraphNodeType::RetargetPose:
				NewNode->SetStringField(PE_TEXT("Retarget"), EString());
				NewNode->SetStringField(PE_TEXT("SourceSkeleton"), EString());
				break;
			case EAnimGraphNodeType::MotionMatching:
				NewNode->SetStringField(PE_TEXT("MotionDatabase"), EString());
				NewNode->SetFloatField(PE_TEXT("BlendTime"), 0.2f);
				NewNode->SetFloatField(PE_TEXT("SearchInterval"), 0.1f);
				NewNode->SetBoolField(PE_TEXT("DebugLog"), FALSE);
				break;
			default:
				break;
			}

			Nodes.Add(NewNode);
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::DeleteNode(const EString& InNodeName, EString& OutError)
	{
		if (!m_DraftGraph)
		{
			OutError = EString("AnimGraph draft is not parsed.");
			return FALSE;
		}
		for (INT32 NodeIndex = 0; NodeIndex < m_DraftGraph->Nodes.Num(); NodeIndex++)
		{
			if ((m_DraftGraph->Nodes[NodeIndex].Name == InNodeName)
				&& (m_DraftGraph->Nodes[NodeIndex].Type == EAnimGraphNodeType::Output))
			{
				OutError = EString("The Output node cannot be deleted.");
				return FALSE;
			}
		}

		BOOL32 bDeleted = FALSE;
		if (!MutateJson([&InNodeName, &bDeleted](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			EString FallbackInput;
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					TArray<EString> Inputs;
					Nodes[NodeIndex]->GetStringArrayField(PE_TEXT("Inputs"), Inputs);
					if (Inputs.Num() > 0)
					{
						FallbackInput = Inputs[0];
					}
					delete Nodes[NodeIndex];
					Nodes.RemoveAt(NodeIndex);
					bDeleted = TRUE;
					break;
				}
			}
			if (!bDeleted)
			{
				return;
			}
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (!Nodes[NodeIndex])
				{
					continue;
				}
				TArray<EString> Inputs;
				if (!Nodes[NodeIndex]->GetStringArrayField(PE_TEXT("Inputs"), Inputs))
				{
					continue;
				}
				TArray<FLOAT> InputWeights;
				TArray<EString> InputParameters;
				const BOOL32 bHasWeights = Nodes[NodeIndex]->GetFloatArrayField(
					PE_TEXT("InputWeights"), InputWeights);
				const BOOL32 bHasParameters = Nodes[NodeIndex]->GetStringArrayField(
					PE_TEXT("InputWeightParameters"), InputParameters);
				const BOOL32 bNInputBlend = ((bHasWeights != FALSE) || (bHasParameters != FALSE)) ? TRUE : FALSE;
				for (INT32 InputIndex = Inputs.Num() - 1; InputIndex >= 0; InputIndex--)
				{
					if (Inputs[InputIndex] != InNodeName)
					{
						continue;
					}
					if (bNInputBlend != FALSE)
					{
						// Keep the three arrays aligned; a resulting 1-input stack is invalid and
						// surfaces through validation instead of silently duplicating an input.
						Inputs.RemoveAt(InputIndex);
						if (InputIndex < InputWeights.Num())
						{
							InputWeights.RemoveAt(InputIndex);
						}
						if (InputIndex < InputParameters.Num())
						{
							InputParameters.RemoveAt(InputIndex);
						}
					}
					else
					{
						Inputs[InputIndex] = FallbackInput;
					}
				}
				Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
				if (bHasWeights != FALSE)
				{
					Nodes[NodeIndex]->SetFloatArrayField(PE_TEXT("InputWeights"), InputWeights);
				}
				if (bHasParameters != FALSE)
				{
					Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("InputWeightParameters"), InputParameters);
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);		}, OutError))
		{
			return FALSE;
		}
		if (!bDeleted)
		{
			OutError = EString("AnimGraph node was not found: ") + InNodeName;
			return FALSE;
		}
		NodePositions.Remove(InNodeName);
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::RenameNode(const EString& InOldName, const EString& InNewName, EString& OutError)
	{
		if ((InNewName.Length() <= 0u) || (InOldName == InNewName))
		{
			OutError = EString("AnimGraph node name is empty or unchanged.");
			return FALSE;
		}
		if ((m_DraftGraph) && (DraftHasNode(*m_DraftGraph, InNewName) != FALSE))
		{
			OutError = EString("AnimGraph node name already exists: ") + InNewName;
			return FALSE;
		}
		if (!MutateJson([&InOldName, &InNewName](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (!Nodes[NodeIndex])
				{
					continue;
				}
				if (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InOldName)
				{
					Nodes[NodeIndex]->SetStringField(PE_TEXT("Name"), InNewName);
				}
				TArray<EString> Inputs;
				if (Nodes[NodeIndex]->GetStringArrayField(PE_TEXT("Inputs"), Inputs))
				{
					BOOL32 bChanged = FALSE;
					for (INT32 InputIndex = 0; InputIndex < Inputs.Num(); InputIndex++)
					{
						if (Inputs[InputIndex] == InOldName)
						{
							Inputs[InputIndex] = InNewName;
							bChanged = TRUE;
						}
					}
					if (bChanged != FALSE)
					{
						Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("Inputs"), Inputs);
					}
				}
			}
			if (GetJsonString(InRoot, PE_TEXT("Output")) == InOldName)
			{
				InRoot.SetStringField(PE_TEXT("Output"), InNewName);
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError))
		{
			return FALSE;
		}
		const ImVec2* Position = NodePositions.FindValueAsPtr(InOldName);
		if (Position)
		{
			const ImVec2 Saved = *Position;
			NodePositions.Remove(InOldName);
			NodePositions.Add(InNewName, Saved);
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::SetNodeInputs(const EString& InNodeName, const TArray<EString>& InInputs
		, EString& OutError)
	{
		BOOL32 bFound = FALSE;
		if (!MutateJson([&InNodeName, &InInputs, &bFound](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("Inputs"), InInputs);
					bFound = TRUE;
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError))
		{
			return FALSE;
		}
		if (!bFound)
		{
			OutError = EString("AnimGraph node was not found: ") + InNodeName;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::SetNodeBlendInputs(const EString& InNodeName
		, const TArray<EString>& InInputs, const TArray<FLOAT>& InWeights
		, const TArray<EString>& InWeightParameters, EString& OutError)
	{
		if ((InWeights.Num() > 0) && (InWeights.Num() != InInputs.Num()))
		{
			OutError = EString("BlendList weight count does not match its input count.");
			return FALSE;
		}
		if ((InWeightParameters.Num() > 0) && (InWeightParameters.Num() != InInputs.Num()))
		{
			OutError = EString("BlendList parameter count does not match its input count.");
			return FALSE;
		}
		BOOL32 bFound = FALSE;
		if (!MutateJson([&InNodeName, &InInputs, &InWeights, &InWeightParameters, &bFound](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("Inputs"), InInputs);
					Nodes[NodeIndex]->SetFloatArrayField(PE_TEXT("InputWeights"), InWeights);
					Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("InputWeightParameters"), InWeightParameters);
					bFound = TRUE;
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError))
		{
			return FALSE;
		}
		if (!bFound)
		{
			OutError = EString("AnimGraph node was not found: ") + InNodeName;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::SetNodeFieldString(const EString& InNodeName, const EString& InField
		, const EString& InValue, EString& OutError)
	{
		return MutateJson([&InNodeName, &InField, &InValue](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					Nodes[NodeIndex]->SetStringField(InField, InValue);
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::SetNodeFieldFloat(const EString& InNodeName, const EString& InField
		, FLOAT InValue, EString& OutError)
	{
		return MutateJson([&InNodeName, &InField, InValue](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					Nodes[NodeIndex]->SetFloatField(InField, InValue);
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::SetNodeFieldBool(const EString& InNodeName, const EString& InField
		, BOOL32 InValue, EString& OutError)
	{
		return MutateJson([&InNodeName, &InField, InValue](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					Nodes[NodeIndex]->SetBoolField(InField, (InValue != FALSE));
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::SetNodeFieldInt(const EString& InNodeName, const EString& InField
		, INT32 InValue, EString& OutError)
	{
		return MutateJson([&InNodeName, &InField, InValue](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					Nodes[NodeIndex]->SetIntField(InField, InValue);
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::SetNodeFieldStringArray(const EString& InNodeName, const EString& InField
		, const TArray<EString>& InValues, EString& OutError)
	{
		return MutateJson([&InNodeName, &InField, &InValues](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (Nodes[NodeIndex] && (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) == InNodeName))
				{
					Nodes[NodeIndex]->SetStringArrayField(InField, InValues);
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::SetNodeSubGraphParameterMap(const EString& InNodeName
		, const TArray<FAnimGraphSubGraphParameter>& InMappings, EString& OutError)
	{
		return MutateJson([this, &InNodeName, &InMappings](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner Owner(Nodes);
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (!Nodes[NodeIndex] || (GetJsonString(*Nodes[NodeIndex], PE_TEXT("Name")) != InNodeName))
				{
					continue;
				}
				// Declare missing parent parameters automatically so a newly established
				// mapping does not leave the graph invalid. Existing declarations are kept.
				const EString SubGraphName = GetJsonString(*Nodes[NodeIndex], PE_TEXT("SubGraph"));
				const EAnimGraph* ChildGraph = (m_DraftGraph ? m_DraftGraph->FindSubGraph(SubGraphName) : nullptr);
				if ((!ChildGraph) && (SubGraphName.Length() > 0u))
				{
					const EAnimGraphAsset* ChildAsset = nullptr;
					if ((EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(
						EBaseSettings::ENGINE_ANIM_GRAPH_PATH, SubGraphName, ChildAsset)) && (ChildAsset))
					{
						ChildGraph = ChildAsset->GetStoragedResource();
					}
				}
				TArray<CJsonObject*> Parameters;
				InRoot.GetObjectArrayField(PE_TEXT("Parameters"), Parameters);
				FJsonObjectArrayOwner ParameterOwner(Parameters);
				for (INT32 MappingIndex = 0; MappingIndex < InMappings.Num(); MappingIndex++)
				{
					const EString& ParentName = InMappings[MappingIndex].ParentName;
					if (ParentName.Length() <= 0u)
					{
						continue;
					}
					BOOL32 bParentExists = FALSE;
					for (INT32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ParameterIndex++)
					{
						if ((Parameters[ParameterIndex])
							&& (GetJsonString(*Parameters[ParameterIndex], PE_TEXT("Name")) == ParentName))
						{
							bParentExists = TRUE;
							break;
						}
					}
					if ((bParentExists) || (!ChildGraph))
					{
						continue;
					}
					const INT32 ChildParameterIndex = ChildGraph->FindParameter(InMappings[MappingIndex].ChildName);
					if ((ChildParameterIndex < 0) || (ChildParameterIndex >= ChildGraph->Parameters.Num()))
					{
						continue;
					}
					const FAnimParameterInit& ChildParameter = ChildGraph->Parameters[ChildParameterIndex];
					CJsonObject* ParentParameter = new CJsonObject();
					ParentParameter->SetStringField(PE_TEXT("Name"), ParentName);
					if (ChildParameter.Type == EAnimParameterValueType::Bool)
					{
						ParentParameter->SetStringField(PE_TEXT("Type"), EString("bool"));
						ParentParameter->SetBoolField(PE_TEXT("Default"), ChildParameter.DefaultBool);
					}
					else if (ChildParameter.Type == EAnimParameterValueType::Trigger)
					{
						ParentParameter->SetStringField(PE_TEXT("Type"), EString("trigger"));
					}
					else if (ChildParameter.Type == EAnimParameterValueType::Vector)
					{
						ParentParameter->SetStringField(PE_TEXT("Type"), EString("vector"));
						TArray<FLOAT> DefaultVector;
						DefaultVector.Add(ChildParameter.DefaultVector.x);
						DefaultVector.Add(ChildParameter.DefaultVector.y);
						DefaultVector.Add(ChildParameter.DefaultVector.z);
						ParentParameter->SetFloatArrayField(PE_TEXT("Default"), DefaultVector);
					}
					else if (ChildParameter.Type == EAnimParameterValueType::Enum)
					{
						ParentParameter->SetStringField(PE_TEXT("Type"), EString("enum"));
						ParentParameter->SetIntField(PE_TEXT("Default"), ChildParameter.DefaultEnum);
					}
					else
					{
						ParentParameter->SetStringField(PE_TEXT("Type"), EString("float"));
						ParentParameter->SetFloatField(PE_TEXT("Default"), ChildParameter.DefaultFloat);
					}
					Parameters.Add(ParentParameter);
				}
				InRoot.SetObjectArrayField(PE_TEXT("Parameters"), Parameters);

				TArray<CJsonObject*> MappingObjects;
				for (INT32 MappingIndex = 0; MappingIndex < InMappings.Num(); MappingIndex++)
				{
					CJsonObject* MappingObject = new CJsonObject();
					MappingObject->SetStringField(PE_TEXT("Child"), InMappings[MappingIndex].ChildName);
					MappingObject->SetStringField(PE_TEXT("Parent"), InMappings[MappingIndex].ParentName);
					MappingObjects.Add(MappingObject);
				}
				{
					FJsonObjectArrayOwner MappingOwner(MappingObjects);
					Nodes[NodeIndex]->SetObjectArrayField(PE_TEXT("ParameterMap"), MappingObjects);
				}
				break;
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::AddParameter(EString& OutParameterName, EString& OutError)
	{
		if (!m_DraftGraph)
		{
			OutError = EString("AnimGraph draft is not parsed.");
			return FALSE;
		}
		OutParameterName = EString("Parameter");
		INT32 Suffix = 1;
		while (DraftHasParameter(*m_DraftGraph, OutParameterName) != FALSE)
		{
			OutParameterName = EString("Parameter") + ToString(Suffix++);
		}
		return MutateJson([&OutParameterName](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Parameters;
			InRoot.GetObjectArrayField(PE_TEXT("Parameters"), Parameters);
			FJsonObjectArrayOwner Owner(Parameters);
			CJsonObject* Parameter = new CJsonObject();
			Parameter->SetStringField(PE_TEXT("Name"), OutParameterName);
			Parameter->SetStringField(PE_TEXT("Type"), EString("float"));
			Parameter->SetFloatField(PE_TEXT("Default"), 0.0f);
			Parameters.Add(Parameter);
			InRoot.SetObjectArrayField(PE_TEXT("Parameters"), Parameters);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::DeleteParameter(const EString& InParameterName, EString& OutError)
	{
		BOOL32 bDeleted = FALSE;
		if (!MutateJson([&InParameterName, &bDeleted](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Parameters;
			InRoot.GetObjectArrayField(PE_TEXT("Parameters"), Parameters);
			FJsonObjectArrayOwner Owner(Parameters);
			for (INT32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ParameterIndex++)
			{
				if (Parameters[ParameterIndex]
					&& (GetJsonString(*Parameters[ParameterIndex], PE_TEXT("Name")) == InParameterName))
				{
					delete Parameters[ParameterIndex];
					Parameters.RemoveAt(ParameterIndex);
					bDeleted = TRUE;
					break;
				}
			}
			InRoot.SetObjectArrayField(PE_TEXT("Parameters"), Parameters);

			TArray<CJsonObject*> Nodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			FJsonObjectArrayOwner NodeOwner(Nodes);
			const CHAR* ParameterFields[] = { "WeightParameter", "XParameter", "YParameter"
				, "YawParameter", "PitchParameter" };
			for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
			{
				if (!Nodes[NodeIndex])
				{
					continue;
				}
				for (INT32 FieldIndex = 0; FieldIndex < 5; FieldIndex++)
				{
					if (GetJsonString(*Nodes[NodeIndex], EString(ParameterFields[FieldIndex])) == InParameterName)
					{
						Nodes[NodeIndex]->SetStringField(EString(ParameterFields[FieldIndex]), EString());
					}
				}
				TArray<EString> InputParameters;
				if (Nodes[NodeIndex]->GetStringArrayField(PE_TEXT("InputWeightParameters"), InputParameters))
				{
					BOOL32 bChanged = FALSE;
					for (INT32 ParameterIndex = 0; ParameterIndex < InputParameters.Num(); ParameterIndex++)
					{
						if (InputParameters[ParameterIndex] == InParameterName)
						{
							InputParameters[ParameterIndex] = EString();
							bChanged = TRUE;
						}
					}
					if (bChanged != FALSE)
					{
						Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("InputWeightParameters"), InputParameters);
					}
				}
			}


			// Drop SubGraph parameter mappings that target the deleted parameter. A mapping
			// whose parent no longer exists would make the whole graph invalid.
			TArray<CJsonObject*> MappingNodes;
			InRoot.GetObjectArrayField(PE_TEXT("Nodes"), MappingNodes);
			FJsonObjectArrayOwner MappingNodeOwner(MappingNodes);
			for (INT32 NodeIndex = 0; NodeIndex < MappingNodes.Num(); NodeIndex++)
			{
				if (!MappingNodes[NodeIndex])
				{
					continue;
				}
				TArray<CJsonObject*> MappingObjects;
				MappingNodes[NodeIndex]->GetObjectArrayField(PE_TEXT("ParameterMap"), MappingObjects);
				FJsonObjectArrayOwner MappingOwner(MappingObjects);
				for (INT32 MappingIndex = MappingObjects.Num() - 1; MappingIndex >= 0; MappingIndex--)
				{
					if ((MappingObjects[MappingIndex])
						&& (GetJsonString(*MappingObjects[MappingIndex], PE_TEXT("Parent")) == InParameterName))
					{
						delete MappingObjects[MappingIndex];
						MappingObjects.RemoveAt(MappingIndex);
					}
				}
				MappingNodes[NodeIndex]->SetObjectArrayField(PE_TEXT("ParameterMap"), MappingObjects);
			}
			InRoot.SetObjectArrayField(PE_TEXT("Nodes"), MappingNodes);
		}, OutError))
		{
			return FALSE;
		}
		if (!bDeleted)
		{
			OutError = EString("AnimGraph parameter was not found: ") + InParameterName;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::UpdateParameter(const EString& InOldName, const EString& InNewName
		, UINT8 InType, FLOAT InDefaultFloat, BOOL8 InDefaultBool, EString& OutError
		, const Vector3* InDefaultVector, INT32 InDefaultEnum)
	{
		if (InNewName.Length() <= 0u)
		{
			OutError = EString("AnimGraph parameter name is empty.");
			return FALSE;
		}
		const EAnimParameterValueType ParameterType = static_cast<EAnimParameterValueType>(InType);
		const CHAR* TypeText = (ParameterType == EAnimParameterValueType::Bool) ? "bool"
			: ((ParameterType == EAnimParameterValueType::Trigger) ? "trigger"
				: ((ParameterType == EAnimParameterValueType::Vector) ? "vector"
					: ((ParameterType == EAnimParameterValueType::Enum) ? "enum" : "float")));

		BOOL32 bUpdated = FALSE;
		if (!MutateJson([&InOldName, &InNewName, ParameterType, TypeText, InDefaultFloat
			, InDefaultBool, InDefaultVector, InDefaultEnum, &bUpdated](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Parameters;
			InRoot.GetObjectArrayField(PE_TEXT("Parameters"), Parameters);
			FJsonObjectArrayOwner Owner(Parameters);
			for (INT32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ParameterIndex++)
			{
				if (!Parameters[ParameterIndex]
					|| (GetJsonString(*Parameters[ParameterIndex], PE_TEXT("Name")) != InOldName))
				{
					continue;
				}
				Parameters[ParameterIndex]->SetStringField(PE_TEXT("Name"), InNewName);
				Parameters[ParameterIndex]->SetStringField(PE_TEXT("Type"), EString(TypeText));
				if (ParameterType == EAnimParameterValueType::Float)
				{
					Parameters[ParameterIndex]->SetFloatField(PE_TEXT("Default"), InDefaultFloat);
					Parameters[ParameterIndex]->RemoveField(PE_TEXT("DefaultBool"));
				}
				else if (ParameterType == EAnimParameterValueType::Bool)
				{
					Parameters[ParameterIndex]->SetBoolField(PE_TEXT("Default"), InDefaultBool);
					Parameters[ParameterIndex]->RemoveField(PE_TEXT("DefaultFloat"));
				}
				else if (ParameterType == EAnimParameterValueType::Vector)
				{
					TArray<FLOAT> DefaultVector;
					DefaultVector.Add((InDefaultVector ? InDefaultVector->x : 0.0f));
					DefaultVector.Add((InDefaultVector ? InDefaultVector->y : 0.0f));
					DefaultVector.Add((InDefaultVector ? InDefaultVector->z : 0.0f));
					Parameters[ParameterIndex]->SetFloatArrayField(PE_TEXT("Default"), DefaultVector);
				}
				else if (ParameterType == EAnimParameterValueType::Enum)
				{
					Parameters[ParameterIndex]->SetIntField(PE_TEXT("Default"), InDefaultEnum);
				}
				else
				{
					Parameters[ParameterIndex]->RemoveField(PE_TEXT("Default"));
				}
				bUpdated = TRUE;
				break;
			}
			InRoot.SetObjectArrayField(PE_TEXT("Parameters"), Parameters);

			if (InOldName != InNewName)
			{
				TArray<CJsonObject*> Nodes;
				InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes);
				FJsonObjectArrayOwner NodeOwner(Nodes);
				const CHAR* ParameterFields[] = { "WeightParameter", "TargetParameter", "PoleParameter"
					, "XParameter", "YParameter", "YawParameter", "PitchParameter", "Parameter" };
				for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
				{
					if (!Nodes[NodeIndex])
					{
						continue;
					}
					for (INT32 FieldIndex = 0; FieldIndex < static_cast<INT32>(sizeof(ParameterFields) / sizeof(ParameterFields[0])); FieldIndex++)
					{
						if (GetJsonString(*Nodes[NodeIndex], EString(ParameterFields[FieldIndex])) == InOldName)
						{
							Nodes[NodeIndex]->SetStringField(EString(ParameterFields[FieldIndex]), InNewName);
						}
					}
					TArray<EString> InputParameters;
					if (Nodes[NodeIndex]->GetStringArrayField(PE_TEXT("InputWeightParameters"), InputParameters))
					{
						BOOL32 bChanged = FALSE;
						for (INT32 ParameterIndex = 0; ParameterIndex < InputParameters.Num(); ParameterIndex++)
						{
							if (InputParameters[ParameterIndex] == InOldName)
							{
								InputParameters[ParameterIndex] = InNewName;
								bChanged = TRUE;
							}
						}
						if (bChanged != FALSE)
						{
							Nodes[NodeIndex]->SetStringArrayField(PE_TEXT("InputWeightParameters"), InputParameters);
						}
					}
					TArray<CJsonObject*> MappingObjects;
					Nodes[NodeIndex]->GetObjectArrayField(PE_TEXT("ParameterMap"), MappingObjects);
					FJsonObjectArrayOwner MappingOwner(MappingObjects);
					for (INT32 MappingIndex = 0; MappingIndex < MappingObjects.Num(); MappingIndex++)
					{
						if ((MappingObjects[MappingIndex])
							&& (GetJsonString(*MappingObjects[MappingIndex], PE_TEXT("Parent")) == InOldName))
						{
							MappingObjects[MappingIndex]->SetStringField(PE_TEXT("Parent"), InNewName);
						}
					}
					Nodes[NodeIndex]->SetObjectArrayField(PE_TEXT("ParameterMap"), MappingObjects);
				}
				InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
			}
		}, OutError))
		{
			return FALSE;
		}
		if (!bUpdated)
		{
			OutError = EString("AnimGraph parameter was not found: ") + InOldName;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::AddCurveBinding(const EString& InCurveName, const EString& InParameterName
		, FLOAT InScale, FLOAT InOffset, EString& OutError)
	{
		if ((!m_DraftGraph) || (InCurveName.Length() <= 0u) || (InParameterName.Length() <= 0u)
			|| (!EMath::IsFinite(InScale)) || (!EMath::IsFinite(InOffset)))
		{
			OutError = EString("Curve binding needs a non-empty curve/parameter and finite scale/offset.");
			return FALSE;
		}
		BOOL32 bFoundFloatParameter = FALSE;
		for (INT32 ParameterIndex = 0; ParameterIndex < m_DraftGraph->Parameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& Parameter = m_DraftGraph->Parameters[ParameterIndex];
			if (Parameter.Name == InParameterName)
			{
				bFoundFloatParameter = (Parameter.Type == EAnimParameterValueType::Float) ? TRUE : FALSE;
				break;
			}
		}
		if (bFoundFloatParameter == FALSE)
		{
			OutError = EString("Curve binding target must be an existing float parameter: ") + InParameterName;
			return FALSE;
		}
		for (INT32 BindingIndex = 0; BindingIndex < m_DraftGraph->CurveBindings.Num(); BindingIndex++)
		{
			if (m_DraftGraph->CurveBindings[BindingIndex].ParameterName == InParameterName)
			{
				OutError = EString("Parameter already has a curve binding: ") + InParameterName;
				return FALSE;
			}
		}
		return MutateJson([&InCurveName, &InParameterName, InScale, InOffset](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Bindings;
			InRoot.GetObjectArrayField(PE_TEXT("CurveBindings"), Bindings);
			FJsonObjectArrayOwner Owner(Bindings);
			CJsonObject* Binding = new CJsonObject();
			Binding->SetStringField(PE_TEXT("Parameter"), InParameterName);
			Binding->SetStringField(PE_TEXT("Curve"), InCurveName);
			Binding->SetFloatField(PE_TEXT("Scale"), InScale);
			Binding->SetFloatField(PE_TEXT("Offset"), InOffset);
			Bindings.Add(Binding);
			InRoot.SetObjectArrayField(PE_TEXT("CurveBindings"), Bindings);
		}, OutError);
	}

	BOOL32 FAnimGraphDocument::UpdateCurveBinding(INT32 InBindingIndex, const EString& InCurveName
		, const EString& InParameterName, FLOAT InScale, FLOAT InOffset, EString& OutError)
	{
		if ((!m_DraftGraph) || (InBindingIndex < 0) || (InBindingIndex >= m_DraftGraph->CurveBindings.Num())
			|| (InCurveName.Length() <= 0u) || (InParameterName.Length() <= 0u)
			|| (!EMath::IsFinite(InScale)) || (!EMath::IsFinite(InOffset)))
		{
			OutError = EString("Curve binding update has an invalid index or field.");
			return FALSE;
		}
		BOOL32 bFoundFloatParameter = FALSE;
		for (INT32 ParameterIndex = 0; ParameterIndex < m_DraftGraph->Parameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& Parameter = m_DraftGraph->Parameters[ParameterIndex];
			if (Parameter.Name == InParameterName)
			{
				bFoundFloatParameter = (Parameter.Type == EAnimParameterValueType::Float) ? TRUE : FALSE;
				break;
			}
		}
		if (bFoundFloatParameter == FALSE)
		{
			OutError = EString("Curve binding target must be an existing float parameter: ") + InParameterName;
			return FALSE;
		}
		for (INT32 BindingIndex = 0; BindingIndex < m_DraftGraph->CurveBindings.Num(); BindingIndex++)
		{
			if ((BindingIndex != InBindingIndex)
				&& (m_DraftGraph->CurveBindings[BindingIndex].ParameterName == InParameterName))
			{
				OutError = EString("Parameter already has a curve binding: ") + InParameterName;
				return FALSE;
			}
		}
		BOOL32 bUpdated = FALSE;
		if (!MutateJson([InBindingIndex, &InCurveName, &InParameterName, InScale, InOffset
			, &bUpdated](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Bindings;
			InRoot.GetObjectArrayField(PE_TEXT("CurveBindings"), Bindings);
			FJsonObjectArrayOwner Owner(Bindings);
			if ((InBindingIndex >= 0) && (InBindingIndex < Bindings.Num()) && (Bindings[InBindingIndex]))
			{
				Bindings[InBindingIndex]->SetStringField(PE_TEXT("Parameter"), InParameterName);
				Bindings[InBindingIndex]->SetStringField(PE_TEXT("Curve"), InCurveName);
				Bindings[InBindingIndex]->SetFloatField(PE_TEXT("Scale"), InScale);
				Bindings[InBindingIndex]->SetFloatField(PE_TEXT("Offset"), InOffset);
				bUpdated = TRUE;
			}
			InRoot.SetObjectArrayField(PE_TEXT("CurveBindings"), Bindings);
		}, OutError))
		{
			return FALSE;
		}
		if (bUpdated == FALSE)
		{
			OutError = EString("Curve binding index is no longer valid.");
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::DeleteCurveBinding(INT32 InBindingIndex, EString& OutError)
	{
		if ((!m_DraftGraph) || (InBindingIndex < 0) || (InBindingIndex >= m_DraftGraph->CurveBindings.Num()))
		{
			OutError = EString("Curve binding delete has an invalid index.");
			return FALSE;
		}
		BOOL32 bDeleted = FALSE;
		if (!MutateJson([InBindingIndex, &bDeleted](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> Bindings;
			InRoot.GetObjectArrayField(PE_TEXT("CurveBindings"), Bindings);
			FJsonObjectArrayOwner Owner(Bindings);
			if ((InBindingIndex >= 0) && (InBindingIndex < Bindings.Num()))
			{
				delete Bindings[InBindingIndex];
				Bindings.RemoveAt(InBindingIndex);
				bDeleted = TRUE;
			}
			InRoot.SetObjectArrayField(PE_TEXT("CurveBindings"), Bindings);
		}, OutError))
		{
			return FALSE;
		}
		if (bDeleted == FALSE)
		{
			OutError = EString("Curve binding index is no longer valid.");
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::Apply(EString& OutError)
	{
		const EString Json = BuildSerializedJson();
		if (m_bEmbedded != FALSE)
		{
			if ((!CommitDraftJson(Json, OutError)) || (!m_bDraftValid))
			{
				OutError = (m_ValidationError.Length() > 0u) ? m_ValidationError : OutError;
				LastError = OutError;
				return FALSE;
			}
			AppliedJson = Json;
			return TRUE;
		}
		if (!CommitDraftJson(Json, OutError) || (!m_bDraftValid))
		{
			OutError = (m_ValidationError.Length() > 0u) ? m_ValidationError : OutError;
			LastError = OutError;
			return FALSE;
		}
		if (!CheckDependencies(OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		const EAnimGraphAsset* NewAsset = nullptr;
		if (!EAnimGraphManager::GetManagerSingleton()->ApplyAnimGraphAsset(
			m_GraphAsset, Json, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		m_GraphAsset = NewAsset;
		PublishedAsset = NewAsset;
		DraftJson = Json;
		AppliedJson = Json;
		LoadNodePositions();
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			if (m_SubGraphDocuments[Index])
			{
				m_SubGraphDocuments[Index]->AppliedJson = m_SubGraphDocuments[Index]->BuildSerializedJson();
			}
		}
		for (INT32 Index = 0; Index < m_StateMachineDocuments.Num(); Index++)
		{
			if (m_StateMachineDocuments[Index])
			{
				m_StateMachineDocuments[Index]->AppliedJson = m_StateMachineDocuments[Index]->BuildSerializedJson();
			}
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::Save(EString& OutError)
	{
		const EString Json = BuildSerializedJson();
		if (m_bEmbedded != FALSE)
		{
			if ((!CommitDraftJson(Json, OutError)) || (!m_bDraftValid))
			{
				OutError = (m_ValidationError.Length() > 0u) ? m_ValidationError : OutError;
				LastError = OutError;
				return FALSE;
			}
			BaselineJson = Json;
			AppliedJson = Json;
			return TRUE;
		}
		if (!CommitDraftJson(Json, OutError) || (!m_bDraftValid))
		{
			OutError = (m_ValidationError.Length() > 0u) ? m_ValidationError : OutError;
			LastError = OutError;
			return FALSE;
		}
		if (!CheckDependencies(OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		const EAnimGraphAsset* NewAsset = nullptr;
		if (!EAnimGraphManager::GetManagerSingleton()->SaveAnimGraphAssetCopyOnWrite(
			m_GraphAsset, Json, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		m_GraphAsset = NewAsset;
		PublishedAsset = NewAsset;
		DraftJson = Json;
		BaselineJson = Json;
		AppliedJson = Json;
		LoadNodePositions();
		for (INT32 Index = 0; Index < m_SubGraphDocuments.Num(); Index++)
		{
			if (m_SubGraphDocuments[Index])
			{
				m_SubGraphDocuments[Index]->BaselineJson = m_SubGraphDocuments[Index]->BuildSerializedJson();
				m_SubGraphDocuments[Index]->AppliedJson = m_SubGraphDocuments[Index]->BaselineJson;
			}
		}
		for (INT32 Index = 0; Index < m_StateMachineDocuments.Num(); Index++)
		{
			if (m_StateMachineDocuments[Index])
			{
				m_StateMachineDocuments[Index]->BaselineJson = m_StateMachineDocuments[Index]->BuildSerializedJson();
				m_StateMachineDocuments[Index]->AppliedJson = m_StateMachineDocuments[Index]->BaselineJson;
			}
		}
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::Reload(EString& OutError)
	{
		if (m_bEmbedded != FALSE)
		{
			DraftJson = BaselineJson;
			LoadNodePositions();
			return CommitDraftJson(DraftJson, OutError);
		}
		const EAnimGraphAsset* NewAsset = nullptr;
		if (!EAnimGraphManager::GetManagerSingleton()->ReloadAnimGraphAsset(
			AssetDirectory, AssetName, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		const EAnimGraph* Graph = (NewAsset ? NewAsset->GetStoragedResource() : nullptr);
		if (!Graph)
		{
			OutError = EString("Reloaded AnimGraph has no resource.");
			LastError = OutError;
			return FALSE;
		}
		m_GraphAsset = NewAsset;
		PublishedAsset = NewAsset;
		DraftJson = Graph->SourceJson;
		BaselineJson = DraftJson;
		AppliedJson = DraftJson;
		LoadNodePositions();
		if (!CommitDraftJson(DraftJson, OutError))
		{
			return FALSE;
		}
		if (!RebuildEmbeddedDocuments())
		{
			return FALSE;
		}
		Selection.Clear();
		return TRUE;
	}

	BOOL32 FAnimGraphDocument::Discard(EString& OutError)
	{
		return Reload(OutError);
	}

	void FAnimGraphDocument::RefreshDerived()
	{
		EString Error;
		// RestoreSnapshot writes DraftJson directly; rebuild the loose graph and inline
		// documents from it so undo/redo restores the canvas, not only the validator.
		if (!CommitDraftJson(DraftJson, Error))
		{
			LastError = Error;
			return;
		}
		LoadNodePositions();
		if (!RebuildEmbeddedDocuments())
		{
			LastError = EString("AnimGraph inline documents could not be rebuilt.");
			return;
		}
		RebuildDiagnostics();
	}

	void FAnimGraphDocument::LoadNodePositions()
	{
		NodePositions.Empty();
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			return;
		}
		TArray<CJsonObject*> Nodes;
		if (!(Root.GetObjectArrayField(PE_TEXT("Nodes"), Nodes)))
		{
			return;
		}
		FJsonObjectArrayOwner Owner(Nodes);
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			CJsonObject* Node = Nodes[NodeIndex];
			if (!Node)
			{
				continue;
			}
			const EString Name = GetJsonString(*Node, PE_TEXT("Name"));
			FLOAT X = 0.0f;
			FLOAT Y = 0.0f;
			Node->GetFloatField(PE_TEXT("NodeX"), X);
			Node->GetFloatField(PE_TEXT("NodeY"), Y);
			NodePositions.Add(Name, ImVec2(X, Y));
		}
	}

	void FAnimGraphDocument::WriteNodePositionsToJson(CJsonObject& InRoot)const
	{
		TArray<CJsonObject*> Nodes;
		if (!(InRoot.GetObjectArrayField(PE_TEXT("Nodes"), Nodes)))
		{
			return;
		}
		FJsonObjectArrayOwner Owner(Nodes);
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			CJsonObject* Node = Nodes[NodeIndex];
			if (!Node)
			{
				continue;
			}
			const EString Name = GetJsonString(*Node, PE_TEXT("Name"));
			const ImVec2* Position = NodePositions.FindValueAsPtr(Name);
			if (Position)
			{
				Node->SetFloatField(PE_TEXT("NodeX"), Position->x);
				Node->SetFloatField(PE_TEXT("NodeY"), Position->y);
			}
		}
		InRoot.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
	}

	BOOL32 FAnimGraphDocument::CheckDependencies(EString& OutError)
	{
		OutError = EString();
		m_DependencyIssues.Empty();
		if (!m_DraftGraph)
		{
			OutError = EString("AnimGraph draft is not parsed.");
			RebuildDiagnostics();
			return FALSE;
		}
		const BOOL32 bValid = EAnimGraphManager::GetManagerSingleton()->ValidateGraphDependencies(
			m_DraftGraph, m_DependencyIssues);
		if ((bValid == FALSE) && (m_DependencyIssues.Num() > 0))
		{
			OutError = m_DependencyIssues[0].Message;
		}
		RebuildDiagnostics();
		return bValid;
	}

	const TArray<FAnimGraphDependencyIssue>& FAnimGraphDocument::GetDependencyIssues()const
	{
		return m_DependencyIssues;
	}

	void FAnimGraphDocument::RebuildDiagnostics()
	{
		Diagnostics.Clear();
		if (!m_DraftGraph)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, ((LastError.Length() > 0u) ? LastError : EString("AnimGraph draft is not parsed."))
				, EString(), -1, -1, EString(), EEditorSelectionType::GRAPH_MACHINE);
			return;
		}
		if (m_bDraftValid == FALSE)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, ((m_ValidationError.Length() > 0u) ? m_ValidationError
					: EString("AnimGraph draft is invalid; Apply/Save is disabled."))
				, EString(), -1, -1, EString(), EEditorSelectionType::GRAPH_MACHINE);
			return;
		}
		Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_INFO
			, EString("AnimGraph validates: ") + ToString(m_DraftGraph->Nodes.Num()) + EString(" nodes, ")
				+ ToString(m_DraftGraph->Parameters.Num()) + EString(" parameters.")
			, EString(), -1, -1, EString(), EEditorSelectionType::GRAPH_MACHINE);
		for (INT32 IssueIndex = 0; IssueIndex < m_DependencyIssues.Num(); IssueIndex++)
		{
			const FAnimGraphDependencyIssue& Issue = m_DependencyIssues[IssueIndex];
			const BOOL32 bMachineIssue = ((Issue.Kind == EAnimGraphDependencyIssueKind::STATE_MACHINE)
				|| (Issue.Kind == EAnimGraphDependencyIssueKind::STATE_GRAPH)
				|| (Issue.Kind == EAnimGraphDependencyIssueKind::STATE_ANIMATION)) ? TRUE : FALSE;
			const EString MachineName = (Issue.MachineName.Length() > 0u)
				? Issue.MachineName : Issue.AssetName;
			const BOOL32 bCanLocate = ((bMachineIssue != FALSE)
				? ((GetStateMachineDocument(MachineName) != nullptr) ? TRUE : FALSE)
				: ((m_DraftGraph->FindNode(Issue.NodeName) >= 0) ? TRUE : FALSE)) ? TRUE : FALSE;
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR, Issue.Message
				, ((bCanLocate != FALSE) ? (bMachineIssue != FALSE ? MachineName : Issue.NodeName) : EString())
				, -1, -1, EString()
				, ((bCanLocate != FALSE)
					? (bMachineIssue != FALSE ? EEditorSelectionType::GRAPH_MACHINE : EEditorSelectionType::GRAPH_NODE)
					: EEditorSelectionType::NONE));
		}
	}

	EString FAnimGraphDocument::MakeUniqueNodeName(const EString& InBaseName)const
	{
		if ((!m_DraftGraph) || (DraftHasNode(*m_DraftGraph, InBaseName) == FALSE))
		{
			return InBaseName;
		}
		INT32 Suffix = 1;
		EString Candidate;
		do
		{
			Candidate = InBaseName + EString("_") + ToString(Suffix++);
		} while (DraftHasNode(*m_DraftGraph, Candidate) != FALSE);
		return Candidate;
	}

	EString FAnimGraphDocument::GetOutputSourceName()const
	{
		if (!m_DraftGraph)
		{
			return EString();
		}
		for (INT32 NodeIndex = 0; NodeIndex < m_DraftGraph->Nodes.Num(); NodeIndex++)
		{
			const EAnimGraphNode& Node = m_DraftGraph->Nodes[NodeIndex];
			if ((Node.Type == EAnimGraphNodeType::Output) && (Node.InputNames.Num() > 0))
			{
				return Node.InputNames[0];
			}
		}
		return EString();
	}

}

#endif
