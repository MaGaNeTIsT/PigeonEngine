#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>
#include <Editor/AnimationEditorCore/AnimGraph/StateMachineDocument.h>
#include <Editor/AnimationEditorCore/Preview/AnimationPreviewView.h>

namespace PigeonEngine
{

	class ESkinnedMeshAsset;
	class ESkeletonAsset;

	/*
	* Draft state machine preview. It uses the normal EAnimInstance path through
	* EAssetPreviewScene, so transitions and parameter conditions evaluate exactly like they
	* do at runtime.
	*/
	class FStateMachinePreviewPanel
	{
	public:
		FStateMachinePreviewPanel();
		~FStateMachinePreviewPanel();

		void Draw(FStateMachineDocument& InDocument);
	private:
		void EnsureInitialized();
		void RebindPreview(FStateMachineDocument& InDocument);
		PE_NODISCARD EAnimGraph* BuildPreviewGraph(FStateMachineDocument& InDocument, EString& OutError);
		void DrawControls(FStateMachineDocument& InDocument);
		void DrawParameters(FStateMachineDocument& InDocument);
	private:
		FAnimationPreviewView		m_PreviewView;
		const ESkeletonAnimationAsset* m_BoundAnimationAsset = nullptr;
		const EAnimStateMachine*	m_BoundMachine = nullptr;
		EAnimGraph*					m_PreviewGraph = nullptr;
		const EAnimGraph*			m_BoundOwnerGraph = nullptr;
		UINT64						m_BoundOwnerRevision = 0xFFFFFFFFFFFFFFFFull;
		const FStateMachineDocument* m_LastDocument = nullptr;
		UINT64						m_LastDraftRevision = 0xFFFFFFFFFFFFFFFFull;
		EString						m_LastSkeletonName;
		BOOL32						m_bPlay = TRUE;
		FLOAT						m_PlayRate = 1.0f;
	};

}

#endif
