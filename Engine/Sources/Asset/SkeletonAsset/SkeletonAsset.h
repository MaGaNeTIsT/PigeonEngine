#pragma once

#include <CoreMinimal.h>
#include <RHI/RHIResources.h>
#include <EngineCommon.h>
#include <BaseAsset.h>
#include <AssetLoadManager.h>

namespace PigeonEngine
{

	enum ESkeletonType : UINT8
	{
		SKELETON_TYPE_UNKNOWN = 0,
		SKELETON_TYPE_NORMAL,
		SKELETON_TYPE_COUNT
	};

	struct EBoneData
	{
		EBoneData() noexcept
			: Index(-2), Name(EEngineSettings::ENGINE_DEFAULT_NAME), DefaultPosition(Vector3::Zero())
			, DefaultRotation(Quaternion::Identity()), DefaultScaling(Vector3::One()), Parent(-2)
		{
		}
		EBoneData(const EBoneData& Other) noexcept
			: Index(Other.Index), Name(Other.Name), DefaultPosition(Other.DefaultPosition)
			, DefaultRotation(Other.DefaultRotation), DefaultScaling(Other.DefaultScaling), Parent(Other.Parent)
		{
			if (Other.Children.Num() > 0)
			{
				for (UINT32 i = 0u, n = Other.Children.Num<UINT32>(); i < n; i++)
				{
					Children.Add(Other.Children[i]);
				}
			}
		}
		EBoneData(const EString& InName) noexcept
			: Index(-2), Name(InName), DefaultPosition(Vector3::Zero())
			, DefaultRotation(Quaternion::Identity()), DefaultScaling(Vector3::One()), Parent(-2)
		{
		}
		EBoneData& operator=(const EBoneData& Other)
		{
			Children.Empty();
			Index			= Other.Index;
			Name			= Other.Name;
			DefaultPosition	= Other.DefaultPosition;
			DefaultRotation	= Other.DefaultRotation;
			DefaultScaling	= Other.DefaultScaling;
			Parent			= Other.Parent;
			if (Other.Children.Num() > 0)
			{
				for (UINT32 i = 0u, n = Other.Children.Num<UINT32>(); i < n; i++)
				{
					Children.Add(Other.Children[i]);
				}
			}
			return (*this);
		}
		BOOL32 operator==(const EBoneData& Other)
		{
			return (Name == Other.Name);
		}
		BOOL32 operator!=(const EBoneData& Other)
		{
			return (Name != Other.Name);
		}

		SHORT			Index;
		EString			Name;
		Vector3			DefaultPosition;
		Quaternion		DefaultRotation;
		Vector3			DefaultScaling;
		SHORT			Parent;
		TArray<SHORT>	Children;
	};

	extern PE_INLINE Matrix4x4 MakeMatrix4x4(const struct EBoneTransform& InBoneTransform);

	struct EBoneTransform
	{
		EBoneTransform(const Vector3& InPosition, const Quaternion& InRotation, const Vector3& InScaling) : Position(InPosition), Rotation(InRotation), Scaling(InScaling) {}
		EBoneTransform() : Position(Vector3::Zero()), Rotation(Quaternion::Identity()), Scaling(Vector3::One()) {}
		EBoneTransform(const EBoneTransform& Other) : Position(Other.Position), Rotation(Other.Rotation), Scaling(Other.Scaling) {}
		EBoneTransform& operator=(const EBoneTransform& Other)
		{
			Position = Other.Position; Rotation = Other.Rotation; Scaling = Other.Scaling;
			return (*this);
		}
		static const EBoneTransform& Identity()
		{
			static EBoneTransform _StaticBoneTransformIdentity(Vector3::Zero(), Quaternion::Identity(), Vector3::One());
			return (_StaticBoneTransformIdentity);
		}

		PE_INLINE Matrix4x4 ToMatrix4x4() const
		{
			return MakeMatrix4x4(*this);
		}

