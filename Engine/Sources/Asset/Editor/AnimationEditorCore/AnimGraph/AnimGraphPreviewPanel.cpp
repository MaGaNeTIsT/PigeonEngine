#include <Editor/AnimationEditorCore/AnimGraph/AnimGraphPreviewPanel.h>

#if ENGINE_EDITOR_ONLY

#include <IO/FileHelper.h>
#include <Editor/AnimationEditorCore/Preview/PreviewRotationControl.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Base/DataStructure/Text/Path.h>
#include <Config/EngineConfig.h>
#include <Editor/Asset/AssetTypeUtil.h>
#include <imgui.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>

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

	FAnimGraphPreviewPanel::FAnimGraphPreviewPanel()
	{
		m_PreviewView.Initialize("AnimGraphPreview");
		m_PreviewView.SetLayoutKind(EAnimationDocumentKind::ANIM_GRAPH);
	}

	FAnimGraphPreviewPanel::~FAnimGraphPreviewPanel()
	{
		m_PreviewView.Shutdown();
	}

	void FAnimGraphPreviewPanel::EnsureInitialized()
	{
		m_PreviewView.Initialize("AnimGraphPreview");
	}

	void FAnimGraphPreviewPanel::Draw(FAnimGraphDocument& InDocument)
	{
		EnsureInitialized();
		const EAnimGraph* Graph = InDocument.GetValidatedPreviewGraph();
		const EString PreferredSkeleton = (Graph ? Graph->SkeletonName : EString());
		m_PreviewView.RefreshForSkeleton(PreferredSkeleton, TRUE);
		// Rebind before Tick and parameter UI so both operate on the current draft graph.
		RebindPreview(InDocument);
		m_PreviewView.Tick(ImGui::GetIO().DeltaTime);

		DrawControls(InDocument);
		if (m_PreviewView.IsLayoutFocused() == FALSE)
		{
			if (ImGui::CollapsingHeader("Parameters"))
			{
				DrawParameters(Graph);
			}
		}
		m_PreviewView.DrawViewport("AnimGraph");
	}

	void FAnimGraphPreviewPanel::DrawControls(FAnimGraphDocument& InDocument)
	{
		ImGui::TextDisabled("Preview (draft graph)");
		m_PreviewView.DrawControls("AnimGraph");
		ImGui::Checkbox("Play", &m_bPlay);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(90.0f);
		ImGui::DragFloat("Rate", &m_PlayRate, 0.01f, 0.0f, 4.0f, "%.2f");
		if (InDocument.IsDraftValid() == FALSE)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Draft is invalid; fix diagnostics first.");
		}
	}

	void FAnimGraphPreviewPanel::DrawParameters(const EAnimGraph* InGraph)
	{
		if (!InGraph)
		{
			return;
		}
		for (INT32 ParameterIndex = 0; ParameterIndex < InGraph->Parameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& Parameter = InGraph->Parameters[ParameterIndex];
			if (Parameter.Name.Length() <= 0u)
			{
				continue;
			}
			ImGui::PushID(ParameterIndex);
			if (Parameter.Type == EAnimParameterValueType::Float)
			{
				FLOAT Value = m_PreviewView.GetScene().GetFloat(Parameter.Name);
				if (ImGui::DragFloat(*Parameter.Name, &Value, 0.01f, -100.0f, 100.0f, "%.3f"))
				{
					(void)m_PreviewView.GetScene().SetFloat(Parameter.Name, Value);
				}
			}
			else if (Parameter.Type == EAnimParameterValueType::Bool)
			{
				bool bValue = false;
				if (ImGui::Checkbox(*Parameter.Name, &bValue))
				{
					(void)m_PreviewView.GetScene().SetBool(Parameter.Name, (bValue != false) ? TRUE : FALSE);
				}
			}
			else if (Parameter.Type == EAnimParameterValueType::Trigger)
			{
				if (ImGui::Button(*Parameter.Name))
				{
					(void)m_PreviewView.GetScene().SetTrigger(Parameter.Name);
				}
			}
			else if (Parameter.Type == EAnimParameterValueType::Vector)
			{
				Vector3 Value = m_PreviewView.GetScene().GetVector(Parameter.Name);
				if (ImGui::DragFloat3(*Parameter.Name, &Value.x, 0.01f, -100.0f, 100.0f, "%.3f"))
				{
					(void)m_PreviewView.GetScene().SetVector(Parameter.Name, Value);
				}
			}
			else if (Parameter.Type == EAnimParameterValueType::Enum)
			{
				INT32 Value = m_PreviewView.GetScene().GetEnum(Parameter.Name);
				if (ImGui::InputInt(*Parameter.Name, &Value))
				{
					(void)m_PreviewView.GetScene().SetEnum(Parameter.Name, Value);
				}
			}
			ImGui::PopID();
		}
	}

	void FAnimGraphPreviewPanel::RebindPreview(FAnimGraphDocument& InDocument)
	{
		if (m_PreviewView.ConsumeAssetsChanged() != FALSE)
		{
			m_BoundGraph = nullptr;
		}
		const EAnimGraph* Graph = InDocument.GetValidatedPreviewGraph();
		const UINT64 Revision = InDocument.GetDraftRevision();
		if ((m_BoundGraph != Graph) || (m_BoundRevision != Revision))
		{
			m_PreviewView.GetScene().ClearAnimGraph();
			if (Graph)
			{
				m_PreviewView.GetScene().SetAnimGraph(Graph);
			}
			m_BoundGraph = Graph;
			m_BoundRevision = Revision;
		}
		m_PreviewView.GetScene().SetPlayAnimation(m_bPlay);
		m_PreviewView.GetScene().SetPlaybackRate(m_PlayRate);
	}

}

#endif
