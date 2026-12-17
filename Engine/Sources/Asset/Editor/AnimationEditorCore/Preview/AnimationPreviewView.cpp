#include <Editor/AnimationEditorCore/Preview/AnimationPreviewView.h>

#if ENGINE_EDITOR_ONLY

#include <AnimationAsset/AnimationAsset.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Base/DataStructure/Text/Path.h>
#include <Config/EngineConfig.h>
#include <imgui.h>
#include <Editor/AnimationEditorCore/Preview/PreviewRotationControl.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>

namespace PigeonEngine
{
	void FAnimationPreviewView::Initialize(const CHAR* InDebugLabel)
	{
		if (m_bInitialized != FALSE)
		{
			return;
		}
		m_Scene.Initialize(InDebugLabel, Vector3::Zero());
		m_bInitialized = TRUE;
		m_bAssetsChanged = TRUE;
	}

	void FAnimationPreviewView::Shutdown()
	{
		if (m_bInitialized != FALSE)
		{
			m_Scene.Shutdown();
		}
		m_bInitialized = FALSE;
		m_MeshAsset = nullptr;
		m_SkeletonAsset = nullptr;
		m_MeshIndex = -1;
		m_SkeletonIndex = -1;
	}

	void FAnimationPreviewView::RefreshForSkeleton(const EString& InPreferredSkeleton, BOOL32 bLockSkeleton)
	{
		if (!m_bInitialized)
		{
			Initialize("AnimationPreview");
		}
		m_bSkeletonLocked = bLockSkeleton;
		if ((m_PreferredSkeleton == InPreferredSkeleton) && (m_MeshPaths.Num() > 0))
		{
			return;
		}
		m_PreferredSkeleton = InPreferredSkeleton;
		RefreshCatalog(InPreferredSkeleton);
	}

	void FAnimationPreviewView::Invalidate()
	{
		m_PreferredSkeleton = EString();
		m_bAssetsChanged = TRUE;
	}

	void FAnimationPreviewView::RefreshCatalog(const EString& InPreferredSkeleton)
	{
		m_Catalog.Refresh(InPreferredSkeleton);
		m_MeshPaths = m_Catalog.GetMeshPaths();
		m_SkeletonPaths = m_Catalog.GetSkeletonPaths();
		m_SkeletonIndex = FPreviewAssetCatalog::FindSkeletonIndex(m_SkeletonPaths, InPreferredSkeleton);
		if ((m_SkeletonIndex < 0) && (m_SkeletonPaths.Num() > 0))
		{
			m_SkeletonIndex = 0;
		}
		m_SkeletonAsset = m_Catalog.LoadSkeleton(m_SkeletonIndex);
		const ESkeleton* Skeleton = (m_SkeletonAsset ? m_SkeletonAsset->GetStoragedResource() : nullptr);
		m_MeshIndex = m_Catalog.GetPreferredMeshIndex();
		if ((m_MeshIndex < 0) && (Skeleton))
		{
			m_MeshIndex = m_Catalog.ResolveMeshIndexForSkeleton(m_MeshIndex, Skeleton);
		}
		LoadSelectedAssets();
		UpdateSceneBinding();
	}

	void FAnimationPreviewView::LoadSelectedAssets()
	{
		const ESkinnedMeshAsset* NewMesh = m_Catalog.LoadMesh(m_MeshIndex);
		if (NewMesh != m_MeshAsset)
		{
			m_bAssetsChanged = TRUE;
		}
		m_MeshAsset = NewMesh;
	}

	void FAnimationPreviewView::UpdateSceneBinding()
	{
		if ((m_MeshAsset != m_Scene.GetPreviewSkinnedMeshAsset())
			|| (m_SkeletonAsset != m_Scene.GetPreviewSkeletonAsset()))
		{
			m_Scene.SetSkinnedMesh(m_MeshAsset, m_SkeletonAsset);
			m_bAssetsChanged = TRUE;
		}
		m_Scene.SetAutoRotate((m_bAutoRotate != FALSE) ? TRUE : FALSE);
	}