		Vector3			Position;
		Quaternion		Rotation;
		Vector3			Scaling;
	};

	/*
	* Ordered slot groups live on the skeleton so every montage agrees on layer priority.
	* A montage section names a slot; the skeleton resolves that slot to its group index.
	* Higher group indices blend later and therefore override lower ones.
	*/
	struct ESkeletonSlotGroup
	{
		EString			Name;
		TArray<EString>	SlotNames;
	};

	class ESkeleton : public EObjectBase, public EResourceInterface
	{
	public:
		typedef TArray<EBoneData>	EBonePart;
	public:
		virtual BOOL32	IsResourceValid() const override;
		virtual BOOL32	InitResource() override;
		virtual void	ReleaseResource() override;
	public:
		ESkeletonType					GetSkeletonType() const;
		const EString&					GetSkeletonName() const;
		EBonePart&						GetBonePart();
		const EBonePart&				GetBonePart() const;
		TMap<EString, USHORT>&			GetBoneMapping();
		const TMap<EString, USHORT>&	GetBoneMapping() const;
		INT32							GetBoneCount() const;
		USHORT							GetBoneIndex(const EString& InBoneName) const;
		TArray<ESkeletonSlotGroup>&		GetSlotGroups();
		const TArray<ESkeletonSlotGroup>& GetSlotGroups() const;
		// Returns the group index containing InSlotName, or -1 when the slot is not defined.
		PE_NODISCARD INT32				FindSlotGroup(const EString& InSlotName) const;
	public:
		BOOL32	AddBoneElement(EBoneData* InIndexData);
		BOOL32	RemoveBoneElement(const EString& InBoneName);
		BOOL32	RemoveBoneElement(USHORT InBoneIndex, EString* OutBoneName = nullptr);
		BOOL32	GetBoneElement(const EString& InBoneName, const EBoneData*& OutBoneData) const;
		BOOL32	GetBoneElement(USHORT InBoneIndex, const EBoneData*& OutBoneData) const;
	protected:
		void			RemoveBoneInternal(USHORT InBoneIndex);
	protected:
		ESkeletonType			SkeletonType;
		EString					SkeletonName;
		EBonePart				Bones;
		TMap<EString, USHORT>	BoneMapping;
		// Ordered by blend priority. The constructor seeds Default/UpperBody/FullBody so a
		// freshly imported skeleton can already host the sample montages.
		TArray<ESkeletonSlotGroup> SlotGroups;
	public:
		ESkeleton(const EString& InSkeletonName);
		virtual ~ESkeleton();
	private:
		friend class ESkeletonAssetManager;
	public:
		ESkeleton() = delete;

		CLASS_REMOVE_COPY_BODY(ESkeleton)
	};

	/*
	* Normal matrix for a bone whose linear part is rotation plus uniform scale. Returns FALSE
	* for non-uniform scale/shear or a singular linear part; the caller then uses the full 4x4
	* inverse or identity. Shared with the skinning sanity checks.
	*/
	PE_NODISCARD BOOL32 BuildSkeletalUniformNormalMatrix(const Matrix4x4& InMatrix, Matrix4x4& OutMatrix);

