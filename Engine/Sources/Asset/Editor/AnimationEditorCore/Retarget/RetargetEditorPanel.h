#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>
#include <Editor/EditorUi.h>
#include <Editor/AnimationEditorCore/Preview/AnimationPreviewView.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>
#include <Editor/AnimationEditorCore/Retarget/RetargetDocument.h>
#include <Editor/AnimationEditorCore/Common/TransportBar.h>
#include <Animation/Graph/AnimGraph.h>
#include <Animation/Retarget/AnimRetarget.h>

namespace PigeonEngine
{

	class ESkinnedMeshAsset;
	class ESkeletonAsset;
	class ESkeleton;
	class ESkeletonAnimationAsset;

	enum class ERetargetPreviewMode : UINT8
	{
		Source = 0,
		TargetBindPose,
		TargetRuntime,
		TargetBaked
	};

	/*
	* Retarget authoring panel: source/target skeleton selection, automatic/manual bone
	* mapping, retarget-pose capture, root-motion settings and offline bake. The target preview
	* can show the bind pose, a transient Retarget graph driven by the draft asset, or the
	* offline-baked clip; all modes share one transport.
	*/
	class FRetargetEditorPanel
	{
	public:
		FRetargetEditorPanel();
		~FRetargetEditorPanel();

		void Draw(FRetargetDocument& InDocument);

	private:
		void EnsureInitialized();
		void RefreshCatalog();
		void LoadSkeletons(FRetargetDocument& InDocument);
		void LoadSourceAnimation();
		void LoadTargetReferenceAnimation();
		void RebindPreview(FRetargetDocument& InDocument);
		BOOL32 BuildRuntimePreviewGraph(FRetargetDocument& InDocument, EString& OutError);
		void ReleaseRuntimePreviewGraph();
		PE_NODISCARD FLOAT GetPreviewDurationSeconds() const;
		PE_NODISCARD BOOL32 IsPreviewTarget() const;
		PE_NODISCARD const ESkeletonAnimationClip* GetPreviewSourceClip() const;
		void ClearPreviewBakedAsset();
		void RefreshRetargeter(FRetargetDocument& InDocument);

		void DrawToolbar(FRetargetDocument& InDocument);
		void DrawLayout(FRetargetDocument& InDocument);
		void DrawSettings(FRetargetDocument& InDocument);
		void DrawAdditive(FRetargetDocument& InDocument);
		void DrawBoneMap(FRetargetDocument& InDocument);
		void DrawRetargetPose(FRetargetDocument& InDocument);
		void DrawBake(FRetargetDocument& InDocument);
		void DrawPreview(FRetargetDocument& InDocument);
		void DrawDiagnostics(FRetargetDocument& InDocument);
		void DrawJsonSource(FRetargetDocument& InDocument);

		BOOL32 CapturePose(FRetargetDocument& InDocument, BOOL32 bSource);
		BOOL32 PreviewBake(FRetargetDocument& InDocument);
		BOOL32 Bake(FRetargetDocument& InDocument);
		BOOL32 RunMutation(FRetargetDocument& InDocument
			, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage);
		void SetStatus(const EString& InMessage, BOOL32 bInSucceeded);

	private:
		FAnimationPreviewView	m_PreviewView;
		FPreviewAssetCatalog	m_PreviewCatalog;
		TArray<EString>			m_MeshPaths;

		INT32					m_SourceMeshIndex = 0;
		INT32					m_TargetMeshIndex = 0;
		const ESkinnedMeshAsset*	m_SourceMeshAsset = nullptr;
		const ESkinnedMeshAsset*	m_TargetMeshAsset = nullptr;
		const ESkeletonAsset*	m_SourceSkeletonAsset = nullptr;
		const ESkeletonAsset*	m_TargetSkeletonAsset = nullptr;
		const ESkeleton*		m_SourceSkeleton = nullptr;
		const ESkeleton*		m_TargetSkeleton = nullptr;
		EString					m_LoadedSourceSkeletonName;
		EString					m_LoadedTargetSkeletonName;

		EString					m_LoadedSourceAnimationName;
		const ESkeletonAnimationAsset*	m_SourceAnimationAsset = nullptr;
		TArray<EString>			m_SourceClipNames;
		INT32					m_SourceClipIndex = 0;
		EString					m_LoadedTargetReferenceAnimationName;
		const ESkeletonAnimationAsset*	m_TargetReferenceAnimationAsset = nullptr;
		TArray<EString>			m_TargetReferenceClipNames;
		ERetargetPreviewMode	m_PreviewMode = ERetargetPreviewMode::Source;
		TUniquePtr<EAnimGraph>	m_RuntimePreviewGraph;
		EString					m_PreviewKey;
		EString					m_RuntimePreviewError;
		FTransportState			m_PreviewTransport;
		FLOAT					m_PreviewDirection = 1.0f;
		TUniquePtr<class ESkeletonAnimationAsset>	m_PreviewBakedAsset;
		UINT64					m_PreviewBakeRevision = 0xFFFFFFFFFFFFFFFFull;
		EString					m_PreviewBakeClipName;
		UINT64					m_PreviewBakeFingerprint = 0u;

		FAnimRetargeter			m_Retargeter;
		UINT64					m_RetargeterRevision = 0xFFFFFFFFFFFFFFFFull;
		EString					m_RetargeterSourceSkeleton;
		EString					m_RetargeterTargetSkeleton;
		FLOAT					m_AutoRootMotionScale = 1.0f;

		FGrowableTextBuffer		m_SourceSkeletonBuffer;
		FGrowableTextBuffer		m_TargetSkeletonBuffer;
		FGrowableTextBuffer		m_SourceAnimationBuffer;
		FGrowableTextBuffer		m_SourceReferenceClipBuffer;
		FGrowableTextBuffer		m_TargetReferenceAnimationBuffer;
		FGrowableTextBuffer		m_TargetReferenceClipBuffer;
		FGrowableTextBuffer		m_OutputAssetBuffer;
		FGrowableTextBuffer		m_JsonBuffer;
		UINT64					m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
		EString					m_BufferDocumentName;

		FLOAT					m_SampleRate = 30.0f;
		BOOL32					m_bReduceKeys = TRUE;
		BOOL32					m_bCopyNotifies = TRUE;
		BOOL32					m_bCopyFloatCurves = TRUE;
		BOOL32					m_bCopyTags = TRUE;
		BOOL32					m_bOverwrite = FALSE;
		TArray<BOOL32>			m_ClipSelected;
		BOOL32					m_bShowJsonSource = FALSE;

		EString					m_StatusMessage;
		BOOL32					m_bStatusSucceeded = TRUE;
	};

}

#endif
