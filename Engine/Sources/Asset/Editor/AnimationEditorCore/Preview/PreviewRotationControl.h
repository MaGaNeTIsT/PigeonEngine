#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class ESkeletonAsset;
	class EAssetPreviewScene;

	/*
	* Shared editor control for the per-skeleton PreviewRotation stored in AssetSources.
	* Every skinned preview panel calls this; the value lives in AssetSources, not in the panel.
	*/
	void DrawPreviewRotationControl(const ESkeletonAsset* InSkeletonAsset
		, EAssetPreviewScene& InScene, const CHAR* InPanelId);

}

#endif