	class ESkeletonRenderResource : public EObjectBase, public RRenderResourceInterface
	{
	public:
		enum ESkeletonRenderResourceType : UINT8
		{
			SKELETON_RENDER_RESOURCE_MATRIX						= 0,
			SKELETON_RENDER_RESOURCE_INVERSE_TRANSPOSE_MATRIX,
			SKELETON_RENDER_RESOURCE_COUNT
		};
	public:
		void						SetBoneNum(const UINT32 InBoneNum);
		UINT32						GetBoneNum() const;
		const RRHIStructuredBuffer&	GetRenderResource(ESkeletonRenderResourceType InType) const;
		void						UpdateRenderResource(const TArray<Matrix4x4>& InMatrices);
		/*
		* InActiveSlots selects which palette entries changed this frame. Inactive entries keep
		* the staging bytes from the previous update unless InIsRefreshInactive is TRUE; callers
		* set that on the first frame of a new bone-LOD depth so inactive slots are rewritten to
		* their bind matrices once. InFallbackSlotSources maps a slot that follows an active
		* ancestor to that ancestor's slot (0xFFFF when none); those slots copy the ancestor's
		* uploaded rows instead of inverting the same matrix again.
		*/
		void						UpdateRenderResource(const TArray<Matrix4x4>& InMatrices
			, const TArray<UINT8>* InActiveSlots, BOOL32 InIsRefreshInactive
			, const TArray<USHORT>* InFallbackSlotSources = nullptr);
	public:
		virtual BOOL32	IsRenderResourceValid() const noexcept override;
		virtual BOOL32	InitRenderResource() noexcept override;
		virtual void	ReleaseGPU(IRRHIDevice* InDevice) noexcept override;
	protected:
		UINT32				BoneNum;
		RRHIStructuredBuffer	RenderResource[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT];
		// CPU staging reused across updates. The arrays are sized once per bone count, so a
		// per-frame upload no longer allocates and frees two Matrix4x4 blocks per character.
		TArray<Matrix4x4>	UploadScratch[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT];
		// Transfers the handles and empties InOutOther, so its destructor has nothing left to
		// hand back.
		void				MoveRenderResourcesInternal(ESkeletonRenderResource& InOutOther) noexcept;
	public:
		ESkeletonRenderResource();
		ESkeletonRenderResource(ESkeletonRenderResource&& InOutOther) noexcept;
		ESkeletonRenderResource& operator=(ESkeletonRenderResource&& InOutOther) noexcept;
		virtual ~ESkeletonRenderResource();
		ESkeletonRenderResource(const ESkeletonRenderResource&) = delete;
		ESkeletonRenderResource& operator=(const ESkeletonRenderResource&) = delete;
	private:
		friend class ESkeletonAssetManager;

	};