	void FAnimationPreviewView::Tick(FLOAT InDeltaSeconds)
	{
		if (m_bInitialized != FALSE)
		{
			m_Scene.Tick(InDeltaSeconds);
		}
	}

	void FAnimationPreviewView::SetExplicitAssets(const ESkinnedMeshAsset* InMesh
		, const ESkeletonAsset* InSkeleton)
	{
		if (!m_bInitialized)
		{
			Initialize("AnimationPreview");
		}
		if ((InMesh == m_MeshAsset) && (InSkeleton == m_SkeletonAsset))
		{
			return;
		}
		if (InMesh != m_MeshAsset)
		{
			m_bAssetsChanged = TRUE;
		}
		m_MeshAsset = InMesh;
		m_SkeletonAsset = InSkeleton;
		UpdateSceneBinding();
	}

	BOOL32 FAnimationPreviewView::DrawControls(const CHAR* InPanelId, BOOL32 bShowSkeletonCombo)
	{
		BOOL32 bChanged = FALSE;
		const ESkeleton* Skeleton = (m_SkeletonAsset ? m_SkeletonAsset->GetStoragedResource() : nullptr);
		const BOOL32 bCompact = IsLayoutFocused();
		const INT32 MeshIndex = ((m_MeshIndex >= 0) && (m_MeshIndex < m_MeshPaths.Num())) ? m_MeshIndex : -1;
		const EString MeshName = (MeshIndex >= 0)
			? EPath::GetFileNameWithoutExtension(m_MeshPaths[MeshIndex]) : EString("None");

		auto DrawMeshOptions = [&]()
		{
			for (INT32 Index = 0; Index < m_MeshPaths.Num(); Index++)
			{
				const BOOL32 bCompatible = ((Skeleton)
					&& (m_Catalog.IsMeshCompatible(Index, Skeleton) != FALSE)) ? TRUE : FALSE;
				ImGui::BeginDisabled((bCompatible == FALSE) || (!Skeleton));
				if (ImGui::Selectable(*EPath::GetFileNameWithoutExtension(m_MeshPaths[Index])
					, Index == MeshIndex))
				{
					m_MeshIndex = Index;
					LoadSelectedAssets();
					UpdateSceneBinding();
					bChanged = TRUE;
				}
				ImGui::EndDisabled();
			}
		};

		if (bCompact != FALSE)
		{
			const EString PopupId = EString("##preview_mesh_popup_") + EString(InPanelId);
			if (ImGui::Button("Mesh..."))
			{
				ImGui::OpenPopup(*PopupId);
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", *MeshName);
			}
			ImGui::SameLine();
			if (ImGui::BeginPopup(*PopupId))
			{
				DrawMeshOptions();
				ImGui::EndPopup();
			}
		}
		else
		{
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##preview_mesh", *MeshName))
			{
				DrawMeshOptions();
				ImGui::EndCombo();
			}
		}

		if ((bShowSkeletonCombo != FALSE) && (m_bSkeletonLocked == FALSE))
		{
			ImGui::SetNextItemWidth(-FLT_MIN);
			const EString CurrentName = ((m_SkeletonIndex >= 0) && (m_SkeletonIndex < m_SkeletonPaths.Num()))
				? EPath::GetFileNameWithoutExtension(m_SkeletonPaths[m_SkeletonIndex]) : EString();
			if (ImGui::BeginCombo("##preview_skeleton", (CurrentName.Length() > 0u) ? *CurrentName : "None"))
			{
				for (INT32 Index = 0; Index < m_SkeletonPaths.Num(); Index++)
				{
					if (ImGui::Selectable(*EPath::GetFileNameWithoutExtension(m_SkeletonPaths[Index])
						, Index == m_SkeletonIndex))
					{
						m_PreferredSkeleton = EPath::GetFileNameWithoutExtension(m_SkeletonPaths[Index]);
						RefreshCatalog(m_PreferredSkeleton);
						bChanged = TRUE;
					}
				}
				ImGui::EndCombo();
			}
		}

		DrawCameraControls(InPanelId, bCompact);
		return bChanged;
	}

