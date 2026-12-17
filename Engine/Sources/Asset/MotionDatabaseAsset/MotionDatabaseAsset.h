#pragma once

#include <CoreMinimal.h>
#include <BaseAsset.h>
#include <AssetLoadManager.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <MultiThread/Mutex.h>
#include <MultiThread/Atomic.h>

namespace PigeonEngine
{

	class ESkeleton;
	class ESkeletonAnimation;
	struct FMotionDatabaseBakedData;
	enum class EMotionDatabaseBakedPayloadStatus : UINT8
	{
		None = 0,
		Valid,
		Stale,
		Invalid,
		Rebuilt,
	};

	class EMotionDatabaseAsset : public TBaseAsset<EAnimMotionDatabase>
	{
	public:
		EMotionDatabaseAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
			, const EString& InDebugName
#endif
		);
		virtual ~EMotionDatabaseAsset();
	public:
		virtual BOOL32 InitResource() override;
		/*
		* Returns the bake shared by every MotionMatching node that uses this asset. The
		* cache is keyed by the stored resource and a content fingerprint; a missing or stale
		* entry is baked on the calling thread. Nodes hold the returned shared pointer, so a
		* later cache replacement cannot invalidate a live graph.
		*/
		BOOL32 AcquireBakedData(const ESkeleton& InSkeleton
			, const TArray<const ESkeletonAnimation*>& InAnimations
			, TSharedPtr<const FMotionDatabaseBakedData>& OutData
			, BOOL32& bOutBakedNow, FLOAT& OutBakeMilliseconds, EString& OutError) const;
		PE_NODISCARD EMotionDatabaseBakedPayloadStatus GetLastPayloadStatus() const;
		PE_NODISCARD const EString& GetLastPayloadError() const;
		// Returns the cached baked data shared with graph nodes; null until first Acquire.
		PE_NODISCARD TSharedPtr<const FMotionDatabaseBakedData> GetCachedBakedData() const;
		PE_NODISCARD UINT32 GetPublishSerial() const;
	public:
		EMotionDatabaseAsset() = delete;

		CLASS_REMOVE_COPY_BODY(EMotionDatabaseAsset)
	private:
		friend class EMotionDatabaseManager;
		mutable EMutex										BakedDataMutex;
		mutable const EAnimMotionDatabase*					CachedBakeResource = nullptr;
		mutable UINT64										CachedBakeFingerprint = 0u;
		mutable TSharedPtr<const FMotionDatabaseBakedData>	CachedBakedData;
		mutable EMotionDatabaseBakedPayloadStatus				LastPayloadStatus = EMotionDatabaseBakedPayloadStatus::None;
		mutable EString									LastPayloadError;
		UINT32											PublishSerial = 0u;
	};

	class EMotionDatabaseManager : public EManagerBase
	{
	public:
		typedef TAssetManager<EString, EMotionDatabaseAsset>	EMotionDatabaseAssetManager;
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
		virtual void	Uninit() override;
	public:
#if ENGINE_EDITOR_ONLY
		// Validates and imports a recipe JSON into a PAsset. No frame data is baked here.
		BOOL32	ImportMotionDatabase(const EString& InAssetName, const EString& InJsonFullPathName
			, const EString& InSavePath);
		// Publishes a copy-on-write asset so live instances keep their old resource until rebind.
		BOOL32	ApplyMotionDatabaseAsset(const EMotionDatabaseAsset* InAsset, const EString& InJsonText
			, const EMotionDatabaseAsset*& OutAsset, EString& OutError
			, const TArray<UINT8>* InBakedPayload = nullptr);
		BOOL32	SaveMotionDatabaseAssetCopyOnWrite(const EMotionDatabaseAsset* InAsset
			, const EString& InJsonText, const EMotionDatabaseAsset*& OutAsset, EString& OutError
			, const TArray<UINT8>* InBakedPayload = nullptr);
#endif
		BOOL32	LoadMotionDatabaseAsset(const EString& InLoadPath, const EString& InLoadName
			, const EMotionDatabaseAsset*& OutAsset);
				BOOL32	AcquireMotionDatabaseAsset(const EString& InLoadPath, const EString& InLoadName
			, const EMotionDatabaseAsset*& OutAsset
			, TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>>& OutLease);
		BOOL32	AcquireMotionDatabaseLeaseByResource(const EAnimMotionDatabase* InResource
			, TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>>& OutLease);
		// Increments whenever a new recipe/payload asset is published; live motion matching
		// runtimes poll this to rebind their database lease without a graph rebuild.
		PE_NODISCARD UINT32 GetCatalogVersion() const;
		void	ReleaseAssetRetain(EMotionDatabaseAsset* InAsset);
BOOL32	RequireLoadMotionDatabaseAsset(const EString& InLoadPath, const EString& InLoadName
			, const EMotionDatabaseAsset*& OutAsset, EAssetLoadCompleteType InOnLoadComplete = nullptr);
		PE_NODISCARD EAnimMotionDatabase* BuildTransientMotionDatabaseResource(const EString& InJsonText
			, EString& OutError);
		void	GetLoadedAssets(TArray<const EMotionDatabaseAsset*>& OutAssets);
	private:
		void	ClearMotionDatabases();
		void	ReleaseAllAssets();
		BOOL32	BuildAndPublishMotionDatabaseAsset(const EMotionDatabaseAsset* InAsset
			, const EString& InJsonText, const TArray<UINT8>* InBakedPayload, BOOL32 bInSaveToDisk
			, const EMotionDatabaseAsset*& OutAsset, EString& OutError);
		void	AssignPublishSerial(EMotionDatabaseAsset* InAsset);
	private:
		EMotionDatabaseAsset*	LoadMotionDatabaseAsset(const EString& InLoadPath, const EString& InLoadName);
		EAnimMotionDatabase*	LoadMotionDatabaseResource(const EString& InLoadPath, const EString& InLoadName
			, EString& OutError);
		BOOL32					SaveMotionDatabaseResource(const EString& InSavePath, const EString& InSaveName
			, const EString& InJsonText, const TArray<UINT8>* InBakedPayload = nullptr);
	private:
		EMotionDatabaseAssetManager	MotionDatabaseAssetManager;
		TAtomic<UINT32>				CatalogVersion{ 0u };

		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(EMotionDatabaseManager)
	};

}