	/*
	* Bone-to-root matrices are stored transposed: the joint position lives in column 3
	* (_14/_24/_34) rather than row 3. See 动画求值.md; the render palette also multiplies in
	* this layout. The pool exposes only the matrix form, because a transform form would need
	* its own parent-rotation composition.
	*/
	class ESkeletonBoneMemoryPool
	{
	public:
		ESkeletonBoneMemoryPool(const ESkeleton* InRawSkeletonPtr);
	public:
		BOOL32	IsValid() const;
		void	GenerateFromSkeleton(const ESkeleton* InRawSkeletonPtr);
		void	RecursionToRootTransforms();
		/*
		* Compact bone-to-root cache. The animation instance builds this from the active-only
		* pose; the render snapshot consumes it directly and the dense arrays above become a
		* lazy fallback for editor/test/default-pose access.
		*/
		BOOL32	BuildCompactPose(const TArray<EBoneTransform>& InCompactLocalPose
			, const TArray<INT32>& InCompactParents
			, const TArray<INT32>& InCompactToSkeleton
			, UINT32 InContainerVersion);
		BOOL32	RebuildCompactPoseFromLocals(const TArray<EBoneTransform>& InCompactLocalPose);
		void	InvalidateCompactPose();
		PE_NODISCARD BOOL32 HasValidCompactPose(UINT32 InContainerVersion, INT32 InCompactBoneNum) const;
		PE_NODISCARD const TArray<EBoneTransform>& GetCompactLocalPose() const;
		PE_NODISCARD const TArray<Matrix4x4>& GetCompactBoneToRootTransforms() const;
		PE_NODISCARD const TArray<INT32>& GetCompactToSkeletonIndices() const;
		PE_NODISCARD UINT32 GetCompactBoneContainerVersion() const;
		// Materializes the dense arrays from the compact cache when a consumer asks for them.
		void	EnsureDensePoseCurrent() const;
	public:
		const ESkeleton*				GetRawSkeleton() const;
		const EBoneTransform&			GetRootTransform() const;
		const TArray<EBoneTransform>&	GetBoneRelativeTransforms() const;
		TArray<EBoneTransform>&			GetBoneRelativeTransforms();
		const TArray<Matrix4x4>&		GetBoneToRootTransforms() const;
		TArray<Matrix4x4>&				GetBoneToRootTransforms();
		const Matrix4x4&				GetBoneToRootTransform(const EString& InBoneName) const;
		const EBoneTransform&			GetBoneRelativeTransform(const EString& InBoneName) const;
	public:
		void	SetRootTransform(const Vector3& InPosition, const Quaternion& InRotation, const Vector3& InScaling);
		void	SetBoneRelativePosition(const EString& InBoneName, const Vector3& InPosition);
		void	SetBoneRelativeRotation(const EString& InBoneName, const Quaternion& InRotation);
		void	SetBoneRelativeScaling(const EString& InBoneName, const Vector3& InScaling);
		void	SetBoneRelativeTransform(const EString& InBoneName, const Vector3& InPosition, const Quaternion& InRotation);
		void	SetBoneRelativeTransform(const EString& InBoneName, const Vector3& InPosition, const Vector3& InScaling);
		void	SetBoneRelativeTransform(const EString& InBoneName, const Quaternion& InRotation, const Vector3& InScaling);
		void	SetBoneRelativeTransform(const EString& InBoneName, const EBoneTransform& InBoneTransform);
	public:
		template<typename _TCustomType, typename _TLambdaType, typename _TConditionType>
		void BackwardRecursionBone(SHORT InBoneIndex, _TCustomType InValue, const _TLambdaType& InFunc, const _TConditionType& InCond)
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData, InValue))
			{
				_TCustomType NewValue = InFunc(CurrentBoneData, InValue);
				if (CurrentBoneData.Children.Num() > 0)
				{
					for (INT32 ChildIndex = 0, ChildNum = CurrentBoneData.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
					{
						BackwardRecursionBone<_TCustomType, _TLambdaType, _TConditionType>(CurrentBoneData.Children[ChildIndex], NewValue, InFunc, InCond);
					}
				}
			}
		}
		template<typename _TCustomType, typename _TLambdaType, typename _TConditionType>
		void BackwardRecursionBone(SHORT InBoneIndex, _TCustomType InValue, const _TLambdaType& InFunc, const _TConditionType& InCond) const
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData, InValue))
			{
				_TCustomType NewValue = InFunc(CurrentBoneData, InValue);
				if (CurrentBoneData.Children.Num() > 0)
				{
					for (INT32 ChildIndex = 0, ChildNum = CurrentBoneData.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
					{
						BackwardRecursionBone<_TCustomType, _TLambdaType, _TConditionType>(CurrentBoneData.Children[ChildIndex], NewValue, InFunc, InCond);
					}
				}
			}
		}
		template<typename _TLambdaType, typename _TConditionType>
		void BackwardRecursionBone(SHORT InBoneIndex, const _TLambdaType& InFunc, const _TConditionType& InCond)
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData))
			{
				InFunc(CurrentBoneData);
				if (CurrentBoneData.Children.Num() > 0)
				{
					for (INT32 ChildIndex = 0, ChildNum = CurrentBoneData.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
					{
						BackwardRecursionBone<_TLambdaType, _TConditionType>(CurrentBoneData.Children[ChildIndex], InFunc, InCond);
					}
				}
			}
		}
		template<typename _TLambdaType, typename _TConditionType>
		void BackwardRecursionBone(SHORT InBoneIndex, const _TLambdaType& InFunc, const _TConditionType& InCond) const
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData))
			{
				InFunc(CurrentBoneData);
				if (CurrentBoneData.Children.Num() > 0)
				{
					for (INT32 ChildIndex = 0, ChildNum = CurrentBoneData.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
					{
						BackwardRecursionBone<_TLambdaType, _TConditionType>(CurrentBoneData.Children[ChildIndex], InFunc, InCond);
					}
				}
			}
		}
		template<typename _TCustomType, typename _TLambdaType, typename _TConditionType>
		void ForwardRecursionBone(SHORT InBoneIndex, _TCustomType InValue, const _TLambdaType& InFunc, const _TConditionType& InCond)
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData, InValue))
			{
				_TCustomType NewValue = InFunc(CurrentBoneData, InValue);
				ForwardRecursionBone<_TCustomType, _TLambdaType, _TConditionType>(CurrentBoneData.Parent, NewValue, InFunc, InCond);
			}
		}
		template<typename _TCustomType, typename _TLambdaType, typename _TConditionType>
		void ForwardRecursionBone(SHORT InBoneIndex, _TCustomType InValue, const _TLambdaType& InFunc, const _TConditionType& InCond) const
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData, InValue))
			{
				_TCustomType NewValue = InFunc(CurrentBoneData, InValue);
				ForwardRecursionBone<_TCustomType, _TLambdaType, _TConditionType>(CurrentBoneData.Parent, NewValue, InFunc, InCond);
			}
		}
		template<typename _TLambdaType, typename _TConditionType>
		void ForwardRecursionBone(SHORT InBoneIndex, const _TLambdaType& InFunc, const _TConditionType& InCond)
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData))
			{
				InFunc(CurrentBoneData);
				ForwardRecursionBone<_TLambdaType, _TConditionType>(CurrentBoneData.Parent, InFunc, InCond);
			}
		}
		template<typename _TLambdaType, typename _TConditionType>
		void ForwardRecursionBone(SHORT InBoneIndex, const _TLambdaType& InFunc, const _TConditionType& InCond) const
		{
			if ((InBoneIndex < 0) || (!RawSkeletonPtr) || (((SHORT)(RawSkeletonPtr->GetBoneCount())) <= InBoneIndex))
			{
				return;
			}
			const EBoneData& CurrentBoneData = (RawSkeletonPtr->GetBonePart())[InBoneIndex];
			if (InCond(CurrentBoneData))
			{
				InFunc(CurrentBoneData);
				ForwardRecursionBone<_TLambdaType, _TConditionType>(CurrentBoneData.Parent, InFunc, InCond);
			}
		}
	private:
		void	RecurseDenseToRootTransforms() const;
		BOOL32	ValidateCompactMapping(const TArray<INT32>& InCompactParents
			, const TArray<INT32>& InCompactToSkeleton, INT32 InBoneNum, UINT32 InContainerVersion) const;
		void	BuildCompactBoneToRootMatrices(const TArray<EBoneTransform>& InCompactLocalPose
			, const TArray<INT32>& InCompactParents);

	private:
		const ESkeleton*		RawSkeletonPtr;
		EBoneTransform			SkeletonRootTransform;
		mutable TArray<EBoneTransform>	BoneRelativeTransforms;
		mutable TArray<Matrix4x4>		BoneToRootTransforms;
		// Compact cache. CompactLocalPose/Parents/ToSkeleton are the mapping the cache was
		// built from; the dense arrays may be stale while bDensePoseCurrent is FALSE.
		TArray<EBoneTransform>	CompactLocalPose;
		TArray<Matrix4x4>		CompactBoneToRootTransforms;
		TArray<INT32>			CompactParentIndices;
		TArray<INT32>			CompactToSkeletonIndices;
		UINT32					CompactBoneContainerVersion = 0u;
		mutable BOOL32			bDensePoseCurrent = TRUE;
		// Reused per-build scratch so the compact path does not allocate every frame.
		mutable TArray<UINT8>	CompactBuildState;
		mutable TArray<INT32>	CompactBuildChain;
	public:
		ESkeletonBoneMemoryPool();
		ESkeletonBoneMemoryPool(const ESkeletonBoneMemoryPool& Other);
		virtual ~ESkeletonBoneMemoryPool();
		ESkeletonBoneMemoryPool& operator=(const ESkeletonBoneMemoryPool& Other);
	};

	class ESkeletonAsset : public TBaseAsset<ESkeleton>
	{
	public:
		ESkeletonAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
			, const EString& InDebugName
#endif
		);
		virtual ~ESkeletonAsset();
	public:
		virtual BOOL32	InitResource() override;
	private:
		friend class ESkeletonAssetManager;
	public:
		ESkeletonAsset() = delete;

		CLASS_REMOVE_COPY_BODY(ESkeletonAsset)

	};

	class ESkeletonAssetManager : public EManagerBase
	{
	public:
		typedef TAssetManager<EString, ESkeletonAsset>	ESkeletonAssetDataManager;
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
		virtual void	Uninit() override;
	public:
#if ENGINE_EDITOR_ONLY
		BOOL32	ImportSkeleton(const EString& InAssetName, const EString& InImportFullPathName, const EString& InSavePath);
#endif
		BOOL32	AcquireSkeletonAsset(const EString& InLoadPath, const EString& InLoadName
			, const ESkeletonAsset*& OutAsset
			, TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>>& OutLease);
		BOOL32	AcquireSkeletonLeaseByResource(const ESkeleton* InResource
			, TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>>& OutLease);
		void	ReleaseAssetRetain(ESkeletonAsset* InAsset);
		BOOL32	LoadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName, const ESkeletonAsset*& OutSkeletonAsset, const BOOL32 bTryLoad = FALSE);
		/*
		* Editor: loads a fresh skeleton from disk, swaps the cache entry and keeps the old
		* object alive for live components that still point at it. OutSkeletonAsset receives
		* the new object.
		*/
		BOOL32	ReloadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName
			, const ESkeletonAsset*& OutSkeletonAsset, EString& OutError);
		/*
		* Any thread: the skeleton when it is already loaded, otherwise FALSE and a null output
		* after recording one load request for the load thread (EAssetLoadManager). Never blocks
		* and never reads the disk on the calling thread; ask again next frame. Load* above is the
		* load thread's synchronous half.
		*
		* InImportSource is the editor's fallback for a skeleton that was never imported: the load
		* thread imports from the raw source and loads again. InOnLoadComplete runs on the load
		* thread once the request is done; see EAssetLoadCompleteType.
		*/
		BOOL32	RequireLoadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName, const ESkeletonAsset*& OutSkeletonAsset
			, const FAssetImportSource* InImportSource = nullptr, EAssetLoadCompleteType InOnLoadComplete = nullptr);
		// Editor: writes the live skeleton resource back to its PAsset after edits such as
		// slot group changes. OutError is filled when the resource is invalid or the file could
		// not be replaced.
		BOOL32	SaveSkeletonAsset(const EString& InSavePath, const EString& InSaveName, const ESkeletonAsset* InSkeletonAsset, EString& OutError);
	private:
		void	ClearSkeletons();
		// Releases every asset this manager caches. Shared by ShutDown and Uninit so the two
		// paths cannot drift apart.
		void	ReleaseAllAssets();
	private:
		ESkeletonAsset* LoadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad = FALSE);
		ESkeleton* LoadSkeletonResource(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad = FALSE);
		BOOL32 SaveSkeletonResource(const EString& InSavePath, const EString& InSaveName, const ESkeleton* InSkeletonResource);
	private:
		ESkeletonAssetDataManager SkeletonAssetDataManager;

		CLASS_MANAGER_VIRTUAL_SINGLETON_BODY(ESkeletonAssetManager)

	};

	extern void TryLoadSkeleton(const EString& InLoadPath, const EString& InLoadName,
		const ESkeletonAsset*& OutAsset,
		const EString* InImportPath = nullptr, const EString* InImportName = nullptr, const EString* InImportFileType = nullptr);

};