	BOOL32 FAnimationPreviewView::IsLayoutFocused() const
	{
		return EAnimationEditorLayout::IsFocused(m_LayoutKind);
	}

	void FAnimationPreviewView::DrawCameraControls(const CHAR* InPanelId, BOOL32 bCompact)
	{
		if (EAnimationEditorLayout::HasPreview(m_LayoutKind) != FALSE)
		{
			const BOOL32 bFocused = IsLayoutFocused();
			if (ImGui::Button((bFocused != FALSE) ? "Exit Focus" : "Focus"))
			{
				EAnimationEditorLayout::TogglePreviewFocus(m_LayoutKind);
			}
			ImGui::SameLine();
		}
		BOOL32 bRootMotion = m_Scene.IsPreviewRootMotionEnabled();
		if (ImGui::Checkbox("Root Motion", &bRootMotion))
		{
			m_Scene.SetPreviewRootMotionEnabled(bRootMotion);
		}
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Preview-only: apply clip root motion to the preview actor and follow it with the camera.");
		}
		ImGui::SameLine();
		BOOL32 bAutoRotate = (m_bAutoRotate != FALSE) ? TRUE : FALSE;
		if (ImGui::Checkbox("Auto Rotate", &bAutoRotate))
		{
			m_bAutoRotate = bAutoRotate;
			m_Scene.SetAutoRotate(bAutoRotate);
		}
		ImGui::SameLine();
		FLOAT Zoom = m_Scene.GetPreviewCameraZoom();
		ImGui::SetNextItemWidth(bCompact != FALSE ? 90.0f : 110.0f);
		if (ImGui::DragFloat("Zoom", &Zoom, 0.01f, 0.1f, 10.0f, "%.2f"))
		{
			m_Scene.SetPreviewCameraZoom(Zoom);
		}
		ImGui::SameLine();
		if (ImGui::Button((bCompact != FALSE) ? "Reset" : "Reset Camera"))
		{
			m_Scene.ResetPreviewCamera();
		}
		ImGui::SameLine();
		m_Overlay.DrawToggle();
		if (bCompact != FALSE)
		{
			ImGui::SameLine();
		}
		DrawPreviewRotationControl(m_SkeletonAsset, m_Scene, InPanelId);
	}

	FPreviewViewportRect FAnimationPreviewView::DrawViewport(const CHAR* InPanelId
		, FLOAT InMaxSize, BOOL32 bDrawSkeletonOverlay)
	{
		(void)InPanelId;
		FPreviewViewportRect Result;
		const ImVec2 Available = ImGui::GetContentRegionAvail();
		FLOAT Width = EMath::Max(Available.x, 64.0f);
		FLOAT Height = EMath::Max(Available.y, 64.0f);
		if (InMaxSize > 0.0f)
		{
			Width = EMath::Min(Width, InMaxSize);
			Height = EMath::Min(Height, InMaxSize);
		}
		const ImVec2 ImageSize(Width, Height);
		m_Scene.UpdateViewportSize(static_cast<UINT32>(ImageSize.x), static_cast<UINT32>(ImageSize.y));
		const ImTextureID TextureId = m_Scene.GetTextureId();
		if (!TextureId)
		{
			ImGui::Dummy(ImageSize);
			ImGui::TextDisabled("No preview mesh matches this skeleton.");
			return Result;
		}
		const ImVec2 ImageMin = ImGui::GetCursorScreenPos();
		ImGui::Image(TextureId, ImageSize);
		const BOOL32 bHovered = ImGui::IsItemHovered() ? TRUE : FALSE;
		ImGuiIO& IO = ImGui::GetIO();
		if (bHovered != FALSE)
		{
			if (IO.MouseWheel != 0.0f)
			{
				ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
				m_Scene.SetPreviewCameraZoom(m_Scene.GetPreviewCameraZoom() * (1.0f + IO.MouseWheel * 0.1f));
			}
			if (ImGui::IsMouseDragging(ImGuiMouseButton_Right))
			{
				m_Scene.OrbitPreviewCamera(IO.MouseDelta.x * 0.01f);
			}
			if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle))
			{
				const FLOAT Scale = EMath::Max(m_Scene.GetPreviewCameraDistance() * 0.0015f, 0.0001f);
				m_Scene.PanPreviewCamera(-IO.MouseDelta.x * Scale, IO.MouseDelta.y * Scale);
			}
			const BOOL32 bCanUseKeyboard = ((ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) != false)
				&& (IO.WantTextInput == false)) ? TRUE : FALSE;
			if (bCanUseKeyboard != FALSE)
			{
				if (ImGui::IsKeyDown(ImGuiKey_A))
				{
					m_Scene.OrbitPreviewCamera(-IO.DeltaTime);
				}
				if (ImGui::IsKeyDown(ImGuiKey_D))
				{
					m_Scene.OrbitPreviewCamera(IO.DeltaTime);
				}
				if (ImGui::IsKeyDown(ImGuiKey_Q))
				{
					m_Scene.SetPreviewCameraZoom(m_Scene.GetPreviewCameraZoom() * (1.0f - IO.DeltaTime));
				}
				if (ImGui::IsKeyDown(ImGuiKey_E))
				{
					m_Scene.SetPreviewCameraZoom(m_Scene.GetPreviewCameraZoom() * (1.0f + IO.DeltaTime));
				}
				if (ImGui::IsKeyDown(ImGuiKey_W))
				{
					m_Scene.PanPreviewCamera(0.0f, m_Scene.GetPreviewCameraDistance() * IO.DeltaTime * 0.4f);
				}
				if (ImGui::IsKeyDown(ImGuiKey_S))
				{
					m_Scene.PanPreviewCamera(0.0f, -m_Scene.GetPreviewCameraDistance() * IO.DeltaTime * 0.4f);
				}
				if (ImGui::IsKeyPressed(ImGuiKey_R))
				{
					m_Scene.ResetPreviewCamera();
				}
			}
			if (ImGui::BeginTooltip())
			{
				ImGui::TextDisabled("Wheel: zoom | RMB: orbit | MMB: pan | A/D: orbit | W/S: pan | Q/E: zoom | R: reset");
				ImGui::EndTooltip();
			}
		}
		if (bDrawSkeletonOverlay != FALSE)
		{
			m_Overlay.Draw(m_Scene, ImageMin, ImageSize);
		}
		Result.MinX = ImageMin.x;
		Result.MinY = ImageMin.y;
		Result.Width = ImageSize.x;
		Result.Height = ImageSize.y;
		Result.bValid = TRUE;
		return Result;
	}

	void FAnimationPreviewView::DrawOverlay(FLOAT InMinX, FLOAT InMinY, FLOAT InWidth, FLOAT InHeight)
	{
		m_Overlay.Draw(m_Scene, ImVec2(InMinX, InMinY), ImVec2(InWidth, InHeight));
	}

	BOOL32 FAnimationPreviewView::ConsumeAssetsChanged()
	{
		const BOOL32 bChanged = m_bAssetsChanged;
		m_bAssetsChanged = FALSE;
		return bChanged;
	}

	BOOL32 FAnimationPreviewView::HasAssets() const
	{
		return ((m_MeshAsset) && (m_SkeletonAsset)) ? TRUE : FALSE;
	}

	void FAnimationPreviewView::SetAutoRotate(BOOL32 bInAutoRotate)
	{
		m_bAutoRotate = bInAutoRotate;
		m_Scene.SetAutoRotate(bInAutoRotate);
	}
}

#endif
