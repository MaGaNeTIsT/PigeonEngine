#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <imgui.h>

namespace PigeonEngine
{

	class EAssetPreviewScene;

	/*
	* Shared skeleton overlay for the animation preview panels. It draws parent->child bone
	* lines and joints over an ImGui::Image, picks the closest projected bone on click, and
	* keeps the selection locally so preview clicks do not disturb the document's graph/state/
	* curve selection. The selection is stored by bone name and re-resolved every frame.
	*/
	class FSkeletonPreviewOverlay
	{
	public:
		void DrawToggle();
		// Call immediately after ImGui::Image, while the image is still the last item.
		void Draw(const EAssetPreviewScene& InScene, const ImVec2& InImageMin, const ImVec2& InImageSize);
		void ClearSelection();
		PE_NODISCARD BOOL32 IsVisible() const;

	private:
		BOOL32		m_bVisible = FALSE;
		EString		m_SelectedBoneName;
	};

}

#endif
