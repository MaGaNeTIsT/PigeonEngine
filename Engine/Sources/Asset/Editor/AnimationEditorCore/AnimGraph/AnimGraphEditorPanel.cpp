#include <Editor/AnimationEditorCore/AnimGraph/AnimGraphEditorPanel.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>

#if ENGINE_EDITOR_ONLY

#include <AnimationAsset/AnimationAsset.h>
#include <Animation/Retarget/AnimRetarget.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>

namespace PigeonEngine
{
	namespace
	{
		INT32 GetGraphNodeInputCount(const EAnimGraphNode& InNode)
		{
			switch (InNode.Type)
			{
			case EAnimGraphNodeType::BlendList:
				return EMath::Clamp(InNode.InputNames.Num(), 2, 16);
			case EAnimGraphNodeType::Layer:
			case EAnimGraphNodeType::Additive:
			case EAnimGraphNodeType::AimOffset:
			case EAnimGraphNodeType::Output:
			case EAnimGraphNodeType::CachedPoseSave:
			case EAnimGraphNodeType::Slot:
			case EAnimGraphNodeType::TwoBoneIK:
			case EAnimGraphNodeType::FABRIK:
			case EAnimGraphNodeType::Curve:
				return 1;
			case EAnimGraphNodeType::CachedPoseRestore:
			default:
				return 0;
			}
		}

		FLOAT GetGraphNodeHeight(const EAnimGraphNode& InNode)
		{
			// Input ports start at y=30 with 20px spacing; keep the output port inside the box.
			return EMath::Max(96.0f, 50.0f + static_cast<FLOAT>(GetGraphNodeInputCount(InNode)) * 20.0f);
		}

