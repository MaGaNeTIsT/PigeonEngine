#include <Editor/AnimationEditorCore/AnimGraph/StateMachinePreviewPanel.h>
#include <Animation/Graph/AnimationStateMachine.h>
#include <Animation/Graph/AnimGraph.h>

#if ENGINE_EDITOR_ONLY

#include <IO/FileHelper.h>
#include <Editor/AnimationEditorCore/Preview/PreviewRotationControl.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Base/DataStructure/Text/Path.h>
#include <Config/EngineConfig.h>
#include <Editor/Asset/AssetTypeUtil.h>
#include <imgui.h>
#include <Asset/AnimGraphAsset/AnimGraphAsset.h>
#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		EString NormalizeAssetDirectory(const EString& InPath)
		{
			EString Result = InPath.Replace("\\", "/");
			if ((Result.Length() > 0u) && (Result[Result.LastIndex()] != '/'))
			{
				Result += "/";
			}
			return Result;
		}

		BOOL32 ReadSkinnedMeshTypeFromAssetFile(const EString& InAssetFullPath)
		{
			void* HeaderData = nullptr;
			if (!(EFileHelper::ReadFirstNumberOfBytesInFile(InAssetFullPath, HeaderData
				, sizeof(UINT32) * 2u)) || (!HeaderData))
			{
				return FALSE;
			}
			const UINT32* HeaderWords = static_cast<const UINT32*>(HeaderData);
			const BOOL32 bSkin = ((HeaderWords[0] == EAssetType::ASSET_TYPE_MESH)
				&& (HeaderWords[1] == EMeshType::MESH_TYPE_SKIN)) ? TRUE : FALSE;
			delete[] static_cast<CHAR*>(HeaderData);
			return bSkin;
		}
	}

	FStateMachinePreviewPanel::FStateMachinePreviewPanel()
	{
		// Register the preview world/renderer during editor construction, before the frame
		// loop starts. Lazy initialization from a panel's Draw registered a renderer while
		// the current frame was already being recorded.
		m_PreviewView.Initialize("StateMachinePreview");
	}

	FStateMachinePreviewPanel::~FStateMachinePreviewPanel()
	{
		if (m_PreviewGraph)
		{
			delete m_PreviewGraph;
			m_PreviewGraph = nullptr;
		}
		m_PreviewView.Shutdown();
	}

	void FStateMachinePreviewPanel::EnsureInitialized()
	{
		m_PreviewView.Initialize("StateMachinePreview");
	}

	void FStateMachinePreviewPanel::Draw(FStateMachineDocument& InDocument)
	{
		EnsureInitialized();
		const EAnimStateMachine* Machine = InDocument.GetDraftMachine();
		if (!Machine)
		{
			ImGui::TextDisabled("Fix the draft before previewing it.");
			return;
		}
		if (m_LastDocument != &InDocument)
		{
			m_LastDocument = &InDocument;
			m_LastDraftRevision = 0xFFFFFFFFFFFFFFFFull;
			m_LastSkeletonName = EString();
		}
		const EAnimGraph* OwnerGraph = InDocument.GetPreviewOwnerGraph();
		const EString PreferredSkeleton = (Machine->SkeletonName.Length() > 0u)
			? Machine->SkeletonName : (OwnerGraph ? OwnerGraph->SkeletonName : EString());
		m_PreviewView.RefreshForSkeleton(PreferredSkeleton, TRUE);

		// A document edit deletes and rebuilds the draft machine. Rebind before Tick and any UI reads
		// the preview instance: otherwise the old instance still points at freed machine data
		// and parameter access can corrupt the STL container.
		const UINT64 Revision = InDocument.GetDraftRevision();
		const UINT64 OwnerRevision = InDocument.GetPreviewOwnerRevision();
		if ((m_LastDraftRevision != Revision) || (m_BoundOwnerRevision != OwnerRevision))
		{
			m_PreviewView.GetScene().ClearAnimGraph();
			m_LastDraftRevision = Revision;
			m_BoundOwnerRevision = OwnerRevision;
			m_BoundMachine = nullptr;
			m_BoundAnimationAsset = nullptr;
		}
		RebindPreview(InDocument);
		m_PreviewView.Tick(ImGui::GetIO().DeltaTime);

		DrawControls(InDocument);
		if (ImGui::CollapsingHeader("Parameters"))
		{
			DrawParameters(InDocument);
		}
		m_PreviewView.DrawViewport("StateMachine");
	}

	EAnimGraph* FStateMachinePreviewPanel::BuildPreviewGraph(FStateMachineDocument& InDocument, EString& OutError)
	{
		const EAnimStateMachine* Machine = InDocument.GetDraftMachine();
		if (!Machine)
		{
			OutError = EString("No draft machine.");
			return nullptr;
		}
		const EAnimGraph* OwnerGraph = InDocument.GetPreviewOwnerGraph();
		CJsonObject Root;
		Root.SetStringField(PE_TEXT("Name"), EString("PreviewMachineGraph"));
		const EString SkeletonName = (Machine->SkeletonName.Length() > 0u)
			? Machine->SkeletonName : (OwnerGraph ? OwnerGraph->SkeletonName : EString());
		const EString AnimationName = (Machine->AnimationAssetName.Length() > 0u)
			? Machine->AnimationAssetName : (OwnerGraph ? OwnerGraph->AnimationAssetName : EString());
		Root.SetStringField(PE_TEXT("Skeleton"), SkeletonName);
		Root.SetStringField(PE_TEXT("Animation"), AnimationName);
		Root.SetObjectArrayField(PE_TEXT("Parameters"), TArray<CJsonObject*>());

		TArray<CJsonObject*> SubGraphObjects;
		if (OwnerGraph && (OwnerGraph->SourceJson.Length() > 0u))
		{
			CJsonObject OwnerRoot(OwnerGraph->SourceJson);
			OwnerRoot.GetObjectArrayField(PE_TEXT("SubGraphs"), SubGraphObjects);
		}
		Root.SetObjectArrayField(PE_TEXT("SubGraphs"), SubGraphObjects);
		for (INT32 SubGraphIndex = 0; SubGraphIndex < SubGraphObjects.Num(); SubGraphIndex++)
		{
			delete SubGraphObjects[SubGraphIndex];
		}

		CJsonObject* MachineObject = new CJsonObject(InDocument.BuildSerializedJson());
		TArray<CJsonObject*> MachineObjects;
		MachineObjects.Add(MachineObject);
		Root.SetObjectArrayField(PE_TEXT("StateMachines"), MachineObjects);
		delete MachineObject;

		CJsonObject* MachineNode = new CJsonObject();
		MachineNode->SetStringField(PE_TEXT("Name"), EString("SM"));
		MachineNode->SetStringField(PE_TEXT("Type"), EString("StateMachine"));
		MachineNode->SetStringField(PE_TEXT("StateMachine"), Machine->Name);
		CJsonObject* OutputNode = new CJsonObject();
		OutputNode->SetStringField(PE_TEXT("Name"), EString("Output"));
		OutputNode->SetStringField(PE_TEXT("Type"), EString("Output"));
		TArray<EString> OutputInputs;
		OutputInputs.Add(EString("SM"));
		OutputNode->SetStringArrayField(PE_TEXT("Inputs"), OutputInputs);
		TArray<CJsonObject*> Nodes;
		Nodes.Add(MachineNode);
		Nodes.Add(OutputNode);
		Root.SetObjectArrayField(PE_TEXT("Nodes"), Nodes);
		delete MachineNode;
		delete OutputNode;
		Root.SetStringField(PE_TEXT("Output"), EString("Output"));
		return EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Root.ToString(), OutError, TRUE);
	}

	void FStateMachinePreviewPanel::RebindPreview(FStateMachineDocument& InDocument)
	{
		if (m_PreviewView.ConsumeAssetsChanged() != FALSE)
		{
			m_BoundAnimationAsset = nullptr;
			m_BoundMachine = nullptr;
		}
		const ESkeletonAnimationAsset* Animation = InDocument.GetAnimationAsset();
		if (m_BoundAnimationAsset != Animation)
		{
			m_PreviewView.GetScene().SetAnimationAsset(Animation, -1);
			m_BoundAnimationAsset = Animation;
			m_BoundMachine = nullptr;
		}
		const EAnimStateMachine* Machine = InDocument.GetDraftMachine();
		const EAnimGraph* OwnerGraph = InDocument.GetPreviewOwnerGraph();
		const UINT64 OwnerRevision = InDocument.GetPreviewOwnerRevision();
		if ((m_BoundMachine != Machine) || (m_BoundOwnerGraph != OwnerGraph)
			|| (m_BoundOwnerRevision != OwnerRevision))
		{
			EString Error;
			EAnimGraph* NewPreviewGraph = BuildPreviewGraph(InDocument, Error);
			if (m_PreviewGraph)
			{
				delete m_PreviewGraph;
				m_PreviewGraph = nullptr;
			}
			m_PreviewView.GetScene().ClearAnimGraph();
			if (NewPreviewGraph)
			{
				m_PreviewGraph = NewPreviewGraph;
				m_PreviewView.GetScene().SetAnimGraph(m_PreviewGraph);
			}
			m_BoundMachine = Machine;
			m_BoundOwnerGraph = OwnerGraph;
			m_BoundOwnerRevision = OwnerRevision;
		}
		m_PreviewView.GetScene().SetPlayAnimation(m_bPlay);
		m_PreviewView.GetScene().SetPlaybackRate(m_PlayRate);
	}

	void FStateMachinePreviewPanel::DrawControls(FStateMachineDocument& InDocument)
	{
		ImGui::TextDisabled("Preview");
		m_PreviewView.DrawControls("StateMachine");
		ImGui::Checkbox("Play", &m_bPlay);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(110.0f);
		ImGui::DragFloat("Rate", &m_PlayRate, 0.01f, 0.0f, 4.0f, "%.2f");
		ImGui::SameLine();
		if (ImGui::Button("Reset"))
		{
			m_PreviewView.GetScene().ResetPlayback();
		}
		const EAnimStateMachineInstance* Instance = m_PreviewView.GetScene().GetGraphStateMachineInstance();
		const EAnimStateMachine* Machine = InDocument.GetDraftMachine();
		if ((Instance) && (Machine) && (Instance->GetCurrentStateIndex() >= 0)
			&& (Instance->GetCurrentStateIndex() < Machine->States.Num()))
		{
			ImGui::TextDisabled("Current state: %s"
				, *Machine->States[Instance->GetCurrentStateIndex()].Name);
		}
		else
		{
			ImGui::TextDisabled("Current state: (not bound)");
		}
	}

	void FStateMachinePreviewPanel::DrawParameters(FStateMachineDocument& InDocument)
	{
		const EAnimStateMachine* Machine = InDocument.GetDraftMachine();
		EAnimStateMachineInstance* Instance = m_PreviewView.GetScene().GetGraphStateMachineInstance();
		if ((!Machine) || (!Instance))
		{
			ImGui::TextDisabled("Bind the preview to inject parameters.");
			return;
		}
		const ImGuiTableFlags TableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV
			| ImGuiTableFlags_SizingStretchProp;
		if (ImGui::BeginTable("##preview_parameters", 2, TableFlags))
		{
			ImGui::TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, 150.0f);
			ImGui::TableHeadersRow();
			for (INT32 ParameterIndex = 0; ParameterIndex < Machine->Parameters.Num(); ParameterIndex++)
			{
				const EAnimStateMachineParameter& Parameter = Machine->Parameters[ParameterIndex];
				ImGui::PushID(ParameterIndex);
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::TextUnformatted(*Parameter.Name);
				ImGui::TableSetColumnIndex(1);
				if (Parameter.Type == ANIM_PARAM_FLOAT)
				{
					FLOAT Value = Instance->GetFloat(Parameter.Name);
					ImGui::SetNextItemWidth(-FLT_MIN);
					if (ImGui::InputFloat("##value", &Value, 0.0f, 0.0f, "%.3f"))
					{
						Instance->SetFloat(Parameter.Name, Value);
					}
				}
				else if (Parameter.Type == ANIM_PARAM_BOOL)
				{
					bool bValue = (Instance->GetBool(Parameter.Name) != FALSE);
					if (ImGui::Checkbox("##value", &bValue))
					{
						Instance->SetBool(Parameter.Name, (bValue ? TRUE : FALSE));
					}
				}
				else
				{
					if (ImGui::Button("Trigger"))
					{
						Instance->SetTrigger(Parameter.Name);
					}
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
	}

}

#endif
