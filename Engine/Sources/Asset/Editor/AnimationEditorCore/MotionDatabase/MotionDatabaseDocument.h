#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationDocument.h>

namespace PigeonEngine
{

	class EAnimMotionDatabase;
	class EMotionDatabaseAsset;
	class CJsonObject;
	class ESkeleton;
	class ESkeletonAnimation;
	struct FMotionDatabaseBakedData;
	enum class EMotionDatabaseClipRole : UINT8;
	enum class EMotionDatabaseStance : UINT8;

	/*
	* Editable Motion Matching recipe document. The draft JSON is parsed into a transient
	* EAnimMotionDatabase for validation and bake/search preview; Apply/Save publish a
	* copy-on-write asset so already-bound runtime nodes keep their old resource.
	*/
	class FMotionDatabaseDocument final : public FAnimationDocument
	{
	public:
		~FMotionDatabaseDocument() override;

	public:
		BOOL32 Initialize(const EString& InAssetPath, const EString& InAssetName
			, const EMotionDatabaseAsset* InAsset, EString& OutError);
		// Releases the previous frame's draft resource after preview/bake panels stopped reading it.
		void BeginFrame();

		PE_NODISCARD EAnimMotionDatabase* GetDraftDatabase()const;
		PE_NODISCARD UINT64 GetDraftRevision()const;
		PE_NODISCARD EString BuildSerializedJson()const;

		// Raw source editor. Invalid JSON/resources are rejected and the last valid draft stays.
		BOOL32 CommitSourceText(const EString& InJsonText, EString& OutError);

		BOOL32 SetStringField(const EString& InField, const EString& InValue, EString& OutError);
		BOOL32 SetFloatField(const EString& InField, FLOAT InValue, EString& OutError);
		BOOL32 SetBoolField(const EString& InField, BOOL32 bInValue, EString& OutError);
		// Sets a three-component float array (used by FootContactUpAxis).
		BOOL32 SetVector3Field(const EString& InField, const Vector3& InValue, EString& OutError);
		BOOL32 SetStringArrayField(const EString& InField, const TArray<EString>& InValues, EString& OutError);
		BOOL32 SetFloatArrayField(const EString& InField, const TArray<FLOAT>& InValues, EString& OutError);
		BOOL32 SetWeightField(const EString& InField, FLOAT InValue, EString& OutError);

		BOOL32 AddClip(const EString& InAnimationAssetName, const EString& InClipName, EString& OutError);
		BOOL32 UpdateClip(INT32 InClipIndex, const EString& InAnimationAssetName
			, const EString& InClipName, EString& OutError);
		BOOL32 SetClipLoop(INT32 InClipIndex, BOOL32 InIsLoop, EString& OutError);
		BOOL32 SetClipRole(INT32 InClipIndex, EMotionDatabaseClipRole InRole, EString& OutError);
		BOOL32 SetClipStance(INT32 InClipIndex, EMotionDatabaseStance InStance, EString& OutError);
		BOOL32 DeleteClip(INT32 InClipIndex, EString& OutError);
		BOOL32 MoveClip(INT32 InClipIndex, INT32 InDelta, EString& OutError);

		// Writes DraftJson back to the AssetSources-registered recipe JSON. This is an explicit
		// action; normal Save only publishes the PAsset cache used by the runtime.
		BOOL32 SaveRecipeSource(EString& OutError);
		// Baked payload associated with the current DraftJson. Editing the recipe clears it so
		// Apply/Save cannot publish a payload that no longer matches the recipe.
		BOOL32 SetBakedPayload(const TArray<UINT8>& InBytes, EString& OutError);
		void ClearBakedPayload();
		PE_NODISCARD BOOL32 HasBakedPayload() const;
		PE_NODISCARD const TArray<UINT8>& GetDraftBakedPayload() const;
		// Acquires the editor preview bake. An applied, unmodified recipe reuses the live
		// asset's shared baked cache/payload; an edited draft falls back to a local bake.
		BOOL32 AcquireBakedData(const ESkeleton& InSkeleton
			, const TArray<const ESkeletonAnimation*>& InAnimations
			, TSharedPtr<const FMotionDatabaseBakedData>& OutData
			, BOOL32& bOutBakedNow, FLOAT& OutBakeMilliseconds, EString& OutError);
		PE_NODISCARD const EString& GetLastBakeStatusText() const;

		virtual BOOL32 Apply(EString& OutError) override;
		virtual BOOL32 Save(EString& OutError) override;
		virtual BOOL32 Reload(EString& OutError) override;
		virtual BOOL32 Discard(EString& OutError) override;
		virtual void RefreshDerived() override;

	private:
		BOOL32 CommitDraftJson(const EString& InJsonText, EString& OutError);
		BOOL32 MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError);
		BOOL32 MutateClipArray(const TFunction<void(TArray<CJsonObject*>&)>& InMutator
			, EString& OutError);
		void ReleaseDraftDatabase();
		void RebuildDiagnostics();

	private:
		const EMotionDatabaseAsset*	m_Asset = nullptr;
		EAnimMotionDatabase*		m_DraftDatabase = nullptr;
		TArray<EAnimMotionDatabase*>	m_RetiredDraftDatabases;
		TArray<UINT8>				m_DraftBakedPayload;
		EString						m_LastBakeStatusText;
		UINT64						m_DraftRevision = 0u;
	};

}

#endif
