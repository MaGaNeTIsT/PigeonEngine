#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>
#include <Editor/AnimationEditorCore/Preview/PreviewAssetCatalog.h>
#include <Editor/AnimationEditorCore/Preview/SkeletonPreviewOverlay.h>
#include <Editor/PreviewScene/AssetPreviewScene.h>

namespace PigeonEngine
{
	class ESkinnedMeshAsset;
	class ESkeletonAsset;
	enum class EAnimationDocumentKind : UINT8;

	struct FPreviewViewportRect
	{
		FLOAT	MinX = 0.0f;
		FLOAT	MinY = 0.0f;
		FLOAT	Width = 0.0f;
		FLOAT	Height = 0.0f;
		BOOL32	bValid = FALSE;
	};

	/*
	* Shared shell for the animation editor previews. It owns the preview scene, the filtered
	* mesh/skeleton catalog and the common controls (mesh selection, rotation, overlay, camera)
	* so each document panel only binds its content.
	*/
	class FAnimationPreviewView
	{
	public:
		void Initialize(const CHAR* InDebugLabel);
		void Shutdown();
		// Re-scans and resolves a mesh compatible with InPreferredSkeleton. When
		// InPreferredSkeleton changes, the previous mesh is kept only if it still matches.
		void RefreshForSkeleton(const EString& InPreferredSkeleton, BOOL32 bLockSkeleton = TRUE);
		// Forces the next RefreshForSkeleton to rebuild the asset list even if the preferred
		// skeleton name is unchanged (for example after a bake invalidated the preview).
		void Invalidate();
		// Binds a mesh/skeleton pair chosen by a panel that does not use the shared catalog
		// selection (for example a transient or baked skeleton).
		void SetExplicitAssets(const ESkinnedMeshAsset* InMesh, const ESkeletonAsset* InSkeleton);
		// Draws the shared controls. Returns TRUE when the mesh/skeleton binding changed.
		BOOL32 DrawControls(const CHAR* InPanelId, BOOL32 bShowSkeletonCombo = FALSE);
		// Draws the camera/rotation/overlay controls without the mesh selection.
		void DrawCameraControls(const CHAR* InPanelId, BOOL32 bCompact = FALSE);
		// Associates the view with a document kind so the shared Focus control and compact
		// layout can follow the workspace layout state.
		void SetLayoutKind(EAnimationDocumentKind InKind) { m_LayoutKind = InKind; }
		PE_NODISCARD BOOL32 IsLayoutFocused() const;
		// Draws the image, overlay and camera input. Tick must be called once before this.
		// InMaxSize caps the square viewport size (0 = fill the available region).
		FPreviewViewportRect DrawViewport(const CHAR* InPanelId, FLOAT InMaxSize = 0.0f
			, BOOL32 bDrawSkeletonOverlay = TRUE);
		void DrawOverlay(FLOAT InMinX, FLOAT InMinY, FLOAT InWidth, FLOAT InHeight);
		void Tick(FLOAT InDeltaSeconds);

		PE_NODISCARD EAssetPreviewScene& GetScene() { return m_Scene; }
		PE_NODISCARD const EAssetPreviewScene& GetScene() const { return m_Scene; }
		PE_NODISCARD const ESkinnedMeshAsset* GetMeshAsset() const { return m_MeshAsset; }
		PE_NODISCARD const ESkeletonAsset* GetSkeletonAsset() const { return m_SkeletonAsset; }
		PE_NODISCARD const EString& GetPreferredSkeletonName() const { return m_PreferredSkeleton; }
		PE_NODISCARD BOOL32 ConsumeAssetsChanged();
		PE_NODISCARD BOOL32 HasAssets() const;

		void SetAutoRotate(BOOL32 bInAutoRotate);
		PE_NODISCARD BOOL32 IsAutoRotate() const { return m_bAutoRotate; }
		void SetSkeletonLocked(BOOL32 bInLocked) { m_bSkeletonLocked = bInLocked; }

	private:
		void RefreshCatalog(const EString& InPreferredSkeleton);
		void LoadSelectedAssets();
		void UpdateSceneBinding();

	private:
		EAssetPreviewScene		m_Scene;
		FPreviewAssetCatalog	m_Catalog;
		FSkeletonPreviewOverlay	m_Overlay;
		TArray<EString>			m_MeshPaths;
		TArray<EString>			m_SkeletonPaths;
		INT32					m_MeshIndex = -1;
		INT32					m_SkeletonIndex = -1;
		const ESkinnedMeshAsset*	m_MeshAsset = nullptr;
		const ESkeletonAsset*	m_SkeletonAsset = nullptr;
		EString					m_PreferredSkeleton;
		BOOL32					m_bSkeletonLocked = TRUE;
		BOOL32					m_bAutoRotate = TRUE;
		BOOL32					m_bInitialized = FALSE;
		BOOL32					m_bAssetsChanged = FALSE;
		EAnimationDocumentKind	m_LayoutKind = static_cast<EAnimationDocumentKind>(0);
	};

}

#endif
