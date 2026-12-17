#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Animation/Core/AnimationTypes.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <AnimationAsset/AnimationAsset.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationDocument.h>

namespace PigeonEngine
{

	class ESkeletonAnimationAsset;
	struct ESkeletonAnimationClip;

	/*
	* Clip document. Animation clips are binary assets, so only the notify lists are stored
	* as an editable draft. A commit applies the draft to the live clip arrays and updates the
	* JSON snapshot used by undo/redo; Save writes the asset back to disk.
	*/
	class FClipDocument final : public FAnimationDocument
	{
	public:
		BOOL32 Initialize(const EString& InAssetPath, const EString& InAssetName
			, const ESkeletonAnimationAsset* InAsset, EString& OutError);

		PE_NODISCARD const ESkeletonAnimationAsset* GetAsset()const;
		PE_NODISCARD const TArray<TArray<FAnimNotifyEvent>>& GetDraftNotifies()const;
		PE_NODISCARD const TArray<TArray<EFloatAnimationCurve>>& GetDraftFloatCurves()const;
		PE_NODISCARD const TArray<TArray<EString>>& GetDraftTags()const;
		PE_NODISCARD const TArray<FAnimationRootMotionProfile>& GetDraftRootMotions()const;

		BOOL32 CommitNotifies(const TArray<TArray<FAnimNotifyEvent>>& InNotifies, EString& OutError);
		BOOL32 CommitFloatCurves(const TArray<TArray<EFloatAnimationCurve>>& InFloatCurves, EString& OutError);
		BOOL32 CommitClipTags(const TArray<TArray<EString>>& InTags, EString& OutError);
		BOOL32 CommitRootMotion(INT32 InClipIndex, const FAnimationRootMotionProfile& InProfile, EString& OutError);
		BOOL32 CommitRootMotions(const TArray<FAnimationRootMotionProfile>& InRootMotions, EString& OutError);
		BOOL32 CommitSourceText(const EString& InJsonText, EString& OutError);
		// Re-imports the asset from its registered raw source, including the sidecars, then
		// reloads the published PAsset. Unsaved drafts are discarded by the reload.
		BOOL32 Reimport(EString& OutError);
		// Writes or merges a root-motion sidecar JSON file for InAnimation's clips. Existing
		// entries for other clips are preserved; disabled profiles are removed from the file.
		// Exposed so checks/tooling can exercise the sidecar contract without a document.
		static BOOL32 WriteRootMotionSidecarFile(const EString& InSidecarPath
			, const ESkeletonAnimation* InAnimation
			, const TArray<FAnimationRootMotionProfile>& InRootMotions, EString& OutError);

		virtual BOOL32 Apply(EString& OutError) override;
		virtual BOOL32 Save(EString& OutError) override;
		virtual BOOL32 Reload(EString& OutError) override;
		virtual BOOL32 Discard(EString& OutError) override;
		virtual void RefreshDerived() override;

	private:
		BOOL32 ParseNotifies(const EString& InJsonText
			, TArray<TArray<FAnimNotifyEvent>>& OutNotifies
			, TArray<TArray<EFloatAnimationCurve>>& OutFloatCurves
			, TArray<TArray<EString>>& OutTags
			, TArray<FAnimationRootMotionProfile>& OutRootMotions, EString& OutError)const;
		EString SerializeNotifies()const;
		BOOL32 ValidateRootMotion(INT32 InClipIndex, const FAnimationRootMotionProfile& InProfile
			, EString& OutError)const;
		BOOL32 SaveFloatCurveSidecar(EString& OutError)const;
		BOOL32 SaveRootMotionSidecar(EString& OutError)const;
		void RebuildDiagnostics();

	private:
		const ESkeletonAnimationAsset* m_Asset = nullptr;
		TArray<TArray<FAnimNotifyEvent>> m_DraftNotifies;
		TArray<TArray<EFloatAnimationCurve>> m_DraftFloatCurves;
		TArray<TArray<EString>> m_DraftTags;
		TArray<FAnimationRootMotionProfile> m_DraftRootMotions;
	};

}

#endif
