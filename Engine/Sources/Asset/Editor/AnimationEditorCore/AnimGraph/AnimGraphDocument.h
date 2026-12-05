#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Animation/Graph/AnimGraph.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Editor/AnimationEditorCore/Workspace/AnimationDocument.h>
#include <Editor/AnimationEditorCore/AnimGraph/StateMachineDocument.h>

namespace PigeonEngine
{

	class EAnimGraphAsset;
	class CJsonObject;

	/*
	* Editable AnimGraph document.
	*
	* Unlike the state machine document, a graph is allowed to be temporarily invalid while
	* the user adds nodes or links inputs: the draft is parsed loosely for display, while a
	* second pass records whether the graph validates. Apply/Save rebuild a validated graph
	* and refuse to publish while diagnostics report an error.
	*/
	class FAnimGraphDocument final : public FAnimationDocument
	{
	public:
		~FAnimGraphDocument() override;

	public:
		BOOL32 Initialize(const EString& InAssetPath, const EString& InAssetName
			, const EAnimGraphAsset* InAsset, EString& OutError);
		// Embedded graph inside another AnimGraph document (inline SubGraph). The child owns
		// its JSON; the root document composes and saves it.
		BOOL32 InitializeEmbedded(const EString& InDocumentName, const EString& InJsonText
			, const TFunction<void()>& InOnChanged, EString& OutError);
		PE_NODISCARD BOOL32 IsEmbedded()const;

		PE_NODISCARD EAnimGraph* GetDraftGraph()const;
		PE_NODISCARD const EAnimGraphAsset* GetGraphAsset()const;
		PE_NODISCARD BOOL32 IsDraftValid()const;
		PE_NODISCARD UINT64 GetDraftRevision()const;
		// Validated transient copy for preview; null while the draft is invalid. The document
		// owns it and drops it on every draft change.
		PE_NODISCARD const EAnimGraph* GetValidatedPreviewGraph()const;
		PE_NODISCARD EString BuildSerializedJson()const;
		BOOL32 CommitSourceText(const EString& InJsonText, EString& OutError);
		// Frees draft graphs retired by the previous frame's mutations. Called by the panel
		// before it takes pointers into the current draft; keeping them alive for one frame
		// makes repeated edits in a single ImGui pass safe.
		void BeginFrame();

		BOOL32 AddNode(EAnimGraphNodeType InType, const ImVec2& InPosition
			, EString& OutNodeName, EString& OutError);
		BOOL32 DeleteNode(const EString& InNodeName, EString& OutError);
		BOOL32 RenameNode(const EString& InOldName, const EString& InNewName, EString& OutError);
		BOOL32 SetNodeInputs(const EString& InNodeName, const TArray<EString>& InInputs, EString& OutError);
		// Atomically replaces a BlendList's inputs, per-input weights and parameter names so a
		// row add/remove never passes through a mismatched-length draft.
		BOOL32 SetNodeBlendInputs(const EString& InNodeName, const TArray<EString>& InInputs
			, const TArray<FLOAT>& InWeights, const TArray<EString>& InWeightParameters, EString& OutError);
		BOOL32 SetNodeFieldString(const EString& InNodeName, const EString& InField
			, const EString& InValue, EString& OutError);
		BOOL32 SetNodeFieldFloat(const EString& InNodeName, const EString& InField
			, FLOAT InValue, EString& OutError);
		BOOL32 SetNodeFieldBool(const EString& InNodeName, const EString& InField
			, BOOL32 InValue, EString& OutError);
		BOOL32 SetNodeFieldInt(const EString& InNodeName, const EString& InField
			, INT32 InValue, EString& OutError);
		BOOL32 SetNodeFieldStringArray(const EString& InNodeName, const EString& InField
			, const TArray<EString>& InValues, EString& OutError);
		// Replaces a SubGraph node's child -> parent parameter map.
		BOOL32 SetNodeSubGraphParameterMap(const EString& InNodeName
			, const TArray<FAnimGraphSubGraphParameter>& InMappings, EString& OutError);

