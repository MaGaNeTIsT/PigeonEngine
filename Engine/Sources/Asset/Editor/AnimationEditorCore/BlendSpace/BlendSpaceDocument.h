#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationDocument.h>

namespace PigeonEngine
{

	class EAnimBlendSpace;
	class EAnimBlendSpaceAsset;
	class CJsonObject;

	/*
	* Editable blend space document. The draft JSON is parsed into a transient EAnimBlendSpace
	* for validation/preview; Apply/Save publish a copy-on-write asset so already-bound
	* instances keep their old resource until the next rebind.
	*/
	class FBlendSpaceDocument final : public FAnimationDocument
	{
	public:
		~FBlendSpaceDocument() override;

	public:
		BOOL32 Initialize(const EString& InAssetPath, const EString& InAssetName
			, const EAnimBlendSpaceAsset* InAsset, EString& OutError);
		// Releases the previous frame's draft resource after preview panels stopped reading it.
		void BeginFrame();

		PE_NODISCARD EAnimBlendSpace* GetDraftBlendSpace()const;
		PE_NODISCARD UINT64 GetDraftRevision()const;
		PE_NODISCARD EString BuildSerializedJson()const;

		BOOL32 SetStringField(const EString& InField, const EString& InValue, EString& OutError);
		BOOL32 SetFloatField(const EString& InField, FLOAT InValue, EString& OutError);
		BOOL32 SetSyncPhases(BOOL8 InIsEnabled, EString& OutError);
		BOOL32 SetSyncCurves(const TArray<EString>& InNames, EString& OutError);

		BOOL32 AddSample(EString& OutError);
		BOOL32 DeleteSample(INT32 InSampleIndex, EString& OutError);
		BOOL32 UpdateSample(INT32 InSampleIndex, const EString& InAnimationAssetName
			, const EString& InClipName, FLOAT InX, FLOAT InY, EString& OutError);

		virtual BOOL32 Apply(EString& OutError) override;
		virtual BOOL32 Save(EString& OutError) override;
		virtual BOOL32 Reload(EString& OutError) override;
		virtual BOOL32 Discard(EString& OutError) override;
		virtual void RefreshDerived() override;

	private:
		BOOL32 CommitDraftJson(const EString& InJsonText, EString& OutError);
		BOOL32 MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError);
		BOOL32 UpdateSampleObject(INT32 InSampleIndex
			, const TFunction<void(CJsonObject&)>& InMutator, EString& OutError);
		void ReleaseDraftBlendSpace();
		void RebuildDiagnostics();

	private:
		const EAnimBlendSpaceAsset*	m_Asset = nullptr;
		EAnimBlendSpace*			m_DraftBlendSpace = nullptr;
		TArray<EAnimBlendSpace*>	m_RetiredDraftBlendSpaces;
		UINT64						m_DraftRevision = 0u;
	};

}

#endif

