#pragma once

#include <CoreMinimal.h>
#include <BaseAsset.h>
#include <AssetLoadManager.h>
#include <Animation/Graph/AnimGraph.h>

namespace PigeonEngine
{

	class EAnimGraphAsset : public TBaseAsset<EAnimGraph>
	{
	public:
		EAnimGraphAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
			, const EString& InDebugName
#endif
		);
		virtual ~EAnimGraphAsset();
	public:
		virtual BOOL32 InitResource() override;
	public:
		EAnimGraphAsset() = delete;

		CLASS_REMOVE_COPY_BODY(EAnimGraphAsset)
	};

	enum class EAnimGraphDependencyIssueKind : UINT8
	{
		ANIMATION = 0,
		BLEND_SPACE,
		SUBGRAPH,
		STATE_MACHINE,
		STATE_GRAPH,
		STATE_ANIMATION,
		RETARGET,
		CYCLE,
		DEPTH,
		ADDITIVE_REFERENCE
	};

	struct FAnimGraphDependencyIssue
	{
	public:
		EAnimGraphDependencyIssueKind	Kind = EAnimGraphDependencyIssueKind::ANIMATION;
		EString							Message;
		EString							GraphName;
		EString							NodeName;
		EString							StateName;
		EString							AssetName;
		EString							MachineName;
	};

	class EAnimGraphManager : public EManagerBase
	{
	public:
		typedef TAssetManager<EString, EAnimGraphAsset>	EAnimGraphAssetManager;
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
		virtual void	Uninit() override;
	public:
#if ENGINE_EDITOR_ONLY
		BOOL32	ImportAnimGraph(const EString& InAssetName, const EString& InJsonFullPathName, const EString& InSavePath);
		// Editor: creates a brand-new graph from in-memory JSON and publishes it.
		BOOL32	CreateAnimGraphAsset(const EString& InAssetName, const EString& InJsonText
			, const EString& InSavePath, EString& OutError);
#endif
		BOOL32	LoadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName, const EAnimGraphAsset*& OutAsset);
		PE_NODISCARD const EAnimGraphAsset* FindAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName);
				BOOL32	AcquireAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimGraphAsset*& OutAsset
			, TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>& OutLease);
		BOOL32	AcquireAnimGraphLeaseByResource(const EAnimGraph* InResource
			, TUniquePtr<TAssetLease<EAnimGraphAsset, EAnimGraphManager>>& OutLease);
		BOOL32	RetainGraphResource(const EAnimGraph* InResource);
		void	ReleaseGraphResource(const EAnimGraph* InResource);
		void	ReleaseAssetRetain(EAnimGraphAsset* InAsset);
BOOL32	RequireLoadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimGraphAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete = nullptr);
		/*
		* Parses JSON. bValidate = FALSE keeps a structurally parseable but currently invalid
		* graph (missing clip, unlinked input, cycle) for the editor draft; runtime/import always
		* validate. The caller owns the returned object.
		*/
		PE_NODISCARD EAnimGraph* BuildTransientAnimGraph(const EString& InJsonText, EString& OutError
			, BOOL32 bValidate = TRUE);
		void	GetLoadedAssets(TArray<const EAnimGraphAsset*>& OutAssets);
		// Editor/cook dependency check: inline + external SubGraphs, inline state-machine
		// state graphs, node animation/blend-space assets and cycle/depth limits.
		// The issue-list form keeps every failure so the editor can show all rows at once.
		BOOL32	ValidateGraphDependencies(const EAnimGraph* InGraph
			, TArray<FAnimGraphDependencyIssue>& OutIssues);
		BOOL32	ValidateGraphDependencies(const EAnimGraph* InGraph, EString& OutError);
#if ENGINE_EDITOR_ONLY
		BOOL32	ReloadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimGraphAsset*& OutAsset, EString& OutError);
		BOOL32	ApplyAnimGraphAsset(const EAnimGraphAsset* InAsset, const EString& InJsonText
			, const EAnimGraphAsset*& OutAsset, EString& OutError);
		BOOL32	SaveAnimGraphAssetCopyOnWrite(const EAnimGraphAsset* InAsset, const EString& InJsonText
			, const EAnimGraphAsset*& OutAsset, EString& OutError);
		BOOL32	SaveAnimGraphAsset(const EAnimGraphAsset* InAsset, const EString& InJsonText, EString& OutError);
#endif
	private:
		void	ClearAnimGraphs();
		void	ReleaseAllAssets();
	private:
		EAnimGraphAsset*	LoadAnimGraphAsset(const EString& InLoadPath, const EString& InLoadName);
		EAnimGraph*		LoadAnimGraphResource(const EString& InLoadPath, const EString& InLoadName, EString& OutError);
		BOOL32			SaveAnimGraphResource(const EString& InSavePath, const EString& InSaveName, const EString& InJsonText);
		BOOL32			BuildAnimGraph(EAnimGraph& OutGraph, const EString& InJsonText, EString& OutError
			, BOOL32 bValidate);
#if ENGINE_EDITOR_ONLY
		BOOL32			BuildAndPublishAnimGraphAsset(const EAnimGraphAsset* InAsset, const EString& InJsonText
			, BOOL32 bInSaveToDisk, const EAnimGraphAsset*& OutAsset, EString& OutError);
#endif
		void			CollectGraphDependencyIssues(const EAnimGraph* InGraph
			, TArray<const EAnimGraph*>& InOutStack
			, TArray<FAnimGraphDependencyIssue>& OutIssues);
	private:
		EAnimGraphAssetManager	AnimGraphAssetManager;

		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(EAnimGraphManager)
	};

}