		BOOL32 AddParameter(EString& OutParameterName, EString& OutError);
		BOOL32 DeleteParameter(const EString& InParameterName, EString& OutError);
		BOOL32 UpdateParameter(const EString& InOldName, const EString& InNewName
			, UINT8 InType, FLOAT InDefaultFloat, BOOL8 InDefaultBool, EString& OutError
			, const Vector3* InDefaultVector = nullptr, INT32 InDefaultEnum = 0);
		// CurveBindings are authored JSON rows; these keep the "float parameter, unique
		// parameter, non-empty curve" validation the runtime relies on.
		BOOL32 AddCurveBinding(const EString& InCurveName, const EString& InParameterName
			, FLOAT InScale, FLOAT InOffset, EString& OutError);
		BOOL32 UpdateCurveBinding(INT32 InBindingIndex, const EString& InCurveName
			, const EString& InParameterName, FLOAT InScale, FLOAT InOffset, EString& OutError);
		BOOL32 DeleteCurveBinding(INT32 InBindingIndex, EString& OutError);

		// Inline sub-documents. These exist only on a root document.
		PE_NODISCARD INT32 GetSubGraphNum()const;
		PE_NODISCARD INT32 GetStateMachineNum()const;
		PE_NODISCARD EString GetSubGraphName(INT32 InIndex)const;
		PE_NODISCARD EString GetStateMachineName(INT32 InIndex)const;
		PE_NODISCARD FAnimGraphDocument* GetSubGraphDocument(const EString& InName);
		PE_NODISCARD FStateMachineDocument* GetStateMachineDocument(const EString& InName);
		BOOL32 AddSubGraph(EString& OutName, EString& OutError);
		BOOL32 AddStateMachine(EString& OutName, EString& OutError);
		BOOL32 DeleteSubGraph(const EString& InName, EString& OutError);
		BOOL32 DeleteStateMachine(const EString& InName, EString& OutError);
		PE_NODISCARD INT32 GetSubGraphUsageCount(const EString& InName)const;
		PE_NODISCARD INT32 GetStateMachineUsageCount(const EString& InName)const;
		BOOL32 RenameSubGraph(const EString& InOldName, const EString& InNewName, EString& OutError);
		BOOL32 RenameStateMachine(const EString& InOldName, const EString& InNewName, EString& OutError);
		// Creates an inline machine for a StateMachine node and points the node at it.
		BOOL32 CreateInlineStateMachineForNode(const EString& InNodeName, EString& OutMachineName, EString& OutError);
		PE_NODISCARD EString ComposeEmbeddedJson()const;
		// Runs the recursive dependency check now (loads assets) and refreshes Diagnostics.
		// The editor calls it from Apply/Save and from the explicit Diagnostics button; normal
		// per-keystroke validation stays structural-only.
		BOOL32 CheckDependencies(EString& OutError);
		PE_NODISCARD const TArray<FAnimGraphDependencyIssue>& GetDependencyIssues()const;

		virtual BOOL32 Apply(EString& OutError) override;
		virtual BOOL32 Save(EString& OutError) override;
		virtual BOOL32 Reload(EString& OutError) override;
		virtual BOOL32 Discard(EString& OutError) override;
		virtual void RefreshDerived() override;

	private:
		BOOL32 CommitDraftJson(const EString& InJsonText, EString& OutError);
		BOOL32 MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError);
		BOOL32 RebuildValidatedGraph(EString& OutError);
		BOOL32 RebuildEmbeddedDocuments();
		void OnEmbeddedDocumentChanged();
		void ReleaseDraftGraph();
		void LoadNodePositions();
		void WriteNodePositionsToJson(CJsonObject& InRoot)const;
		void RebuildDiagnostics();
		PE_NODISCARD EString MakeUniqueNodeName(const EString& InBaseName)const;
		PE_NODISCARD EString GetOutputSourceName()const;

	private:
		const EAnimGraphAsset*	m_GraphAsset = nullptr;
		EAnimGraph*				m_DraftGraph = nullptr;
		TArray<EAnimGraph*>		m_RetiredDraftGraphs;
		BOOL32					m_bDraftValid = FALSE;
		EString					m_ValidationError;
		BOOL32					m_bEmbedded = FALSE;
		UINT64					m_DraftRevision = 0u;
		mutable EAnimGraph*		m_ValidatedPreviewGraph = nullptr;
		BOOL32					m_bSyncingEmbedded = FALSE;
		TArray<FAnimGraphDependencyIssue>	m_DependencyIssues;
		TFunction<void()>		m_OnChanged;
		TArray<TUniquePtr<FAnimGraphDocument>>	m_SubGraphDocuments;
		TArray<TUniquePtr<FStateMachineDocument>>	m_StateMachineDocuments;
	};

}

#endif
