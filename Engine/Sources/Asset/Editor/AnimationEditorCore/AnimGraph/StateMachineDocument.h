#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Animation/Core/AnimationTypes.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationDocument.h>

namespace PigeonEngine
{

	class EAnimStateMachine;
	class EAnimGraph;
	class ESkeletonAnimationAsset;
	class CJsonObject;

	/*
	* Editable state machine document. All structured edits mutate DraftJson, validate it by
	* building a transient EAnimStateMachine, and only then replace the graph the panel reads.
	* The live asset is never touched until Apply.
	*/
	class FStateMachineDocument final : public FAnimationDocument
	{
	public:
		~FStateMachineDocument() override;

	public:
		// Inline state machine inside an AnimGraph asset. The child document owns its JSON and
		// draft machine; Apply/Save are handled by the parent document.
		BOOL32 InitializeEmbedded(const EString& InDocumentName, const EString& InJsonText
			, const TFunction<void()>& InOnChanged, EString& OutError);
		PE_NODISCARD BOOL32 IsEmbedded()const;
		void SetOwnerGraphProvider(const TFunction<const EAnimGraph*()>& InGraphProvider
			, const TFunction<UINT64()>& InRevisionProvider);
		PE_NODISCARD const EAnimGraph* GetPreviewOwnerGraph()const;
		PE_NODISCARD UINT64 GetPreviewOwnerRevision()const;
		// Releases the previous frame's draft machine. The editor panel calls this before it
		// reads the document so previews that already ticked this frame keep valid data.
		void BeginFrame();

		PE_NODISCARD EAnimStateMachine* GetDraftMachine()const;
		// Increments whenever a successful edit replaces the draft machine. Preview panels use
		// it to rebind even when the allocator reuses the old machine's address.
		PE_NODISCARD UINT64 GetDraftRevision()const;
		PE_NODISCARD const ESkeletonAnimationAsset* GetAnimationAsset()const;
		PE_NODISCARD EString BuildSerializedJson()const;

		BOOL32 CommitSourceText(const EString& InJsonText, EString& OutError);

		BOOL32 AddState(EString& OutError);
		BOOL32 DeleteState(const EString& InStateName, EString& OutError);
		BOOL32 RenameState(const EString& InOldName, const EString& InNewName, EString& OutError);
		BOOL32 SetEntryState(const EString& InStateName, EString& OutError);
		BOOL32 SetStateAnimationAsset(INT32 InStateIndex, const EString& InAnimationAssetName, EString& OutError);
		BOOL32 UpdateState(INT32 InStateIndex, const EString& InClipName, const EString& InGraphName
			, EAnimationLoopMode InLoopMode, FLOAT InPlayRate, FLOAT InBlendSeconds, EString& OutError);

		BOOL32 AddTransition(const EString& InFromStateName, const EString& InToStateName, EString& OutError);
		BOOL32 DeleteTransition(INT32 InTransitionIndex, EString& OutError);
		BOOL32 UpdateTransition(INT32 InTransitionIndex, INT32 InPriority, FLOAT InBlendSeconds
			, FLOAT InMinTimeInState, BOOL8 bInUseSourceClipDuration, BOOL8 bInCanTransitionToSelf, EString& OutError);

		BOOL32 AddParameter(EString& OutError);
		BOOL32 RemoveParameter(INT32 InParameterIndex, EString& OutError);
		BOOL32 RenameParameter(INT32 InParameterIndex, const EString& InNewName, EString& OutError);
		BOOL32 UpdateParameter(INT32 InParameterIndex, UINT8 InParameterType
			, FLOAT InDefaultFloat, BOOL8 InDefaultBool, EString& OutError);

		BOOL32 AddTransitionCondition(INT32 InTransitionIndex, INT32 InParameterIndex, EString& OutError);
		BOOL32 UpdateTransitionCondition(INT32 InTransitionIndex, INT32 InConditionIndex
			, INT32 InParameterIndex, const EString& InOp, FLOAT InValue, EString& OutError);
		BOOL32 RemoveTransitionCondition(INT32 InTransitionIndex, INT32 InConditionIndex, EString& OutError);

		virtual BOOL32 Apply(EString& OutError) override;
		virtual BOOL32 Save(EString& OutError) override;
		virtual BOOL32 Reload(EString& OutError) override;
		virtual BOOL32 Discard(EString& OutError) override;
		virtual void RefreshDerived() override;

	private:
		BOOL32 CommitJsonText(const EString& InJsonText, EString& OutError);
		BOOL32 MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError);
		BOOL32 UpdateArrayObject(const EString& InFieldName, INT32 InIndex
			, const TFunction<void(CJsonObject&)>& InMutator, EString& OutError);
		void ReleaseDraftMachine();
		void SyncAnimationAsset();
		void RebuildDiagnostics();
		void LoadNodePositions();
		void WriteNodePositionsToJson(CJsonObject& InRoot)const;

	private:
		EAnimStateMachine*				m_DraftMachine = nullptr;
		UINT64							m_DraftRevision = 0u;
		const ESkeletonAnimationAsset*	m_AnimationAsset = nullptr;
		BOOL32							m_bEmbedded = FALSE;
		TFunction<void()>				m_OnChanged;
		TFunction<const EAnimGraph*()>	m_OwnerGraphProvider;
		TFunction<UINT64()>				m_OwnerRevisionProvider;
		// Drafts replaced by a mutation. They stay alive until the next BeginFrame because a
		// preview panel may still hold the previous machine pointer during this frame.
		TArray<EAnimStateMachine*>		m_RetiredDraftMachines;
	};

}

#endif
