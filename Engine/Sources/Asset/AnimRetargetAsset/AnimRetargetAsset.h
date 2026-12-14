#pragma once

#include <CoreMinimal.h>
#include <BaseAsset.h>
#include <AssetLoadManager.h>
#include <Animation/Retarget/AnimRetarget.h>

namespace PigeonEngine
{

	class EAnimRetargetAsset : public TBaseAsset<EAnimRetarget>
	{
	public:
		EAnimRetargetAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
			, const EString& InDebugName
#endif
		);
		virtual ~EAnimRetargetAsset();
	public:
		virtual BOOL32 InitResource() override;
	public:
		EAnimRetargetAsset() = delete;

		CLASS_REMOVE_COPY_BODY(EAnimRetargetAsset)
	};

	class EAnimRetargetManager : public EManagerBase
	{
	public:
		typedef TAssetManager<EString, EAnimRetargetAsset>	EAnimRetargetAssetManager;
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
		virtual void	Uninit() override;
	public:
#if ENGINE_EDITOR_ONLY
		BOOL32	ImportRetarget(const EString& InAssetName, const EString& InJsonFullPathName, const EString& InSavePath);
		BOOL32	ApplyRetargetAsset(const EAnimRetargetAsset* InAsset, const EString& InJsonText
			, const EAnimRetargetAsset*& OutAsset, EString& OutError);
		BOOL32	SaveRetargetAssetCopyOnWrite(const EAnimRetargetAsset* InAsset, const EString& InJsonText
			, const EAnimRetargetAsset*& OutAsset, EString& OutError);
		BOOL32	SaveRetargetAsset(const EAnimRetargetAsset* InAsset, const EString& InJsonText
			, EString& OutError);
#endif
		BOOL32	LoadRetargetAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimRetargetAsset*& OutAsset);
				BOOL32	AcquireRetargetAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimRetargetAsset*& OutAsset
			, TUniquePtr<TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>>& OutLease);
		BOOL32	AcquireRetargetLeaseByResource(const EAnimRetarget* InResource
			, TUniquePtr<TAssetLease<EAnimRetargetAsset, EAnimRetargetManager>>& OutLease);
		void	ReleaseAssetRetain(EAnimRetargetAsset* InAsset);
BOOL32	RequireLoadRetargetAsset(const EString& InLoadPath, const EString& InLoadName
			, const EAnimRetargetAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete = nullptr);
		PE_NODISCARD EAnimRetarget* BuildTransientRetarget(const EString& InJsonText, EString& OutError);
		void	GetLoadedAssets(TArray<const EAnimRetargetAsset*>& OutAssets);
	private:
		void	ClearRetargets();
		void	ReleaseAllAssets();
	private:
		EAnimRetargetAsset*	LoadRetargetAsset(const EString& InLoadPath, const EString& InLoadName);
		EAnimRetarget*		LoadRetargetResource(const EString& InLoadPath, const EString& InLoadName
			, EString& OutError);
		BOOL32				SaveRetargetResource(const EString& InSavePath, const EString& InSaveName
			, const EString& InJsonText);
		BOOL32				BuildRetarget(EAnimRetarget& OutRetarget, const EString& InJsonText
			, EString& OutError);
#if ENGINE_EDITOR_ONLY
		BOOL32				BuildAndPublishRetargetAsset(const EAnimRetargetAsset* InAsset
			, const EString& InJsonText, BOOL32 bInSaveToDisk
			, const EAnimRetargetAsset*& OutAsset, EString& OutError);
#endif
	private:
		EAnimRetargetAssetManager	RetargetAssetManager;

		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(EAnimRetargetManager)
	};

}
