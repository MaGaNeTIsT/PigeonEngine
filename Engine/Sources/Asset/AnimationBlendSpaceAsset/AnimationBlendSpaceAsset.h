#pragma once

#include <CoreMinimal.h>
#include <BaseAsset.h>
#include <AssetLoadManager.h>
#include <Animation/BlendSpace/AnimationBlendSpace.h>

namespace PigeonEngine
{

	class EAnimBlendSpaceAsset : public TBaseAsset<EAnimBlendSpace>
	{
	public:
		EAnimBlendSpaceAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
			, const EString& InDebugName
#endif
		);
		virtual ~EAnimBlendSpaceAsset();
	public:
		virtual BOOL32 InitResource() override;
	public:
		EAnimBlendSpaceAsset() = delete;

		CLASS_REMOVE_COPY_BODY(EAnimBlendSpaceAsset)
	};

	class EAnimBlendSpaceManager : public EManagerBase
	{
	public:
		typedef TAssetManager<EString, EAnimBlendSpaceAsset>	EAnimBlendSpaceAssetManager;
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
		virtual void	Uninit() override;
	public:
#if ENGINE_EDITOR_ONLY
		/*
		* Imports a JSON blend space source into a PAsset. The JSON is validated before it is
		* written; an invalid file does not replace an existing asset.
		*/
		BOOL32	ImportBlendSpace(const EString& InAssetName, const EString& InJsonFullPathName, const EString& InSavePath);
		// Editor: publishes a new live blend-space asset from draft JSON. Apply keeps the
		// change in memory; Save also writes the PAsset. The previous asset is retired so
		// instances already holding it keep evaluating safely.
		BOOL32	ApplyBlendSpaceAsset(const EAnimBlendSpaceAsset* InAsset, const EString& InJsonText
			, const EAnimBlendSpaceAsset*& OutAsset, EString& OutError);
		BOOL32	SaveBlendSpaceAssetCopyOnWrite(const EAnimBlendSpaceAsset* InAsset, const EString& InJsonText
			, const EAnimBlendSpaceAsset*& OutAsset, EString& OutError);
		BOOL32	SaveBlendSpaceAsset(const EAnimBlendSpaceAsset* InAsset, const EString& InJsonText, EString& OutError);
#endif
		BOOL32	LoadBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName, const EAnimBlendSpaceAsset*& OutAsset);
		PE_NODISCARD const EAnimBlendSpaceAsset* FindBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName);
				BOOL32	AcquireBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimBlendSpaceAsset*& OutAsset
			, TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>>& OutLease);
		BOOL32	AcquireBlendSpaceLeaseByResource(const EAnimBlendSpace* InResource
			, TUniquePtr<TAssetLease<EAnimBlendSpaceAsset, EAnimBlendSpaceManager>>& OutLease);
		void	ReleaseAssetRetain(EAnimBlendSpaceAsset* InAsset);
BOOL32	RequireLoadBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimBlendSpaceAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete = nullptr);
		/*
		* Parses JSON into a standalone resource owned by the caller. Used by the editor and
		* the self-checks so a structured edit can be validated without touching the cache.
		*/
		PE_NODISCARD EAnimBlendSpace* BuildTransientBlendSpace(const EString& InJsonText, EString& OutError);
		// Reference index: every blend space asset currently resident in the cache.
		void	GetLoadedAssets(TArray<const EAnimBlendSpaceAsset*>& OutAssets);
	private:
		void	ClearBlendSpaces();
		void	ReleaseAllAssets();
	private:
		EAnimBlendSpaceAsset*	LoadBlendSpaceAsset(const EString& InLoadPath, const EString& InLoadName);
		EAnimBlendSpace*		LoadBlendSpaceResource(const EString& InLoadPath, const EString& InLoadName, EString& OutError);
		BOOL32					SaveBlendSpaceResource(const EString& InSavePath, const EString& InSaveName, const EString& InJsonText);
		BOOL32					BuildBlendSpace(EAnimBlendSpace& OutBlendSpace, const EString& InJsonText, EString& OutError);
#if ENGINE_EDITOR_ONLY
		BOOL32					BuildAndPublishBlendSpaceAsset(const EAnimBlendSpaceAsset* InAsset
			, const EString& InJsonText, BOOL32 bInSaveToDisk
			, const EAnimBlendSpaceAsset*& OutAsset, EString& OutError);
#endif
	private:
		EAnimBlendSpaceAssetManager	BlendSpaceAssetManager;

		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(EAnimBlendSpaceManager)
	};

}