		const CHAR* GetGraphNodeTypeText(const EAnimGraphNodeType InType)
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
			default:							return "Unknown";
			}
		}

		EString JoinMask(const TArray<EString>& InNames)
		{
			EString Result;
			for (INT32 Index = 0; Index < InNames.Num(); Index++)
			{
				if (Index > 0)
				{
					Result += EString(", ");
				}
				Result += InNames[Index];
			}
			return Result;
		}

		void SplitMask(const EString& InText, TArray<EString>& OutNames)
		{
			OutNames.Empty();
			EString Current;
			for (UINT32 Index = 0; Index < InText.Length(); Index++)
			{
				const CHAR Character = InText[Index];
				if ((Character == ',') || (Character == ';'))
				{
					if (Current.Length() > 0u)
					{
						OutNames.Add(Current);
						Current = EString();
					}
				}
				else if ((Character != ' ') && (Character != '\t'))
				{
					CHAR CharacterText[2] = { Character, '\0' };
					Current += CharacterText;
				}
			}
			if (Current.Length() > 0u)
			{
				OutNames.Add(Current);
			}
		}

		const EAnimGraphNode* FindNodeByName(const EAnimGraph* InGraph, const EString& InName)
		{
			if (!InGraph)
			{
				return nullptr;
			}
			for (INT32 NodeIndex = 0; NodeIndex < InGraph->Nodes.Num(); NodeIndex++)
			{
				if (InGraph->Nodes[NodeIndex].Name == InName)
				{
					return &InGraph->Nodes[NodeIndex];
				}
			}
			return nullptr;
		}
	}

	FAnimGraphEditorPanel::FAnimGraphEditorPanel() = default;

	FAnimGraphEditorPanel::~FAnimGraphEditorPanel() = default;

	void FAnimGraphEditorPanel::Draw(FAnimGraphDocument& InDocument)
	{
		InDocument.BeginFrame();
		const ImGuiIO& IO = ImGui::GetIO();
		if ((IO.WantTextInput == false) && (IO.KeyCtrl != false))
		{
			if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
			{
				FEditorSnapshot Snapshot;
				if (InDocument.Commands.Undo(InDocument.CaptureSnapshot(), Snapshot))
				{
					InDocument.RestoreSnapshot(Snapshot);
					m_InspectorNode = EString();
					m_InspectorParameter = EString();
					m_SourceDocument = nullptr;
					SetStatus(EString("Undo."), TRUE);
				}
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
			{
				FEditorSnapshot Snapshot;
				if (InDocument.Commands.Redo(InDocument.CaptureSnapshot(), Snapshot))
				{
					InDocument.RestoreSnapshot(Snapshot);
					m_InspectorNode = EString();
					m_InspectorParameter = EString();
					m_SourceDocument = nullptr;
					SetStatus(EString("Redo."), TRUE);
				}
			}
		}
		DrawSubDocumentTabs(InDocument);
		if (m_StatusMessage.Length() > 0u)
		{
			ImGui::TextColored((m_bStatusSucceeded != FALSE)
				? ImVec4(0.45f, 0.9f, 0.5f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				, "%s", *m_StatusMessage);
		}
		if (m_ActiveStateMachine.Length() > 0u)
		{
			FStateMachineDocument* MachineDocument = InDocument.GetStateMachineDocument(m_ActiveStateMachine);
			if (MachineDocument)
			{
				m_StateMachinePanel.DrawEmbedded(*MachineDocument);
				return;
			}
			m_ActiveStateMachine = EString();
		}
		if (m_ActiveSubGraph.Length() > 0u)
		{
			FAnimGraphDocument* SubGraphDocument = InDocument.GetSubGraphDocument(m_ActiveSubGraph);
			if (SubGraphDocument)
			{
				if (!m_SubGraphPanel)
				{
					m_SubGraphPanel = EMemory::MakeUnique<FAnimGraphEditorPanel>();
				}
				if (m_SubGraphPanel)
				{
					m_SubGraphPanel->Draw(*SubGraphDocument);
				}
				return;
			}
			m_ActiveSubGraph = EString();
		}
		DrawToolbar(InDocument);
		DrawLayout(InDocument);
	}

	void FAnimGraphEditorPanel::RequestSubGraphView(const EString& InName)
	{
		m_RequestedSubGraph = InName;
		m_RequestedStateMachine = EString();
	}

	void FAnimGraphEditorPanel::RequestStateMachineView(const EString& InName)
	{
		m_RequestedStateMachine = InName;
		m_RequestedSubGraph = EString();
	}

	void FAnimGraphEditorPanel::DrawSubDocumentTabs(FAnimGraphDocument& InDocument)
	{
		// Inline SubGraphs are flat: the format rejects nested SubGraphs/StateMachines.
		if (InDocument.IsEmbedded())
		{
			return;
		}
		// A request from the previous frame's inspector or a node double-click is turned into
		// ImGuiTabItemFlags_SetSelected so the tab bar actually switches. Without this the
		// still-selected Graph tab would clear the active name every frame.
		if ((m_RequestedSubGraph.Length() > 0u) && (!InDocument.GetSubGraphDocument(m_RequestedSubGraph)))
		{
			m_RequestedSubGraph = EString();
		}
		if ((m_RequestedStateMachine.Length() > 0u) && (!InDocument.GetStateMachineDocument(m_RequestedStateMachine)))
		{
			m_RequestedStateMachine = EString();
		}
		if (ImGui::Button("+ SubGraph"))
		{
			EString Name;
			if (RunMutation(InDocument, [&InDocument, &Name](EString& OutError) -> BOOL32
			{
				return InDocument.AddSubGraph(Name, OutError);
			}, EString("Added inline SubGraph.")))
			{
				RequestSubGraphView(Name);
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("+ StateMachine"))
		{
			EString Name;
			if (RunMutation(InDocument, [&InDocument, &Name](EString& OutError) -> BOOL32
			{
				return InDocument.AddStateMachine(Name, OutError);
			}, EString("Added inline StateMachine.")))
			{
				RequestStateMachineView(Name);
			}
		}
		if (m_ActiveSubGraph.Length() > 0u)
		{
			ImGui::SameLine();
			const INT32 UsageCount = InDocument.GetSubGraphUsageCount(m_ActiveSubGraph);
			ImGui::BeginDisabled((UsageCount > 0) ? TRUE : FALSE);
			if (ImGui::Button("Delete SubGraph"))
			{
				const EString Name = m_ActiveSubGraph;
				if (RunMutation(InDocument, [&InDocument, &Name](EString& OutError) -> BOOL32
				{
					return InDocument.DeleteSubGraph(Name, OutError);
				}, EString("Deleted inline SubGraph.")))
				{
					m_ActiveSubGraph = EString();
				}
			}
			ImGui::EndDisabled();
			if ((UsageCount > 0) && (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)))
			{
				ImGui::SetTooltip("Referenced by %d node/state(s); remove those references first.", UsageCount);
			}
		}
		if (m_ActiveStateMachine.Length() > 0u)
		{
			ImGui::SameLine();
			const INT32 UsageCount = InDocument.GetStateMachineUsageCount(m_ActiveStateMachine);
			ImGui::BeginDisabled((UsageCount > 0) ? TRUE : FALSE);
			if (ImGui::Button("Delete StateMachine"))
			{
				const EString Name = m_ActiveStateMachine;
				if (RunMutation(InDocument, [&InDocument, &Name](EString& OutError) -> BOOL32
				{
					return InDocument.DeleteStateMachine(Name, OutError);
				}, EString("Deleted inline StateMachine.")))
				{
					m_ActiveStateMachine = EString();
				}
			}
			ImGui::EndDisabled();
			if ((UsageCount > 0) && (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)))
			{
				ImGui::SetTooltip("Referenced by %d node(s); remove those references first.", UsageCount);
			}
		}
		if ((m_ActiveSubGraph.Length() > 0u) || (m_ActiveStateMachine.Length() > 0u))
		{
			ImGui::SameLine();
			if (ImGui::Button("Rename Sub-document"))
			{
				m_bRenameIsSubGraph = (m_ActiveSubGraph.Length() > 0u) ? TRUE : FALSE;
				m_RenameTarget = (m_bRenameIsSubGraph != FALSE) ? m_ActiveSubGraph : m_ActiveStateMachine;
				m_SubDocumentRenameBuffer.SetText(m_RenameTarget);
				ImGui::OpenPopup("##rename_sub_document");
			}
		}
		if (ImGui::BeginPopupModal("##rename_sub_document", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::InputText("Name", m_SubDocumentRenameBuffer.GetData(), m_SubDocumentRenameBuffer.GetCapacity());
			if (ImGui::Button("Rename"))
			{
				const EString NewName = m_SubDocumentRenameBuffer.ToString();
				const BOOL32 bSubGraph = m_bRenameIsSubGraph;
				const EString OldName = m_RenameTarget;
				if (RunMutation(InDocument, [&InDocument, bSubGraph, &OldName, &NewName](EString& OutError) -> BOOL32
				{
					return ((bSubGraph != FALSE)
						? InDocument.RenameSubGraph(OldName, NewName, OutError)
						: InDocument.RenameStateMachine(OldName, NewName, OutError));
				}, EString("Sub-document renamed.")))
				{
					if (bSubGraph != FALSE)
					{
						RequestSubGraphView(NewName);
					}
					else
					{
						RequestStateMachineView(NewName);
					}
					m_RenameTarget = EString();
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel"))
			{
				m_RenameTarget = EString();
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (ImGui::BeginTabBar("##anim_graph_sub_documents"))
		{
			if (ImGui::BeginTabItem("Graph"))
			{
				if (m_RequestedSubGraph.Length() <= 0u && m_RequestedStateMachine.Length() <= 0u)
				{
					m_ActiveSubGraph = EString();
					m_ActiveStateMachine = EString();
				}
				ImGui::EndTabItem();
			}
			for (INT32 Index = 0; Index < InDocument.GetSubGraphNum(); Index++)
			{
				const EString Name = InDocument.GetSubGraphName(Index);
				if (Name.Length() <= 0u)
				{
					continue;
				}
				ImGui::PushID(*Name);
				const ImGuiTabItemFlags Flags = ((Name == m_RequestedSubGraph)
					? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
				if (ImGui::BeginTabItem(*Name, nullptr, Flags))
				{
					m_ActiveSubGraph = Name;
					m_ActiveStateMachine = EString();
					if (Name == m_RequestedSubGraph)
					{
						m_RequestedSubGraph = EString();
					}
					ImGui::EndTabItem();
				}
				ImGui::PopID();
			}
			for (INT32 Index = 0; Index < InDocument.GetStateMachineNum(); Index++)
			{
				const EString Name = InDocument.GetStateMachineName(Index);
				if (Name.Length() <= 0u)
				{
					continue;
				}
				ImGui::PushID(*Name);
				const ImGuiTabItemFlags Flags = ((Name == m_RequestedStateMachine)
					? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
				if (ImGui::BeginTabItem(*Name, nullptr, Flags))
				{
					m_ActiveStateMachine = Name;
					m_ActiveSubGraph = EString();
					if (Name == m_RequestedStateMachine)
					{
						m_RequestedStateMachine = EString();
					}
					ImGui::EndTabItem();
				}
				ImGui::PopID();
			}
			ImGui::EndTabBar();
		}
	}

	void FAnimGraphEditorPanel::DrawToolbar(FAnimGraphDocument& InDocument)
	{
		if (ImGui::Button("Add Node"))
		{
			ImGui::OpenPopup("##anim_graph_add_node");
		}
		if (ImGui::BeginPopup("##anim_graph_add_node"))
		{
			const EAnimGraphNodeType Types[] = { EAnimGraphNodeType::Sequence
				, EAnimGraphNodeType::BlendList, EAnimGraphNodeType::BlendSpace
				, EAnimGraphNodeType::Layer, EAnimGraphNodeType::Additive
				, EAnimGraphNodeType::AimOffset, EAnimGraphNodeType::CachedPoseSave
				, EAnimGraphNodeType::CachedPoseRestore, EAnimGraphNodeType::StateMachine
				, EAnimGraphNodeType::SubGraph, EAnimGraphNodeType::Slot
				, EAnimGraphNodeType::TwoBoneIK, EAnimGraphNodeType::FABRIK
				, EAnimGraphNodeType::Curve
				, EAnimGraphNodeType::Retarget, EAnimGraphNodeType::RetargetPose
				, EAnimGraphNodeType::MotionMatching };
			const INT32 TypeNum = static_cast<INT32>(sizeof(Types) / sizeof(Types[0]));
			for (INT32 TypeIndex = 0; TypeIndex < TypeNum; TypeIndex++)
			{
				if (ImGui::MenuItem(GetGraphNodeTypeText(Types[TypeIndex])))
				{
					EString NewName;
					const ImVec2 Position(40.0f + (m_GraphPan.x == 0.0f ? 0.0f : -m_GraphPan.x / m_GraphZoom)
						, 40.0f + (m_GraphPan.y == 0.0f ? 0.0f : -m_GraphPan.y / m_GraphZoom));
					if (RunMutation(InDocument, [&InDocument, Types, TypeIndex, &Position, &NewName](EString& OutError) -> BOOL32
					{
						return InDocument.AddNode(Types[TypeIndex], Position, NewName, OutError);
					}, EString("Node added.")))
					{
						InDocument.Selection.Type = EEditorSelectionType::GRAPH_NODE;
						InDocument.Selection.ObjectId = NewName;
					}
				}
			}
			ImGui::EndPopup();
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(InDocument.Commands.CanUndo() == FALSE);
		if (ImGui::Button("Undo"))
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Undo(InDocument.CaptureSnapshot(), Snapshot))
			{
				InDocument.RestoreSnapshot(Snapshot);
				m_InspectorNode = EString();
				m_InspectorParameter = EString();
				m_SourceDocument = nullptr;
				m_PendingSubGraphChild = EString();
				SetStatus(EString("Undo."), TRUE);
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(InDocument.Commands.CanRedo() == FALSE);
		if (ImGui::Button("Redo"))
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Redo(InDocument.CaptureSnapshot(), Snapshot))
			{
				InDocument.RestoreSnapshot(Snapshot);
				m_InspectorNode = EString();
				m_InspectorParameter = EString();
				m_SourceDocument = nullptr;
				m_PendingSubGraphChild = EString();
				SetStatus(EString("Redo."), TRUE);
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Fit"))
		{
			m_bGraphFitRequested = TRUE;
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(150.0f);
		const BOOL32 bSearchEnter = ImGui::InputTextWithHint("##node_search", "Find node"
			, m_NodeSearchBuffer.GetData(), m_NodeSearchBuffer.GetCapacity()
			, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		const EAnimGraph* SearchGraph = InDocument.GetDraftGraph();
		if ((ImGui::Button("Find") || (bSearchEnter != FALSE)) && (SearchGraph != nullptr))
		{
			const EString Query = m_NodeSearchBuffer.ToString().ToLower();
			if (Query.Length() > 0u)
			{
				for (INT32 NodeIndex = 0; NodeIndex < SearchGraph->Nodes.Num(); NodeIndex++)
				{
					const EString& NodeName = SearchGraph->Nodes[NodeIndex].Name;
					if (NodeName.ToLower().Contains(Query) != FALSE)
					{
						InDocument.Selection.Type = EEditorSelectionType::GRAPH_NODE;
						InDocument.Selection.ObjectId = NodeName;
						m_PendingCenterNode = NodeName;
						break;
					}
				}
			}
		}
		ImGui::SameLine();
		bool bSnapToGrid = (m_bSnapToGrid != FALSE);
		if (ImGui::Checkbox("Snap", &bSnapToGrid))
		{
			m_bSnapToGrid = (bSnapToGrid) ? TRUE : FALSE;
		}
		ImGui::SameLine();
		if (ImGui::Button("Align Grid"))
		{
			const EString SelectedNode = ((InDocument.Selection.Type == EEditorSelectionType::GRAPH_NODE)
				? InDocument.Selection.ObjectId : EString());
			ImVec2* StoredPosition = ((SelectedNode.Length() > 0u)
				? InDocument.NodePositions.FindValueAsPtr(SelectedNode) : nullptr);
			if (StoredPosition)
			{
				const FLOAT Grid = EMath::Max(m_NodeGridSize, 1.0f);
				InDocument.Commands.BeginTransaction(InDocument.CaptureSnapshot());
				StoredPosition->x = EMath::RoundToInt32(StoredPosition->x / Grid) * Grid;
				StoredPosition->y = EMath::RoundToInt32(StoredPosition->y / Grid) * Grid;
				EString AlignError;
				InDocument.CommitSourceText(InDocument.BuildSerializedJson(), AlignError);
				InDocument.Commands.CommitTransaction(InDocument.CaptureSnapshot());
				SetStatus(EString("Node aligned to grid."), TRUE);
			}
		}
		ImGui::SameLine();
		FAnimationLayoutState& Layout = EAnimationEditorLayout::State(EAnimationDocumentKind::ANIM_GRAPH);
		bool bSourceVisible = (Layout.bBottomOpen != FALSE);
		if (ImGui::Checkbox("Source", &bSourceVisible))
		{
			Layout.bBottomOpen = (bSourceVisible != false) ? TRUE : FALSE;
			EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::ANIM_GRAPH);
		}
		ImGui::SameLine();
		if (ImGui::Button("Apply"))
		{
			EString Error;
			const BOOL32 bSucceeded = InDocument.Apply(Error);
			SetStatus((bSucceeded != FALSE) ? EString("Applied.") : Error, bSucceeded);
		}
		ImGui::SameLine();
		if (ImGui::Button("Save"))
		{
			EString Error;
			const BOOL32 bSucceeded = InDocument.Save(Error);
			SetStatus((bSucceeded != FALSE) ? EString("Saved.") : Error, bSucceeded);
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload"))
		{
			EString Error;
			const BOOL32 bSucceeded = InDocument.Reload(Error);
			SetStatus((bSucceeded != FALSE) ? EString("Reloaded.") : Error, bSucceeded);
			if (bSucceeded != FALSE)
			{
				m_InspectorNode = EString();
				m_InspectorParameter = EString();
				m_SourceDocument = nullptr;
			}
		}
		ImGui::SameLine();
		if (InDocument.IsDirty())
		{
			ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Unsaved changes");
		}
		else if (InDocument.IsDraftValid())
		{
			ImGui::TextDisabled("Saved / valid");
		}
		else
		{
			ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Draft invalid");
		}
	}

	void FAnimGraphEditorPanel::DrawLayout(FAnimGraphDocument& InDocument)
	{
		const ImVec2 Available = ImGui::GetContentRegionAvail();
		const FAnimationLayoutMetrics Layout = EAnimationEditorLayout::Resolve(
			EAnimationDocumentKind::ANIM_GRAPH, Available.x, Available.y);
		if (Layout.bPreviewFocused != FALSE)
		{
			m_PreviewPanel.Draw(InDocument);
			return;
		}
		if (Layout.ContentHeight <= 0.0f)
		{
			return;
		}
		FAnimationLayoutState& LayoutState = EAnimationEditorLayout::State(EAnimationDocumentKind::ANIM_GRAPH);
		const FAnimationLayoutState Defaults = EAnimationEditorLayout::GetDefaultState(EAnimationDocumentKind::ANIM_GRAPH);

		if (ImGui::BeginChild("##anim_graph_main", ImVec2(0.0f, Layout.ContentHeight), false))
		{
			FLOAT LeftWidth = Layout.LeftWidth;
			if (Layout.bLeftVisible != FALSE)
			{
				if (ImGui::BeginChild("##anim_graph_left", ImVec2(LeftWidth, 0.0f), true))
				{
					DrawNodeList(InDocument);
					ImGui::Separator();
					DrawParameterList(InDocument);
				}
				ImGui::EndChild();
				ImGui::SameLine();
				const FLOAT LeftMinSecond = 180.0f + ((Layout.bRightVisible != FALSE)
					? (Layout.RightWidth + FEditorSplitter::GetVerticalCost()) : 0.0f);
				if (FEditorSplitter::Vertical("##anim_graph_left_split", LeftWidth, 180.0f, LeftMinSecond
					, Layout.TotalWidth, Layout.ContentHeight
					, Defaults.LeftRatio * Layout.TotalWidth) != FALSE)
				{
					LayoutState.LeftRatio = EMath::Clamp(LeftWidth / Layout.TotalWidth, 0.10f, 0.40f);
					EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::ANIM_GRAPH);
				}
				ImGui::SameLine();
			}
			if (ImGui::BeginChild("##anim_graph_center", ImVec2(Layout.CenterWidth, 0.0f), false))
			{
				DrawCanvas(InDocument);
			}
			ImGui::EndChild();
			if (Layout.bRightVisible != FALSE)
			{
				ImGui::SameLine();
				FLOAT RightWidth = Layout.RightWidth;
				if (FEditorSplitter::VerticalInverted(PE_TEXT("##anim_graph_right_split"), RightWidth, 280.0f, 180.0f
					, Layout.TotalWidth, Layout.ContentHeight
					, Defaults.RightRatio * Layout.TotalWidth) != FALSE)
				{
					LayoutState.RightRatio = EMath::Clamp(RightWidth / Layout.TotalWidth, 0.20f, 0.60f);
					EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::ANIM_GRAPH);
				}
				ImGui::SameLine();
				if (ImGui::BeginChild("##anim_graph_right", ImVec2(Layout.RightWidth, 0.0f), true))
				{
					FLOAT PreviewHeight = Layout.RightPreviewHeight;
					if (ImGui::BeginChild("##anim_graph_preview", ImVec2(0.0f, PreviewHeight), false))
					{
						m_PreviewPanel.Draw(InDocument);
					}
					ImGui::EndChild();
					if (FEditorSplitter::Horizontal("##anim_graph_preview_split", PreviewHeight
						, 160.0f, 100.0f, Layout.ContentHeight
						, Defaults.EditorPreviewRatio * Layout.ContentHeight) != FALSE)
					{
						LayoutState.EditorPreviewRatio = EMath::Clamp(PreviewHeight / Layout.ContentHeight
							, 0.30f, 0.80f);
						EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::ANIM_GRAPH);
					}
					if (ImGui::BeginChild("##anim_graph_inspector", ImVec2(0.0f, 0.0f), false))
					{
						DrawInspector(InDocument);
						ImGui::Separator();
						DrawDiagnostics(InDocument);
					}
					ImGui::EndChild();
				}
				ImGui::EndChild();
			}
		}
		ImGui::EndChild();

		if ((Layout.bBottomVisible != FALSE) && (Layout.BottomHeight > 0.0f))
		{
			FLOAT BottomHeight = Layout.BottomHeight;
			if (FEditorSplitter::HorizontalInverted("##anim_graph_source_split", BottomHeight, 120.0f, 120.0f
				, Layout.TotalHeight, Defaults.BottomRatio * Layout.TotalHeight) != FALSE)
			{
				LayoutState.BottomRatio = EMath::Clamp(BottomHeight / Layout.TotalHeight, 0.10f, 0.55f);
				EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::ANIM_GRAPH);
			}
			if (ImGui::BeginChild("##anim_graph_source_area", ImVec2(0.0f, BottomHeight), true))
			{
				DrawSourcePanel(InDocument);
			}
			ImGui::EndChild();
		}
	}

	void FAnimGraphEditorPanel::DrawNodeList(FAnimGraphDocument& InDocument)
	{
		const EAnimGraph* Graph = InDocument.GetDraftGraph();
		ImGui::TextDisabled("Nodes");
		if (!Graph)
		{
			return;
		}
		for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
		{
			const EAnimGraphNode& Node = Graph->Nodes[NodeIndex];
			EString Label = Node.Name + EString("  [") + EString(GetGraphNodeTypeText(Node.Type)) + EString("]");
			const BOOL32 bSelected = ((InDocument.Selection.Type == EEditorSelectionType::GRAPH_NODE)
				&& (InDocument.Selection.ObjectId == Node.Name)) ? TRUE : FALSE;
			if (ImGui::Selectable(*Label, bSelected))
			{
				InDocument.Selection.Type = EEditorSelectionType::GRAPH_NODE;
				InDocument.Selection.ObjectId = Node.Name;
			}
		}
	}

	void FAnimGraphEditorPanel::DrawParameterList(FAnimGraphDocument& InDocument)
	{
		const EAnimGraph* Graph = InDocument.GetDraftGraph();
		ImGui::TextDisabled("Parameters");
		if (ImGui::SmallButton("Add Parameter"))
		{
			EString Name;
			EString Error;
			if (InDocument.AddParameter(Name, Error))
			{
				InDocument.Selection.Type = EEditorSelectionType::GRAPH_PARAMETER;
				InDocument.Selection.ObjectId = Name;
				SetStatus(EString("Added parameter ") + Name, TRUE);
			}
			else
			{
				SetStatus(Error, FALSE);
			}
		}
		if (!Graph)
		{
			return;
		}
		for (INT32 ParameterIndex = 0; ParameterIndex < Graph->Parameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& Parameter = Graph->Parameters[ParameterIndex];
			EString Label = Parameter.Name;
			if (Parameter.Type == EAnimParameterValueType::Bool)
			{
				Label += EString("  [bool]");
			}
			else if (Parameter.Type == EAnimParameterValueType::Trigger)
			{
				Label += EString("  [trigger]");
			}
			else if (Parameter.Type == EAnimParameterValueType::Vector)
			{
				Label += EString("  [vector]");
			}
			else if (Parameter.Type == EAnimParameterValueType::Enum)
			{
				Label += EString("  [enum]");
			}
			else
			{
				Label += EString("  [float]");
			}
			const BOOL32 bSelected = ((InDocument.Selection.Type == EEditorSelectionType::GRAPH_PARAMETER)
				&& (InDocument.Selection.ObjectId == Parameter.Name)) ? TRUE : FALSE;
			if (ImGui::Selectable(*Label, bSelected))
			{
				InDocument.Selection.Type = EEditorSelectionType::GRAPH_PARAMETER;
				InDocument.Selection.ObjectId = Parameter.Name;
			}
		}
	}

	void FAnimGraphEditorPanel::DrawCanvas(FAnimGraphDocument& InDocument)
	{
		const EAnimGraph* Graph = InDocument.GetDraftGraph();
		if (!Graph)
		{
			ImGui::TextDisabled("No graph data.");
			return;
		}
		if (m_LastGraphDocument != &InDocument)
		{
			m_LastGraphDocument = &InDocument;
			m_GraphPan = ImVec2(0.0f, 0.0f);
			m_GraphZoom = 1.0f;
			m_bGraphPanning = FALSE;
			m_GraphPanButton = -1;
			m_bGraphFitRequested = TRUE;
		}
		for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
		{
			const EString& Name = Graph->Nodes[NodeIndex].Name;
			if (!InDocument.NodePositions.FindValueAsPtr(Name))
			{
				InDocument.NodePositions.Add(Name, ImVec2(40.0f + (NodeIndex % 3) * 260.0f
					, 40.0f + (NodeIndex / 3) * 130.0f));
			}
		}

		ImGui::BeginChild("##anim_graph_canvas", ImVec2(0.0f, 0.0f), true
			, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		const ImVec2 Origin = ImGui::GetCursorScreenPos();
		const ImVec2 Available = ImGui::GetContentRegionAvail();
		const ImVec2 CanvasSize(EMath::Max(Available.x, 120.0f), EMath::Max(Available.y, 120.0f));
		if (m_PendingCenterNode.Length() > 0u)
		{
			if (const ImVec2* NodePosition = InDocument.NodePositions.FindValueAsPtr(m_PendingCenterNode))
			{
				constexpr FLOAT NodeWidth = 190.0f;
				constexpr FLOAT NodeHeight = 60.0f;
				m_GraphPan.x = (CanvasSize.x * 0.5f)
					- ((NodePosition->x + NodeWidth * 0.5f) * m_GraphZoom);
				m_GraphPan.y = (CanvasSize.y * 0.5f)
					- ((NodePosition->y + NodeHeight * 0.5f) * m_GraphZoom);
			}
			m_PendingCenterNode = EString();
		}
		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		constexpr FLOAT NodeWidth = 190.0f;
		const ImGuiIO& IO = ImGui::GetIO();

		if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
		{
			if (IO.MouseWheel != 0.0f)
			{
				const ImVec2 Mouse = IO.MousePos;
				const ImVec2 LocalBefore((Mouse.x - Origin.x - m_GraphPan.x) / m_GraphZoom
					, (Mouse.y - Origin.y - m_GraphPan.y) / m_GraphZoom);
				m_GraphZoom = EMath::Clamp(m_GraphZoom * ((IO.MouseWheel > 0.0f) ? 1.1f : 0.9f), 0.2f, 3.0f);
				m_GraphPan.x = Mouse.x - Origin.x - LocalBefore.x * m_GraphZoom;
				m_GraphPan.y = Mouse.y - Origin.y - LocalBefore.y * m_GraphZoom;
			}
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
			{
				m_bGraphPanning = TRUE;
				m_GraphPanButton = static_cast<INT32>(ImGuiMouseButton_Middle);
			}
			if ((IO.WantTextInput == false) && (ImGui::IsKeyPressed(ImGuiKey_Home, false) != false))
			{
				m_bGraphFitRequested = TRUE;
			}
			if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
			{
				m_PendingLinkSource = EString();
			}
		}
		if (m_bGraphPanning != FALSE)
		{
			const BOOL32 bPanDown = ((m_GraphPanButton == static_cast<INT32>(ImGuiMouseButton_Left))
				? ImGui::IsMouseDown(ImGuiMouseButton_Left)
				: ((m_GraphPanButton == static_cast<INT32>(ImGuiMouseButton_Middle))
					? ImGui::IsMouseDown(ImGuiMouseButton_Middle) : FALSE));
			if (bPanDown != FALSE)
			{
				m_GraphPan.x += IO.MouseDelta.x;
				m_GraphPan.y += IO.MouseDelta.y;
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
			}
			else
			{
				m_bGraphPanning = FALSE;
				m_GraphPanButton = -1;
			}
		}

		FLOAT MinX = FLT_MAX;
		FLOAT MinY = FLT_MAX;
		FLOAT MaxX = -FLT_MAX;
		FLOAT MaxY = -FLT_MAX;
		for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
		{
			const ImVec2* Stored = InDocument.NodePositions.FindValueAsPtr(Graph->Nodes[NodeIndex].Name);
			const ImVec2 Local = (Stored ? *Stored : ImVec2(40.0f, 40.0f));
			MinX = EMath::Min(MinX, Local.x);
			MinY = EMath::Min(MinY, Local.y);
			MaxX = EMath::Max(MaxX, Local.x + NodeWidth);
			MaxY = EMath::Max(MaxY, Local.y + GetGraphNodeHeight(Graph->Nodes[NodeIndex]));
		}
		if ((m_bGraphFitRequested != FALSE) && (MinX <= MaxX))
		{
			const FLOAT GraphWidth = EMath::Max(MaxX - MinX, 1.0f);
			const FLOAT GraphHeight = EMath::Max(MaxY - MinY, 1.0f);
			m_GraphZoom = EMath::Clamp(EMath::Min((CanvasSize.x - 40.0f) / GraphWidth
				, (CanvasSize.y - 40.0f) / GraphHeight), 0.2f, 1.5f);
			m_GraphPan.x = (CanvasSize.x - GraphWidth * m_GraphZoom) * 0.5f - MinX * m_GraphZoom;
			m_GraphPan.y = (CanvasSize.y - GraphHeight * m_GraphZoom) * 0.5f - MinY * m_GraphZoom;
			m_bGraphFitRequested = FALSE;
		}

		const FLOAT Zoom = m_GraphZoom;
		const FLOAT PortRadius = 7.0f * EMath::Max(Zoom, 0.6f);
		ImGui::SetCursorScreenPos(Origin);
		ImGui::SetNextItemAllowOverlap();
		ImGui::InvisibleButton("##anim_graph_canvas_bg", CanvasSize);
		const BOOL32 bCanvasClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
		if ((ImGui::IsItemHovered()) || (ImGui::IsItemActive()))
		{
			ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
		}

		auto GraphToScreen = [this, &Origin](const ImVec2& InLocal) -> ImVec2
		{
			return ImVec2(Origin.x + m_GraphPan.x + InLocal.x * m_GraphZoom
				, Origin.y + m_GraphPan.y + InLocal.y * m_GraphZoom);
		};
		auto GetNodePosition = [&InDocument](const EString& InName) -> ImVec2
		{
			const ImVec2* Stored = InDocument.NodePositions.FindValueAsPtr(InName);
			return (Stored ? *Stored : ImVec2(40.0f, 40.0f));
		};
		auto GetNodeHeight = [Graph](const EString& InName) -> FLOAT
		{
			const EAnimGraphNode* Found = FindNodeByName(Graph, InName);
			return (Found ? GetGraphNodeHeight(*Found) : 96.0f);
		};
		auto GetInputPort = [&GraphToScreen, &GetNodePosition, NodeWidth](const EString& InName
			, INT32 InInputIndex) -> ImVec2
		{
			const ImVec2 Local = GetNodePosition(InName);
			return GraphToScreen(ImVec2(Local.x, Local.y + 30.0f + InInputIndex * 20.0f));
		};
		auto GetOutputPort = [&GraphToScreen, &GetNodePosition, &GetNodeHeight, NodeWidth](const EString& InName) -> ImVec2
		{
			const ImVec2 Local = GetNodePosition(InName);
			return GraphToScreen(ImVec2(Local.x + NodeWidth, Local.y + GetNodeHeight(InName) * 0.5f));
		};

		const ImU32 EdgeColor = IM_COL32(170, 180, 200, 180);
		for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
		{
			const EAnimGraphNode& Node = Graph->Nodes[NodeIndex];
			for (INT32 InputIndex = 0; InputIndex < Node.InputNames.Num(); InputIndex++)
			{
				const EAnimGraphNode* SourceNode = FindNodeByName(Graph, Node.InputNames[InputIndex]);
				if (!SourceNode)
				{
					continue;
				}
				const ImVec2 From = GetOutputPort(SourceNode->Name);
				const ImVec2 To = GetInputPort(Node.Name, InputIndex);
				DrawList->AddLine(From, To, EdgeColor, 2.0f * EMath::Max(Zoom, 0.6f));
				DrawList->AddCircleFilled(To, PortRadius * 0.7f, IM_COL32(120, 190, 255, 220));
			}
		}
		if (m_PendingLinkSource.Length() > 0u)
		{
			const ImVec2 From = GetOutputPort(m_PendingLinkSource);
			DrawList->AddLine(From, IO.MousePos, IM_COL32(255, 205, 90, 230), 2.0f);
		}

		BOOL32 bStopGraph = FALSE;
		for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
		{
			const EAnimGraphNode& Node = Graph->Nodes[NodeIndex];
			ImVec2* StoredPosition = InDocument.NodePositions.FindValueAsPtr(Node.Name);
			const ImVec2 Position = GraphToScreen(StoredPosition ? *StoredPosition : ImVec2(40.0f, 40.0f));
			const ImVec2 NodeSize(NodeWidth * Zoom, GetGraphNodeHeight(Node) * Zoom);
			const BOOL32 bSelected = ((InDocument.Selection.Type == EEditorSelectionType::GRAPH_NODE)
				&& (InDocument.Selection.ObjectId == Node.Name)) ? TRUE : FALSE;
			const ImU32 NodeColor = (bSelected != FALSE) ? IM_COL32(90, 120, 190, 255) : IM_COL32(55, 60, 72, 255);
			DrawList->AddRectFilled(Position, ImVec2(Position.x + NodeSize.x, Position.y + NodeSize.y)
				, NodeColor, 5.0f * Zoom);
			DrawList->AddRect(Position, ImVec2(Position.x + NodeSize.x, Position.y + NodeSize.y)
				, (bSelected != FALSE) ? IM_COL32(255, 205, 90, 255) : IM_COL32(120, 130, 150, 255)
				, 5.0f * Zoom);
			DrawList->AddText(ImGui::GetFont(), ImGui::GetFontSize() * Zoom
				, ImVec2(Position.x + 9.0f * Zoom, Position.y + 7.0f * Zoom)
				, IM_COL32(235, 235, 245, 255), *Node.Name);
			DrawList->AddText(ImGui::GetFont(), ImGui::GetFontSize() * Zoom * 0.85f
				, ImVec2(Position.x + 9.0f * Zoom, Position.y + 27.0f * Zoom)
				, IM_COL32(170, 190, 220, 255), GetGraphNodeTypeText(Node.Type));
			EString Summary = Node.ClipName;
			if (Node.Type == EAnimGraphNodeType::BlendSpace)
			{
				Summary = Node.BlendSpaceName;
			}
			else if (Node.Type == EAnimGraphNodeType::Output)
			{
				Summary = Node.InputNames.Num() > 0 ? Node.InputNames[0] : EString();
			}
			else if ((Node.Type == EAnimGraphNodeType::CachedPoseSave)
				|| (Node.Type == EAnimGraphNodeType::CachedPoseRestore))
			{
				Summary = Node.CacheName.Length() > 0u ? Node.CacheName : Node.Name;
			}
			else if (Node.Type == EAnimGraphNodeType::StateMachine)
			{
				Summary = Node.StateMachineAssetName;
			}
			else if (Node.Type == EAnimGraphNodeType::SubGraph)
			{
				Summary = Node.SubGraphAssetName;
			}
			if (Summary.Length() > 0u)
			{
				DrawList->AddText(ImGui::GetFont(), ImGui::GetFontSize() * Zoom * 0.8f
					, ImVec2(Position.x + 9.0f * Zoom, Position.y + 50.0f * Zoom)
					, IM_COL32(150, 160, 180, 255), *Summary);
			}

			ImGui::PushID(*Node.Name);
			ImGui::SetCursorScreenPos(Position);
			ImGui::SetNextItemAllowOverlap();
			ImGui::InvisibleButton("##node", NodeSize);
			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				InDocument.Selection.Type = EEditorSelectionType::GRAPH_NODE;
				InDocument.Selection.ObjectId = Node.Name;
			}
			// Double-click opens the composite node's inline document. A StateMachine node
			// without a machine creates one first, so the block is editable from the canvas.
			BOOL32 bOpenSubDocument = FALSE;
			if ((ImGui::IsItemHovered() != false) && (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) != false))
			{
				if (Node.Type == EAnimGraphNodeType::StateMachine)
				{
					if (Node.StateMachineAssetName.Length() > 0u)
					{
						RequestStateMachineView(Node.StateMachineAssetName);
						bOpenSubDocument = TRUE;
					}
					else
					{
						EString MachineName;
						if (RunMutation(InDocument, [&InDocument, &Node, &MachineName](EString& OutError) -> BOOL32
						{
							return InDocument.CreateInlineStateMachineForNode(Node.Name, MachineName, OutError);
						}, EString("Inline StateMachine created.")))
						{
							RequestStateMachineView(MachineName);
							bOpenSubDocument = TRUE;
						}
					}
				}
				else if ((Node.Type == EAnimGraphNodeType::SubGraph) && (Node.SubGraphAssetName.Length() > 0u))
				{
					RequestSubGraphView(Node.SubGraphAssetName);
					bOpenSubDocument = TRUE;
				}
			}
			if (bOpenSubDocument != FALSE)
			{
				ImGui::PopID();
				bStopGraph = TRUE;
				break;
			}
			if ((ImGui::IsItemHovered() != false) && (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) == false))
			{
				if (Node.Type == EAnimGraphNodeType::StateMachine)
				{
					ImGui::SetTooltip((Node.StateMachineAssetName.Length() > 0u)
						? "Double-click to edit this inline StateMachine."
						: "Double-click to create an inline StateMachine for this node.");
				}
				else if (Node.Type == EAnimGraphNodeType::SubGraph)
				{
					ImGui::SetTooltip("Double-click to open this SubGraph.");
				}
			}
			if (ImGui::BeginPopupContextItem("##node_menu"))
			{
				InDocument.Selection.Type = EEditorSelectionType::GRAPH_NODE;
				InDocument.Selection.ObjectId = Node.Name;
				if ((Node.Type == EAnimGraphNodeType::StateMachine) && (Node.StateMachineAssetName.Length() > 0u)
					&& (ImGui::MenuItem("Open StateMachine")))
				{
					RequestStateMachineView(Node.StateMachineAssetName);
					ImGui::EndPopup();
					ImGui::PopID();
					bStopGraph = TRUE;
					break;
				}
				if ((Node.Type == EAnimGraphNodeType::SubGraph) && (Node.SubGraphAssetName.Length() > 0u)
					&& (ImGui::MenuItem("Open SubGraph")))
				{
					RequestSubGraphView(Node.SubGraphAssetName);
					ImGui::EndPopup();
					ImGui::PopID();
					bStopGraph = TRUE;
					break;
				}
				if (ImGui::MenuItem("Delete Node", nullptr, false, Node.Type != EAnimGraphNodeType::Output))
				{
					const EString NodeName = Node.Name;
					if (RunMutation(InDocument, [&InDocument, &NodeName](EString& OutError) -> BOOL32
					{
						return InDocument.DeleteNode(NodeName, OutError);
					}, EString("Node deleted.")))
					{
						InDocument.Selection.Clear();
						ImGui::EndPopup();
						ImGui::PopID();
						bStopGraph = TRUE;
						break;
					}
				}
				ImGui::EndPopup();
			}
			BOOL32 bNodeMoved = FALSE;
			if ((ImGui::IsItemActivated()) && (StoredPosition))
			{
				InDocument.Commands.BeginTransaction(InDocument.CaptureSnapshot());
			}
			if ((ImGui::IsItemActive()) && (StoredPosition))
			{
				const ImVec2 MouseDelta = IO.MouseDelta;
				if ((MouseDelta.x != 0.0f) || (MouseDelta.y != 0.0f))
				{
					StoredPosition->x += MouseDelta.x / Zoom;
					StoredPosition->y += MouseDelta.y / Zoom;
					if (m_bSnapToGrid != FALSE)
					{
						const FLOAT Grid = EMath::Max(m_NodeGridSize, 1.0f);
						StoredPosition->x = EMath::RoundToInt32(StoredPosition->x / Grid) * Grid;
						StoredPosition->y = EMath::RoundToInt32(StoredPosition->y / Grid) * Grid;
					}
					bNodeMoved = TRUE;
				}
			}
			if (ImGui::IsItemDeactivated())
			{
				if (bNodeMoved != FALSE)
				{
					EString Error;
					InDocument.CommitSourceText(InDocument.BuildSerializedJson(), Error);
					InDocument.Commands.CommitTransaction(InDocument.CaptureSnapshot());
				}
				else
				{
					InDocument.Commands.CancelTransaction();
				}
				if (bNodeMoved != FALSE)
				{
					ImGui::PopID();
					bStopGraph = TRUE;
					break;
				}
			}

			// Output port: start a link.
			ImGui::SetCursorScreenPos(ImVec2(GetOutputPort(Node.Name).x - PortRadius
				, GetOutputPort(Node.Name).y - PortRadius));
			ImGui::SetNextItemAllowOverlap();
			ImGui::InvisibleButton("##out_port", ImVec2(PortRadius * 2.0f, PortRadius * 2.0f));
			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				m_PendingLinkSource = Node.Name;
			}
			DrawList->AddCircleFilled(GetOutputPort(Node.Name), PortRadius, IM_COL32(110, 220, 140, 255));

			// Input ports: finish a link, or clear it with right click.
			for (INT32 InputIndex = 0; InputIndex < Node.InputNames.Num(); InputIndex++)
			{
				const ImVec2 Port = GetInputPort(Node.Name, InputIndex);
				ImGui::SetCursorScreenPos(ImVec2(Port.x - PortRadius, Port.y - PortRadius));
				ImGui::SetNextItemAllowOverlap();
				const EString InputPortLabel = EString("##in_port") + ToString(InputIndex);
				ImGui::InvisibleButton(*InputPortLabel, ImVec2(PortRadius * 2.0f, PortRadius * 2.0f));
				if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
				{
					if (m_PendingLinkSource.Length() > 0u)
					{
						TArray<EString> Inputs = Node.InputNames;
						Inputs.SetNum(GetGraphNodeInputCount(Node));
						Inputs[InputIndex] = m_PendingLinkSource;
						const EString NodeName = Node.Name;
						if (RunMutation(InDocument, [&InDocument, &NodeName, &Inputs](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeInputs(NodeName, Inputs, OutError);
						}, EString("Input linked.")))
						{
							m_PendingLinkSource = EString();
							bStopGraph = TRUE;
							break;
						}
					}
				}
				else if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
				{
					TArray<EString> Inputs = Node.InputNames;
					Inputs.SetNum(GetGraphNodeInputCount(Node));
					Inputs[InputIndex] = EString();
					EString Error;
					const BOOL32 bSucceeded = InDocument.SetNodeInputs(Node.Name, Inputs, Error);
					SetStatus((bSucceeded != FALSE) ? EString("Input cleared.") : Error, bSucceeded);
					if (bSucceeded != FALSE)
					{
						bStopGraph = TRUE;
						break;
					}
				}
				DrawList->AddCircleFilled(Port, PortRadius, IM_COL32(120, 190, 255, 255));
			}
			ImGui::PopID();
			if (bStopGraph != FALSE)
			{
				break;
			}
		}

		const BOOL32 bCanvasPressed = ((bCanvasClicked != FALSE)
			|| ((ImGui::IsMouseClicked(ImGuiMouseButton_Left) != false)
				&& (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) != false))) ? TRUE : FALSE;
		if (bCanvasPressed != FALSE)
		{
			const ImVec2 MousePosition = IO.MousePos;
			const BOOL32 bInsideCanvas = ((MousePosition.x >= Origin.x)
				&& (MousePosition.x <= Origin.x + CanvasSize.x)
				&& (MousePosition.y >= Origin.y)
				&& (MousePosition.y <= Origin.y + CanvasSize.y)) ? TRUE : FALSE;
			BOOL32 bOverGraphItem = FALSE;
			for (INT32 NodeIndex = 0; (NodeIndex < Graph->Nodes.Num()) && (bOverGraphItem == FALSE); NodeIndex++)
			{
				const ImVec2 Position = GraphToScreen(GetNodePosition(Graph->Nodes[NodeIndex].Name));
				const ImVec2 NodeSize(NodeWidth * Zoom
					, GetGraphNodeHeight(Graph->Nodes[NodeIndex]) * Zoom);
				const FLOAT Left = Position.x - PortRadius;
				const FLOAT Top = Position.y - PortRadius;
				const FLOAT Right = Position.x + NodeSize.x + PortRadius;
				const FLOAT Bottom = Position.y + NodeSize.y + PortRadius;
				if ((MousePosition.x >= Left) && (MousePosition.x <= Right)
					&& (MousePosition.y >= Top) && (MousePosition.y <= Bottom))
				{
					bOverGraphItem = TRUE;
				}
			}
			if ((bOverGraphItem == FALSE) && (bInsideCanvas != FALSE))
			{
				// Left-drag on empty canvas pans the graph like middle-drag. Nodes and ports
				// keep their own click/drag behavior.
				m_bGraphPanning = TRUE;
				m_GraphPanButton = static_cast<INT32>(ImGuiMouseButton_Left);
			}
		}
		ImGui::EndChild();
	}

	void FAnimGraphEditorPanel::DrawInspector(FAnimGraphDocument& InDocument)
	{
		if (InDocument.Selection.Type == EEditorSelectionType::GRAPH_NODE)
		{
			DrawNodeInspector(InDocument, InDocument.Selection.ObjectId);
		}
		else if (InDocument.Selection.Type == EEditorSelectionType::GRAPH_PARAMETER)
		{
			DrawParameterInspector(InDocument, InDocument.Selection.ObjectId);
		}
		else
		{
			const EAnimGraph* Graph = InDocument.GetDraftGraph();
			ImGui::TextDisabled("Inspector");
			if (Graph)
			{
				ImGui::TextWrapped("%s", *Graph->Name);
				ImGui::TextDisabled("Animation: %s", *Graph->AnimationAssetName);
				ImGui::TextDisabled("%d nodes, %d parameters", Graph->Nodes.Num(), Graph->Parameters.Num());
				ImGui::TextDisabled("Click a node or parameter.");
			}
		}
	}

	const EAnimGraphNode* FAnimGraphEditorPanel::FindNode(const FAnimGraphDocument& InDocument
		, const EString& InName)const
	{
		return FindNodeByName(InDocument.GetDraftGraph(), InName);
	}

	void FAnimGraphEditorPanel::ResetInspectorBuffers(const EAnimGraphNode* InNode)
	{
		m_NameBuffer.SetText(InNode ? InNode->Name : EString());
		m_ClipBuffer.SetText(InNode ? InNode->ClipName : EString());
		m_AnimationBuffer.SetText(InNode ? InNode->AnimationAssetName : EString());
		m_ReferenceBuffer.SetText(InNode ? InNode->ReferenceClipName : EString());
		m_BlendSpaceBuffer.SetText(InNode ? InNode->BlendSpaceName : EString());
		m_StateMachineBuffer.SetText(InNode ? InNode->StateMachineAssetName : EString());
		m_SubGraphBuffer.SetText(InNode ? InNode->SubGraphAssetName : EString());
		m_SlotBuffer.SetText(InNode ? InNode->SlotName : EString());
		m_CurveBuffer.SetText(InNode ? InNode->CurveName.ToString() : EString());
		m_BoneBuffer.SetText(InNode ? InNode->BoneName : EString());
		m_RetargetBuffer.SetText(InNode ? InNode->RetargetAssetName : EString());
		m_MotionDatabaseBuffer.SetText(InNode ? InNode->MotionDatabaseName : EString());
		m_SourceSkeletonBuffer.SetText(InNode ? InNode->SourceSkeletonName : EString());
		m_SourceAnimationBuffer.SetText(InNode ? InNode->SourceAnimationAssetName : EString());
		m_MaskBuffer.SetText(InNode ? JoinMask(InNode->BoneMask) : EString());
		m_CacheBuffer.SetText(InNode ? InNode->CacheName : EString());
	}

	void FAnimGraphEditorPanel::DrawNodeInspector(FAnimGraphDocument& InDocument, const EString& InNodeName)
	{
		const EAnimGraph* Graph = InDocument.GetDraftGraph();
		const EAnimGraphNode* Node = FindNode(InDocument, InNodeName);
		if (!Graph || !Node)
		{
			ImGui::TextDisabled("No node selected.");
			return;
		}
		if (m_InspectorNode != InNodeName)
		{
			m_InspectorNode = InNodeName;
			m_PendingSubGraphChild = EString();
			ResetInspectorBuffers(Node);
		}

		ImGui::Text("Node: %s", *Node->Name);
		ImGui::TextDisabled("Type: %s", GetGraphNodeTypeText(Node->Type));

		// Name/rename.
		ImGui::InputText("##node_name", m_NameBuffer.GetData(), m_NameBuffer.GetCapacity());
		ImGui::SameLine();
		if (ImGui::Button("Rename"))
		{
			EString Error;
			const BOOL32 bSucceeded = InDocument.RenameNode(Node->Name, m_NameBuffer.ToString(), Error);
			SetStatus((bSucceeded != FALSE) ? EString("Renamed.") : Error, bSucceeded);
			if (bSucceeded != FALSE)
			{
				m_InspectorNode = m_NameBuffer.ToString();
				InDocument.Selection.ObjectId = m_InspectorNode;
				return;
			}
		}

		// Inputs.
		const INT32 InputCount = GetGraphNodeInputCount(*Node);
		const BOOL32 bBlendList = ((Node->Type == EAnimGraphNodeType::BlendList)
			&& (Node->InputNames.Num() >= 2)) ? TRUE : FALSE;
		auto BuildBlendWeights = [Node, InputCount](TArray<FLOAT>& OutWeights) -> void
		{
			OutWeights.SetNum(InputCount);
			for (INT32 WeightIndex = 0; WeightIndex < InputCount; WeightIndex++)
			{
				if (WeightIndex < Node->InputWeights.Num())
				{
					OutWeights[WeightIndex] = Node->InputWeights[WeightIndex];
				}
				else if ((InputCount == 2) && (Node->InputWeights.Num() <= 0))
				{
					// Seed the N-mode arrays from the legacy scalar weight.
					const FLOAT LegacyWeight = EMath::Clamp(Node->Weight, 0.0f, 1.0f);
					OutWeights[WeightIndex] = (WeightIndex == 0) ? (1.0f - LegacyWeight) : LegacyWeight;
				}
				else
				{
					OutWeights[WeightIndex] = 1.0f / static_cast<FLOAT>(InputCount);
				}
			}
		};
		auto BuildBlendParameters = [Node, InputCount](TArray<EString>& OutParameters) -> void
		{
			OutParameters.SetNum(InputCount);
			for (INT32 ParameterIndex = 0; ParameterIndex < InputCount; ParameterIndex++)
			{
				OutParameters[ParameterIndex] = (ParameterIndex < Node->InputWeightParameters.Num())
					? Node->InputWeightParameters[ParameterIndex] : EString();
			}
		};
		for (INT32 InputIndex = 0; InputIndex < InputCount; InputIndex++)
		{
			const EString Current = ((InputIndex < Node->InputNames.Num()) ? Node->InputNames[InputIndex] : EString());
			EString Preview = (Current.Length() > 0u) ? Current : EString("(none)");
			const EString Label = EString("Input ") + ToString(InputIndex);
			if (ImGui::BeginCombo(*Label, *Preview))
			{
				if (ImGui::Selectable("(none)", Current.Length() == 0u))
				{
					TArray<EString> Inputs = Node->InputNames;
					Inputs.SetNum(InputCount);
					Inputs[InputIndex] = EString();
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, &Inputs](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeInputs(Node->Name, Inputs, OutError);
					}, EString("Input cleared."));
				}
				for (INT32 CandidateIndex = 0; CandidateIndex < Graph->Nodes.Num(); CandidateIndex++)
				{
					const EAnimGraphNode& Candidate = Graph->Nodes[CandidateIndex];
					if ((Candidate.Name == Node->Name) || (Candidate.Type == EAnimGraphNodeType::Output))
					{
						continue;
					}
					if (ImGui::Selectable(*Candidate.Name, Candidate.Name == Current))
					{
						TArray<EString> Inputs = Node->InputNames;
						Inputs.SetNum(InputCount);
						Inputs[InputIndex] = Candidate.Name;
						EString Error;
						RunMutation(InDocument, [&InDocument, &Node, &Inputs](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeInputs(Node->Name, Inputs, OutError);
						}, EString("Input linked."));
					}
				}
				ImGui::EndCombo();
			}
			if (bBlendList != FALSE)
			{
				ImGui::PushID(InputIndex);
				TArray<FLOAT> Weights;
				BuildBlendWeights(Weights);
				ImGui::SetNextItemWidth(80.0f);
				ImGui::DragFloat("Weight", &Weights[InputIndex], 0.01f, 0.0f, 1.0f, "%.2f");
				if (ImGui::IsItemDeactivatedAfterEdit())
				{
					TArray<EString> Inputs = Node->InputNames;
					Inputs.SetNum(InputCount);
					TArray<EString> Parameters;
					BuildBlendParameters(Parameters);
					const EString NodeName = Node->Name;
					RunMutation(InDocument, [&InDocument, NodeName, Inputs, Weights, Parameters](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeBlendInputs(NodeName, Inputs, Weights, Parameters, OutError);
					}, EString("Blend weight updated."));
				}
				ImGui::SameLine();
				TArray<EString> Parameters;
				BuildBlendParameters(Parameters);
				const EString CurrentParameter = Parameters[InputIndex];
				if (ImGui::BeginCombo("Param"
					, *((CurrentParameter.Length() > 0u) ? CurrentParameter : EString("(constant)"))))
				{
					if (ImGui::Selectable("(constant)", CurrentParameter.Length() == 0u))
					{
						Parameters[InputIndex] = EString();
						TArray<EString> Inputs = Node->InputNames;
						Inputs.SetNum(InputCount);
						const EString NodeName = Node->Name;
						RunMutation(InDocument, [&InDocument, NodeName, Inputs, Weights, Parameters](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeBlendInputs(NodeName, Inputs, Weights, Parameters, OutError);
						}, EString("Blend parameter cleared."));
					}
					for (INT32 ParameterIndex = 0; ParameterIndex < Graph->Parameters.Num(); ParameterIndex++)
					{
						const FAnimParameterInit& GraphParameter = Graph->Parameters[ParameterIndex];
						if ((GraphParameter.Type != EAnimParameterValueType::Float)
							|| (GraphParameter.Name.Length() <= 0u))
						{
							continue;
						}
						if (ImGui::Selectable(*GraphParameter.Name, GraphParameter.Name == CurrentParameter))
						{
							Parameters[InputIndex] = GraphParameter.Name;
							TArray<EString> Inputs = Node->InputNames;
							Inputs.SetNum(InputCount);
							const EString NodeName = Node->Name;
							RunMutation(InDocument, [&InDocument, NodeName, Inputs, Weights, Parameters](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeBlendInputs(NodeName, Inputs, Weights, Parameters, OutError);
							}, EString("Blend parameter bound."));
						}
					}
					ImGui::EndCombo();
				}
				ImGui::SameLine();
				ImGui::BeginDisabled(InputCount <= 2);
				if (ImGui::Button("Remove"))
				{
					TArray<EString> Inputs = Node->InputNames;
					Inputs.SetNum(InputCount);
					Inputs.RemoveAt(InputIndex);
					Weights.RemoveAt(InputIndex);
					Parameters.RemoveAt(InputIndex);
					const EString NodeName = Node->Name;
					RunMutation(InDocument, [&InDocument, NodeName, Inputs, Weights, Parameters](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeBlendInputs(NodeName, Inputs, Weights, Parameters, OutError);
					}, EString("Blend input removed."));
				}
				ImGui::EndDisabled();
				ImGui::PopID();
			}
		}
		if (bBlendList != FALSE && InputCount < 16)
		{
			if (ImGui::Button("+ Input"))
			{
				TArray<EString> Inputs = Node->InputNames;
				Inputs.SetNum(InputCount);
				Inputs.Add(EString());
				TArray<FLOAT> Weights;
				BuildBlendWeights(Weights);
				Weights.Add(0.0f);
				TArray<EString> Parameters;
				BuildBlendParameters(Parameters);
				Parameters.Add(EString());
				const EString NodeName = Node->Name;
				RunMutation(InDocument, [&InDocument, NodeName, Inputs, Weights, Parameters](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeBlendInputs(NodeName, Inputs, Weights, Parameters, OutError);
				}, EString("Blend input added."));
			}
		}

		auto DrawFloatParameterCombo = [this, &InDocument, Graph, Node](const CHAR* InLabel
			, const EString& InCurrent, const EString& InField) -> void
		{
			const EString Preview = (InCurrent.Length() > 0u) ? InCurrent : EString("(constant)");
			const EString FullLabel = EString(InLabel) + EString("##") + InField;
			if (ImGui::BeginCombo(*FullLabel, *Preview))
			{
				if (ImGui::Selectable("(constant)", InCurrent.Length() == 0u))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, &InField](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldString(Node->Name, InField, EString(), OutError);
					}, EString("Parameter binding cleared."));
				}
				for (INT32 ParameterIndex = 0; ParameterIndex < Graph->Parameters.Num(); ParameterIndex++)
				{
					const FAnimParameterInit& Parameter = Graph->Parameters[ParameterIndex];
					if (Parameter.Type != EAnimParameterValueType::Float)
					{
						continue;
					}
					if (ImGui::Selectable(*Parameter.Name, Parameter.Name == InCurrent))
					{
						EString Error;
						RunMutation(InDocument, [&InDocument, &Node, &InField, &Parameter](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeFieldString(Node->Name, InField, Parameter.Name, OutError);
						}, EString("Parameter bound."));
					}
				}
				ImGui::EndCombo();
			}
		};

		auto DrawNodeAnimationField = [this, &InDocument, Node]() -> void
		{
			if (ImGui::InputText("Animation (empty = graph)", m_AnimationBuffer.GetData()
				, m_AnimationBuffer.GetCapacity(), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Animation")
						, m_AnimationBuffer.ToString(), OutError);
				}, EString("Node animation asset updated."));
			}
			const EString CurrentAnimation = ((Node->AnimationAssetName.Length() > 0u)
				? Node->AnimationAssetName : EString("(graph)"));
			if (ImGui::BeginCombo("##node_animation_list", *CurrentAnimation))
			{
				if (ImGui::Selectable("(graph)", Node->AnimationAssetName.Length() <= 0u))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldString(Node->Name, EString("Animation"), EString(), OutError);
					}, EString("Node animation asset cleared."));
				}
				const TArray<FAssetSourceEntry>& Entries = EAssetSourceRegistry::GetEntries();
				for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
				{
					const FAssetSourceEntry& Entry = Entries[EntryIndex];
					if ((Entry.Family != EAssetSourceFamilyType::ANIMATION) || (Entry.AssetName.Length() <= 0u))
					{
						continue;
					}
					if (ImGui::Selectable(*Entry.AssetName, Entry.AssetName == Node->AnimationAssetName))
					{
						EString Error;
						const EString SelectedName = Entry.AssetName;
						RunMutation(InDocument, [&InDocument, &Node, &SelectedName](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeFieldString(Node->Name, EString("Animation"), SelectedName, OutError);
						}, EString("Node animation asset selected."));
					}
				}
				ImGui::EndCombo();
			}
		};
		auto DrawClipField = [this, &InDocument, Graph, Node](const CHAR* InLabel, const EString& InCurrent
			, const EString& InField, const EString& InAnimationAssetName) -> void
		{
			if (ImGui::InputText(InLabel, m_ClipBuffer.GetData(), m_ClipBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, &InField, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, InField, m_ClipBuffer.ToString(), OutError);
				}, EString("Clip updated."));
			}
			// A clip dropdown when the node's (or the graph's) source animation asset is
			// available. A node-level asset wins, which is how cross-asset clips are authored.
			const EString& AnimationAssetName = ((InAnimationAssetName.Length() > 0u)
				? InAnimationAssetName : Graph->AnimationAssetName);
			const ESkeletonAnimationAsset* AnimationAsset = nullptr;
			if (AnimationAssetName.Length() > 0u)
			{
				EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, AnimationAssetName, AnimationAsset);
			}
			if (AnimationAsset && AnimationAsset->GetStoragedResource())
			{
				const ESkeletonAnimation* Animation = AnimationAsset->GetStoragedResource();
				const EString ClipComboLabel = EString("##clip_list") + InField;
				if (ImGui::BeginCombo(*ClipComboLabel, *InCurrent))
				{
					for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
					{
						const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
						if (Clip && ImGui::Selectable(*Clip->ClipName, Clip->ClipName == InCurrent))
						{
							EString Error;
							RunMutation(InDocument, [&InDocument, &Node, &InField, Clip](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, InField, Clip->ClipName, OutError);
							}, EString("Clip selected."));
						}
					}
					ImGui::EndCombo();
				}
			}
		};

		switch (Node->Type)
		{
		case EAnimGraphNodeType::Sequence:
			DrawNodeAnimationField();
			DrawClipField("Clip", Node->ClipName, EString("Clip"), Node->AnimationAssetName);
			{
				const CHAR* LoopNames[] = { "Once", "Repeat", "PingPong", "Clamp" };
				const CHAR* CurrentLoop = LoopNames[static_cast<INT32>(Node->LoopMode) % 4];
				if (ImGui::BeginCombo("Loop", CurrentLoop))
				{
					for (INT32 LoopIndex = 0; LoopIndex < 4; LoopIndex++)
					{
						if (ImGui::Selectable(LoopNames[LoopIndex], static_cast<INT32>(Node->LoopMode) == LoopIndex))
						{
							EString Error;
							static const CHAR* LoopTexts[] = { "Once", "Repeat", "PingPong", "Clamp" };
							RunMutation(InDocument, [&InDocument, &Node, LoopIndex](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, EString("Loop")
									, EString(LoopTexts[LoopIndex]), OutError);
							}, EString("Loop updated."));
						}
					}
					ImGui::EndCombo();
				}
			}
			{
				FLOAT Rate = Node->PlayRate;
				if (ImGui::DragFloat("Rate", &Rate, 0.01f, -10.0f, 10.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Rate](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Rate"), Rate, OutError);
					}, EString("Rate updated."));
				}
			}
			break;
		case EAnimGraphNodeType::BlendList:
		{
			FLOAT Weight = Node->Weight;
			if (ImGui::DragFloat("Weight", &Weight, 0.01f, 0.0f, 1.0f, "%.2f"))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, Weight](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldFloat(Node->Name, EString("Weight"), Weight, OutError);
				}, EString("Weight updated."));
			}
			DrawFloatParameterCombo("WeightParameter", Node->WeightParameter, EString("WeightParameter"));
			bool bInertialization = (Node->bBlendListInertialization != FALSE);
			if (ImGui::Checkbox("Inertialization", &bInertialization))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, bInertialization](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldBool(Node->Name, EString("Inertialization")
						, (bInertialization ? TRUE : FALSE), OutError);
				}, EString("Inertialization updated."));
			}
			ImGui::SameLine();
			ImGui::TextDisabled("discrete weight changes / N-input output");
			FLOAT BlendTime = Node->BlendTime;
			if (ImGui::DragFloat("BlendTime", &BlendTime, 0.01f, 0.0f, 2.0f, "%.2f"))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, BlendTime](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldFloat(Node->Name, EString("BlendTime"), BlendTime, OutError);
				}, EString("Blend time updated."));
			}
			bool bSyncPhases = (Node->bBlendListPhaseSync != FALSE);
			if (ImGui::Checkbox("Sync Phases", &bSyncPhases))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, bSyncPhases](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldBool(Node->Name, EString("SyncPhases")
						, (bSyncPhases ? TRUE : FALSE), OutError);
				}, EString("Phase sync updated."));
			}
			ImGui::SameLine();
			ImGui::TextDisabled("highest-weight time input leads");
			break;
		}
		case EAnimGraphNodeType::BlendSpace:
		{
			if (ImGui::InputText("BlendSpace", m_BlendSpaceBuffer.GetData(), m_BlendSpaceBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("BlendSpace")
						, m_BlendSpaceBuffer.ToString(), OutError);
				}, EString("BlendSpace updated."));
			}
			const EString CurrentBlendSpace = ((Node->BlendSpaceName.Length() > 0u)
				? Node->BlendSpaceName : EString("(none)"));
			if (ImGui::BeginCombo("##blend_space_list", *CurrentBlendSpace))
			{
				const TArray<FAssetSourceEntry>& Entries = EAssetSourceRegistry::GetEntries();
				for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
				{
					const FAssetSourceEntry& Entry = Entries[EntryIndex];
					if ((Entry.Family != EAssetSourceFamilyType::BLEND_SPACE) || (Entry.AssetName.Length() <= 0u))
					{
						continue;
					}
					if (ImGui::Selectable(*Entry.AssetName, Entry.AssetName == Node->BlendSpaceName))
					{
						EString Error;
						const EString SelectedName = Entry.AssetName;
						RunMutation(InDocument, [&InDocument, &Node, &SelectedName](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeFieldString(Node->Name, EString("BlendSpace"), SelectedName, OutError);
						}, EString("BlendSpace selected."));
					}
				}
				ImGui::EndCombo();
			}
			FLOAT X = Node->SampleX;
			if (ImGui::DragFloat("X", &X, 0.01f, -100.0f, 100.0f, "%.2f"))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, X](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldFloat(Node->Name, EString("X"), X, OutError);
				}, EString("X updated."));
			}
			DrawFloatParameterCombo("XParameter", Node->SampleXParameter, EString("XParameter"));
			FLOAT Y = Node->SampleY;
			if (ImGui::DragFloat("Y", &Y, 0.01f, -100.0f, 100.0f, "%.2f"))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, Y](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldFloat(Node->Name, EString("Y"), Y, OutError);
				}, EString("Y updated."));
			}
			DrawFloatParameterCombo("YParameter", Node->SampleYParameter, EString("YParameter"));
			bool bInertialization = (Node->bBlendSpaceInertialization != FALSE);
			if (ImGui::Checkbox("Inertialization", &bInertialization))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, bInertialization](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldBool(Node->Name, EString("Inertialization")
						, (bInertialization ? TRUE : FALSE), OutError);
				}, EString("BlendSpace inertialization updated."));
			}
			ImGui::SameLine();
			ImGui::TextDisabled("graph sample transitions");
			FLOAT BlendTime = Node->BlendTime;
			if (ImGui::DragFloat("BlendTime", &BlendTime, 0.01f, 0.0f, 2.0f, "%.2f"))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, BlendTime](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldFloat(Node->Name, EString("BlendTime"), BlendTime, OutError);
				}, EString("BlendSpace blend time updated."));
			}
			break;
		}
		case EAnimGraphNodeType::Layer:
		case EAnimGraphNodeType::Additive:
			DrawNodeAnimationField();
			DrawClipField("Clip", Node->ClipName, EString("Clip"), Node->AnimationAssetName);
			if (Node->Type == EAnimGraphNodeType::Additive)
			{
				if (ImGui::InputText("Reference", m_ReferenceBuffer.GetData(), m_ReferenceBuffer.GetCapacity()
					, ImGuiInputTextFlags_EnterReturnsTrue))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldString(Node->Name, EString("Reference")
							, m_ReferenceBuffer.ToString(), OutError);
					}, EString("Reference updated."));
				}
				const ESkeletonAnimationAsset* ReferenceAnimationAsset = nullptr;
				const ESkeletonAnimationClip* ReferenceClip = nullptr;
				if ((Node->AnimationAssetName.Length() > 0u) && (Node->ReferenceClipName.Length() > 0u))
				{
					if ((EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
						EBaseSettings::ENGINE_ANIMATION_PATH, Node->AnimationAssetName
						, ReferenceAnimationAsset, TRUE) != FALSE) && (ReferenceAnimationAsset)
						&& (ReferenceAnimationAsset->GetStoragedResource()))
					{
						ReferenceClip = ReferenceAnimationAsset->GetStoragedResource()->GetAnimationClip(
							Node->ReferenceClipName);
					}
				}
				BOOL32 bReferenceRequiresSync = FALSE;
				if (ReferenceClip)
				{
					for (INT32 TagIndex = 0; TagIndex < ReferenceClip->Tags.Num(); TagIndex++)
					{
						if (ReferenceClip->Tags[TagIndex] == EString(RetargetSyncReferenceTimeClipTag))
						{
							bReferenceRequiresSync = TRUE;
							break;
						}
					}
				}
				bool bSyncReference = (Node->bSyncReference != FALSE);
				if (ImGui::Checkbox("Sync Reference", &bSyncReference))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, bSyncReference](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldBool(Node->Name, EString("SyncReference")
							, (bSyncReference ? TRUE : FALSE), OutError);
					}, EString("Reference sync updated."));
				}
				if ((bReferenceRequiresSync != FALSE) && (Node->bSyncReference == FALSE))
				{
					ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f)
						, "This reference clip was baked with time-varying Sync Reference Time.");
					if (ImGui::Button("Enable Sync Reference"))
					{
						EString Error;
						RunMutation(InDocument, [&InDocument, &Node](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeFieldBool(Node->Name, EString("SyncReference")
								, TRUE, OutError);
						}, EString("Sync Reference enabled."));
					}
				}
				else
				{
					ImGui::TextDisabled("On: reference clip follows the source clip time. Off: static time-0 reference.");
				}
			}
			if (ImGui::InputText("Mask (comma separated)", m_MaskBuffer.GetData(), m_MaskBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				TArray<EString> Names;
				SplitMask(m_MaskBuffer.ToString(), Names);
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, &Names](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldStringArray(Node->Name, EString("Mask"), Names, OutError);
				}, EString("Mask updated."));
			}
			{
				FLOAT Weight = Node->Weight;
				if (ImGui::DragFloat("Weight", &Weight, 0.01f, 0.0f, 1.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Weight](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Weight"), Weight, OutError);
					}, EString("Weight updated."));
				}
				DrawFloatParameterCombo("WeightParameter", Node->WeightParameter, EString("WeightParameter"));
			}
			break;
		case EAnimGraphNodeType::AimOffset:
			if (ImGui::InputText("Bone", m_BoneBuffer.GetData(), m_BoneBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Bone"), m_BoneBuffer.ToString()
						, OutError);
				}, EString("Bone updated."));
			}
			{
				INT32 ChainLength = Node->ChainLength;
				if (ImGui::DragInt("ChainLength", &ChainLength, 1, 1, 16))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, ChainLength](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldInt(Node->Name, EString("ChainLength"), ChainLength, OutError);
					}, EString("Chain length updated."));
				}
			}
			{
				FLOAT Yaw = Node->Yaw;
				if (ImGui::DragFloat("Yaw", &Yaw, 0.5f, -180.0f, 180.0f, "%.1f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Yaw](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Yaw"), Yaw, OutError);
					}, EString("Yaw updated."));
				}
			}
			DrawFloatParameterCombo("YawParameter", Node->YawParameter, EString("YawParameter"));
			{
				FLOAT Pitch = Node->Pitch;
				if (ImGui::DragFloat("Pitch", &Pitch, 0.5f, -180.0f, 180.0f, "%.1f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Pitch](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Pitch"), Pitch, OutError);
					}, EString("Pitch updated."));
				}
			}
			DrawFloatParameterCombo("PitchParameter", Node->PitchParameter, EString("PitchParameter"));
			DrawFloatParameterCombo("WeightParameter", Node->WeightParameter, EString("WeightParameter"));
			break;
		case EAnimGraphNodeType::StateMachine:
			if (ImGui::InputText("StateMachine", m_StateMachineBuffer.GetData(), m_StateMachineBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("StateMachine")
						, m_StateMachineBuffer.ToString(), OutError);
				}, EString("StateMachine asset updated."));
			}
			{
				if (ImGui::BeginCombo("##state_machine_list", *((Node->StateMachineAssetName.Length() > 0u)
					? Node->StateMachineAssetName : EString("(none)"))))
				{
					for (INT32 MachineIndex = 0; MachineIndex < InDocument.GetStateMachineNum(); MachineIndex++)
					{
						const EString MachineName = InDocument.GetStateMachineName(MachineIndex);
						if (MachineName.Length() <= 0u)
						{
							continue;
						}
						if (ImGui::Selectable(*MachineName, MachineName == Node->StateMachineAssetName))
						{
							EString Error;
							const EString SelectedName = MachineName;
							RunMutation(InDocument, [&InDocument, &Node, &SelectedName](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, EString("StateMachine")
									, SelectedName, OutError);
							}, EString("StateMachine selected."));
						}
					}
					ImGui::EndCombo();
				}
				ImGui::SameLine();
				if (Node->StateMachineAssetName.Length() <= 0u)
				{
					if (ImGui::Button("Create Inline StateMachine"))
					{
						EString MachineName;
						EString Error;
						if (RunMutation(InDocument, [&InDocument, &Node, &MachineName](EString& OutError) -> BOOL32
						{
							return InDocument.CreateInlineStateMachineForNode(Node->Name, MachineName, OutError);
						}, EString("Inline StateMachine created.")))
						{
							RequestStateMachineView(MachineName);
						}
					}
				}
				else if (ImGui::Button("Edit StateMachine"))
				{
					RequestStateMachineView(Node->StateMachineAssetName);
				}
			}
			ImGui::TextDisabled("Runtime node: the inline state machine is evaluated in this graph.");
			break;
		case EAnimGraphNodeType::SubGraph:
			if (ImGui::InputText("SubGraph", m_SubGraphBuffer.GetData(), m_SubGraphBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("SubGraph")
						, m_SubGraphBuffer.ToString(), OutError);
				}, EString("SubGraph asset updated."));
			}
			{
				const TArray<FAssetSourceEntry>& Entries = EAssetSourceRegistry::GetEntries();
				if (ImGui::BeginCombo("##subgraph_list", *((Node->SubGraphAssetName.Length() > 0u)
					? Node->SubGraphAssetName : EString("(none)"))))
				{
					for (INT32 LocalIndex = 0; LocalIndex < InDocument.GetSubGraphNum(); LocalIndex++)
					{
						const EString LocalName = InDocument.GetSubGraphName(LocalIndex);
						if (LocalName.Length() <= 0u)
						{
							continue;
						}
						if (ImGui::Selectable(*LocalName, LocalName == Node->SubGraphAssetName))
						{
							EString Error;
							const EString SelectedName = LocalName;
							RunMutation(InDocument, [&InDocument, &Node, &SelectedName](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, EString("SubGraph")
									, SelectedName, OutError);
							}, EString("SubGraph selected."));
						}
					}
					for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
					{
						const FAssetSourceEntry& Entry = Entries[EntryIndex];
						if ((Entry.Family != EAssetSourceFamilyType::ANIM_GRAPH) || (Entry.AssetName.Length() <= 0u))
						{
							continue;
						}
						if (ImGui::Selectable(*Entry.AssetName, Entry.AssetName == Node->SubGraphAssetName))
						{
							EString Error;
							const EString SelectedName = Entry.AssetName;
							RunMutation(InDocument, [&InDocument, &Node, &SelectedName](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, EString("SubGraph")
									, SelectedName, OutError);
							}, EString("SubGraph asset selected."));
						}
					}
					ImGui::EndCombo();
				}
				ImGui::SameLine();
				if ((Node->SubGraphAssetName.Length() > 0u) && (ImGui::Button("Open SubGraph")))
				{
					RequestSubGraphView(Node->SubGraphAssetName);
				}
			}
			{
				const EAnimGraph* ParentGraph = InDocument.GetDraftGraph();
				const EAnimGraphAsset* ChildAsset = nullptr;
				const EAnimGraph* ChildGraph = nullptr;
				if (FAnimGraphDocument* LocalDocument = InDocument.GetSubGraphDocument(Node->SubGraphAssetName))
				{
					ChildGraph = LocalDocument->GetDraftGraph();
				}
				else if ((Node->SubGraphAssetName.Length() > 0u)
					&& (EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(
						EBaseSettings::ENGINE_ANIM_GRAPH_PATH, Node->SubGraphAssetName, ChildAsset))
					&& ChildAsset)
				{
					ChildGraph = ChildAsset->GetStoragedResource();
				}

				TArray<FAnimGraphSubGraphParameter> Mappings = Node->SubGraphParameterMap;
				INT32 RemoveIndex = -1;
				for (INT32 MappingIndex = 0; MappingIndex < Mappings.Num(); MappingIndex++)
				{
					ImGui::PushID(MappingIndex);
					ImGui::Text("%s -> %s", *Mappings[MappingIndex].ChildName, *Mappings[MappingIndex].ParentName);
					ImGui::SameLine();
					if (ImGui::SmallButton("Remove"))
					{
						RemoveIndex = MappingIndex;
					}
					ImGui::PopID();
				}
				if (RemoveIndex >= 0)
				{
					Mappings.RemoveAt(RemoveIndex);
					const EString NodeName = Node->Name;
					RunMutation(InDocument, [&InDocument, &NodeName, &Mappings](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeSubGraphParameterMap(NodeName, Mappings, OutError);
					}, EString("SubGraph parameter mapping removed."));
					return;
				}

				if ((ChildGraph) && (ParentGraph))
				{
					EString PendingChild = m_PendingSubGraphChild;
					if (ImGui::BeginCombo("Child parameter", *((PendingChild.Length() > 0u)
						? PendingChild : EString("(select child parameter)"))))
					{
						for (INT32 ParameterIndex = 0; ParameterIndex < ChildGraph->Parameters.Num(); ParameterIndex++)
						{
							const FAnimParameterInit& Parameter = ChildGraph->Parameters[ParameterIndex];
							if (Parameter.Name.Length() <= 0u)
							{
								continue;
							}
							BOOL32 bMapped = FALSE;
							for (INT32 MappingIndex = 0; MappingIndex < Mappings.Num(); MappingIndex++)
							{
								if (Mappings[MappingIndex].ChildName == Parameter.Name)
								{
									bMapped = TRUE;
									break;
								}
							}
							if (bMapped != FALSE)
							{
								continue;
							}
							if (ImGui::Selectable(*Parameter.Name, PendingChild == Parameter.Name))
							{
								m_PendingSubGraphChild = Parameter.Name;
								PendingChild = Parameter.Name;
							}
						}
						ImGui::EndCombo();
					}

					if (PendingChild.Length() > 0u)
					{
						EAnimParameterValueType ChildType = EAnimParameterValueType::Count;
						for (INT32 ParameterIndex = 0; ParameterIndex < ChildGraph->Parameters.Num(); ParameterIndex++)
						{
							if (ChildGraph->Parameters[ParameterIndex].Name == PendingChild)
							{
								ChildType = ChildGraph->Parameters[ParameterIndex].Type;
								break;
							}
						}
						if (ImGui::BeginCombo("Parent parameter", "(select parent parameter)"))
						{
							for (INT32 ParameterIndex = 0; ParameterIndex < ParentGraph->Parameters.Num(); ParameterIndex++)
							{
								const FAnimParameterInit& Parameter = ParentGraph->Parameters[ParameterIndex];
								if ((Parameter.Name.Length() <= 0u) || (Parameter.Type != ChildType))
								{
									continue;
								}
								if (ImGui::Selectable(*Parameter.Name, FALSE))
								{
									FAnimGraphSubGraphParameter Mapping;
									Mapping.ChildName = PendingChild;
									Mapping.ParentName = Parameter.Name;
									Mappings.Add(Mapping);
									const EString NodeName = Node->Name;
									m_PendingSubGraphChild = EString();
									RunMutation(InDocument, [&InDocument, &NodeName, &Mappings](EString& OutError) -> BOOL32
									{
										return InDocument.SetNodeSubGraphParameterMap(NodeName, Mappings, OutError);
									}, EString("SubGraph parameter mapping added."));
									return;
								}
							}
							ImGui::EndCombo();
						}
					}
					ImGui::TextDisabled("Unmapped child parameters use the parent parameter with the same name.");
				}
				else
				{
					ImGui::TextDisabled("Select a child graph asset to edit its parameter mappings.");
				}
			}
			ImGui::TextDisabled("Runtime node: the child graph is compiled into this graph and shares its parameter block.");
			break;
		case EAnimGraphNodeType::Slot:
			if (ImGui::InputText("Slot", m_SlotBuffer.GetData(), m_SlotBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Slot")
						, m_SlotBuffer.ToString(), OutError);
				}, EString("Slot filter updated."));
			}
			ImGui::TextDisabled("Evaluates the instance montage stack here. Empty slot = all layers.");
			break;
		case EAnimGraphNodeType::TwoBoneIK:
			{
				if (ImGui::InputText("End Bone", m_BoneBuffer.GetData(), m_BoneBuffer.GetCapacity()
					, ImGuiInputTextFlags_EnterReturnsTrue))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldString(Node->Name, EString("Bone")
							, m_BoneBuffer.ToString(), OutError);
					}, EString("IK end bone updated."));
				}
				auto DrawVectorParameterCombo = [this, &InDocument, Graph, Node](const CHAR* InLabel
					, const EString& InCurrent, const EString& InField) -> void
				{
					const EString Preview = (InCurrent.Length() > 0u) ? InCurrent : EString("(component settings)");
					if (ImGui::BeginCombo(InLabel, *Preview))
					{
						if (ImGui::Selectable("(component settings)", InCurrent.Length() == 0u))
						{
							EString Error;
							RunMutation(InDocument, [&InDocument, &Node, &InField](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, InField, EString(), OutError);
							}, EString("IK parameter cleared."));
						}
						for (INT32 ParameterIndex = 0; ParameterIndex < Graph->Parameters.Num(); ParameterIndex++)
						{
							const FAnimParameterInit& Parameter = Graph->Parameters[ParameterIndex];
							if (Parameter.Type != EAnimParameterValueType::Vector)
							{
								continue;
							}
							if (ImGui::Selectable(*Parameter.Name, Parameter.Name == InCurrent))
							{
								EString Error;
								const EString SelectedName = Parameter.Name;
								RunMutation(InDocument, [&InDocument, &Node, &InField, &SelectedName](EString& OutError) -> BOOL32
								{
									return InDocument.SetNodeFieldString(Node->Name, InField, SelectedName, OutError);
								}, EString("IK parameter selected."));
							}
						}
						ImGui::EndCombo();
					}
				};
				DrawVectorParameterCombo("TargetParameter", Node->TargetParameter, EString("TargetParameter"));
				DrawVectorParameterCombo("PoleParameter", Node->PoleParameter, EString("PoleParameter"));
				FLOAT Weight = Node->Weight;
				if (ImGui::DragFloat("Weight", &Weight, 0.01f, 0.0f, 1.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Weight](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Weight"), Weight, OutError);
					}, EString("IK weight updated."));
				}
				DrawFloatParameterCombo("WeightParameter", Node->WeightParameter, EString("WeightParameter"));
			}
			ImGui::TextDisabled("Authored bone/target/pole uses vector parameters; empty fields fall back to component IK.");
			break;
		case EAnimGraphNodeType::FABRIK:
			{
				if (ImGui::InputText("End Bone", m_BoneBuffer.GetData(), m_BoneBuffer.GetCapacity()
					, ImGuiInputTextFlags_EnterReturnsTrue))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldString(Node->Name, EString("Bone")
							, m_BoneBuffer.ToString(), OutError);
					}, EString("FABRIK end bone updated."));
				}
				INT32 ChainLength = Node->ChainLength;
				if (ImGui::DragInt("Chain Length", &ChainLength, 0.1f, 2, 16))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, ChainLength](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldInt(Node->Name, EString("ChainLength"), ChainLength, OutError);
					}, EString("FABRIK chain length updated."));
				}
				auto DrawFabrikVectorCombo = [this, &InDocument, Graph, Node](const CHAR* InLabel
					, const EString& InCurrent, const EString& InField) -> void
				{
					const EString Preview = (InCurrent.Length() > 0u) ? InCurrent : EString("(none)");
					if (ImGui::BeginCombo(InLabel, *Preview))
					{
						if (ImGui::Selectable("(none)", InCurrent.Length() == 0u))
						{
							EString Error;
							RunMutation(InDocument, [&InDocument, &Node, &InField](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, InField, EString(), OutError);
							}, EString("FABRIK parameter cleared."));
						}
						for (INT32 ParameterIndex = 0; ParameterIndex < Graph->Parameters.Num(); ParameterIndex++)
						{
							const FAnimParameterInit& Parameter = Graph->Parameters[ParameterIndex];
							if (Parameter.Type != EAnimParameterValueType::Vector)
							{
								continue;
							}
							if (ImGui::Selectable(*Parameter.Name, Parameter.Name == InCurrent))
							{
								EString Error;
								const EString SelectedName = Parameter.Name;
								RunMutation(InDocument, [&InDocument, &Node, &InField, &SelectedName](EString& OutError) -> BOOL32
								{
									return InDocument.SetNodeFieldString(Node->Name, InField, SelectedName, OutError);
								}, EString("FABRIK parameter selected."));
							}
						}
						ImGui::EndCombo();
					}
				};
				DrawFabrikVectorCombo("TargetParameter", Node->TargetParameter, EString("TargetParameter"));
				DrawFabrikVectorCombo("PoleParameter", Node->PoleParameter, EString("PoleParameter"));
				INT32 Iterations = Node->FabrikIterations;
				if (ImGui::DragInt("Iterations", &Iterations, 0.1f, 1, 32))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Iterations](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldInt(Node->Name, EString("Iterations"), Iterations, OutError);
					}, EString("FABRIK iterations updated."));
				}
				FLOAT Tolerance = Node->FabrikTolerance;
				if (ImGui::DragFloat("Tolerance", &Tolerance, 0.01f, 0.0f, 100.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Tolerance](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Tolerance"), Tolerance, OutError);
					}, EString("FABRIK tolerance updated."));
				}
				FLOAT Weight = Node->Weight;
				if (ImGui::DragFloat("Weight", &Weight, 0.01f, 0.0f, 1.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Weight](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Weight"), Weight, OutError);
					}, EString("FABRIK weight updated."));
				}
				DrawFloatParameterCombo("WeightParameter", Node->WeightParameter, EString("WeightParameter"));
			}
			ImGui::TextDisabled("ChainLength includes the end bone; target/pole are component-local vector parameters.");
			break;
		case EAnimGraphNodeType::Curve:
			if (ImGui::InputText("Curve", m_CurveBuffer.GetData(), m_CurveBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Curve")
						, m_CurveBuffer.ToString(), OutError);
				}, EString("Curve name updated."));
			}
			{
				const EString Mode = ((Node->CurveMode.Length() > 0u) ? Node->CurveMode : EString("Sample"));
				if (ImGui::BeginCombo("Mode", *Mode))
				{
					if (ImGui::Selectable("Sample", Mode == EString("Sample")))
					{
						EString Error;
						RunMutation(InDocument, [&InDocument, &Node](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeFieldString(Node->Name, EString("Mode")
								, EString("Sample"), OutError);
						}, EString("Curve mode updated."));
					}
					if (ImGui::Selectable("Set", Mode == EString("Set")))
					{
						EString Error;
						RunMutation(InDocument, [&InDocument, &Node](EString& OutError) -> BOOL32
						{
							return InDocument.SetNodeFieldString(Node->Name, EString("Mode")
								, EString("Set"), OutError);
						}, EString("Curve mode updated."));
					}
					ImGui::EndCombo();
				}
			}
			DrawFloatParameterCombo("Parameter", Node->CurveParameter, EString("Parameter"));
			if (Node->CurveMode == EString("Set"))
			{
				FLOAT Value = Node->CurveValue;
				if (ImGui::DragFloat("Value", &Value, 0.01f, -100.0f, 100.0f, "%.3f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Value](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Value"), Value, OutError);
					}, EString("Curve value updated."));
				}
			}
			{
				FLOAT Scale = Node->CurveScale;
				if (ImGui::DragFloat("Scale", &Scale, 0.01f, -100.0f, 100.0f, "%.3f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Scale](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Scale"), Scale, OutError);
					}, EString("Curve scale updated."));
				}
				FLOAT Offset = Node->CurveOffset;
				if (ImGui::DragFloat("Offset", &Offset, 0.01f, -100.0f, 100.0f, "%.3f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, Offset](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Offset"), Offset, OutError);
					}, EString("Curve offset updated."));
				}
			}
			ImGui::TextDisabled("Sample writes the graph float parameter; Set writes a pose curve.");
			break;
		case EAnimGraphNodeType::MotionMatching:
			if (ImGui::InputText("Motion Database", m_MotionDatabaseBuffer.GetData()
				, m_MotionDatabaseBuffer.GetCapacity(), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("MotionDatabase")
						, m_MotionDatabaseBuffer.ToString(), OutError);
				}, EString("Motion database updated."));
			}
			{
				FLOAT BlendTime = Node->BlendTime;
				if (ImGui::DragFloat("Blend Time", &BlendTime, 0.01f, 0.0f, 2.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, BlendTime](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("BlendTime"), BlendTime, OutError);
					}, EString("Motion matching blend time updated."));
				}
				FLOAT SearchInterval = Node->SearchInterval;
				if (ImGui::DragFloat("Search Interval", &SearchInterval, 0.01f, 0.02f, 1.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, SearchInterval](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("SearchInterval"), SearchInterval, OutError);
					}, EString("Motion matching search interval updated."));
				}
				BOOL32 bDebugLog = Node->bMotionMatchingDebugLog;
				if (ImGui::Checkbox("Debug Log", reinterpret_cast<bool*>(&bDebugLog)))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, bDebugLog](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldBool(Node->Name, EString("DebugLog"), bDebugLog, OutError);
					}, EString("Motion matching debug log updated."));
				}
			}
			ImGui::TextDisabled("Searches the database from the injected trajectory and crossfades the selected clip.");
			break;
		case EAnimGraphNodeType::RetargetPose:
			if (ImGui::InputText("Retarget Asset", m_RetargetBuffer.GetData()
				, m_RetargetBuffer.GetCapacity(), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Retarget")
						, m_RetargetBuffer.ToString(), OutError);
				}, EString("Retarget asset updated."));
			}
			if (ImGui::InputText("Source Skeleton", m_SourceSkeletonBuffer.GetData()
				, m_SourceSkeletonBuffer.GetCapacity(), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("SourceSkeleton")
						, m_SourceSkeletonBuffer.ToString(), OutError);
				}, EString("Retarget pose source skeleton updated."));
			}
			ImGui::TextDisabled("Consumes a full source-skeleton pose injected by the anim instance.");
			ImGui::TextDisabled("Use the graph preview source controls to inject a source clip pose (default bind pose).");
			break;
		case EAnimGraphNodeType::Retarget:
			if (ImGui::InputText("Retarget Asset", m_RetargetBuffer.GetData()
				, m_RetargetBuffer.GetCapacity(), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Retarget")
						, m_RetargetBuffer.ToString(), OutError);
				}, EString("Retarget asset updated."));
			}
			if (ImGui::InputText("Source Skeleton", m_SourceSkeletonBuffer.GetData()
				, m_SourceSkeletonBuffer.GetCapacity(), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("SourceSkeleton")
						, m_SourceSkeletonBuffer.ToString(), OutError);
				}, EString("Retarget source skeleton updated."));
			}
			if (ImGui::InputText("Source Animation", m_SourceAnimationBuffer.GetData()
				, m_SourceAnimationBuffer.GetCapacity(), ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("SourceAnimation")
						, m_SourceAnimationBuffer.ToString(), OutError);
				}, EString("Retarget source animation updated."));
			}
			if (ImGui::InputText("Clip", m_ClipBuffer.GetData(), m_ClipBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Clip")
						, m_ClipBuffer.ToString(), OutError);
				}, EString("Retarget clip updated."));
			}
			{
				const CHAR* LoopNames[] = { "Once", "Repeat", "PingPong", "Clamp" };
				const CHAR* CurrentLoop = LoopNames[static_cast<INT32>(Node->LoopMode) % 4];
				if (ImGui::BeginCombo("Loop", CurrentLoop))
				{
					for (INT32 LoopIndex = 0; LoopIndex < 4; LoopIndex++)
					{
						if (ImGui::Selectable(LoopNames[LoopIndex], static_cast<INT32>(Node->LoopMode) == LoopIndex))
						{
							static const CHAR* LoopTexts[] = { "Once", "Repeat", "PingPong", "Clamp" };
							EString Error;
							RunMutation(InDocument, [&InDocument, &Node, LoopIndex](EString& OutError) -> BOOL32
							{
								return InDocument.SetNodeFieldString(Node->Name, EString("Loop")
									, EString(LoopTexts[LoopIndex]), OutError);
							}, EString("Retarget loop mode updated."));
						}
					}
					ImGui::EndCombo();
				}
				FLOAT PlayRate = Node->PlayRate;
				if (ImGui::DragFloat("Rate", &PlayRate, 0.01f, -10.0f, 10.0f, "%.2f"))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, &Node, PlayRate](EString& OutError) -> BOOL32
					{
						return InDocument.SetNodeFieldFloat(Node->Name, EString("Rate"), PlayRate, OutError);
					}, EString("Retarget rate updated."));
				}
			}
			ImGui::TextDisabled("Samples a clip on the source skeleton and retargets it into this graph's skeleton.");
			break;
		case EAnimGraphNodeType::CachedPoseSave:
		case EAnimGraphNodeType::CachedPoseRestore:
			if (ImGui::InputText("Cache", m_CacheBuffer.GetData(), m_CacheBuffer.GetCapacity()
				, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				EString Error;
				RunMutation(InDocument, [&InDocument, &Node, this](EString& OutError) -> BOOL32
				{
					return InDocument.SetNodeFieldString(Node->Name, EString("Cache")
						, m_CacheBuffer.ToString(), OutError);
				}, EString("Cache name updated."));
			}
			if (Node->Type == EAnimGraphNodeType::CachedPoseSave)
			{
				ImGui::TextDisabled("Saves the input pose for Restore nodes in later frames.");
			}
			else
			{
				ImGui::TextDisabled("Outputs the cached pose; bind pose until the first save.");
			}
			break;
		case EAnimGraphNodeType::Output:
			ImGui::TextDisabled("Output has one input; it is the graph result.");
			break;
		default:
			break;
		}
	}

	void FAnimGraphEditorPanel::DrawParameterInspector(FAnimGraphDocument& InDocument, const EString& InParameterName)
	{
		const EAnimGraph* Graph = InDocument.GetDraftGraph();
		if (!Graph)
		{
			return;
		}
		const FAnimParameterInit* Parameter = nullptr;
		for (INT32 ParameterIndex = 0; ParameterIndex < Graph->Parameters.Num(); ParameterIndex++)
		{
			if (Graph->Parameters[ParameterIndex].Name == InParameterName)
			{
				Parameter = &Graph->Parameters[ParameterIndex];
				break;
			}
		}
		if (!Parameter)
		{
			ImGui::TextDisabled("No parameter selected.");
		}
		else
		{
			if (m_InspectorParameter != InParameterName)
			{
				m_InspectorParameter = InParameterName;
				m_ParameterNameBuffer.SetText(Parameter->Name);
			}

			ImGui::Text("Parameter: %s", *Parameter->Name);
			ImGui::InputText("##param_name", m_ParameterNameBuffer.GetData(), m_ParameterNameBuffer.GetCapacity());

			INT32 TypeIndex = static_cast<INT32>(Parameter->Type);
		const CHAR* TypeNames[] = { "float", "bool", "trigger", "vector", "enum" };
		if (ImGui::BeginCombo("Type", TypeNames[EMath::Clamp(TypeIndex, 0, 4)]))
		{
			for (INT32 Candidate = 0; Candidate < 5; Candidate++)
			{
				if (ImGui::Selectable(TypeNames[Candidate], Candidate == TypeIndex))
				{
					EString Error;
					RunMutation(InDocument, [&InDocument, Parameter, Candidate](EString& OutError) -> BOOL32
					{
						return InDocument.UpdateParameter(Parameter->Name
							, (Candidate == static_cast<INT32>(Parameter->Type))
								? Parameter->Name : Parameter->Name
							, static_cast<UINT8>(Candidate), Parameter->DefaultFloat
							, (Candidate == static_cast<INT32>(EAnimParameterValueType::Bool))
								? TRUE : Parameter->DefaultBool, OutError
							, &Parameter->DefaultVector, Parameter->DefaultEnum);
					}, EString("Parameter type updated."));
				}
			}
			ImGui::EndCombo();
		}
		FLOAT DefaultFloat = Parameter->DefaultFloat;
		BOOL8 DefaultBool = (Parameter->DefaultBool != FALSE) ? 1 : 0;
		Vector3 DefaultVector = Parameter->DefaultVector;
		INT32 DefaultEnum = Parameter->DefaultEnum;
		BOOL32 bChanged = FALSE;
		if (Parameter->Type == EAnimParameterValueType::Float)
		{
			bChanged = ImGui::DragFloat("Default", &DefaultFloat, 0.01f, -100.0f, 100.0f, "%.3f");
		}
		else if (Parameter->Type == EAnimParameterValueType::Bool)
		{
			bool bValue = (DefaultBool != 0);
			if (ImGui::Checkbox("Default", &bValue))
			{
				DefaultBool = (bValue) ? 1 : 0;
				bChanged = TRUE;
			}
		}
		else if (Parameter->Type == EAnimParameterValueType::Vector)
		{
			bChanged = ImGui::DragFloat3("Default", &DefaultVector.x, 0.01f, -100.0f, 100.0f, "%.3f");
		}
		else if (Parameter->Type == EAnimParameterValueType::Enum)
		{
			bChanged = ImGui::InputInt("Default", &DefaultEnum);
		}
		// Curve bindings are authored in the graph JSON for now; show the one that drives
		// this parameter so the panel and the runtime agree on who owns the value.
		for (INT32 BindingIndex = 0; BindingIndex < Graph->CurveBindings.Num(); BindingIndex++)
		{
			const EAnimGraphCurveBinding& CurveBinding = Graph->CurveBindings[BindingIndex];
			if (CurveBinding.ParameterName == Parameter->Name)
			{
				ImGui::Separator();
				ImGui::Text("Driven by curve: %s", CurveBinding.CurveName.GetData());
				ImGui::TextDisabled("Scale %.2f  Offset %.2f  (applied on the next update)"
					, CurveBinding.Scale, CurveBinding.Offset);
			}
		}
		if (ImGui::Button("Apply Parameter"))
		{
			EString Error;
			RunMutation(InDocument, [&InDocument, Parameter, this, TypeIndex, DefaultFloat
				, DefaultBool, &DefaultVector, DefaultEnum](EString& OutError) -> BOOL32
			{
				return InDocument.UpdateParameter(Parameter->Name, m_ParameterNameBuffer.ToString()
					, static_cast<UINT8>(TypeIndex), DefaultFloat, DefaultBool, OutError
					, &DefaultVector, DefaultEnum);
			}, EString("Parameter updated."));
		}
		ImGui::SameLine();
		if (ImGui::Button("Delete Parameter"))
		{
			const EString ParameterName = Parameter->Name;
			if (RunMutation(InDocument, [&InDocument, &ParameterName](EString& OutError) -> BOOL32
			{
				return InDocument.DeleteParameter(ParameterName, OutError);
			}, EString("Parameter deleted.")))
			{
				InDocument.Selection.Clear();
			}
			}
		}
		ImGui::Separator();
		ImGui::Text("Curve Bindings");
		if (Graph->CurveBindings.Num() <= 0)
		{
			ImGui::TextDisabled("No curve drives a graph parameter.");
		}
		else if (ImGui::BeginTable("##curve_bindings", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
		{
			ImGui::TableSetupColumn("Curve");
			ImGui::TableSetupColumn("Parameter");
			ImGui::TableSetupColumn("Scale");
			ImGui::TableSetupColumn("Offset");
			ImGui::TableHeadersRow();
			for (INT32 BindingIndex = 0; BindingIndex < Graph->CurveBindings.Num(); BindingIndex++)
			{
				const EAnimGraphCurveBinding& Binding = Graph->CurveBindings[BindingIndex];
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				const BOOL32 bSelected = (m_SelectedCurveBinding == BindingIndex) ? TRUE : FALSE;
				if (ImGui::Selectable(Binding.CurveName.GetData(), bSelected, ImGuiSelectableFlags_SpanAllColumns))
				{
					m_SelectedCurveBinding = BindingIndex;
					m_CurveBindingCurveBuffer.SetText(Binding.CurveName.ToString());
					m_CurveBindingParameterBuffer.SetText(Binding.ParameterName);
					m_CurveBindingScale = Binding.Scale;
					m_CurveBindingOffset = Binding.Offset;
				}
				ImGui::TableSetColumnIndex(1);
				ImGui::TextUnformatted(*Binding.ParameterName);
				ImGui::TableSetColumnIndex(2);
				ImGui::Text("%.3f", Binding.Scale);
				ImGui::TableSetColumnIndex(3);
				ImGui::Text("%.3f", Binding.Offset);
			}
			ImGui::EndTable();
		}
		ImGui::SetNextItemWidth(180.0f);
		ImGui::InputTextWithHint("##curve_binding_curve", "Curve name"
			, m_CurveBindingCurveBuffer.GetData(), m_CurveBindingCurveBuffer.GetCapacity());
		ImGui::SameLine();
		ImGui::SetNextItemWidth(180.0f);
		ImGui::InputTextWithHint("##curve_binding_parameter", "Float parameter"
			, m_CurveBindingParameterBuffer.GetData(), m_CurveBindingParameterBuffer.GetCapacity());
		ImGui::SetNextItemWidth(120.0f);
		ImGui::DragFloat("Scale##curve_binding", &m_CurveBindingScale, 0.01f, -100.0f, 100.0f, "%.3f");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120.0f);
		ImGui::DragFloat("Offset##curve_binding", &m_CurveBindingOffset, 0.01f, -100.0f, 100.0f, "%.3f");
		const EString CurveName = m_CurveBindingCurveBuffer.ToString();
		const EString ParameterName = m_CurveBindingParameterBuffer.ToString();
		if (ImGui::Button("Add Binding"))
		{
			RunMutation(InDocument, [&InDocument, CurveName, ParameterName, this](EString& OutError) -> BOOL32
			{
				return InDocument.AddCurveBinding(CurveName, ParameterName, m_CurveBindingScale
					, m_CurveBindingOffset, OutError);
			}, EString("Curve binding added."));
		}
		ImGui::SameLine();
		if (ImGui::Button("Update Selected"))
		{
			const INT32 BindingIndex = m_SelectedCurveBinding;
			RunMutation(InDocument, [&InDocument, BindingIndex, CurveName, ParameterName, this](EString& OutError) -> BOOL32
			{
				return InDocument.UpdateCurveBinding(BindingIndex, CurveName, ParameterName
					, m_CurveBindingScale, m_CurveBindingOffset, OutError);
			}, EString("Curve binding updated."));
		}
		ImGui::SameLine();
		if (ImGui::Button("Delete Selected"))
		{
			const INT32 BindingIndex = m_SelectedCurveBinding;
			if (RunMutation(InDocument, [&InDocument, BindingIndex](EString& OutError) -> BOOL32
			{
				return InDocument.DeleteCurveBinding(BindingIndex, OutError);
			}, EString("Curve binding deleted.")))
			{
				m_SelectedCurveBinding = -1;
			}
		}
	}

	void FAnimGraphEditorPanel::DrawSourcePanel(FAnimGraphDocument& InDocument)
	{
		if (m_SourceDocument != &InDocument)
		{
			m_SourceDocument = &InDocument;
			m_SourceBuffer.SetText(InDocument.DraftJson);
		}
		if (ImGui::BeginChild("##anim_graph_source", ImVec2(0.0f, 0.0f), true))
		{
			ImGui::TextDisabled("JSON source");
			ImGui::SameLine();
			if (ImGui::SmallButton("Refresh Source"))
			{
				m_SourceBuffer.SetText(InDocument.DraftJson);
			}
			ImGui::InputTextMultiline("##anim_graph_source_text", m_SourceBuffer.GetData()
				, m_SourceBuffer.GetCapacity(), ImVec2(-1.0f, -28.0f));
			if (ImGui::Button("Commit Source"))
			{
				EString Error;
				const BOOL32 bSucceeded = InDocument.CommitSourceText(m_SourceBuffer.ToString(), Error);
				if (bSucceeded != FALSE)
				{
					SetStatus((InDocument.IsDraftValid() != FALSE)
						? EString("Source committed.")
						: EString("Source committed, but the graph is invalid."), InDocument.IsDraftValid());
					m_InspectorNode = EString();
					m_InspectorParameter = EString();
				}
				else
				{
					SetStatus(Error, FALSE);
				}
			}
			ImGui::SameLine();
			ImGui::TextDisabled("Invalid drafts are allowed; Apply/Save requires a valid graph.");
		}
		ImGui::EndChild();
	}

	void FAnimGraphEditorPanel::DrawDiagnostics(FAnimGraphDocument& InDocument)
	{
		ImGui::TextDisabled("Diagnostics");
		if (ImGui::Button("Check Dependencies"))
		{
			EString Error;
			const BOOL32 bValid = InDocument.CheckDependencies(Error);
			SetStatus((bValid != FALSE) ? EString("Dependencies resolved.") : Error, bValid);
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Loads referenced assets; Apply/Save runs it automatically.");
		const TArray<FEditorDiagnostic>& Items = InDocument.Diagnostics.GetItems();
		for (INT32 Index = 0; Index < Items.Num(); Index++)
		{
			const ImVec4 Color = (Items[Index].Severity == EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR)
				? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
				: ((Items[Index].Severity == EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING)
					? ImVec4(1.0f, 0.8f, 0.3f, 1.0f) : ImVec4(0.55f, 0.8f, 0.55f, 1.0f));
			ImGui::TextColored(Color, "%s", *Items[Index].Message);
			if ((Items[Index].ObjectType != EEditorSelectionType::NONE) && (Items[Index].ObjectId.Length() > 0u))
			{
				ImGui::SameLine();
				if (ImGui::SmallButton("Locate"))
				{
					if (Items[Index].ObjectType == EEditorSelectionType::GRAPH_MACHINE)
					{
						RequestStateMachineView(Items[Index].ObjectId);
					}
					else
					{
						InDocument.Selection.Type = EEditorSelectionType::GRAPH_NODE;
						InDocument.Selection.ObjectId = Items[Index].ObjectId;
						m_InspectorNode = EString();
					}
				}
			}
		}
		if (InDocument.LastError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *InDocument.LastError);
		}
	}

	BOOL32 FAnimGraphEditorPanel::RunMutation(FAnimGraphDocument& InDocument
		, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage)
	{
		InDocument.Commands.BeginTransaction(InDocument.CaptureSnapshot());
		EString Error;
		if (InMutation(Error))
		{
			InDocument.Commands.CommitTransaction(InDocument.CaptureSnapshot());
			InDocument.LastError = EString();
			SetStatus(InSuccessMessage, TRUE);
			m_SourceDocument = nullptr;
			return TRUE;
		}
		InDocument.Commands.CancelTransaction();
		InDocument.LastError = Error;
		SetStatus(Error, FALSE);
		return FALSE;
	}

	void FAnimGraphEditorPanel::SetStatus(const EString& InMessage, BOOL32 bInSucceeded)
	{
		m_StatusMessage = InMessage;
		m_bStatusSucceeded = bInSucceeded;
	}

}

#endif
