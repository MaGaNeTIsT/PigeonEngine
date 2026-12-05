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

	private:
		FAnimationPreviewView		m_PreviewView;
		const EAnimGraph*			m_BoundGraph = nullptr;
		UINT64						m_BoundRevision = 0xFFFFFFFFFFFFFFFFull;
		EString						m_LastSkeletonName;
		BOOL32						m_bPlay = TRUE;
		FLOAT						m_PlayRate = 1.0f;
	};

}

#endif
