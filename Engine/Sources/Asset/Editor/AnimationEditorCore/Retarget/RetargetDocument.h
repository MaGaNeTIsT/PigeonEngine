#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationDocument.h>
#include <Animation/Retarget/AnimRetarget.h>

namespace PigeonEngine
{

	class EAnimRetargetAsset;
	class CJsonObject;
	class ESkeleton;

	/*
	* Editable retarget document. The draft JSON is parsed into a transient EAnimRetarget;
	* Apply/Save publish a copy-on-write asset so already-bound consumers keep the previous
	* resource until they rebind.
	*/
	class FRetargetDocument final : public FAnimationDocument
	{
	public:
		~FRetargetDocument() override;

	public:
		BOOL32 Initialize(const EString& InAssetPath, const EString& InAssetName
			, const EAnimRetargetAsset* InAsset, EString& OutError);
		void BeginFrame();

		PE_NODISCARD EAnimRetarget* GetDraftRetarget()const;
		PE_NODISCARD UINT64 GetDraftRevision()const;
		PE_NODISCARD EString BuildSerializedJson()const;

		BOOL32 SetSourceSkeleton(const EString& InSkeletonName, EString& OutError);
		BOOL32 SetTargetSkeleton(const EString& InSkeletonName, EString& OutError);
		BOOL32 SetRootMotion(BOOL32 InIsEnabled, FLOAT InScale, EString& OutError);
		BOOL32 SetAdditiveSettings(BOOL32 InIsEnabled, BOOL32 InIsSyncReferenceTime
			, const EString& InSourceReferenceClip, const EString& InTargetReferenceAnimation
			, const EString& InTargetReferenceClip, EString& OutError);
		BOOL32 SetBoneMap(const TArray<FAnimRetargetBoneMapEntry>& InBoneMap, EString& OutError);
		BOOL32 AutoMapBones(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, EString& OutError);
		BOOL32 SetSourceRetargetPose(const FAnimRetargetPose& InPose, EString& OutError);
		BOOL32 SetTargetRetargetPose(const FAnimRetargetPose& InPose, EString& OutError);
		BOOL32 CommitJson(const EString& InJsonText, EString& OutError);

		virtual BOOL32 Apply(EString& OutError) override;
		virtual BOOL32 Save(EString& OutError) override;
		virtual BOOL32 Reload(EString& OutError) override;
		virtual BOOL32 Discard(EString& OutError) override;
		virtual void RefreshDerived() override;

	private:
		BOOL32 CommitDraftJson(const EString& InJsonText, EString& OutError);
		BOOL32 MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError);
		void ReleaseDraftRetarget();
		void RebuildDiagnostics();

	private:
		const EAnimRetargetAsset*	m_Asset = nullptr;
		EAnimRetarget*				m_DraftRetarget = nullptr;
		TArray<EAnimRetarget*>		m_RetiredDraftRetargets;
		UINT64						m_DraftRevision = 0u;
	};

}

#endif
