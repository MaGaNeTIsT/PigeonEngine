#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>
#include <Editor/AnimationEditorCore/AnimGraph/AnimGraphDocument.h>
#include <Editor/AnimationEditorCore/Preview/AnimationPreviewView.h>

namespace PigeonEngine
{

	class ESkinnedMeshAsset;
	class ESkeletonAsset;
	class ESkeleton;
	class ESkeletonAnimationAsset;

	/*
	* Draft AnimGraph preview. It binds the document's validated transient graph to the normal
	* EAnimInstance path, so inline StateMachines/SubGraphs and graph parameters behave like
	* runtime without publishing the asset.
	*/
	class FAnimGraphPreviewPanel
	{
	public:
		FAnimGraphPreviewPanel();
		~FAnimGraphPreviewPanel();

		void Draw(FAnimGraphDocument& InDocument);

	private:
		void EnsureInitialized();
		void RebindPreview(FAnimGraphDocument& InDocument);
		void DrawControls(FAnimGraphDocument& InDocument);
		void DrawParameters(const EAnimGraph* InGraph);
		void UpdateRetargetSourcePreview(FAnimGraphDocument& InDocument);
		void DrawRetargetSourceControls(FAnimGraphDocument& InDocument);
		PE_NODISCARD BOOL32 HasRetargetPoseNode(const EAnimGraph* InGraph
			, EString& OutSourceSkeletonName) const;

	private:
		FAnimationPreviewView		m_PreviewView;
		const EAnimGraph*			m_BoundGraph = nullptr;
		UINT64						m_BoundRevision = 0xFFFFFFFFFFFFFFFFull;
		EString						m_LastSkeletonName;
		BOOL32						m_bPlay = TRUE;
		FLOAT						m_PlayRate = 1.0f;
		// RetargetPose preview-only source pose selection. Never written into the graph JSON.
		BOOL32						m_bRetargetSourceVisible = FALSE;
		BOOL32						m_bRetargetSourceBindPose = FALSE;
		BOOL32						m_bRetargetSourcePlaying = TRUE;
		BOOL32						m_bRetargetSourceActive = FALSE;
		FLOAT						m_RetargetSourceRate = 1.0f;
		FLOAT						m_RetargetSourceTime = 0.0f;
		EString						m_RetargetSourceSkeletonName;
		const ESkeleton*			m_RetargetSourceSkeleton = nullptr;
		FPreviewAssetCatalog		m_RetargetSourceCatalog;
		TArray<EString>			m_RetargetSourceAnimationNames;
		TArray<EString>			m_RetargetSourceClipNames;
		INT32						m_RetargetSourceAnimationIndex = -1;
		INT32						m_RetargetSourceClipIndex = -1;
		const ESkeletonAnimationAsset*	m_RetargetSourceAnimationAsset = nullptr;
		EString						m_RetargetSourceAppliedKey;
	};

}

#endif
