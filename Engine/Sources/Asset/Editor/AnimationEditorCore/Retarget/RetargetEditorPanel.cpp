#include <Editor/AnimationEditorCore/Retarget/RetargetEditorPanel.h>

#if ENGINE_EDITOR_ONLY

#include <AnimationAsset/AnimationAsset.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Editor/AnimationEditorCore/Common/TransportBar.h>
#include <AnimRetargetAsset/AnimRetargetAsset.h>
#include <Animation/Retarget/AnimRetargetBaker.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>
#include <Base/DataStructure/Text/Path.h>
#include <imgui.h>
#include <cfloat>

namespace PigeonEngine
{
	namespace
	{
		EString BoneDisplayName(const ESkeleton& InSkeleton, INT32 InBoneIndex)
		{
			if ((InBoneIndex < 0) || (InBoneIndex >= InSkeleton.GetBoneCount()))
			{
				return EString("(none)");
			}
			return InSkeleton.GetBonePart()[InBoneIndex].Name;
		}

		BOOL32 ContainsBone(const ESkeleton& InSkeleton, const EString& InName, INT32& OutIndex)
		{
			const USHORT* Found = InSkeleton.GetBoneMapping().FindValueAsPtr(InName);
			if ((!Found) || (*Found >= static_cast<USHORT>(InSkeleton.GetBoneCount())))
			{
				OutIndex = -1;
				return FALSE;
			}
			OutIndex = static_cast<INT32>(*Found);
			return TRUE;
		}
	}

	FRetargetEditorPanel::FRetargetEditorPanel()
	{
		EnsureInitialized();
	}

	FRetargetEditorPanel::~FRetargetEditorPanel()
	{
		ReleaseRuntimePreviewGraph();
		ClearPreviewBakedAsset();
		m_PreviewView.Shutdown();
	}

	void FRetargetEditorPanel::EnsureInitialized()
	{
		m_PreviewView.Initialize("RetargetPreview");
		m_PreviewView.SetLayoutKind(EAnimationDocumentKind::RETARGET);
	}

	void FRetargetEditorPanel::RefreshCatalog()
	{
		m_PreviewCatalog.Refresh(EString());
		m_MeshPaths = m_PreviewCatalog.GetMeshPaths();
		if ((m_SourceMeshIndex < 0) || (m_SourceMeshIndex >= m_MeshPaths.Num()))
		{
			m_SourceMeshIndex = ((m_MeshPaths.Num() > 0) ? 0 : -1);
		}
		if ((m_TargetMeshIndex < 0) || (m_TargetMeshIndex >= m_MeshPaths.Num()))
		{
			m_TargetMeshIndex = ((m_MeshPaths.Num() > 0) ? 0 : -1);
		}
	}

