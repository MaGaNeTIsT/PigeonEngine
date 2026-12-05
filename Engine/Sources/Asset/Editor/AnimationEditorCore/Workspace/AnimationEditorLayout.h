#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationDocument.h>

namespace PigeonEngine
{
	enum class EAnimationLayoutMode : UINT8
	{
		PREVIEW_PRIMARY = 0,
		EDITOR_PRIMARY
	};

	/*
	* Per-document-kind pane proportions for the animation workspace. Ratios are stored
	* instead of absolute pixels so resizing the workspace never destroys the user's split.
	*/
	struct FAnimationLayoutState
	{
		FLOAT	LeftRatio = 0.18f;
		FLOAT	RightRatio = 0.27f;
		FLOAT	BottomRatio = 0.30f;
		FLOAT	EditorPreviewRatio = 0.62f;
		BOOL32	bLeftOpen = TRUE;
		BOOL32	bRightOpen = TRUE;
		BOOL32	bBottomOpen = TRUE;
		// Runtime only: entering preview focus also maximizes the workspace window.
		BOOL32	bPreviewFocused = FALSE;
	};

	struct FAnimationLayoutMetrics
	{
		FLOAT	TotalWidth = 0.0f;
		FLOAT	TotalHeight = 0.0f;
		FLOAT	LeftWidth = 0.0f;
		FLOAT	CenterWidth = 0.0f;
		FLOAT	RightWidth = 0.0f;
		FLOAT	ContentHeight = 0.0f;
		FLOAT	BottomHeight = 0.0f;
		FLOAT	RightPreviewHeight = 0.0f;
		FLOAT	RightInspectorHeight = 0.0f;
		BOOL32	bLeftVisible = FALSE;
		BOOL32	bRightVisible = FALSE;
		BOOL32	bBottomVisible = FALSE;
		BOOL32	bPreviewFocused = FALSE;
	};

	namespace EAnimationEditorLayout
	{
		// Loads the persisted ratios. Call once from the animation workspace before drawing.
		void Initialize();
		PE_NODISCARD FAnimationLayoutState& State(EAnimationDocumentKind InKind);
		PE_NODISCARD const FAnimationLayoutState& GetState(EAnimationDocumentKind InKind);
		PE_NODISCARD FAnimationLayoutState GetDefaultState(EAnimationDocumentKind InKind);
		PE_NODISCARD EAnimationLayoutMode GetMode(EAnimationDocumentKind InKind);
		PE_NODISCARD BOOL32 HasPreview(EAnimationDocumentKind InKind);
		PE_NODISCARD BOOL32 HasLayout(EAnimationDocumentKind InKind);
		PE_NODISCARD BOOL32 HasLeftPane(EAnimationDocumentKind InKind);
		PE_NODISCARD BOOL32 HasRightPane(EAnimationDocumentKind InKind);
		PE_NODISCARD BOOL32 HasBottomPane(EAnimationDocumentKind InKind);
		// Resolves pixel sizes for one document area. Pure aside from the ImGui style cost.
		PE_NODISCARD FAnimationLayoutMetrics Resolve(EAnimationDocumentKind InKind
			, FLOAT InWidth, FLOAT InHeight);
		void Reset(EAnimationDocumentKind InKind);
		void ResetAll();
		void MarkChanged(EAnimationDocumentKind InKind);
		// Writes changed kinds only when bCanSave is true (for example, the mouse is released).
		void SaveIfDirty(BOOL32 bCanSave);
		void TogglePreviewFocus(EAnimationDocumentKind InKind);
		void ClearPreviewFocus(EAnimationDocumentKind InKind);
		PE_NODISCARD BOOL32 IsFocused(EAnimationDocumentKind InKind);
	}
}

#endif
