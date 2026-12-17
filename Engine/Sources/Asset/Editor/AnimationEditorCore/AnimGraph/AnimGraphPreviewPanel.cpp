#include <Editor/AnimationEditorCore/AnimGraph/AnimGraphPreviewPanel.h>

#if ENGINE_EDITOR_ONLY

#include <IO/FileHelper.h>
#include <Editor/AnimationEditorCore/Preview/PreviewRotationControl.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <AnimationAsset/AnimationAsset.h>
#include <AnimRetargetAsset/AnimRetargetAsset.h>
#include <Animation/Retarget/AnimRetarget.h>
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
		UpdateRetargetSourcePreview(InDocument);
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
		DrawRetargetSourceControls(InDocument);
	}

	BOOL32 FAnimGraphPreviewPanel::HasRetargetPoseNode(const EAnimGraph* InGraph
		, EString& OutSourceSkeletonName) const
	{
		OutSourceSkeletonName = EString();
		if (!InGraph)
		{
			return FALSE;
		}
		BOOL32 bFoundNode = FALSE;
		for (INT32 NodeIndex = 0; NodeIndex < InGraph->Nodes.Num(); NodeIndex++)
		{
			const EAnimGraphNode& Node = InGraph->Nodes[NodeIndex];
			if (Node.Type != EAnimGraphNodeType::RetargetPose)
			{
				continue;
			}
			bFoundNode = TRUE;
			const EAnimRetargetAsset* RetargetAsset = nullptr;
			if ((Node.RetargetAssetName.Length() > 0u)
				&& (EAnimRetargetManager::GetManagerSingleton()->LoadRetargetAsset(
					EBaseSettings::ENGINE_RETARGET_PATH, Node.RetargetAssetName, RetargetAsset) != FALSE)
				&& (RetargetAsset) && (RetargetAsset->GetStoragedResource())
				&& (RetargetAsset->GetStoragedResource()->SourceSkeletonName.Length() > 0u))
			{
				OutSourceSkeletonName = RetargetAsset->GetStoragedResource()->SourceSkeletonName;
			}
			else if (Node.SourceSkeletonName.Length() > 0u)
			{
				OutSourceSkeletonName = Node.SourceSkeletonName;
			}
			if (OutSourceSkeletonName.Length() > 0u)
			{
				break;
			}
		}
		return bFoundNode;
	}

	void FAnimGraphPreviewPanel::UpdateRetargetSourcePreview(FAnimGraphDocument& InDocument)
	{
		const EAnimGraph* Graph = InDocument.GetValidatedPreviewGraph();
		EString SourceSkeletonName;
		const BOOL32 bHasRetargetPose = HasRetargetPoseNode(Graph, SourceSkeletonName);
		m_bRetargetSourceVisible = bHasRetargetPose;
		if (bHasRetargetPose == FALSE)
		{
			if (m_bRetargetSourceActive != FALSE)
			{
				m_PreviewView.GetScene().ClearPreviewRetargetSourceAnimation();
				m_bRetargetSourceActive = FALSE;
			}
			m_RetargetSourceAppliedKey = EString();
			m_RetargetSourceSkeletonName = EString();
			m_RetargetSourceSkeleton = nullptr;
			return;
		}
		if (SourceSkeletonName != m_RetargetSourceSkeletonName)
		{
			m_RetargetSourceSkeletonName = SourceSkeletonName;
			m_RetargetSourceSkeleton = nullptr;
			m_RetargetSourceAnimationAsset = nullptr;
			m_RetargetSourceAnimationIndex = -1;
			m_RetargetSourceClipIndex = -1;
			m_RetargetSourceClipNames.Empty();
			m_RetargetSourceAnimationNames.Empty();
			m_RetargetSourceAppliedKey = EString();
			if (m_bRetargetSourceActive != FALSE)
			{
				m_PreviewView.GetScene().ClearPreviewRetargetSourceAnimation();
				m_bRetargetSourceActive = FALSE;
			}
			if (SourceSkeletonName.Length() > 0u)
			{
				const ESkeletonAsset* SkeletonAsset = nullptr;
				if ((ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
					EBaseSettings::ENGINE_SKELETON_PATH, SourceSkeletonName, SkeletonAsset, TRUE) != FALSE)
					&& (SkeletonAsset))
				{
					m_RetargetSourceSkeleton = SkeletonAsset->GetStoragedResource();
				}
				m_RetargetSourceCatalog.RefreshAnimationAssets(SourceSkeletonName);
				m_RetargetSourceAnimationNames = m_RetargetSourceCatalog.GetAnimationAssetNames();
				if (m_RetargetSourceAnimationNames.Num() > 0)
				{
					m_RetargetSourceAnimationIndex = 0;
				}
			}
		}
		if ((m_RetargetSourceAnimationIndex >= 0)
			&& (m_RetargetSourceAnimationIndex < m_RetargetSourceAnimationNames.Num()))
		{
			const ESkeletonAnimationAsset* AnimationAsset = m_RetargetSourceCatalog.LoadAnimationAsset(
				m_RetargetSourceAnimationIndex);
			if (AnimationAsset != m_RetargetSourceAnimationAsset)
			{
				m_RetargetSourceAnimationAsset = AnimationAsset;
				m_RetargetSourceClipNames.Empty();
				m_RetargetSourceClipIndex = -1;
				if ((AnimationAsset) && (AnimationAsset->GetStoragedResource()))
				{
					const ESkeletonAnimation* Animation = AnimationAsset->GetStoragedResource();
					for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
					{
						const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
						if (Clip)
						{
							m_RetargetSourceClipNames.Add(Clip->ClipName);
						}
					}
				}
				m_RetargetSourceClipIndex = (m_RetargetSourceClipNames.Num() > 0) ? 0 : -1;
				m_RetargetSourceAppliedKey = EString();
			}
		}
		const BOOL32 bValidSelection = ((m_RetargetSourceSkeleton) && (m_RetargetSourceAnimationAsset)
			&& (m_RetargetSourceAnimationAsset->GetStoragedResource())
			&& (m_RetargetSourceClipIndex >= 0)
			&& (m_RetargetSourceClipIndex < m_RetargetSourceClipNames.Num())) ? TRUE : FALSE;
		if ((m_bRetargetSourceBindPose != FALSE) || (bValidSelection == FALSE))
		{
			if (m_bRetargetSourceActive != FALSE)
			{
				m_PreviewView.GetScene().ClearPreviewRetargetSourceAnimation();
				m_bRetargetSourceActive = FALSE;
			}
			m_RetargetSourceAppliedKey = EString();
			return;
		}
		const EString Key = m_RetargetSourceSkeletonName + EString("|")
			+ m_RetargetSourceAnimationNames[m_RetargetSourceAnimationIndex] + EString("|")
			+ m_RetargetSourceClipNames[m_RetargetSourceClipIndex];
		if (Key != m_RetargetSourceAppliedKey)
		{
			m_RetargetSourceAppliedKey = Key;
			m_RetargetSourceTime = 0.0f;
			m_PreviewView.GetScene().SetPreviewRetargetSourceAnimation(m_RetargetSourceSkeleton
				, m_RetargetSourceAnimationAsset->GetStoragedResource()
				, m_RetargetSourceClipNames[m_RetargetSourceClipIndex], 0.0f);
			m_PreviewView.GetScene().SetPreviewRetargetSourceRate(m_RetargetSourceRate);
			m_PreviewView.GetScene().SetPreviewRetargetSourcePlaying(m_bRetargetSourcePlaying);
			m_bRetargetSourceActive = m_PreviewView.GetScene().HasPreviewRetargetSourceAnimation();
		}
		else if (m_bRetargetSourceActive != FALSE)
		{
			m_PreviewView.GetScene().SetPreviewRetargetSourceRate(m_RetargetSourceRate);
			m_PreviewView.GetScene().SetPreviewRetargetSourcePlaying(m_bRetargetSourcePlaying);
		}
	}

	void FAnimGraphPreviewPanel::DrawRetargetSourceControls(FAnimGraphDocument& InDocument)
	{
		(void)InDocument;
		if (m_bRetargetSourceVisible == FALSE)
		{
			return;
		}
		ImGui::Separator();
		ImGui::TextDisabled("RetargetPose Preview Source");
		if (ImGui::Checkbox("Bind pose", &m_bRetargetSourceBindPose))
		{
			m_RetargetSourceAppliedKey = EString();
		}
		if (m_RetargetSourceSkeletonName.Length() <= 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f)
				, "Source skeleton could not be resolved from the Retarget asset.");
			return;
		}
		ImGui::TextDisabled("Source skeleton: %s", *m_RetargetSourceSkeletonName);
		ImGui::SetNextItemWidth(-FLT_MIN);
		const EString AnimPreview = ((m_RetargetSourceAnimationIndex >= 0)
			&& (m_RetargetSourceAnimationIndex < m_RetargetSourceAnimationNames.Num()))
			? m_RetargetSourceAnimationNames[m_RetargetSourceAnimationIndex] : EString("(no compatible animation)");
		if (ImGui::BeginCombo("##retarget_pose_source_animation", *AnimPreview))
		{
			for (INT32 Index = 0; Index < m_RetargetSourceAnimationNames.Num(); Index++)
			{
				if (ImGui::Selectable(*m_RetargetSourceAnimationNames[Index]
					, Index == m_RetargetSourceAnimationIndex))
				{
					m_RetargetSourceAnimationIndex = Index;
					m_RetargetSourceAnimationAsset = nullptr;
					m_RetargetSourceAppliedKey = EString();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		const EString ClipPreview = ((m_RetargetSourceClipIndex >= 0)
			&& (m_RetargetSourceClipIndex < m_RetargetSourceClipNames.Num()))
			? m_RetargetSourceClipNames[m_RetargetSourceClipIndex] : EString("(no clip)");
		if (ImGui::BeginCombo("##retarget_pose_source_clip", *ClipPreview))
		{
			for (INT32 Index = 0; Index < m_RetargetSourceClipNames.Num(); Index++)
			{
				if (ImGui::Selectable(*m_RetargetSourceClipNames[Index], Index == m_RetargetSourceClipIndex))
				{
					m_RetargetSourceClipIndex = Index;
					m_RetargetSourceAppliedKey = EString();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::BeginDisabled(m_bRetargetSourceBindPose != FALSE);
		bool bSourcePlay = (m_bRetargetSourcePlaying != FALSE);
		if (ImGui::Checkbox("Source Play", &bSourcePlay))
		{
			m_bRetargetSourcePlaying = (bSourcePlay ? TRUE : FALSE);
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(90.0f);
		ImGui::DragFloat("Source Rate", &m_RetargetSourceRate, 0.01f, 0.0f, 4.0f, "%.2f");
		const FLOAT Duration = (m_bRetargetSourceActive != FALSE)
			? m_PreviewView.GetScene().GetPreviewRetargetSourceDurationSeconds() : 0.0f;
		if (Duration > 0.0f)
		{
			FLOAT Time = (m_bRetargetSourceActive != FALSE)
				? m_PreviewView.GetScene().GetPreviewRetargetSourceTimeSeconds() : m_RetargetSourceTime;
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::SliderFloat("##retarget_pose_source_time", &Time, 0.0f
				, EMath::Max(Duration, 1.0e-3f), "%.2fs"))
			{
				m_RetargetSourceTime = Time;
				m_bRetargetSourcePlaying = FALSE;
				m_PreviewView.GetScene().SetPreviewRetargetSourcePlaying(FALSE);
				m_PreviewView.GetScene().SetPreviewRetargetSourceTimeSeconds(Time);
			}
		}
		ImGui::EndDisabled();
		if (m_bRetargetSourceBindPose != FALSE)
		{
			ImGui::TextDisabled("Target bind pose: source pose injection is disabled.");
		}
		else if (m_bRetargetSourceActive != FALSE)
		{
			ImGui::TextDisabled("Injecting source pose: %s / %s"
				, (m_RetargetSourceAnimationIndex >= 0)
					? *m_RetargetSourceAnimationNames[m_RetargetSourceAnimationIndex]
					: *EString(PE_TEXT("(none)"))
				, (m_RetargetSourceClipIndex >= 0)
					? *m_RetargetSourceClipNames[m_RetargetSourceClipIndex]
					: *EString(PE_TEXT("(none)")));
		}
		else
		{
			ImGui::TextDisabled("Select a source animation to inject a RetargetPose source pose.");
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