	void FRetargetEditorPanel::LoadSkeletons(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if (!Draft)
		{
			return;
		}
		BOOL32 bSkeletonChanged = FALSE;
		if (Draft->SourceSkeletonName != m_LoadedSourceSkeletonName)
		{
			m_LoadedSourceSkeletonName = Draft->SourceSkeletonName;
			m_SourceSkeletonAsset = nullptr;
			m_SourceSkeleton = nullptr;
			if (Draft->SourceSkeletonName.Length() > 0u)
			{
				(void)ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
					EBaseSettings::ENGINE_SKELETON_PATH, Draft->SourceSkeletonName
					, m_SourceSkeletonAsset, TRUE);
				m_SourceSkeleton = (m_SourceSkeletonAsset ? m_SourceSkeletonAsset->GetStoragedResource() : nullptr);
			}
			bSkeletonChanged = TRUE;
		}
		if (Draft->TargetSkeletonName != m_LoadedTargetSkeletonName)
		{
			m_LoadedTargetSkeletonName = Draft->TargetSkeletonName;
			m_TargetSkeletonAsset = nullptr;
			m_TargetSkeleton = nullptr;
			if (Draft->TargetSkeletonName.Length() > 0u)
			{
				(void)ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
					EBaseSettings::ENGINE_SKELETON_PATH, Draft->TargetSkeletonName
					, m_TargetSkeletonAsset, TRUE);
				m_TargetSkeleton = (m_TargetSkeletonAsset ? m_TargetSkeletonAsset->GetStoragedResource() : nullptr);
			}
			bSkeletonChanged = TRUE;
		}
		if (bSkeletonChanged != FALSE)
		{
			RefreshCatalog();
		}
		m_SourceMeshIndex = m_PreviewCatalog.ResolveMeshIndexForSkeleton(m_SourceMeshIndex, m_SourceSkeleton);
		m_TargetMeshIndex = m_PreviewCatalog.ResolveMeshIndexForSkeleton(m_TargetMeshIndex, m_TargetSkeleton);
		m_SourceMeshAsset = ((m_SourceMeshIndex >= 0) && (m_SourceMeshIndex < m_MeshPaths.Num()))
			? m_PreviewCatalog.LoadMesh(m_SourceMeshIndex) : nullptr;
		m_TargetMeshAsset = ((m_TargetMeshIndex >= 0) && (m_TargetMeshIndex < m_MeshPaths.Num()))
			? m_PreviewCatalog.LoadMesh(m_TargetMeshIndex) : nullptr;
	}

	void FRetargetEditorPanel::LoadSourceAnimation()
	{
		const EString AssetName = m_SourceAnimationBuffer.ToString();
		if (AssetName == m_LoadedSourceAnimationName)
		{
			return;
		}
		m_LoadedSourceAnimationName = AssetName;
		m_SourceAnimationAsset = nullptr;
		m_SourceClipNames.Empty();
		m_SourceClipIndex = 0;
		m_ClipSelected.Empty();
		if (AssetName.Length() <= 0u)
		{
			return;
		}
		BOOL32 bLoaded = EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
			EBaseSettings::ENGINE_ANIMATION_PATH, AssetName, m_SourceAnimationAsset, TRUE);
		if (!bLoaded)
		{
			FAssetImportSource ImportSource;
			if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, AssetName, ImportSource))
			{
				const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				if (EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
					AssetName, JsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
					, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
					, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
					, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
					, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
				{
					bLoaded = EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
						EBaseSettings::ENGINE_ANIMATION_PATH, AssetName, m_SourceAnimationAsset, TRUE);
				}
			}
		}
		if ((!bLoaded) || (!m_SourceAnimationAsset) || (!m_SourceAnimationAsset->GetStoragedResource()))
		{
			m_SourceAnimationAsset = nullptr;
			SetStatus(EString("Source animation could not be loaded: ") + AssetName, FALSE);
			return;
		}
		const ESkeletonAnimation* Animation = m_SourceAnimationAsset->GetStoragedResource();
		for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			if (Clip)
			{
				m_SourceClipNames.Add(Clip->ClipName);
				m_ClipSelected.Add(TRUE);
			}
		}
		m_SourceClipIndex = ((m_SourceClipNames.Num() > 0) ? 0 : -1);
		SetStatus(EString("Loaded source animation: ") + AssetName, TRUE);
	}

	void FRetargetEditorPanel::LoadTargetReferenceAnimation()
	{
		const EString AssetName = m_TargetReferenceAnimationBuffer.ToString();
		if (AssetName == m_LoadedTargetReferenceAnimationName)
		{
			return;
		}
		m_LoadedTargetReferenceAnimationName = AssetName;
		m_TargetReferenceAnimationAsset = nullptr;
		m_TargetReferenceClipNames.Empty();
		if (AssetName.Length() <= 0u)
		{
			return;
		}
		BOOL32 bLoaded = EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
			EBaseSettings::ENGINE_ANIMATION_PATH, AssetName, m_TargetReferenceAnimationAsset, TRUE);
		if (!bLoaded)
		{
			FAssetImportSource ImportSource;
			if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, AssetName, ImportSource))
			{
				const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
					+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
				if (EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
					AssetName, JsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
					, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
					, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
					, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
					, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
				{
					bLoaded = EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
						EBaseSettings::ENGINE_ANIMATION_PATH, AssetName, m_TargetReferenceAnimationAsset, TRUE);
				}
			}
		}
		if ((!bLoaded) || (!m_TargetReferenceAnimationAsset)
			|| (!m_TargetReferenceAnimationAsset->GetStoragedResource()))
		{
			m_TargetReferenceAnimationAsset = nullptr;
			SetStatus(EString("Target reference animation could not be loaded: ") + AssetName, FALSE);
			return;
		}
		const ESkeletonAnimation* Animation = m_TargetReferenceAnimationAsset->GetStoragedResource();
		for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			if (Clip)
			{
				m_TargetReferenceClipNames.Add(Clip->ClipName);
			}
		}
	}

	BOOL32 FRetargetEditorPanel::IsPreviewTarget() const
	{
		return ((m_PreviewMode != ERetargetPreviewMode::Source) ? TRUE : FALSE);
	}

	const ESkeletonAnimationClip* FRetargetEditorPanel::GetPreviewSourceClip() const
	{
		const ESkeletonAnimation* Animation = (m_SourceAnimationAsset
			? m_SourceAnimationAsset->GetStoragedResource() : nullptr);
		if ((!Animation) || (m_SourceClipIndex < 0)
			|| (m_SourceClipIndex >= Animation->GetAnimationClipNum()))
		{
			return nullptr;
		}
		return Animation->GetAnimationClip(m_SourceClipIndex);
	}

	FLOAT FRetargetEditorPanel::GetPreviewDurationSeconds() const
	{
		const ESkeletonAnimationClip* Clip = nullptr;
		if (m_PreviewMode == ERetargetPreviewMode::TargetBaked)
		{
			const ESkeletonAnimation* Animation = (m_PreviewBakedAsset
				? m_PreviewBakedAsset->GetStoragedResource() : nullptr);
			Clip = ((Animation) ? Animation->GetAnimationClip(0) : nullptr);
		}
		else
		{
			Clip = GetPreviewSourceClip();
		}
		if ((!Clip) || (Clip->Duration <= 0.0f))
		{
			return 0.0f;
		}
		const FLOAT TicksPerSecond = ((Clip->TicksPerSecond > 1.0e-3f)
			? Clip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND);
		return (Clip->Duration / TicksPerSecond);
	}

	void FRetargetEditorPanel::ReleaseRuntimePreviewGraph()
	{
		m_PreviewView.GetScene().ClearAnimGraph();
		m_PreviewView.GetScene().ClearPreviewGraphOverrides();
		m_RuntimePreviewGraph.reset();
	}

	BOOL32 FRetargetEditorPanel::BuildRuntimePreviewGraph(FRetargetDocument& InDocument, EString& OutError)
	{
		OutError = EString();
		m_RuntimePreviewError = EString();
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		const ESkeletonAnimationClip* Clip = GetPreviewSourceClip();
		if ((!Draft) || (!m_SourceSkeleton) || (!m_TargetSkeleton) || (!m_SourceAnimationAsset) || (!Clip))
		{
			OutError = EString("Runtime preview needs a source clip, source/target skeleton and a valid Retarget draft.");
			return FALSE;
		}
		if (Draft->bAdditive != FALSE)
		{
			OutError = EString("Runtime Retarget does not support an additive RetargetAsset; use Preview Bake.");
			return FALSE;
		}
		const ESkeletonAnimation* SourceAnimation = m_SourceAnimationAsset->GetStoragedResource();
		if ((!SourceAnimation) || (InDocument.AssetName.Length() <= 0u))
		{
			OutError = EString("Runtime preview has no source animation or Retarget asset name.");
			return FALSE;
		}
		EString SourceSkeletonName = Draft->SourceSkeletonName;
		if (SourceSkeletonName.Length() <= 0u)
		{
			SourceSkeletonName = SourceAnimation->GetSkeletonName();
		}
		if ((SourceSkeletonName.Length() <= 0u) || (m_LoadedTargetSkeletonName.Length() <= 0u)
			|| (m_SourceClipIndex < 0) || (m_SourceClipIndex >= m_SourceClipNames.Num()))
		{
			OutError = EString("Runtime preview is missing a skeleton or clip name.");
			return FALSE;
		}
		const EString Json = EString("{\"Name\":\"RetargetEditorPreview\",\"Skeleton\":\"")
			+ m_LoadedTargetSkeletonName + EString("\",\"Parameters\":[],\"Nodes\":[")
			+ EString("{\"Name\":\"Retarget\",\"Type\":\"Retarget\",\"Retarget\":\"")
			+ InDocument.AssetName + EString("\",\"SourceSkeleton\":\"") + SourceSkeletonName
			+ EString("\",\"SourceAnimation\":\"") + m_SourceAnimationAsset->GetAssetName()
			+ EString("\",\"Clip\":\"") + m_SourceClipNames[m_SourceClipIndex]
			+ EString("\",\"Loop\":\"Repeat\",\"Rate\":1.0},")
			+ EString("{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Retarget\"]}],\"Output\":\"Output\"}");
		m_RuntimePreviewGraph.reset(EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(
			Json, OutError, TRUE));
		if (!m_RuntimePreviewGraph)
		{
			m_RuntimePreviewError = ((OutError.Length() > 0u) ? OutError : EString("Could not build the preview graph."));
			return FALSE;
		}
		return TRUE;
	}

	void FRetargetEditorPanel::RebindPreview(FRetargetDocument& InDocument)
	{
		const BOOL32 bTarget = IsPreviewTarget();
		const ESkinnedMeshAsset* MeshAsset = (bTarget != FALSE) ? m_TargetMeshAsset : m_SourceMeshAsset;
		const ESkeletonAsset* SkeletonAsset = (bTarget != FALSE) ? m_TargetSkeletonAsset : m_SourceSkeletonAsset;
		const INT32 PreviewMeshIndex = (bTarget != FALSE) ? m_TargetMeshIndex : m_SourceMeshIndex;
		const EString PreviewMeshName = ((PreviewMeshIndex >= 0) && (PreviewMeshIndex < m_MeshPaths.Num()))
			? EPath::GetFileNameWithoutExtension(m_MeshPaths[PreviewMeshIndex]) : EString();
		const ESkeleton* PreviewSkeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		if ((MeshAsset) && (m_PreviewCatalog.IsMeshCompatible(PreviewMeshIndex, PreviewSkeleton) == FALSE))
		{
			// Never bind a mesh from another rig to this skeleton: the render proxy would look up
			// bind bones that do not exist (for example ball_l on the Goblin skeleton).
			MeshAsset = nullptr;
			SetStatus(EString("Preview mesh does not match the retarget skeleton."), FALSE);
		}
		m_PreviewView.SetExplicitAssets(MeshAsset, SkeletonAsset);

		const EString Key = EString::FromInt(static_cast<UINT32>(m_PreviewMode))
			+ EString("|") + m_LoadedSourceAnimationName + EString("|")
			+ EString::FromInt(static_cast<UINT32>(m_SourceClipIndex)) + EString("|")
			+ EString::FromInt(static_cast<UINT32>(InDocument.GetDraftRevision())) + EString("|")
			+ m_LoadedTargetSkeletonName + EString("|") + PreviewMeshName + EString("|")
			+ ((m_PreviewBakedAsset) ? m_PreviewBakeClipName : EString()) + EString("|")
			+ EString::FromInt(static_cast<UINT32>(m_PreviewBakeRevision & 0xFFFFFFFFull));
		if (Key == m_PreviewKey)
		{
			return;
		}
		m_PreviewKey = Key;
		ReleaseRuntimePreviewGraph();
		m_PreviewView.GetScene().SetAnimationAsset(nullptr, -1);
		m_PreviewTransport.Time = 0.0f;
		m_PreviewDirection = 1.0f;
		m_RuntimePreviewError = EString();

		switch (m_PreviewMode)
		{
		case ERetargetPreviewMode::Source:
			m_PreviewView.GetScene().SetAnimationAsset(m_SourceAnimationAsset, m_SourceClipIndex);
			break;
		case ERetargetPreviewMode::TargetBindPose:
			break;
		case ERetargetPreviewMode::TargetBaked:
			m_PreviewView.GetScene().SetAnimationAsset(m_PreviewBakedAsset.get(), 0);
			break;
		case ERetargetPreviewMode::TargetRuntime:
		{
			EString Error;
			if (BuildRuntimePreviewGraph(InDocument, Error))
			{
				m_PreviewView.GetScene().SetPreviewSkeletonOverride(
					((InDocument.GetDraftRetarget() && InDocument.GetDraftRetarget()->SourceSkeletonName.Length() > 0u)
						? InDocument.GetDraftRetarget()->SourceSkeletonName
						: ((m_SourceAnimationAsset && m_SourceAnimationAsset->GetStoragedResource())
							? m_SourceAnimationAsset->GetStoragedResource()->GetSkeletonName() : EString()))
					, m_SourceSkeleton);
				m_PreviewView.GetScene().SetPreviewRetargetOverride(InDocument.AssetName, InDocument.GetDraftRetarget());
				if ((m_SourceAnimationAsset) && (m_SourceAnimationAsset->GetStoragedResource()))
				{
					m_PreviewView.GetScene().SetPreviewAnimationOverride(m_SourceAnimationAsset->GetAssetName()
						, m_SourceAnimationAsset->GetStoragedResource());
				}
				m_PreviewView.GetScene().SetAnimGraph(m_RuntimePreviewGraph.get());
				m_PreviewView.GetScene().ClearPreviewGraphOverrides();
				if (m_PreviewView.GetScene().HasAnimGraph() == FALSE)
				{
					m_RuntimePreviewError = EString("Runtime retarget graph did not bind to the target preview.");
					SetStatus(m_RuntimePreviewError, FALSE);
				}
			}
			else
			{
				m_RuntimePreviewError = Error;
				SetStatus(Error, FALSE);
			}
			break;
		}
		default:
			break;
		}
		m_PreviewView.GetScene().SetPlayAnimation(FALSE);
	}

	void FRetargetEditorPanel::ClearPreviewBakedAsset()
	{
		m_PreviewView.GetScene().SetAnimationAsset(nullptr, -1);
		m_PreviewBakedAsset.reset();
		m_PreviewBakeRevision = 0xFFFFFFFFFFFFFFFFull;
		m_PreviewBakeClipName = EString();
		m_PreviewBakeFingerprint = 0u;
	}

	void FRetargetEditorPanel::RefreshRetargeter(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if ((!Draft) || (!m_SourceSkeleton) || (!m_TargetSkeleton) || (Draft->BoneMap.Num() <= 0))
		{
			m_Retargeter.Reset();
			m_RetargeterRevision = 0xFFFFFFFFFFFFFFFFull;
			m_RetargeterSourceSkeleton = EString();
			m_RetargeterTargetSkeleton = EString();
			m_AutoRootMotionScale = 1.0f;
			return;
		}
		if ((m_Retargeter.IsValid() != FALSE)
			&& (m_RetargeterRevision == InDocument.GetDraftRevision())
			&& (m_RetargeterSourceSkeleton == Draft->SourceSkeletonName)
			&& (m_RetargeterTargetSkeleton == Draft->TargetSkeletonName))
		{
			return;
		}
		EString Error;
		if (m_Retargeter.Build(*m_SourceSkeleton, *m_TargetSkeleton, *Draft, Error, nullptr))
		{
			m_AutoRootMotionScale = m_Retargeter.GetAutoRootMotionScale();
		}
		else
		{
			m_AutoRootMotionScale = 1.0f;
		}
		m_RetargeterRevision = InDocument.GetDraftRevision();
		m_RetargeterSourceSkeleton = Draft->SourceSkeletonName;
		m_RetargeterTargetSkeleton = Draft->TargetSkeletonName;
	}

	void FRetargetEditorPanel::Draw(FRetargetDocument& InDocument)
	{
		EnsureInitialized();
		InDocument.BeginFrame();
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if (m_BufferDocumentName != InDocument.AssetName)
		{
			m_BufferDocumentName = InDocument.AssetName;
			m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
			m_SourceAnimationBuffer.SetText(EString());
			m_LoadedSourceAnimationName = EString();
			m_SourceReferenceClipBuffer.SetText(EString());
			m_TargetReferenceAnimationBuffer.SetText(EString());
			m_TargetReferenceClipBuffer.SetText(EString());
			m_LoadedTargetReferenceAnimationName = EString();
			m_TargetReferenceAnimationAsset = nullptr;
			m_TargetReferenceClipNames.Empty();
			m_OutputAssetBuffer.SetText(EString());
			m_PreviewMode = ERetargetPreviewMode::Source;
			m_PreviewKey = EString();
			ClearPreviewBakedAsset();
			m_Retargeter.Reset();
			m_RetargeterRevision = 0xFFFFFFFFFFFFFFFFull;
			m_RetargeterSourceSkeleton = EString();
			m_RetargeterTargetSkeleton = EString();
		}
		if ((Draft) && (m_BufferRevision != InDocument.GetDraftRevision()))
		{
			m_BufferRevision = InDocument.GetDraftRevision();
			m_SourceSkeletonBuffer.SetText(Draft->SourceSkeletonName);
			m_TargetSkeletonBuffer.SetText(Draft->TargetSkeletonName);
			m_SourceReferenceClipBuffer.SetText(Draft->SourceReferenceClipName);
			m_TargetReferenceAnimationBuffer.SetText(Draft->TargetReferenceAnimationAssetName);
			m_TargetReferenceClipBuffer.SetText(Draft->TargetReferenceClipName);
			if (m_OutputAssetBuffer.ToString().Length() <= 0u)
			{
				m_OutputAssetBuffer.SetText(Draft->Name + EString("_Retargeted"));
			}
			m_JsonBuffer.SetText(InDocument.DraftJson);
		}

		LoadSkeletons(InDocument);
		LoadSourceAnimation();
		LoadTargetReferenceAnimation();
		RefreshRetargeter(InDocument);
		RebindPreview(InDocument);
		m_PreviewView.Tick(ImGui::GetIO().DeltaTime);

		DrawToolbar(InDocument);
		DrawLayout(InDocument);
	}

	void FRetargetEditorPanel::DrawToolbar(FRetargetDocument& InDocument)
	{
		if (ImGui::Button("Apply"))
		{
			EString Error;
			if (InDocument.Apply(Error))
			{
				SetStatus(EString("Applied."), TRUE);
			}
			else
			{
				SetStatus(Error, FALSE);
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Save"))
		{
			EString Error;
			if (InDocument.Save(Error))
			{
				SetStatus(EString("Saved."), TRUE);
			}
			else
			{
				SetStatus(Error, FALSE);
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload"))
		{
			EString Error;
			if (InDocument.Reload(Error))
			{
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
				SetStatus(EString("Reloaded."), TRUE);
			}
			else
			{
				SetStatus(Error, FALSE);
			}
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(InDocument.Commands.CanUndo() == FALSE);
		if (ImGui::Button("Undo"))
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Undo(InDocument.CaptureSnapshot(), Snapshot))
			{
				InDocument.RestoreSnapshot(Snapshot);
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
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
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
				SetStatus(EString("Redo."), TRUE);
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (InDocument.IsDirty())
		{
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "UNSAVED");
		}
		else if (InDocument.IsApplied() == FALSE)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.45f, 1.0f), "NOT APPLIED");
		}
		else
		{
			ImGui::TextDisabled("SYNCED");
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", *InDocument.AssetPath);
		if (m_StatusMessage.Length() > 0u)
		{
			ImGui::TextColored((m_bStatusSucceeded != FALSE)
				? ImVec4(0.45f, 0.85f, 0.45f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				, "%s", *m_StatusMessage);
		}
		ImGui::Separator();
	}

	void FRetargetEditorPanel::DrawLayout(FRetargetDocument& InDocument)
	{
		const ImVec2 Available = ImGui::GetContentRegionAvail();
		const FAnimationLayoutMetrics Layout = EAnimationEditorLayout::Resolve(
			EAnimationDocumentKind::RETARGET, Available.x, Available.y);
		if (Layout.bPreviewFocused != FALSE)
		{
			DrawPreview(InDocument);
			return;
		}
		FAnimationLayoutState& LayoutState = EAnimationEditorLayout::State(EAnimationDocumentKind::RETARGET);
		const FAnimationLayoutState Defaults = EAnimationEditorLayout::GetDefaultState(EAnimationDocumentKind::RETARGET);

		if (ImGui::BeginChild("##retarget_main", ImVec2(0.0f, Layout.ContentHeight), false))
		{
			FLOAT LeftWidth = Layout.LeftWidth;
			if (Layout.bLeftVisible != FALSE)
			{
				if (ImGui::BeginChild("##retarget_controls", ImVec2(LeftWidth, 0.0f), false))
				{
					DrawSettings(InDocument);
					DrawAdditive(InDocument);
					DrawBoneMap(InDocument);
					DrawRetargetPose(InDocument);
					DrawBake(InDocument);
				}
				ImGui::EndChild();
				ImGui::SameLine();
				if (FEditorSplitter::Vertical("##retarget_left_split", LeftWidth, 240.0f, 240.0f
					, Layout.TotalWidth, Layout.ContentHeight
					, Defaults.LeftRatio * Layout.TotalWidth) != FALSE)
				{
					LayoutState.LeftRatio = EMath::Clamp(LeftWidth / Layout.TotalWidth, 0.18f, 0.55f);
					EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::RETARGET);
				}
				ImGui::SameLine();
			}
			if (ImGui::BeginChild("##retarget_preview", ImVec2(0.0f, 0.0f), false))
			{
				DrawPreview(InDocument);
			}
			ImGui::EndChild();
		}
		ImGui::EndChild();

		if ((Layout.bBottomVisible != FALSE) && (Layout.BottomHeight > 0.0f))
		{
			FLOAT BottomHeight = Layout.BottomHeight;
			if (FEditorSplitter::HorizontalInverted("##retarget_bottom_split", BottomHeight, 120.0f, 120.0f
				, Layout.TotalHeight, Defaults.BottomRatio * Layout.TotalHeight) != FALSE)
			{
				LayoutState.BottomRatio = EMath::Clamp(BottomHeight / Layout.TotalHeight, 0.10f, 0.55f);
				EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::RETARGET);
			}
			if (ImGui::BeginChild("##retarget_bottom", ImVec2(0.0f, BottomHeight), true))
			{
				if (ImGui::BeginTabBar("##retarget_bottom_tabs"))
				{
					if (ImGui::BeginTabItem("Diagnostics"))
					{
						DrawDiagnostics(InDocument);
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Source"))
					{
						DrawJsonSource(InDocument);
						ImGui::EndTabItem();
					}
					ImGui::EndTabBar();
				}
			}
			ImGui::EndChild();
		}
	}

	void FRetargetEditorPanel::DrawSettings(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if (!Draft)
		{
			return;
		}
		ImGui::TextDisabled("Skeletons");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##retarget_source_skeleton", "Source skeleton asset"
			, m_SourceSkeletonBuffer.GetData(), m_SourceSkeletonBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.SetSourceSkeleton(m_SourceSkeletonBuffer.ToString(), OutError);
			}, EString("Source skeleton updated."));
			m_LoadedSourceSkeletonName = EString();
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##retarget_target_skeleton", "Target skeleton asset"
			, m_TargetSkeletonBuffer.GetData(), m_TargetSkeletonBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.SetTargetSkeleton(m_TargetSkeletonBuffer.ToString(), OutError);
			}, EString("Target skeleton updated."));
			m_LoadedTargetSkeletonName = EString();
			return;
		}
		const EString SourceStatus = (m_SourceSkeleton
			? (EString("Source: ") + ToString(m_SourceSkeleton->GetBoneCount()) + EString(" bones"))
			: EString("Source skeleton not loaded."));
		const EString TargetStatus = (m_TargetSkeleton
			? (EString("Target: ") + ToString(m_TargetSkeleton->GetBoneCount()) + EString(" bones"))
			: EString("Target skeleton not loaded."));
		ImGui::TextUnformatted(*SourceStatus);
		ImGui::TextUnformatted(*TargetStatus);

		ImGui::Separator();
		ImGui::TextDisabled("Root Motion");
		bool bRootMotion = (Draft->bRetargetRootMotion != FALSE);
		if (ImGui::Checkbox("Retarget root motion", &bRootMotion))
		{
			RunMutation(InDocument, [&InDocument, bRootMotion](EString& OutError) -> BOOL32
			{
				return InDocument.SetRootMotion(bRootMotion ? TRUE : FALSE
					, InDocument.GetDraftRetarget()->RootMotionScale, OutError);
			}, EString("Root motion updated."));
			return;
		}
		FLOAT RootMotionScale = Draft->RootMotionScale;
		ImGui::SetNextItemWidth(140.0f);
		ImGui::DragFloat("Scale (0 = auto)", &RootMotionScale, 0.01f, 0.0f, 100.0f, "%.3f");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, RootMotionScale](EString& OutError) -> BOOL32
			{
				return InDocument.SetRootMotion(InDocument.GetDraftRetarget()->bRetargetRootMotion
					, RootMotionScale, OutError);
			}, EString("Root motion scale updated."));
			return;
		}
		ImGui::SameLine();
		ImGui::TextDisabled("auto %.3f", m_AutoRootMotionScale);
	}

	void FRetargetEditorPanel::DrawAdditive(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if (!Draft)
		{
			return;
		}
		ImGui::Separator();
		ImGui::TextDisabled("Additive");
		bool bAdditive = (Draft->bAdditive != FALSE);
		if (ImGui::Checkbox("Additive retarget", &bAdditive))
		{
			RunMutation(InDocument, [&InDocument, bAdditive](EString& OutError) -> BOOL32
			{
				const EAnimRetarget* Current = InDocument.GetDraftRetarget();
				return InDocument.SetAdditiveSettings(bAdditive ? TRUE : FALSE
					, Current->bSyncReferenceTime, Current->SourceReferenceClipName
					, Current->TargetReferenceAnimationAssetName, Current->TargetReferenceClipName
					, OutError);
			}, EString("Additive mode updated."));
			return;
		}
		ImGui::BeginDisabled(bAdditive == false);
		ImGui::PushID("retarget_additive");
		bool bSyncReferenceTime = (Draft->bSyncReferenceTime != FALSE);
		if (ImGui::Checkbox("Sync Reference Time", &bSyncReferenceTime))
		{
			RunMutation(InDocument, [&InDocument, bSyncReferenceTime](EString& OutError) -> BOOL32
			{
				const EAnimRetarget* Current = InDocument.GetDraftRetarget();
				return InDocument.SetAdditiveSettings(TRUE, bSyncReferenceTime ? TRUE : FALSE
					, Current->SourceReferenceClipName, Current->TargetReferenceAnimationAssetName
					, Current->TargetReferenceClipName, OutError);
			}, EString("Additive reference time sync updated."));
			ImGui::PopID();
			ImGui::EndDisabled();
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		const EString SourceRefPreview = (Draft->SourceReferenceClipName.Length() > 0u)
			? Draft->SourceReferenceClipName : EString("(source reference clip)");
		if (ImGui::BeginCombo("##retarget_source_reference", *SourceRefPreview))
		{
			for (INT32 ClipIndex = 0; ClipIndex < m_SourceClipNames.Num(); ClipIndex++)
			{
				if (ImGui::Selectable(*m_SourceClipNames[ClipIndex]
					, m_SourceClipNames[ClipIndex] == Draft->SourceReferenceClipName))
				{
					const EString Selected = m_SourceClipNames[ClipIndex];
					RunMutation(InDocument, [&InDocument, &Selected](EString& OutError) -> BOOL32
					{
						const EAnimRetarget* Current = InDocument.GetDraftRetarget();
						return InDocument.SetAdditiveSettings(TRUE, Current->bSyncReferenceTime
							, Selected, Current->TargetReferenceAnimationAssetName
							, Current->TargetReferenceClipName, OutError);
					}, EString("Additive source reference clip updated."));
					ImGui::EndCombo();
					ImGui::PopID();
					ImGui::EndDisabled();
					return;
				}
			}
			ImGui::EndCombo();
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##retarget_target_reference_animation", "Target reference animation asset"
			, m_TargetReferenceAnimationBuffer.GetData(), m_TargetReferenceAnimationBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				const EAnimRetarget* Current = InDocument.GetDraftRetarget();
				return InDocument.SetAdditiveSettings(TRUE, Current->bSyncReferenceTime
					, Current->SourceReferenceClipName, m_TargetReferenceAnimationBuffer.ToString()
					, Current->TargetReferenceClipName, OutError);
			}, EString("Additive target reference animation updated."));
			m_LoadedTargetReferenceAnimationName = EString();
			ImGui::PopID();
			ImGui::EndDisabled();
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		const EString TargetRefPreview = (Draft->TargetReferenceClipName.Length() > 0u)
			? Draft->TargetReferenceClipName : EString("(target reference clip)");
		if (ImGui::BeginCombo("##retarget_target_reference_clip", *TargetRefPreview))
		{
			for (INT32 ClipIndex = 0; ClipIndex < m_TargetReferenceClipNames.Num(); ClipIndex++)
			{
				if (ImGui::Selectable(*m_TargetReferenceClipNames[ClipIndex]
					, m_TargetReferenceClipNames[ClipIndex] == Draft->TargetReferenceClipName))
				{
					const EString Selected = m_TargetReferenceClipNames[ClipIndex];
					RunMutation(InDocument, [&InDocument, &Selected](EString& OutError) -> BOOL32
					{
						const EAnimRetarget* Current = InDocument.GetDraftRetarget();
						return InDocument.SetAdditiveSettings(TRUE, Current->bSyncReferenceTime
							, Current->SourceReferenceClipName, Current->TargetReferenceAnimationAssetName
							, Selected, OutError);
					}, EString("Additive target reference clip updated."));
					ImGui::EndCombo();
					ImGui::PopID();
					ImGui::EndDisabled();
					return;
				}
			}
			ImGui::EndCombo();
		}
		ImGui::TextDisabled((Draft->bSyncReferenceTime != FALSE)
			? "Reference clips follow the main clip time; enable Sync Reference on the consuming Additive node."
			: "Reference pose is sampled at time 0. Bake copies a base clip into the output asset.");
		ImGui::PopID();
		ImGui::EndDisabled();
		if ((bAdditive != false) && (m_TargetReferenceAnimationAsset == nullptr))
		{
			ImGui::TextDisabled("Load the target reference animation to pick its base clip.");
		}
	}

	void FRetargetEditorPanel::DrawBoneMap(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if (!Draft)
		{
			return;
		}
		ImGui::Separator();
		ImGui::TextDisabled("Bone Map");
		ImGui::BeginDisabled((m_SourceSkeleton == nullptr) || (m_TargetSkeleton == nullptr));
		if (ImGui::Button("Auto Map"))
		{
			if (m_SourceSkeleton && m_TargetSkeleton)
			{
				RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
				{
					return InDocument.AutoMapBones(*m_SourceSkeleton, *m_TargetSkeleton, OutError);
				}, EString("Bone map generated."));
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::TextDisabled("%d mapped", Draft->BoneMap.Num());
		if ((!m_SourceSkeleton) || (!m_TargetSkeleton))
		{
			ImGui::TextDisabled("Load both skeletons to edit the mapping.");
			return;
		}

		TArray<FAnimRetargetBoneMapEntry> NewMap = Draft->BoneMap;
		BOOL32 bChanged = FALSE;
		INT32 DeleteIndex = -1;
		const ImGuiTableFlags TableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg
			| ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
		if (ImGui::BeginTable("##retarget_bone_rows", 3, TableFlags))
		{
			ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthStretch, 0.44f);
			ImGui::TableSetupColumn("Target", ImGuiTableColumnFlags_WidthStretch, 0.44f);
			ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 28.0f);
			ImGui::TableHeadersRow();
			for (INT32 RowIndex = 0; RowIndex < NewMap.Num(); RowIndex++)
			{
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::PushID(RowIndex);
				const EString SourceName = NewMap[RowIndex].SourceBoneName;
				if (ImGui::BeginCombo("##src", *SourceName))
				{
					for (INT32 BoneIndex = 0; BoneIndex < m_SourceSkeleton->GetBoneCount(); BoneIndex++)
					{
						const EString& BoneName = m_SourceSkeleton->GetBonePart()[BoneIndex].Name;
						if (ImGui::Selectable(*BoneName, BoneName == SourceName))
						{
							NewMap[RowIndex].SourceBoneName = BoneName;
							bChanged = TRUE;
						}
					}
					ImGui::EndCombo();
				}
				ImGui::TableSetColumnIndex(1);
				const EString TargetName = NewMap[RowIndex].TargetBoneName;
				if (ImGui::BeginCombo("##dst", *TargetName))
				{
					for (INT32 BoneIndex = 0; BoneIndex < m_TargetSkeleton->GetBoneCount(); BoneIndex++)
					{
						const EString& BoneName = m_TargetSkeleton->GetBonePart()[BoneIndex].Name;
						if (ImGui::Selectable(*BoneName, BoneName == TargetName))
						{
							NewMap[RowIndex].TargetBoneName = BoneName;
							bChanged = TRUE;
						}
					}
					ImGui::EndCombo();
				}
				ImGui::TableSetColumnIndex(2);
				if (ImGui::SmallButton("X"))
				{
					DeleteIndex = RowIndex;
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (DeleteIndex >= 0)
		{
			NewMap.RemoveAt(DeleteIndex);
			bChanged = TRUE;
		}
		if (ImGui::Button("Add Mapping"))
		{
			INT32 SourceIndex = -1;
			INT32 TargetIndex = -1;
			for (INT32 BoneIndex = 0; BoneIndex < m_SourceSkeleton->GetBoneCount(); BoneIndex++)
			{
				const EString& BoneName = m_SourceSkeleton->GetBonePart()[BoneIndex].Name;
				BOOL32 bUsed = FALSE;
				for (INT32 MapIndex = 0; MapIndex < NewMap.Num(); MapIndex++)
				{
					if (NewMap[MapIndex].SourceBoneName == BoneName)
					{
						bUsed = TRUE;
						break;
					}
				}
				if (bUsed == FALSE)
				{
					SourceIndex = BoneIndex;
					break;
				}
			}
			for (INT32 BoneIndex = 0; BoneIndex < m_TargetSkeleton->GetBoneCount(); BoneIndex++)
			{
				const EString& BoneName = m_TargetSkeleton->GetBonePart()[BoneIndex].Name;
				BOOL32 bUsed = FALSE;
				for (INT32 MapIndex = 0; MapIndex < NewMap.Num(); MapIndex++)
				{
					if (NewMap[MapIndex].TargetBoneName == BoneName)
					{
						bUsed = TRUE;
						break;
					}
				}
				if (bUsed == FALSE)
				{
					TargetIndex = BoneIndex;
					break;
				}
			}
			if ((SourceIndex >= 0) && (TargetIndex >= 0))
			{
				FAnimRetargetBoneMapEntry Entry;
				Entry.SourceBoneName = m_SourceSkeleton->GetBonePart()[SourceIndex].Name;
				Entry.TargetBoneName = m_TargetSkeleton->GetBonePart()[TargetIndex].Name;
				NewMap.Add(Entry);
				bChanged = TRUE;
			}
		}
		if (bChanged != FALSE)
		{
			RunMutation(InDocument, [&InDocument, &NewMap](EString& OutError) -> BOOL32
			{
				return InDocument.SetBoneMap(NewMap, OutError);
			}, EString("Bone map updated."));
		}
	}

	void FRetargetEditorPanel::DrawRetargetPose(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if (!Draft)
		{
			return;
		}
		ImGui::Separator();
		ImGui::TextDisabled("Retarget Pose");
		ImGui::BeginDisabled((m_SourceSkeleton == nullptr) || (IsPreviewTarget() != FALSE));
		if (ImGui::Button("Capture Source"))
		{
			CapturePose(InDocument, TRUE);
		}
		ImGui::SameLine();
		if (ImGui::Button("Reset Source"))
		{
			FAnimRetargetPose EmptyPose;
			EmptyPose.SkeletonName = Draft->SourceSkeletonName;
			RunMutation(InDocument, [&InDocument, &EmptyPose](EString& OutError) -> BOOL32
			{
				return InDocument.SetSourceRetargetPose(EmptyPose, OutError);
			}, EString("Source retarget pose cleared."));
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::TextDisabled("%d overrides", Draft->SourceRetargetPose.Bones.Num());

		ImGui::BeginDisabled((m_TargetSkeleton == nullptr) || (IsPreviewTarget() == FALSE)
			|| (m_PreviewMode == ERetargetPreviewMode::TargetRuntime));
		if (ImGui::Button("Capture Target"))
		{
			CapturePose(InDocument, FALSE);
		}
		ImGui::SameLine();
		if (ImGui::Button("Reset Target"))
		{
			FAnimRetargetPose EmptyPose;
			EmptyPose.SkeletonName = Draft->TargetSkeletonName;
			RunMutation(InDocument, [&InDocument, &EmptyPose](EString& OutError) -> BOOL32
			{
				return InDocument.SetTargetRetargetPose(EmptyPose, OutError);
			}, EString("Target retarget pose cleared."));
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::TextDisabled("%d overrides", Draft->TargetRetargetPose.Bones.Num());
		ImGui::TextDisabled("Switch the preview to Source/Target before capturing.");
	}

	void FRetargetEditorPanel::DrawBake(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if (!Draft)
		{
			return;
		}
		ImGui::Separator();
		ImGui::TextDisabled("Bake");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##retarget_source_animation", "Source animation asset"
			, m_SourceAnimationBuffer.GetData(), m_SourceAnimationBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			m_LoadedSourceAnimationName = EString();
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##retarget_output_asset", "Output animation asset"
			, m_OutputAssetBuffer.GetData(), m_OutputAssetBuffer.GetCapacity());
		if (m_SourceAnimationAsset && (m_SourceClipNames.Num() > 0))
		{
			ImGui::TextDisabled("Clips");
			if (m_ClipSelected.Num() != m_SourceClipNames.Num())
			{
				m_ClipSelected.SetNum(m_SourceClipNames.Num());
				for (INT32 ClipIndex = 0; ClipIndex < m_ClipSelected.Num(); ClipIndex++)
				{
					m_ClipSelected[ClipIndex] = TRUE;
				}
			}
			for (INT32 ClipIndex = 0; ClipIndex < m_SourceClipNames.Num(); ClipIndex++)
			{
				ImGui::PushID(ClipIndex);
				bool bSelected = (m_ClipSelected[ClipIndex] != FALSE);
				if (ImGui::Checkbox(*m_SourceClipNames[ClipIndex], &bSelected))
				{
					m_ClipSelected[ClipIndex] = (bSelected ? TRUE : FALSE);
				}
				ImGui::SameLine();
				const ESkeletonAnimationClip* Clip = m_SourceAnimationAsset->GetStoragedResource()->GetAnimationClip(ClipIndex);
				if (Clip)
				{
					const FLOAT TicksPerSecond = (Clip->TicksPerSecond > 0.0f) ? Clip->TicksPerSecond : 30.0f;
					ImGui::TextDisabled("%.2fs", Clip->Duration / TicksPerSecond);
				}
				else
				{
					ImGui::NewLine();
				}
				ImGui::PopID();
			}
			ImGui::TextDisabled("Preview clip");
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##retarget_preview_clip"
				, ((m_SourceClipIndex >= 0) && (m_SourceClipIndex < m_SourceClipNames.Num()))
					? *m_SourceClipNames[m_SourceClipIndex] : "None"))
			{
				for (INT32 ClipIndex = 0; ClipIndex < m_SourceClipNames.Num(); ClipIndex++)
				{
					if (ImGui::Selectable(*m_SourceClipNames[ClipIndex], ClipIndex == m_SourceClipIndex))
					{
						m_SourceClipIndex = ClipIndex;
					}
				}
				ImGui::EndCombo();
			}
		}
		ImGui::SetNextItemWidth(120.0f);
		ImGui::DragFloat("Sample Rate", &m_SampleRate, 1.0f, 1.0f, 240.0f, "%.0f");
		bool bReduce = (m_bReduceKeys != FALSE);
		if (ImGui::Checkbox("Reduce Keys", &bReduce))
		{
			m_bReduceKeys = (bReduce ? TRUE : FALSE);
		}
		ImGui::SameLine();
		bool bNotifies = (m_bCopyNotifies != FALSE);
		if (ImGui::Checkbox("Notifies", &bNotifies))
		{
			m_bCopyNotifies = (bNotifies ? TRUE : FALSE);
		}
		ImGui::SameLine();
		bool bCurves = (m_bCopyFloatCurves != FALSE);
		if (ImGui::Checkbox("Curves", &bCurves))
		{
			m_bCopyFloatCurves = (bCurves ? TRUE : FALSE);
		}
		ImGui::SameLine();
		bool bTags = (m_bCopyTags != FALSE);
		if (ImGui::Checkbox("Tags", &bTags))
		{
			m_bCopyTags = (bTags ? TRUE : FALSE);
		}
		ImGui::SameLine();
		bool bOverwrite = (m_bOverwrite != FALSE);
		if (ImGui::Checkbox("Overwrite", &bOverwrite))
		{
			m_bOverwrite = (bOverwrite ? TRUE : FALSE);
		}
		ImGui::BeginDisabled((m_SourceSkeleton == nullptr) || (m_TargetSkeleton == nullptr)
			|| (m_SourceAnimationAsset == nullptr) || (Draft->BoneMap.Num() <= 0));
		if (ImGui::Button("Preview Bake"))
		{
			PreviewBake(InDocument);
		}
		ImGui::SameLine();
		if (ImGui::Button("Bake"))
		{
			Bake(InDocument);
		}
		ImGui::EndDisabled();
	}

	BOOL32 FRetargetEditorPanel::CapturePose(FRetargetDocument& InDocument, BOOL32 bSource)
	{
		const ESkeleton* Skeleton = (bSource != FALSE) ? m_SourceSkeleton : m_TargetSkeleton;
		if (!Skeleton)
		{
			SetStatus(EString("The target skeleton is not loaded."), FALSE);
			return FALSE;
		}
		if ((bSource != FALSE) ? (IsPreviewTarget() != FALSE)
			: ((IsPreviewTarget() == FALSE) || (m_PreviewMode == ERetargetPreviewMode::TargetRuntime)))
		{
			SetStatus(EString("Switch the preview to the same skeleton before capturing."), FALSE);
			return FALSE;
		}
		const ESkeletonAsset* PreviewSkeletonAsset = m_PreviewView.GetScene().GetPreviewSkeletonAsset();
		if ((!PreviewSkeletonAsset) || (PreviewSkeletonAsset->GetStoragedResource() != Skeleton))
		{
			SetStatus(EString("Preview skeleton does not match the retarget skeleton."), FALSE);
			return FALSE;
		}
		TArray<EBoneTransform> Pose;
		if ((m_PreviewView.GetScene().CapturePreviewPose(Pose) == FALSE) || (Pose.Num() != Skeleton->GetBoneCount()))
		{
			SetStatus(EString("Could not capture the preview pose."), FALSE);
			return FALSE;
		}
		FAnimRetargetPose CapturedPose;
		if (!CapturedPose.CaptureFromPose(*Skeleton, Pose))
		{
			SetStatus(EString("Captured pose does not match the skeleton."), FALSE);
			return FALSE;
		}
		CapturedPose.SkeletonName = Skeleton->GetSkeletonName();
		const BOOL32 bResult = (bSource != FALSE)
			? RunMutation(InDocument, [&InDocument, &CapturedPose](EString& OutError) -> BOOL32
				{
					return InDocument.SetSourceRetargetPose(CapturedPose, OutError);
				}, EString("Source retarget pose captured."))
			: RunMutation(InDocument, [&InDocument, &CapturedPose](EString& OutError) -> BOOL32
				{
					return InDocument.SetTargetRetargetPose(CapturedPose, OutError);
				}, EString("Target retarget pose captured."));
		return bResult;
	}

	BOOL32 FRetargetEditorPanel::PreviewBake(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if ((!Draft) || (!m_SourceSkeleton) || (!m_TargetSkeleton) || (!m_SourceAnimationAsset))
		{
			SetStatus(EString("Load both skeletons and a source animation first."), FALSE);
			return FALSE;
		}
		FAnimRetargetBakeOptions Options;
		Options.OutputAssetName = EString("RetargetPreview");
		Options.SampleRate = m_SampleRate;
		Options.bReduceKeys = m_bReduceKeys;
		Options.bCopyNotifies = m_bCopyNotifies;
		Options.bCopyFloatCurves = m_bCopyFloatCurves;
		Options.bCopyTags = m_bCopyTags;
		const INT32 ClipIndex = ((m_SourceClipIndex >= 0) && (m_SourceClipIndex < m_SourceClipNames.Num()))
			? m_SourceClipIndex : 0;
		if ((ClipIndex < 0) || (ClipIndex >= m_SourceClipNames.Num()))
		{
			SetStatus(EString("Select a source clip to preview."), FALSE);
			return FALSE;
		}
		Options.ClipNames.Add(m_SourceClipNames[ClipIndex]);

		ESkeletonAnimation* Resource = nullptr;
		FAnimRetargetBakeResult Result;
		EString Error;
		FAnimRetargetBaker Baker;
		if (!Baker.BakeResource(*m_SourceSkeleton, *m_TargetSkeleton, *Draft
			, *m_SourceAnimationAsset->GetStoragedResource(), Options, Resource, Result, Error))
		{
			SetStatus(Error, FALSE);
			return FALSE;
		}
		ESkeletonAnimationAsset* PreviewAsset = new ESkeletonAnimationAsset(
			EBaseSettings::ENGINE_ANIMATION_PATH, Options.OutputAssetName
#if ENGINE_EDITOR_ONLY
			, Options.OutputAssetName
#endif
		);
		if (!(PreviewAsset->StorageResourceInternal([Resource]() -> ESkeletonAnimation*
			{
				return Resource;
			})) || (!(PreviewAsset->InitResource())))
		{
			delete PreviewAsset;
			SetStatus(EString("Could not build the preview animation asset."), FALSE);
			return FALSE;
		}
		ClearPreviewBakedAsset();
		m_PreviewBakedAsset.reset(PreviewAsset);
		m_PreviewBakeRevision = InDocument.GetDraftRevision();
		m_PreviewBakeClipName = m_SourceClipNames[ClipIndex];
		m_PreviewBakeFingerprint = ComputeRetargetBakeFingerprint(*Draft
			, *m_SourceSkeleton, *m_TargetSkeleton, *m_SourceAnimationAsset->GetStoragedResource()
			, Options, nullptr);
		m_PreviewMode = ERetargetPreviewMode::TargetBaked;
		m_PreviewKey = EString();
		m_PreviewTransport.Time = 0.0f;
		m_PreviewDirection = 1.0f;
		RebindPreview(InDocument);
		EString PreviewStatus = EString("Preview baked: ") + m_PreviewBakeClipName;
		if (Result.ReferenceClipName.Length() > 0u)
		{
			PreviewStatus += EString(" (base ") + Result.ReferenceClipName + EString(")");
		}
		if ((Draft->bAdditive != FALSE) && (Draft->bSyncReferenceTime != FALSE))
		{
			PreviewStatus += EString("; enable Sync Reference on the Additive node.");
		}
		SetStatus(PreviewStatus, TRUE);
		return TRUE;
	}

	BOOL32 FRetargetEditorPanel::Bake(FRetargetDocument& InDocument)
	{
		const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
		if ((!Draft) || (!m_SourceSkeleton) || (!m_TargetSkeleton) || (!m_SourceAnimationAsset))
		{
			SetStatus(EString("Load both skeletons and a source animation first."), FALSE);
			return FALSE;
		}
		const EString OutputName = m_OutputAssetBuffer.ToString();
		if (OutputName.Length() <= 0u)
		{
			SetStatus(EString("Enter an output animation asset name."), FALSE);
			return FALSE;
		}
		FAnimRetargetBakeOptions Options;
		Options.OutputAssetName = OutputName;
		Options.SampleRate = m_SampleRate;
		Options.bReduceKeys = m_bReduceKeys;
		Options.bCopyNotifies = m_bCopyNotifies;
		Options.bCopyFloatCurves = m_bCopyFloatCurves;
		Options.bCopyTags = m_bCopyTags;
		Options.bOverwrite = m_bOverwrite;
		for (INT32 ClipIndex = 0; (ClipIndex < m_SourceClipNames.Num()) && (ClipIndex < m_ClipSelected.Num()); ClipIndex++)
		{
			if (m_ClipSelected[ClipIndex] != FALSE)
			{
				Options.ClipNames.Add(m_SourceClipNames[ClipIndex]);
			}
		}
		if (Options.ClipNames.Num() <= 0)
		{
			SetStatus(EString("Select at least one clip to bake."), FALSE);
			return FALSE;
		}
		FAnimRetargetBakeResult Result;
		EString Error;
		FAnimRetargetBaker Baker;
		if (!Baker.BakeAndSave(*m_SourceSkeleton, *m_TargetSkeleton, *Draft
			, *m_SourceAnimationAsset->GetStoragedResource(), Options, Result, Error))
		{
			SetStatus(Error, FALSE);
			return FALSE;
		}
		EString BakeStatus = EString("Baked ") + ToString(Result.ClipCount) + EString(" clips, ")
			+ ToString(Result.KeyCount) + EString(" keys -> ") + OutputName;
		if (Result.ReferenceClipName.Length() > 0u)
		{
			BakeStatus += EString("; Additive Reference=") + Result.ReferenceClipName;
		}
		if ((Draft->bAdditive != FALSE) && (Draft->bSyncReferenceTime != FALSE))
		{
			BakeStatus += EString("; reference is time-varying, enable Sync Reference on the Additive node.");
		}
		SetStatus(BakeStatus, TRUE);
		return TRUE;
	}

	void FRetargetEditorPanel::DrawPreview(FRetargetDocument& InDocument)
	{
		ImGui::TextDisabled("Preview");
		int SourceTarget = (IsPreviewTarget() != FALSE) ? 1 : 0;
		if (ImGui::RadioButton("Source", &SourceTarget, 0))
		{
			m_PreviewMode = ERetargetPreviewMode::Source;
			m_PreviewKey = EString();
		}
		ImGui::SameLine();
		if (ImGui::RadioButton("Target", &SourceTarget, 1))
		{
			if (IsPreviewTarget() == FALSE)
			{
				m_PreviewMode = ERetargetPreviewMode::TargetBindPose;
				m_PreviewKey = EString();
			}
		}
		if (IsPreviewTarget() != FALSE)
		{
			const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
			const BOOL32 bAdditive = ((Draft) && (Draft->bAdditive != FALSE)) ? TRUE : FALSE;
			ImGui::SameLine();
			ImGui::SetNextItemWidth(170.0f);
			const CHAR* ModeLabel = "Bind pose";
			switch (m_PreviewMode)
			{
			case ERetargetPreviewMode::TargetRuntime: ModeLabel = "Runtime retarget"; break;
			case ERetargetPreviewMode::TargetBaked: ModeLabel = "Baked preview"; break;
			default: break;
			}
			if (ImGui::BeginCombo("##retarget_preview_mode", ModeLabel))
			{
				if (ImGui::Selectable("Bind pose", m_PreviewMode == ERetargetPreviewMode::TargetBindPose))
				{
					m_PreviewMode = ERetargetPreviewMode::TargetBindPose;
					m_PreviewKey = EString();
				}
				ImGui::BeginDisabled((bAdditive != FALSE) || (!m_SourceAnimationAsset) || (!GetPreviewSourceClip()));
				if (ImGui::Selectable("Runtime retarget", m_PreviewMode == ERetargetPreviewMode::TargetRuntime))
				{
					m_PreviewMode = ERetargetPreviewMode::TargetRuntime;
					m_PreviewKey = EString();
				}
				ImGui::EndDisabled();
				ImGui::BeginDisabled(m_PreviewBakedAsset == nullptr);
				if (ImGui::Selectable("Baked preview", m_PreviewMode == ERetargetPreviewMode::TargetBaked))
				{
					m_PreviewMode = ERetargetPreviewMode::TargetBaked;
					m_PreviewKey = EString();
				}
				ImGui::EndDisabled();
				ImGui::EndCombo();
			}
			if ((bAdditive != FALSE) && (m_PreviewMode == ERetargetPreviewMode::TargetRuntime))
			{
				ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f)
					, "Additive RetargetAsset: use Preview Bake.");
			}
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		const INT32 MeshIndex = (IsPreviewTarget() != FALSE) ? m_TargetMeshIndex : m_SourceMeshIndex;
		const ESkeleton* PreviewSkeleton = ((IsPreviewTarget() != FALSE) ? m_TargetSkeleton : m_SourceSkeleton);
		if (ImGui::BeginCombo("##retarget_preview_mesh"
			, ((MeshIndex >= 0) && (MeshIndex < m_MeshPaths.Num()))
				? *EPath::GetFileNameWithoutExtension(m_MeshPaths[MeshIndex]) : "None"))
		{
			for (INT32 Index = 0; Index < m_MeshPaths.Num(); Index++)
			{
				const BOOL32 bCompatible = m_PreviewCatalog.IsMeshCompatible(Index, PreviewSkeleton);
				ImGui::BeginDisabled(bCompatible == FALSE);
				if (ImGui::Selectable(*EPath::GetFileNameWithoutExtension(m_MeshPaths[Index])
					, Index == MeshIndex))
				{
					if (IsPreviewTarget() != FALSE)
					{
						m_TargetMeshIndex = Index;
					}
					else
					{
						m_SourceMeshIndex = Index;
					}
					m_PreviewKey = EString();
				}
				ImGui::EndDisabled();
			}
			ImGui::EndCombo();
		}
		m_PreviewView.DrawCameraControls("Retarget");

		const FLOAT Duration = GetPreviewDurationSeconds();
		m_PreviewTransport.Duration = Duration;
		m_PreviewTransport.Time = EMath::Clamp(m_PreviewTransport.Time, 0.0f, Duration);
		FTransportInteraction Interaction;
		FTransportBar::Draw("##retarget_preview_transport", m_PreviewTransport, Interaction);
		if (Interaction.bSeekRequested != FALSE)
		{
			m_PreviewTransport.Time = EMath::Clamp(Interaction.SeekTime, 0.0f, Duration);
			m_PreviewTransport.bPlaying = FALSE;
			m_PreviewDirection = 1.0f;
		}
		FLOAT ScrubTime = m_PreviewTransport.Time;
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::SliderFloat("##retarget_preview_scrub", &ScrubTime, 0.0f
			, EMath::Max(Duration, 1.0e-3f), "%.3fs"))
		{
			m_PreviewTransport.Time = EMath::Clamp(ScrubTime, 0.0f, Duration);
			m_PreviewTransport.bPlaying = FALSE;
			m_PreviewDirection = 1.0f;
		}
		if ((m_PreviewTransport.bPlaying != FALSE) && (Duration > 0.0f))
		{
			const FLOAT Next = m_PreviewTransport.Time
				+ (ImGui::GetIO().DeltaTime * m_PreviewTransport.PlayRate * m_PreviewDirection);
			switch (m_PreviewTransport.LoopMode)
			{
			case ANIMATION_LOOP_REPEAT:
				m_PreviewTransport.Time = EMath::FMod(Next, Duration);
				if (m_PreviewTransport.Time < 0.0f)
				{
					m_PreviewTransport.Time += Duration;
				}
				break;
			case ANIMATION_LOOP_PINGPONG:
				if (Next > Duration)
				{
					m_PreviewTransport.Time = Duration - (Next - Duration);
					m_PreviewDirection = -1.0f;
				}
				else if (Next < 0.0f)
				{
					m_PreviewTransport.Time = -Next;
					m_PreviewDirection = 1.0f;
				}
				else
				{
					m_PreviewTransport.Time = Next;
				}
				break;
			case ANIMATION_LOOP_CLAMP:
				m_PreviewTransport.Time = EMath::Clamp(Next, 0.0f, Duration);
				break;
			default:
				m_PreviewTransport.Time = EMath::Clamp(Next, 0.0f, Duration);
				if (m_PreviewTransport.Time >= Duration)
				{
					m_PreviewTransport.Time = Duration;
					m_PreviewTransport.bPlaying = FALSE;
				}
				break;
			}
		}
		m_PreviewView.GetScene().SetPlayAnimation(FALSE);
		m_PreviewView.GetScene().SetPreviewTimeSeconds(m_PreviewTransport.Time);

		if ((m_PreviewMode == ERetargetPreviewMode::TargetRuntime) && (m_RuntimePreviewError.Length() > 0u))
		{
			ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Runtime preview: %s", *m_RuntimePreviewError);
		}
		else if (m_PreviewMode == ERetargetPreviewMode::TargetBaked)
		{
			const EAnimRetarget* Draft = InDocument.GetDraftRetarget();
			UINT64 CurrentFingerprint = 0u;
			const INT32 SelectedClip = ((m_SourceClipIndex >= 0) && (m_SourceClipIndex < m_SourceClipNames.Num()))
				? m_SourceClipIndex : -1;
			if ((Draft) && (m_SourceSkeleton) && (m_TargetSkeleton) && (m_SourceAnimationAsset)
				&& (SelectedClip >= 0))
			{
				FAnimRetargetBakeOptions CurrentOptions;
				CurrentOptions.OutputAssetName = EString("RetargetPreview");
				CurrentOptions.SampleRate = m_SampleRate;
				CurrentOptions.bReduceKeys = m_bReduceKeys;
				CurrentOptions.bCopyNotifies = m_bCopyNotifies;
				CurrentOptions.bCopyFloatCurves = m_bCopyFloatCurves;
				CurrentOptions.bCopyTags = m_bCopyTags;
				CurrentOptions.ClipNames.Add(m_SourceClipNames[SelectedClip]);
				CurrentFingerprint = ComputeRetargetBakeFingerprint(*Draft, *m_SourceSkeleton
					, *m_TargetSkeleton, *m_SourceAnimationAsset->GetStoragedResource(), CurrentOptions, nullptr);
			}
			if ((m_PreviewBakeRevision != InDocument.GetDraftRevision())
				|| (m_PreviewBakeFingerprint == 0u) || (CurrentFingerprint != m_PreviewBakeFingerprint))
			{
				ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f)
					, "Preview bake is stale; click Preview Bake again.");
			}
		}
		else if ((m_PreviewMode == ERetargetPreviewMode::TargetBindPose)
			&& (!m_PreviewBakedAsset))
		{
			ImGui::TextDisabled("Choose Runtime retarget or Preview Bake to inspect the retargeted motion.");
		}
		m_PreviewView.DrawViewport("Retarget");
	}

	void FRetargetEditorPanel::DrawDiagnostics(FRetargetDocument& InDocument)
	{
		ImGui::Separator();
		ImGui::TextDisabled("Diagnostics");
		const TArray<FEditorDiagnostic>& Items = InDocument.Diagnostics.GetItems();
		for (INT32 Index = 0; Index < Items.Num(); Index++)
		{
			const ImVec4 Color = (Items[Index].Severity == EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR)
				? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
				: ((Items[Index].Severity == EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING)
					? ImVec4(1.0f, 0.8f, 0.3f, 1.0f) : ImVec4(0.55f, 0.8f, 0.55f, 1.0f));
			ImGui::TextColored(Color, "%s", *Items[Index].Message);
		}
		if (InDocument.LastError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *InDocument.LastError);
		}
	}

	void FRetargetEditorPanel::DrawJsonSource(FRetargetDocument& InDocument)
	{
		ImGui::Separator();
		bool bShow = (m_bShowJsonSource != FALSE);
		if (ImGui::Checkbox("JSON Source", &bShow))
		{
			m_bShowJsonSource = (bShow ? TRUE : FALSE);
		}
		if (m_bShowJsonSource == FALSE)
		{
			return;
		}
		ImGui::InputTextMultiline("##retarget_json", m_JsonBuffer.GetData(), m_JsonBuffer.GetCapacity()
			, ImVec2(-FLT_MIN, 180.0f));
		if (ImGui::Button("Commit JSON"))
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.CommitJson(m_JsonBuffer.ToString(), OutError);
			}, EString("JSON committed."));
		}
	}

	BOOL32 FRetargetEditorPanel::RunMutation(FRetargetDocument& InDocument
		, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage)
	{
		InDocument.Commands.BeginTransaction(InDocument.CaptureSnapshot());
		EString Error;
		if (InMutation(Error))
		{
			InDocument.Commands.CommitTransaction(InDocument.CaptureSnapshot());
			InDocument.LastError = EString();
			m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
			SetStatus(InSuccessMessage, TRUE);
			return TRUE;
		}
		InDocument.Commands.CancelTransaction();
		InDocument.LastError = Error;
		SetStatus(Error, FALSE);
		return FALSE;
	}

	void FRetargetEditorPanel::SetStatus(const EString& InMessage, BOOL32 bInSucceeded)
	{
		m_StatusMessage = InMessage;
		m_bStatusSucceeded = bInSucceeded;
	}

}

#endif
