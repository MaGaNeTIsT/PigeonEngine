#include "SkeletonAsset.h"
#include <Asset/AssetLoadManager.h>
#include <RHI/IRRHIDevice.h>
#include <Main/MainManager.h>
#include <RenderResourceLifetime.h>
#include <Config/EngineConfig.h>
#include <RenderConfig/RenderConfig.h>
#if ENGINE_EDITOR_ONLY
#include <Editor/EditorLogManager.h>
#include "../../../EngineThirdParty/assimp/Headers/assimpManager.h"
#endif
#include <Shader/ShaderParameter.h>

namespace PigeonEngine
{

	template <typename _TAssetResourceType, typename _AssetType>
	static void RegisterSkeletonClassTypes()
	{
		RegisterBaseAssetClassTypes<_TAssetResourceType>();
		RegisterClassType<_AssetType, TBaseAsset<_TAssetResourceType>>();
	}

	static void RegisterClassTypes()
	{
		RegisterClassType<ESkeleton, EObjectBase, EResourceInterface>();
		RegisterClassType<ESkeletonRenderResource, EObjectBase, RRenderResourceInterface>();
		RegisterClassType<ESkeletonAssetManager, EManagerBase>();

		RegisterSkeletonClassTypes<ESkeleton, ESkeletonAsset>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	PE_INLINE Matrix4x4 MakeMatrix4x4(const EBoneTransform& InBoneTransform)
	{
		return MakeMatrix4x4(InBoneTransform.Position, InBoneTransform.Rotation, InBoneTransform.Scaling);
	}

	static void BreakBoneRelation(ESkeleton::EBonePart& InOutDatas, USHORT InBoneIndex)
	{
		SHORT BoneNum = InOutDatas.Num<SHORT>();
		EBoneData& BoneData = InOutDatas[InBoneIndex];
		if (BoneData.Parent >= 0 && BoneData.Parent < BoneNum)
		{
			InOutDatas[BoneData.Parent].Children.Remove(static_cast<SHORT>(InBoneIndex));
		}
		BoneData.Parent = -2;
		for (INT32 ChildIndex = 0, ChildNum = BoneData.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
		{
			if (BoneData.Children[ChildIndex] >= 0 && BoneData.Children[ChildIndex] < BoneNum)
			{
				InOutDatas[BoneData.Children[ChildIndex]].Parent = -2;
			}
		}
		BoneData.Children.Empty();
	}
	static void ExchangeBoneData(ESkeleton::EBonePart& InOutDatas, USHORT InBoneIndex0, USHORT InBoneIndex1)
	{
		SHORT BoneNum = InOutDatas.Num<SHORT>();
		EBoneData& BoneData0 = InOutDatas[InBoneIndex0];
		EBoneData& BoneData1 = InOutDatas[InBoneIndex1];
		if (BoneData0.Parent >= 0 && BoneData0.Parent < BoneNum)
		{
			InOutDatas[BoneData0.Parent].Children.Remove(static_cast<SHORT>(InBoneIndex0));
			InOutDatas[BoneData0.Parent].Children.Add(static_cast<SHORT>(InBoneIndex1));
		}
		if (BoneData1.Parent >= 0 && BoneData1.Parent < BoneNum)
		{
			InOutDatas[BoneData1.Parent].Children.Remove(static_cast<SHORT>(InBoneIndex1));
			InOutDatas[BoneData1.Parent].Children.Add(static_cast<SHORT>(InBoneIndex0));
		}
		for (INT32 ChildIndex = 0, ChildNum = BoneData0.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
		{
			if (BoneData0.Children[ChildIndex] >= 0 && BoneData0.Children[ChildIndex] < BoneNum)
			{
				InOutDatas[BoneData0.Children[ChildIndex]].Parent = static_cast<SHORT>(InBoneIndex1);
			}
		}
		for (INT32 ChildIndex = 0, ChildNum = BoneData1.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
		{
			if (BoneData1.Children[ChildIndex] >= 0 && BoneData1.Children[ChildIndex] < BoneNum)
			{
				InOutDatas[BoneData1.Children[ChildIndex]].Parent = static_cast<SHORT>(InBoneIndex0);
			}
		}
		EBoneData TempBoneData;
		TempBoneData.Index = InBoneIndex0;
		TempBoneData.Name = BoneData0.Name;
		TempBoneData.DefaultPosition = BoneData0.DefaultPosition;
		TempBoneData.DefaultRotation = BoneData0.DefaultRotation;
		TempBoneData.DefaultScaling = BoneData0.DefaultScaling;
		TempBoneData.Parent = BoneData0.Parent;
		if (BoneData0.Children.Num() > 0)
		{
			TempBoneData.Children.Reserve(BoneData0.Children.Num());
			for (INT32 ChildIndex = 0, ChildNum = BoneData0.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
			{
				if (BoneData0.Children[ChildIndex] >= 0 && BoneData0.Children[ChildIndex] < BoneNum)
				{
					TempBoneData.Children.Add(BoneData0.Children[ChildIndex]);
				}
			}
		}
		BoneData0.Index = InBoneIndex1;
		BoneData0.Name = BoneData1.Name;
		BoneData0.DefaultPosition = BoneData1.DefaultPosition;
		BoneData0.DefaultRotation = BoneData1.DefaultRotation;
		BoneData0.DefaultScaling = BoneData1.DefaultScaling;
		BoneData0.Parent = BoneData1.Parent;
		BoneData0.Children.Empty();
		if (BoneData1.Children.Num() > 0)
		{
			BoneData0.Children.Reserve(BoneData1.Children.Num());
			for (INT32 ChildIndex = 0, ChildNum = BoneData1.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
			{
				if (BoneData1.Children[ChildIndex] >= 0 && BoneData1.Children[ChildIndex] < BoneNum)
				{
					BoneData0.Children.Add(BoneData1.Children[ChildIndex]);
				}
			}
		}
		BoneData1.Index = InBoneIndex0;
		BoneData1.Name = TempBoneData.Name;
		BoneData1.DefaultPosition = TempBoneData.DefaultPosition;
		BoneData1.DefaultRotation = TempBoneData.DefaultRotation;
		BoneData1.DefaultScaling = TempBoneData.DefaultScaling;
		BoneData1.Parent = TempBoneData.Parent;
		BoneData1.Children.Empty();
		if (TempBoneData.Children.Num() > 0)
		{
			BoneData1.Children.Reserve(TempBoneData.Children.Num());
			for (INT32 ChildIndex = 0, ChildNum = TempBoneData.Children.Num(); ChildIndex < ChildNum; ChildIndex++)
			{
				BoneData1.Children.Add(TempBoneData.Children[ChildIndex]);
			}
		}
	}
	static void RecursionRemoveBone(ESkeleton::EBonePart& InOutDatas, USHORT InBoneIndex)
	{
		USHORT CurrentBoneNum = InOutDatas.Num<USHORT>();
		if (CurrentBoneNum > 0u)
		{
			if (InBoneIndex >= CurrentBoneNum)
			{
				return;
			}

			USHORT LastBoneIndex = CurrentBoneNum - 1u;
			if (InBoneIndex != (CurrentBoneNum - 1u))
			{
				ExchangeBoneData(InOutDatas, InBoneIndex, LastBoneIndex);
			}

			TArray<SHORT> TempChildren;
			if (InOutDatas[InBoneIndex].Children.Num() > 0)
			{
				SHORT TempBoneNum = static_cast<SHORT>(CurrentBoneNum);
				TempChildren.SetNum(InOutDatas[InBoneIndex].Children.Num());
				for (INT32 ChildIndex = 0, ChildNum = InOutDatas[InBoneIndex].Children.Num(); ChildIndex < ChildNum; ChildIndex++)
				{
					SHORT TempChildIndex = InOutDatas[InBoneIndex].Children[ChildIndex];
					if (TempChildIndex >= 0 && TempChildIndex < TempBoneNum)
					{
						TempChildren[ChildIndex] = TempChildIndex;
					}
					else
					{
						TempChildren[ChildIndex] = -2;
					}
				}
			}

			{
				BreakBoneRelation(InOutDatas, InBoneIndex);
				InOutDatas.RemoveAt(LastBoneIndex);
			}

			if (TempChildren.Num() > 0)
			{
				for (INT32 ChildIndex = 0, ChildNum = TempChildren.Num(); ChildIndex < ChildNum; ChildIndex++)
				{
					if (TempChildren[ChildIndex] < 0)
					{
						continue;
					}
					RecursionRemoveBone(InOutDatas, static_cast<USHORT>(TempChildren[ChildIndex]));
				}
			}
		}
	}

	ESkeleton::ESkeleton(const EString& InSkeletonName)
		: SkeletonType(ESkeletonType::SKELETON_TYPE_NORMAL), SkeletonName(InSkeletonName)
	{
#if ENGINE_EDITOR_ONLY
		DebugName = InSkeletonName;
#endif
		// Seed the conventional layer order. A skeleton can carry more groups later; the
		// order here is the blend order, from base to highest overlay.
		const CHAR* DefaultGroupNames[] = { "Default", "UpperBody", "FullBody" };
		for (const CHAR* GroupName : DefaultGroupNames)
		{
			ESkeletonSlotGroup& Group = SlotGroups.AddDefaultGetRef();
			Group.Name = EString(GroupName);
			Group.SlotNames.Add(EString(GroupName));
		}
	}
	ESkeleton::~ESkeleton()
	{
		ReleaseResource();
	}
	BOOL32 ESkeleton::IsResourceValid() const
	{
		return ((Bones.Num() > 0) && (Bones.Num() == BoneMapping.Num()));
	}
	BOOL32 ESkeleton::InitResource()
	{
		// Skeleton resource must init by skeleton manager.
		return TRUE;
	}
	void ESkeleton::ReleaseResource()
	{
		SkeletonName = EEngineSettings::ENGINE_DEFAULT_NAME;
		Bones.Empty();
		BoneMapping.Empty();
		SlotGroups.Empty();
	}
	ESkeletonType ESkeleton::GetSkeletonType() const
	{
		return SkeletonType;
	}
	const EString& ESkeleton::GetSkeletonName() const
	{
		return SkeletonName;
	}
	ESkeleton::EBonePart& ESkeleton::GetBonePart()
	{
		return Bones;
	}
	const ESkeleton::EBonePart& ESkeleton::GetBonePart() const
	{
		return Bones;
	}
	TMap<EString, USHORT>& ESkeleton::GetBoneMapping()
	{
		return BoneMapping;
	}
	const TMap<EString, USHORT>& ESkeleton::GetBoneMapping() const
	{
		return BoneMapping;
	}
	INT32 ESkeleton::GetBoneCount() const
	{
		Check((Bones.Num() == BoneMapping.Num()));
		return (Bones.Num());
	}
	USHORT ESkeleton::GetBoneIndex(const EString& InBoneName) const
	{
#if ENGINE_EDITOR_ONLY
		if (const USHORT* BoneIndex = BoneMapping.FindValueAsPtr(InBoneName); !!BoneIndex)
#else
		const USHORT* BoneIndex = BoneMapping.FindValueAsPtr(InBoneName);
#endif
		{
			return (*BoneIndex);
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + SkeletonName + "] skeleton.";
			PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
		}
		return (static_cast<USHORT>(-1));
#endif
	}
	TArray<ESkeletonSlotGroup>& ESkeleton::GetSlotGroups()
	{
		return SlotGroups;
	}
	const TArray<ESkeletonSlotGroup>& ESkeleton::GetSlotGroups() const
	{
		return SlotGroups;
	}
	INT32 ESkeleton::FindSlotGroup(const EString& InSlotName) const
	{
		for (INT32 GroupIndex = 0; GroupIndex < SlotGroups.Num(); GroupIndex++)
		{
			const TArray<EString>& SlotNames = SlotGroups[GroupIndex].SlotNames;
			for (INT32 SlotIndex = 0; SlotIndex < SlotNames.Num(); SlotIndex++)
			{
				if (SlotNames[SlotIndex] == InSlotName)
				{
					return GroupIndex;
				}
			}
		}
		return -1;
	}
	BOOL32 ESkeleton::AddBoneElement(EBoneData* InIndexData)
	{
		if (!InIndexData)
		{
			return FALSE;
		}
		USHORT TempIndex = 0u;
		if (BoneMapping.FindValue(InIndexData->Name, TempIndex))
		{
			return FALSE;
		}
		const INT32 NewIndex = Bones.Num();
		Bones.Add(EBoneData());
		BoneMapping.Add(InIndexData->Name, static_cast<USHORT>(NewIndex));
		Bones[NewIndex].Index			= static_cast<SHORT>(NewIndex);
		Bones[NewIndex].Name			= InIndexData->Name;
		Bones[NewIndex].DefaultPosition	= InIndexData->DefaultPosition;
		Bones[NewIndex].DefaultRotation	= InIndexData->DefaultRotation;
		Bones[NewIndex].DefaultScaling	= InIndexData->DefaultScaling;
		Bones[NewIndex].Parent			= static_cast<SHORT>(InIndexData->Parent);
		for (INT32 ChildIndex = 0, ChildrenNum = InIndexData->Children.Num(); ChildIndex < ChildrenNum; ChildIndex++)
		{
			Bones[NewIndex].Children.Add(InIndexData->Children[ChildIndex]);
		}
		return TRUE;
	}
	BOOL32 ESkeleton::RemoveBoneElement(const EString& InBoneName)
	{
		if (Bones.Num() <= 0)
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Try to removing bone from empty skeleton."));
			return FALSE;
		}
		USHORT TempIndex = 0u;
		if (!BoneMapping.FindValue(InBoneName, TempIndex))
		{
#if (defined(ENGINE_DEBUG_MODE) || defined(ENGINE_DEVELOP_MODE))
			EString ErrorInfo("Try to removing not exist bone [");
			ErrorInfo = ErrorInfo + InBoneName + "] in skeleton [";
			ErrorInfo = ErrorInfo + SkeletonName + "].";
			PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
#endif
			return FALSE;
		}
#if (defined(ENGINE_DEBUG_MODE) || defined(ENGINE_DEVELOP_MODE))
		if (TempIndex >= Bones.Num<USHORT>())
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Check error that index out of bones list."));
			return FALSE;
		}
#endif
		RemoveBoneInternal(TempIndex);
		return TRUE;
	}
	BOOL32 ESkeleton::RemoveBoneElement(USHORT InBoneIndex, EString* OutBoneName)
	{
		if (Bones.Num() <= 0)
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Try to removing bone from empty skeleton."));
			return FALSE;
		}
#if (defined(ENGINE_DEBUG_MODE) || defined(ENGINE_DEVELOP_MODE))
		if (InBoneIndex >= Bones.Num<USHORT>())
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Check error that index out of bones list."));
			return FALSE;
		}
#endif
		if (OutBoneName)
		{
			(*OutBoneName) = Bones[InBoneIndex].Name;
		}
		RemoveBoneInternal(InBoneIndex);
		return TRUE;
	}
	BOOL32 ESkeleton::GetBoneElement(const EString& InBoneName, const EBoneData*& OutBoneData) const
	{
		USHORT TempIndex = 0u;
		if (!BoneMapping.FindValue(InBoneName, TempIndex))
		{
#if (defined(ENGINE_DEBUG_MODE) || defined(ENGINE_DEVELOP_MODE))
			EString ErrorInfo("Try to getting not exist bone [");
			ErrorInfo = ErrorInfo + InBoneName + "] in skeleton [";
			ErrorInfo = ErrorInfo + SkeletonName + "].";
			PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
#endif
			return FALSE;
		}
		return (GetBoneElement(TempIndex, OutBoneData));
	}
	BOOL32 ESkeleton::GetBoneElement(USHORT InBoneIndex, const EBoneData*& OutBoneData) const
	{
		if (Bones.Num() <= 0)
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Try to removing bone from empty skeleton."));
			return FALSE;
		}
#if (defined(ENGINE_DEBUG_MODE) || defined(ENGINE_DEVELOP_MODE))
		if (InBoneIndex >= Bones.Num<USHORT>())
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Check error that index out of bones list."));
			return FALSE;
		}
#endif
		OutBoneData = static_cast<const EBoneData*>(&(Bones[InBoneIndex]));
		return TRUE;
	}
	void ESkeleton::RemoveBoneInternal(USHORT InBoneIndex)
	{
		RecursionRemoveBone(this->Bones, InBoneIndex);
	}

	ESkeletonRenderResource::ESkeletonRenderResource()
		: BoneNum(0u)
	{
	}
	ESkeletonRenderResource::ESkeletonRenderResource(ESkeletonRenderResource&& InOutOther) noexcept
	{
		MoveRenderResourcesInternal(InOutOther);
	}
	ESkeletonRenderResource& ESkeletonRenderResource::operator=(ESkeletonRenderResource&& InOutOther) noexcept
	{
		if ((&InOutOther) != this)
		{
			ReleaseGPU(RRenderResourceManager::GetReleaseDevice());
			MoveRenderResourcesInternal(InOutOther);
		}
		return (*this);
	}
	void ESkeletonRenderResource::MoveRenderResourcesInternal(ESkeletonRenderResource& InOutOther) noexcept
	{
		// The handles are transferred, not shared: emptying the source leaves its destructor
		// nothing to hand back.
		BoneNum = InOutOther.BoneNum;
		InOutOther.BoneNum = 0u;
		for (UINT32 ResourceIndex = 0u, ResourceNum = ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT; ResourceIndex < ResourceNum; ResourceIndex++)
		{
			RenderResource[ResourceIndex] = InOutOther.RenderResource[ResourceIndex];
			InOutOther.RenderResource[ResourceIndex].Buffer = nullptr;
		}
	}
	ESkeletonRenderResource::~ESkeletonRenderResource()
	{
		// The proxy that owns this resource is deleted on the render thread, while the device
		// is still alive, so the bones buffers are handed back here rather than leaked.
		ReleaseGPU(RRenderResourceManager::GetReleaseDevice());
	}
	void ESkeletonRenderResource::SetBoneNum(const UINT32 InBoneNum)
	{
		if (BoneNum != InBoneNum)
		{
			BoneNum = InBoneNum;
			{
#if ENGINE_EDITOR_ONLY
				BOOL32 Result =
#endif
					InitRenderResource();
#if ENGINE_EDITOR_ONLY
				PE_CHECK((ENGINE_ASSET_ERROR), ("New skeleton render resource create failed."), (Result));
#endif
			}
		}
	}
	UINT32 ESkeletonRenderResource::GetBoneNum() const
	{
		return BoneNum;
	}
	const RRHIStructuredBuffer& ESkeletonRenderResource::GetRenderResource(ESkeletonRenderResourceType InType) const
	{
		Check(((InType >= ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX) && (InType < ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT)), (ENGINE_ASSET_ERROR));
		return (RenderResource[InType]);
	}
	void ESkeletonRenderResource::UpdateRenderResource(const TArray<Matrix4x4>& InMatrices)
	{
		const UINT32 InMatrixNum = InMatrices.Num<UINT32>();
#if ENGINE_EDITOR_ONLY
		if ((InMatrixNum > 0u) && (InMatrixNum <= RCommonSettings::RENDER_MESH_BONE_NUM_MAX))
#endif
		{
			Check((IsRenderResourceValid()), (ENGINE_ASSET_ERROR));
			Check((BoneNum == InMatrices.Num<UINT32>()), (ENGINE_ASSET_ERROR));
			Matrix4x4* NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT];
			NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX] = new Matrix4x4[InMatrixNum];
			const UINT32 MatrixSize = sizeof(Matrix4x4) * InMatrixNum;
			::memcpy_s(NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX], MatrixSize, InMatrices.GetData(), MatrixSize);
			NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_INVERSE_TRANSPOSE_MATRIX] = new Matrix4x4[InMatrixNum];
			for (UINT32 i = 0u; i < InMatrixNum; i++)
			{
				(NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_INVERSE_TRANSPOSE_MATRIX])[i] = TranslateUploadMatrixType((NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX])[i].Inverse());
				(NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX])[i] = TranslateUploadTransposeMatrixType((NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX])[i]);
			}
			IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
			for (UINT32 i = 0u, n = ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT; i < n; i++)
			{
				RenderResource[i].Upload(RenderDevice, NewMatrices[i], MatrixSize, 0u);
			}
			delete[](NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX]);
			delete[](NewMatrices[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_INVERSE_TRANSPOSE_MATRIX]);
		}
	}
	BOOL32 ESkeletonRenderResource::IsRenderResourceValid() const noexcept
	{
		BOOL32 Result = (BoneNum > 0u) && (BoneNum <= RCommonSettings::RENDER_MESH_BONE_NUM_MAX);
		if (Result)
		{
			for (UINT32 i = 0u, n = ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT; i < n; i++)
			{
				Result = Result && (RenderResource[i].IsRenderResourceValid());
			}
		}
		return Result;
	}
	BOOL32 ESkeletonRenderResource::InitRenderResource() noexcept
	{
		IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
		for (UINT32 ResourceIndex = 0u, ResourceNum = ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT; ResourceIndex < ResourceNum; ResourceIndex++)
		{
			if (RenderResource[ResourceIndex].IsRenderResourceValid())
			{
				RenderResource[ResourceIndex].ReleaseGPU(RenderDevice);
			}
		}
		if ((BoneNum == 0u) || (BoneNum > RCommonSettings::RENDER_MESH_BONE_NUM_MAX))
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Skeleton asset init render resource failed(bone num error)."));
			return FALSE;
		}
		const UINT32 SkeletonBoneNum = BoneNum;
		const UINT32 SkeletonMatrixSize = sizeof(Matrix4x4) * SkeletonBoneNum;
		Matrix4x4* SkeletonMatrices = new Matrix4x4[SkeletonBoneNum];
		{
			for (UINT32 j = 0u; j < SkeletonBoneNum; j++)
			{
				SkeletonMatrices[j] = Matrix4x4::Identity();
			}
		}
		// The element stride together with the structured misc flag is what makes this a
		// structured resource on either back-end, so both ride in the buffer description
		// instead of in a back-end specific create call.
		const RBufferDesc SkeletonBufferDesc(SkeletonMatrixSize
			, RBindFlagType::BIND_SHADER_RESOURCE
			, sizeof(Matrix4x4)
			, RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED);
		const RRHISubresourceData SkeletonSubresourceData(
			reinterpret_cast<const UINT8*>(SkeletonMatrices), SkeletonMatrixSize, 0u, 0u);
		for (UINT32 i = 0u, n = ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT; i < n; i++)
		{
			if (!(RenderResource[i].Create(RenderDevice, SkeletonBufferDesc, &SkeletonSubresourceData)))
			{
#if ENGINE_EDITOR_ONLY
				EString ErrorInfo("Create skeleton resource bones buffer [num = ");
				ErrorInfo += ToString(SkeletonBoneNum);
				ErrorInfo += "] failed.";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
#endif
				delete[]SkeletonMatrices;
				return FALSE;
			}
		}
		delete[]SkeletonMatrices;
		return TRUE;
	}
	void ESkeletonRenderResource::ReleaseGPU(IRRHIDevice* InDevice) noexcept
	{
		BoneNum = 0u;
		for (UINT32 ResourceIndex = 0u, ResourceNum = ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_COUNT; ResourceIndex < ResourceNum; ResourceIndex++)
		{
			RenderResource[ResourceIndex].ReleaseGPU(InDevice);
		}
	}

	ESkeletonBoneMemoryPool::ESkeletonBoneMemoryPool(const ESkeleton* InRawSkeletonPtr)
		: RawSkeletonPtr(InRawSkeletonPtr), SkeletonRootTransform(EBoneTransform::Identity())
	{
		GenerateFromSkeleton(InRawSkeletonPtr);
	}
	ESkeletonBoneMemoryPool::ESkeletonBoneMemoryPool()
		: RawSkeletonPtr(nullptr), SkeletonRootTransform(EBoneTransform::Identity())
	{
	}
	ESkeletonBoneMemoryPool::ESkeletonBoneMemoryPool(const ESkeletonBoneMemoryPool& Other)
		: RawSkeletonPtr(Other.RawSkeletonPtr)
		, SkeletonRootTransform(Other.SkeletonRootTransform)
		, BoneRelativeTransforms(Other.BoneRelativeTransforms)
		, BoneToRootTransforms(Other.BoneToRootTransforms)
	{
	}
	ESkeletonBoneMemoryPool::~ESkeletonBoneMemoryPool()
	{
	}
	ESkeletonBoneMemoryPool& ESkeletonBoneMemoryPool::operator=(const ESkeletonBoneMemoryPool& Other)
	{
		if (BoneRelativeTransforms.Num() > 0)
		{
			BoneRelativeTransforms.Empty();
		}
		if (BoneToRootTransforms.Num() > 0)
		{
			BoneToRootTransforms.Empty();
		}
		RawSkeletonPtr			= Other.RawSkeletonPtr;
		BoneRelativeTransforms	= Other.BoneRelativeTransforms;
		BoneToRootTransforms	= Other.BoneToRootTransforms;
		return (*this);
	}
	BOOL32 ESkeletonBoneMemoryPool::IsValid() const
	{
		return ((!!RawSkeletonPtr) && (BoneRelativeTransforms.Num() > 0) && (BoneRelativeTransforms.Num() == BoneToRootTransforms.Num()));
	}
	void ESkeletonBoneMemoryPool::GenerateFromSkeleton(const ESkeleton* InRawSkeletonPtr)
	{
		if (BoneRelativeTransforms.Num() > 0)
		{
			BoneRelativeTransforms.Empty();
		}
		if (BoneToRootTransforms.Num() > 0)
		{
			BoneToRootTransforms.Empty();
		}
		RawSkeletonPtr = InRawSkeletonPtr;
		if (!!RawSkeletonPtr)
		{
			// Referenced by the Check below only, which compiles to nothing in Shipping.
			[[maybe_unused]] const TMap<EString, USHORT>& BoneMappings = RawSkeletonPtr->GetBoneMapping();
			const ESkeleton::EBonePart& BonePart = RawSkeletonPtr->GetBonePart();
			Check(((BoneMappings.Num() > 0) && (BoneMappings.Num() == BonePart.Num())));
			const INT32 BoneNum = BonePart.Num();
			BoneRelativeTransforms.SetNum(BoneNum);
			BoneToRootTransforms.SetNum(BoneNum);
			for (INT32 BoneIndex = 0u; BoneIndex < BoneNum; BoneIndex++)
			{
				BoneRelativeTransforms[BoneIndex].Position	= BonePart[BoneIndex].DefaultPosition;
				BoneRelativeTransforms[BoneIndex].Rotation	= BonePart[BoneIndex].DefaultRotation;
				BoneRelativeTransforms[BoneIndex].Scaling	= BonePart[BoneIndex].DefaultScaling;
			}
			RecursionToRootTransforms();
		}
	}
	void ESkeletonBoneMemoryPool::RecursionToRootTransforms()
	{
#if ENGINE_EDITOR_ONLY
		if (IsValid())
#endif
		{
			TArray<EBoneTransform>& UsedRelativeTransforms = BoneRelativeTransforms;
#if (SKELETON_USE_MATRIX_FOR_BONE_TO_ROOT)
			TArray<Matrix4x4>& UsedToRootTransforms = BoneToRootTransforms;
#else
			TArray<EBoneTransform>& UsedToRootTransforms = BoneToRootTransforms;
#endif
#if ENGINE_EDITOR_ONLY
			const INT32 UsedRelativeTransformNum = UsedRelativeTransforms.Num();
#endif
			BackwardRecursionBone(
				0,
#if (SKELETON_USE_MATRIX_FOR_BONE_TO_ROOT)
				SkeletonRootTransform.ToMatrix4x4(),
#else
				SkeletonRootTransform,
#endif
				[&UsedRelativeTransforms, &UsedToRootTransforms
#if ENGINE_EDITOR_ONLY
				, &UsedRelativeTransformNum
#endif
				](const EBoneData& InBoneData,
#if (SKELETON_USE_MATRIX_FOR_BONE_TO_ROOT)
					Matrix4x4& InBoneMatrix
#else
					EBoneTransform& InBoneTransform
#endif
#if (SKELETON_USE_MATRIX_FOR_BONE_TO_ROOT)
				)->Matrix4x4
#else
				)->EBoneTransform
#endif
				{
					Check((InBoneData.Index >= 0));
#if ENGINE_EDITOR_ONLY
					Check((((INT32)(InBoneData.Index)) < UsedRelativeTransformNum));
#endif
#if (SKELETON_USE_MATRIX_FOR_BONE_TO_ROOT)
					const EBoneTransform& TempRelativeBoneTransform = UsedRelativeTransforms[InBoneData.Index];
					UsedToRootTransforms[InBoneData.Index] = TempRelativeBoneTransform.ToMatrix4x4().Transpose();
					UsedToRootTransforms[InBoneData.Index] = InBoneMatrix * UsedToRootTransforms[InBoneData.Index];
					return (UsedToRootTransforms[InBoneData.Index]);
#else
					const EBoneTransform& TempRelativeBoneTransform = UsedRelativeTransforms[InBoneData.Index];
					UsedToRootTransforms[InBoneData.Index] = TempRelativeBoneTransform;
					UsedToRootTransforms[InBoneData.Index].Position += InBoneTransform.Position;
					UsedToRootTransforms[InBoneData.Index].Rotation = (TempRelativeBoneTransform.Rotation) * (InBoneTransform.Rotation);
					UsedToRootTransforms[InBoneData.Index].Scaling *= InBoneTransform.Scaling;
					return (UsedToRootTransforms[InBoneData.Index]);
#endif
				},
				[](const EBoneData& InBoneData,
#if (SKELETON_USE_MATRIX_FOR_BONE_TO_ROOT)
					const Matrix4x4& InMatrix
#else
					const EBoneTransform& InMatrix
#endif
					)->BOOL32
				{
					return TRUE;
				});
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Skeleton [");
			ErrorInfo = ErrorInfo + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] could not do [RecursionToRootTransforms()].";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}
	const ESkeleton* ESkeletonBoneMemoryPool::GetRawSkeleton() const
	{
		return RawSkeletonPtr;
	}
	const EBoneTransform& ESkeletonBoneMemoryPool::GetRootTransform() const
	{
		return SkeletonRootTransform;
	}
	const TArray<EBoneTransform>& ESkeletonBoneMemoryPool::GetBoneRelativeTransforms() const
	{
		return BoneRelativeTransforms;
	}
	TArray<EBoneTransform>& ESkeletonBoneMemoryPool::GetBoneRelativeTransforms()
	{
		return BoneRelativeTransforms;
	}
#if (SKELETON_USE_MATRIX_FOR_BONE_TO_ROOT)
	const TArray<Matrix4x4>& ESkeletonBoneMemoryPool::GetBoneToRootTransforms() const
	{
		return BoneToRootTransforms;
	}
	TArray<Matrix4x4>& ESkeletonBoneMemoryPool::GetBoneToRootTransforms()
	{
		return BoneToRootTransforms;
	}
	const Matrix4x4& ESkeletonBoneMemoryPool::GetBoneToRootTransform(const EString& InBoneName) const
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			return (BoneToRootTransforms[BoneIndex]);
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
	}
		return (Matrix4x4::Identity());
#endif
	}
#else
	const TArray<EBoneTransform>& ESkeletonBoneMemoryPool::GetBoneToRootTransforms() const
	{
		return BoneToRootTransforms;
	}
	TArray<EBoneTransform>& ESkeletonBoneMemoryPool::GetBoneToRootTransforms()
	{
		return BoneToRootTransforms;
	}
	const EBoneTransform& ESkeletonBoneMemoryPool::GetBoneToRootTransform(const EString& InBoneName) const
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#endif
		{
			return (BoneToRootTransforms[BoneIndex]);
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
		return (EBoneTransform::Identity());
#endif
	}
#endif
	const EBoneTransform& ESkeletonBoneMemoryPool::GetBoneRelativeTransform(const EString& InBoneName) const
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			return (BoneRelativeTransforms[BoneIndex]);
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
		return (EBoneTransform::Identity());
#endif
	}
	void ESkeletonBoneMemoryPool::SetRootTransform(const Vector3& InPosition, const Quaternion& InRotation, const Vector3& InScaling)
	{
		SkeletonRootTransform.Position = InPosition;
		SkeletonRootTransform.Rotation = InRotation;
		SkeletonRootTransform.Scaling = InScaling;
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativePosition(const EString& InBoneName, const Vector3& InPosition)
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			BoneRelativeTransforms[BoneIndex].Position = InPosition;
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativeRotation(const EString& InBoneName, const Quaternion& InRotation)
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			BoneRelativeTransforms[BoneIndex].Rotation = InRotation;
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativeScaling(const EString& InBoneName, const Vector3& InScaling)
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			BoneRelativeTransforms[BoneIndex].Scaling = InScaling;
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativeTransform(const EString& InBoneName, const Vector3& InPosition, const Quaternion& InRotation)
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			BoneRelativeTransforms[BoneIndex].Position = InPosition;
			BoneRelativeTransforms[BoneIndex].Rotation = InRotation;
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativeTransform(const EString& InBoneName, const Vector3& InPosition, const Vector3& InScaling)
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			BoneRelativeTransforms[BoneIndex].Position = InPosition;
			BoneRelativeTransforms[BoneIndex].Scaling = InScaling;
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativeTransform(const EString& InBoneName, const Quaternion& InRotation, const Vector3& InScaling)
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			BoneRelativeTransforms[BoneIndex].Rotation = InRotation;
			BoneRelativeTransforms[BoneIndex].Scaling = InScaling;
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativeTransform(const EString& InBoneName, const EBoneTransform& InBoneTransform)
	{
		CheckSlow(IsValid());
#if ENGINE_EDITOR_ONLY
		if (const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName)); BoneIndex < BoneRelativeTransforms.Num())
#else
		const INT32 BoneIndex = (INT32)(RawSkeletonPtr->GetBoneIndex(InBoneName));
#endif
		{
			BoneRelativeTransforms[BoneIndex] = InBoneTransform;
		}
#if ENGINE_EDITOR_ONLY
		else
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
	}

	ESkeletonAsset::ESkeletonAsset(const EString& InAssetPath, const EString& InAssetName
#if ENGINE_EDITOR_ONLY
		, const EString& InDebugName
#endif
	) : TBaseAsset<ESkeleton>(InAssetPath, InAssetName
#if ENGINE_EDITOR_ONLY
		, InDebugName
#endif
	)
	{

	}
	ESkeletonAsset::~ESkeletonAsset()
	{
	}
	BOOL32 ESkeletonAsset::InitResource()
	{
		// Skeleton resource do not need to initialize.
		if (IsInitialized())
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorInfo = EString("Skeleton name=[") + GetAssetName() + "] path = [" + GetAssetPath() + "] has been Initialized.";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
			}
#endif
			return TRUE;
		}
		bIsInitialized = TRUE;
		return TRUE;
	}

	ESkeletonAssetManager::ESkeletonAssetManager()
	{
#if ENGINE_EDITOR_ONLY
		DebugName = ENGINE_SKELETON_ASSET_MANAGER_NAME;
#endif
	}
	ESkeletonAssetManager::~ESkeletonAssetManager()
	{
	}
	void ESkeletonAssetManager::Initialize()
	{

	}
	void ESkeletonAssetManager::ShutDown()
	{
		ReleaseAllAssets();
	}
	void ESkeletonAssetManager::Uninit()
	{
		ReleaseAllAssets();
	}
	void ESkeletonAssetManager::ReleaseAllAssets()
	{
		ClearSkeletons();
	}
#if ENGINE_EDITOR_ONLY
	BOOL32 ESkeletonAssetManager::ImportSkeleton(const EString& InAssetName, const EString& InImportFullPathName, const EString& InSavePath)
	{
		EString TempFullPathName(InSavePath);
		TempFullPathName = TempFullPathName + InAssetName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if ((InImportFullPathName.Length() < 3u) || (TempFullPathName.Length() < 10u))
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Error file path for skeleton importer (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		EString ImportPathName; EString ImportFileType;
		if (!(SplitByLastSign('.', InImportFullPathName, ImportPathName, ImportFileType)))
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Error file path for skeleton importer (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		//TODO Check import type(like fbx, ab...).
		if (ImportPathName.Length() <= 3u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Error file path for skeleton importer (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		EString UsedSkeletonName;
		if (InAssetName.Length() < 2u)
		{
			UsedSkeletonName = EEngineSettings::ENGINE_DEFAULT_NAME;
		}
		else
		{
			UsedSkeletonName = InAssetName;
		}
		ESkeleton AssimpSkeleton(UsedSkeletonName);
		CAssimpManager* AssimpManager = CAssimpManager::GetManagerSingleton();
		if ((AssimpManager->ReadSkeletonFile(InImportFullPathName, AssimpSkeleton)) != (CAssimpManager::CReadFileStateType::ASSIMP_READ_FILE_STATE_SUCCEED))
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Assimp importer can not load skeleton file from path (import file path : ");
				ErrorData = ErrorData + InImportFullPathName + ", save assset path : " + TempFullPathName + ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		if (!(SaveSkeletonResource(InSavePath, InAssetName, (&(AssimpSkeleton)))))
		{
			return FALSE;
		}
		return TRUE;
	}
#endif
	BOOL32 ESkeletonAssetManager::LoadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName, const ESkeletonAsset*& OutSkeletonAsset, const BOOL32 bTryLoad)
	{
		EString TempFullPathName(InLoadPath);
		TempFullPathName = TempFullPathName + InLoadName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		ESkeletonAsset* ResultSkeletonAsset = SkeletonAssetDataManager.Find(TempFullPathName);
		if (ResultSkeletonAsset)
		{
			OutSkeletonAsset = ResultSkeletonAsset;
			return TRUE;
		}
		ResultSkeletonAsset = LoadSkeletonAsset(InLoadPath, InLoadName, bTryLoad);
		if (!ResultSkeletonAsset)
		{
			return FALSE;
		}
		if (!ResultSkeletonAsset->InitResource())
		{
			delete ResultSkeletonAsset;
			return FALSE;
		}
		if (SkeletonAssetDataManager.Add(TempFullPathName, ResultSkeletonAsset, TRUE) == 0u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorInfo = EString("Skeleton asset path = [") + TempFullPathName + "] add into manager list failed.";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
			}
#endif
			delete ResultSkeletonAsset;
			return FALSE;
		}
		OutSkeletonAsset = ResultSkeletonAsset;
		return TRUE;
	}
	BOOL32 ESkeletonAssetManager::RequireLoadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAsset*& OutSkeletonAsset, const FAssetImportSource* InImportSource, EAssetLoadCompleteType InOnLoadComplete)
	{
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		if (ESkeletonAsset* LoadedAsset = SkeletonAssetDataManager.Find(FullPathName))
		{
			OutSkeletonAsset = LoadedAsset;
			return TRUE;
		}
		OutSkeletonAsset = nullptr;
		// The import source is copied into the request: a request outlives the frame that made it,
		// so it may not read the caller's strings.
		FAssetImportSource ImportSource;
		if (InImportSource)
		{
			ImportSource = *InImportSource;
		}
		EAssetLoadManager::GetManagerSingleton()->RequestLoad(
			MakeAssetLoadRequestKey(PE_TEXT("Skeleton"), FullPathName),
			[InLoadPath, InLoadName, ImportSource]() -> BOOL32
			{
				const ESkeletonAsset* LoadedAsset = nullptr;
				if (ImportSource.IsValid())
				{
					// The editor form: load, and when the PAsset is not on disk yet, import from the
					// raw source and load again. Both halves run here, on the load thread.
					TryLoadSkeleton(InLoadPath, InLoadName, LoadedAsset, &ImportSource.ImportPath
						, &ImportSource.ImportName, &ImportSource.ImportFileType);
				}
				else
				{
					ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(InLoadPath, InLoadName, LoadedAsset, TRUE);
				}
				return ((LoadedAsset != nullptr) ? TRUE : FALSE);
			},
			static_cast<EAssetLoadCompleteType&&>(InOnLoadComplete));
		return FALSE;
	}
	void ESkeletonAssetManager::ClearSkeletons()
	{
		SkeletonAssetDataManager.Clear();
	}
	ESkeletonAsset* ESkeletonAssetManager::LoadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad)
	{
		ESkeletonAsset* NewSkeletonAsset = nullptr;
		ESkeleton* LoadedSkeletonResource = LoadSkeletonResource(InLoadPath, InLoadName, bTryLoad);
		if ((!LoadedSkeletonResource) || (!(LoadedSkeletonResource->IsResourceValid())))
		{
			return NewSkeletonAsset;
		}

		NewSkeletonAsset = new ESkeletonAsset(InLoadPath, InLoadName
#if ENGINE_EDITOR_ONLY
			, InLoadName
#endif
		);
		if (!(NewSkeletonAsset->StorageResourceInternal(
			[LoadedSkeletonResource]()->ESkeleton*
			{
				return LoadedSkeletonResource;
			})))
		{
			//TODO
			delete NewSkeletonAsset;
			NewSkeletonAsset = nullptr;
			return NewSkeletonAsset;
		}
		return NewSkeletonAsset;
	}
	BOOL32 ESkeletonAssetManager::SaveSkeletonAsset(const EString& InSavePath, const EString& InSaveName, const ESkeletonAsset* InSkeletonAsset)
	{
		EString TempFullPathName(InSavePath);
		TempFullPathName = TempFullPathName + InSaveName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if (TempFullPathName.Length() < 10u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Save skeleton asset path name check failed (save file path : ");
				ErrorData += InSavePath;
				ErrorData += ", save file name : ";
				ErrorData += InSaveName;
				ErrorData += ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		if (!InSkeletonAsset)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Save skeleton asset failed (save file path : ");
				ErrorData += TempFullPathName;
				ErrorData += ") this asset is null.";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		const ESkeleton* SavedSkeletonResource = InSkeletonAsset->GetStoragedResource();
		if ((!SavedSkeletonResource) || (!(SavedSkeletonResource->IsResourceValid())))
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Save skeleton asset failed (save file path : ");
				ErrorData += TempFullPathName;
				ErrorData += ", skeleton asset name : ";
				ErrorData += (POBJ_DEBUGNAME_GET(InSkeletonAsset));
				ErrorData += ") this asset is not contain valid skeleton resource.";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}
		return (SaveSkeletonResource(InSavePath, InSaveName, SavedSkeletonResource));
	}
	ESkeleton* ESkeletonAssetManager::LoadSkeletonResource(const EString& InLoadPath, const EString& InLoadName, const BOOL32 bTryLoad)
	{
		EString TempFullPathName(InLoadPath);
		TempFullPathName = TempFullPathName + InLoadName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if (TempFullPathName.Length() < 10u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Load skeleton asset path name check failed (load file path : ");
				ErrorData += InLoadPath;
				ErrorData += ", load file name : ";
				ErrorData += InLoadName;
				ErrorData += ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return nullptr;
		}
		ESkeleton* LoadedSkeletonResource = nullptr;
		void* ReadFileMem = nullptr; ULONG ReadFileSize = 0u;
		if (!EFileHelper::ReadFileAsBinary(TempFullPathName, ReadFileMem, ReadFileSize))
		{
			if (ReadFileMem)
			{
				delete[]ReadFileMem;
			}
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Load skeleton asset failed (load file path : ");
				ErrorData += TempFullPathName;
				ErrorData += ").";
				if (bTryLoad) { PE_LOG_WARN(ErrorData); }
				else          { PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData)); }
			}
#endif
			return LoadedSkeletonResource;
		}

		const void* RstMemPtr = ReadFileMem;
		LONGLONG RstMemSize = static_cast<LONGLONG>(ReadFileSize);

#define LOAD_ASSET_MEMORY(__MemType, __MemSize, __OutputValue) \
		__MemType __OutputValue;\
		{\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check load skeleton asset [rest memory size] failed."), (RstMemSize >= (__MemSize)));\
			const __MemType* TempPtr = (const __MemType*)RstMemPtr;\
			(__OutputValue) = TempPtr[0];\
			RstMemPtr = &(TempPtr[1]);\
			RstMemSize -= (__MemSize);\
		}\

#define LOAD_ASSET_STRING_MEMORY(__LengthMax, __OutputEString) \
		EString __OutputEString;\
		{\
			const UINT32 StrStride = sizeof(CHAR) * (__LengthMax);\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check load skeleton asset [rest memory size] failed."), (RstMemSize >= StrStride));\
			const CHAR* TempPtr = (const CHAR*)RstMemPtr;\
			CHAR StrValues[(__LengthMax)];\
			::memcpy_s(StrValues, StrStride, TempPtr, StrStride);\
			(__OutputEString) = StrValues;\
			RstMemPtr = &(TempPtr[(__LengthMax)]);\
			RstMemSize -= StrStride;\
		}\

#define LOAD_ASSET_PTR_MEMORY(__ElementStride, __ElementNum, __PtrType, __OutputPtr) \
		__PtrType* __OutputPtr = nullptr;\
		{\
			const UINT32 MemSize = (__ElementStride) * (__ElementNum);\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check load skeleton asset [rest memory size] failed."), (RstMemSize >= MemSize));\
			void* NewPtr = new BYTE[MemSize];\
			const BYTE* TempPtr = (const BYTE*)RstMemPtr;\
			::memcpy_s(NewPtr, MemSize, TempPtr, MemSize);\
			(__OutputPtr) = (__PtrType*)NewPtr;\
			RstMemPtr = &(TempPtr[MemSize]);\
			RstMemSize -= MemSize;\
		}\

		{
			{
				LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempAssetType);
				EAssetType AssetType = static_cast<EAssetType>(TempAssetType);
				if (AssetType != EAssetType::ASSET_TYPE_SKELETON)
				{
#if ENGINE_EDITOR_ONLY
					{
						EString ErrorData("Load skeleton asset failed (load file path : ");
						ErrorData += TempFullPathName;
						ErrorData += ") this asset is not skeleton type.";
						PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
					}
#endif
					delete[]ReadFileMem;
					return LoadedSkeletonResource;
				}
			}
			{
				LOAD_ASSET_MEMORY(UINT32, sizeof(UINT32), TempSkeletonType);
				//ESkeletonType SkeletonType = static_cast<ESkeletonType>(TempSkeletonType);
				if ((TempSkeletonType == ESkeletonType::SKELETON_TYPE_UNKNOWN) || (TempSkeletonType >= ESkeletonType::SKELETON_TYPE_COUNT))
				{
#if ENGINE_EDITOR_ONLY
					{
						EString ErrorData("Load skeleton asset failed (load file path : ");
						ErrorData += TempFullPathName;
						ErrorData += ") this asset is not skeleton type.";
						PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
					}
#endif
					delete[]ReadFileMem;
					return LoadedSkeletonResource;
				}
			}
			{
				LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_SKELETON_NAME_LENGTH_MAX, TempSkeletonName);
				LoadedSkeletonResource = new ESkeleton(TempSkeletonName);
			}
			{
				LOAD_ASSET_MEMORY(USHORT, sizeof(USHORT), TempBoneNum);

				ESkeleton::EBonePart&	BonePart	= LoadedSkeletonResource->Bones;
				TMap<EString, USHORT>&	BoneMapping	= LoadedSkeletonResource->BoneMapping;

				for (SHORT i = 0u, n = static_cast<SHORT>(TempBoneNum); i < n; i++)
				{
					LOAD_ASSET_MEMORY(SHORT, sizeof(SHORT), TempIndex);
					LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX, TempBoneName);
					LOAD_ASSET_MEMORY(Vector3, sizeof(Vector3), TempDefaultPosition);
					LOAD_ASSET_MEMORY(Quaternion, sizeof(Quaternion), TempDefaultRotation);
					LOAD_ASSET_MEMORY(Vector3, sizeof(Vector3), TempDefaultScaling);
					LOAD_ASSET_MEMORY(SHORT, sizeof(SHORT), TempParentIndex);
					LOAD_ASSET_MEMORY(USHORT, sizeof(USHORT), TempChildrenNum);

					EBoneData& BoneData = BonePart.AddDefaultGetRef();

					for (USHORT ChildIndex = 0u; ChildIndex < TempChildrenNum; ChildIndex++)
					{
						LOAD_ASSET_MEMORY(SHORT, sizeof(SHORT), TempChildIndex);

						BoneData.Children.Add(TempChildIndex);
					}

					PE_CHECK((ENGINE_ASSET_ERROR), ("Check read skeleton resource's bone index failed"), (TempIndex == i));

					BoneData.Index				= TempIndex;
					BoneData.Name				= TempBoneName;
					BoneData.DefaultPosition	= TempDefaultPosition;
					BoneData.DefaultRotation	= TempDefaultRotation;
					BoneData.DefaultScaling		= TempDefaultScaling;
					BoneData.Parent				= TempParentIndex;
				}
				for (USHORT i = 0u; i < TempBoneNum; i++)
				{
					LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX, TempBoneName);
					LOAD_ASSET_MEMORY(USHORT, sizeof(USHORT), TempBoneIndex);

					BoneMapping.Add(TempBoneName, TempBoneIndex);
				}
			}
			{
				// The constructor seeds the conventional groups; the file is authoritative
				// once it contains slot data.
				LOAD_ASSET_MEMORY(USHORT, sizeof(USHORT), TempSlotGroupNum);
				TArray<ESkeletonSlotGroup>& SlotGroups = LoadedSkeletonResource->GetSlotGroups();
				SlotGroups.Empty();
				for (USHORT GroupIndex = 0u; GroupIndex < TempSlotGroupNum; GroupIndex++)
				{
					LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_SLOT_GROUP_NAME_LENGTH_MAX, TempSlotGroupName);
					LOAD_ASSET_MEMORY(USHORT, sizeof(USHORT), TempSlotNum);

					ESkeletonSlotGroup& Group = SlotGroups.AddDefaultGetRef();
					Group.Name = TempSlotGroupName;
					for (USHORT SlotIndex = 0u; SlotIndex < TempSlotNum; SlotIndex++)
					{
						LOAD_ASSET_STRING_MEMORY(EEngineSettings::ENGINE_ANIMATION_SLOT_NAME_LENGTH_MAX, TempSlotName);
						Group.SlotNames.Add(TempSlotName);
					}
				}
			}

			PE_CHECK((ENGINE_ASSET_ERROR), ("Check read skeleton resource rest memory already failed."), (RstMemSize == 0));
		}

#undef LOAD_ASSET_MEMORY
#undef LOAD_ASSET_STRING_MEMORY
#undef LOAD_ASSET_PTR_MEMORY

		delete[]ReadFileMem;
		if (!(LoadedSkeletonResource->IsResourceValid()))
		{
			delete LoadedSkeletonResource;
			LoadedSkeletonResource = nullptr;
		}
		return LoadedSkeletonResource;
	}
	BOOL32 ESkeletonAssetManager::SaveSkeletonResource(const EString& InSavePath, const EString& InSaveName, const ESkeleton* InSkeletonResource)
	{
		if ((!InSkeletonResource) || (!(InSkeletonResource->IsResourceValid())))
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Check skeleton resource error, skeleton resource is null."));
			return FALSE;
		}
		EString TempFullPathName(InSavePath);
		TempFullPathName = TempFullPathName + InSaveName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if (TempFullPathName.Length() < 10u)
		{
#if ENGINE_EDITOR_ONLY
			{
				EString ErrorData("Save skeleton asset path name check failed (save file path : ");
				ErrorData += InSavePath;
				ErrorData += ", save file name : ";
				ErrorData += InSaveName;
				ErrorData += ").";
				PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorData));
			}
#endif
			return FALSE;
		}

		auto CalculateSkeletonBytes = [](const ESkeleton* InSkeleton)->ULONG
		{
			ULONG Result = 0u;

			Result += sizeof(UINT32);		// EAssetType
			Result += sizeof(UINT32);		// ESkeletonType
			Result += sizeof(CHAR) * EEngineSettings::ENGINE_SKELETON_NAME_LENGTH_MAX;	// Skeleton name
			Result += sizeof(USHORT);		// Bone num and bone mapping

			const ESkeleton::EBonePart& BonePart = InSkeleton->GetBonePart();
			for (INT32 i = 0u, n = BonePart.Num(); i < n; i++)
			{
				const EBoneData& BoneData = BonePart[i];

				Result += sizeof(SHORT);		// Bone data index
				Result += sizeof(CHAR) * EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX;	// Bone data name
				Result += sizeof(Vector3);		// Bone data default position
				Result += sizeof(Quaternion);	// Bone data default rotation
				Result += sizeof(Vector3);		// Bone data default scaling
				Result += sizeof(SHORT);		// Bone data parent index
				Result += sizeof(USHORT);		// Bone data children num
				Result += sizeof(SHORT) * BoneData.Children.Num<UINT32>();	// Bone data children index
			}
			Result += (sizeof(CHAR) * EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX + sizeof(USHORT)) * BonePart.Num<UINT32>();	// Bone mapping datas

			const TArray<ESkeletonSlotGroup>& SlotGroups = InSkeleton->GetSlotGroups();
			Result += sizeof(USHORT);	// Slot group num
			for (INT32 GroupIndex = 0; GroupIndex < SlotGroups.Num(); GroupIndex++)
			{
				const ESkeletonSlotGroup& Group = SlotGroups[GroupIndex];
				Result += sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_SLOT_GROUP_NAME_LENGTH_MAX;	// Group name
				Result += sizeof(USHORT);																// Slot num
				Result += (sizeof(CHAR) * EEngineSettings::ENGINE_ANIMATION_SLOT_NAME_LENGTH_MAX) * Group.SlotNames.Num<UINT32>();	// Slot names
			}

			return Result;
		};

		const ULONG OutputMemSize = CalculateSkeletonBytes(InSkeletonResource);
		BYTE* OutputMem = new BYTE[OutputMemSize];

		void* RstMemPtr = OutputMem;
		LONGLONG RstMemSize = static_cast<LONGLONG>(OutputMemSize);

#define SAVE_ASSET_MEMORY(__Type, __Value) \
		{\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check save skeleton asset [rest memory size] failed."), (RstMemSize >= (sizeof(__Type))));\
			__Type* TempPtr = (__Type*)RstMemPtr;\
			TempPtr[0] = (__Value);\
			RstMemPtr = &(TempPtr[1]);\
			RstMemSize -= (sizeof(__Type));\
		}\

#define SAVE_ASSET_STRING_MEMORY(__EString, __LengthMax) \
		{\
			const UINT32 NameLengthMax = sizeof(CHAR) * (__LengthMax);\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check save skeleton asset [rest memory size] failed."), (RstMemSize >= NameLengthMax));\
			const EString& SavedName = (__EString);\
			const UINT32 NameLength = EMath::Clamp(static_cast<UINT32>(sizeof(CHAR) * (SavedName.Length() + 1u)), 0u, NameLengthMax);\
			CHAR* TempPtr = (CHAR*)RstMemPtr;\
			::memcpy_s(TempPtr, NameLengthMax, (*SavedName), NameLength);\
			RstMemPtr = &(TempPtr[(__LengthMax)]);\
			RstMemSize -= NameLengthMax;\
		}\

#define SAVE_ASSET_PTR_MEMORY(__ElementStride, __ElementNum, __Ptr) \
		{\
			const UINT32 MemSize = (__ElementStride) * (__ElementNum);\
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check save skeleton asset [rest memory size] failed."), (RstMemSize >= MemSize));\
			BYTE* TempPtr = (BYTE*)RstMemPtr;\
			::memcpy_s(TempPtr, MemSize, (__Ptr), MemSize);\
			RstMemPtr = &(TempPtr[MemSize]);\
			RstMemSize -= MemSize;\
		}\

		{
			SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(EAssetType::ASSET_TYPE_SKELETON));
			SAVE_ASSET_MEMORY(UINT32, static_cast<UINT32>(InSkeletonResource->GetSkeletonType()));
			SAVE_ASSET_STRING_MEMORY(InSkeletonResource->GetSkeletonName(), EEngineSettings::ENGINE_SKELETON_NAME_LENGTH_MAX);

			const ESkeleton::EBonePart&		BonePart	= InSkeletonResource->GetBonePart();
			const TMap<EString, USHORT>&	BoneMapping = InSkeletonResource->GetBoneMapping();
			const USHORT					BoneNum		= BonePart.Num<USHORT>();	// Skeleton bone num can not greater than 65535u.
			PE_CHECK((ENGINE_ASSET_ERROR), ("Check save skeleton asset bone num failed, bone mapping num is not match bone num."), ((BoneNum > 0u) && (BoneNum == (BoneMapping.Num<USHORT>()))));

			SAVE_ASSET_MEMORY(USHORT, BoneNum);

			for (USHORT i = 0u; i < BoneNum; i++)
			{
				const EBoneData& BondData = BonePart[i];

				SAVE_ASSET_MEMORY(SHORT, BondData.Index);
				SAVE_ASSET_STRING_MEMORY(BondData.Name, EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX);
				SAVE_ASSET_MEMORY(Vector3, BondData.DefaultPosition);
				SAVE_ASSET_MEMORY(Quaternion, BondData.DefaultRotation);
				SAVE_ASSET_MEMORY(Vector3, BondData.DefaultScaling);
				SAVE_ASSET_MEMORY(SHORT, BondData.Parent);

				const TArray<SHORT>& ChildrenDatas = BondData.Children;
				const USHORT ChildrenNum = ChildrenDatas.Num<USHORT>();

				SAVE_ASSET_MEMORY(USHORT, ChildrenNum);

				for (USHORT ChildIndex = 0u; ChildIndex < ChildrenNum; ChildIndex++)
				{
					SAVE_ASSET_MEMORY(SHORT, ChildrenDatas[ChildIndex]);
				}
			}
			for (TMap<EString, USHORT>::TConstIterator ItMapping = BoneMapping.Begin(); ItMapping != BoneMapping.End(); ItMapping++)
			{
				SAVE_ASSET_STRING_MEMORY(ItMapping->first, EEngineSettings::ENGINE_BONE_NAME_LENGTH_MAX);
				SAVE_ASSET_MEMORY(USHORT, ItMapping->second);
			}

			const TArray<ESkeletonSlotGroup>& SlotGroups = InSkeletonResource->GetSlotGroups();
			SAVE_ASSET_MEMORY(USHORT, static_cast<USHORT>(SlotGroups.Num()));
			for (INT32 GroupIndex = 0; GroupIndex < SlotGroups.Num(); GroupIndex++)
			{
				const ESkeletonSlotGroup& Group = SlotGroups[GroupIndex];
				SAVE_ASSET_STRING_MEMORY(Group.Name, EEngineSettings::ENGINE_ANIMATION_SLOT_GROUP_NAME_LENGTH_MAX);
				SAVE_ASSET_MEMORY(USHORT, static_cast<USHORT>(Group.SlotNames.Num()));
				for (INT32 SlotIndex = 0; SlotIndex < Group.SlotNames.Num(); SlotIndex++)
				{
					SAVE_ASSET_STRING_MEMORY(Group.SlotNames[SlotIndex], EEngineSettings::ENGINE_ANIMATION_SLOT_NAME_LENGTH_MAX);
				}
			}

			PE_CHECK((ENGINE_ASSET_ERROR), ("Check write skeleton resource rest memory already failed."), (RstMemSize == 0));
		}

#undef SAVE_ASSET_MEMORY
#undef SAVE_ASSET_STRING_MEMORY
#undef SAVE_ASSET_PTR_MEMORY

		if (EFileHelper::SaveBytesToFile(TempFullPathName, OutputMem, OutputMemSize))
		{
			delete[]OutputMem;
			return TRUE;
		}
		delete[]OutputMem;
		return FALSE;
	}

	void TryLoadSkeleton(const EString& InLoadPath, const EString& InLoadName, const ESkeletonAsset*& OutAsset, const EString* InImportPath, const EString* InImportName, const EString* InImportFileType)
	{
		ESkeletonAssetManager* SkeletonAssetManager = ESkeletonAssetManager::GetManagerSingleton();
		PE_CHECK((ENGINE_ASSET_ERROR), ("Check output skeleton asset pointer is initialized failed."), (!OutAsset));
		if (SkeletonAssetManager->LoadSkeletonAsset(InLoadPath, InLoadName, OutAsset, TRUE))
		{
			return;
		}
#if ENGINE_EDITOR_ONLY
		const BOOL32 bHasImport = (!!InImportPath) && (!!InImportName) && (!!InImportFileType);
		if (bHasImport)
		{
			PE_LOG_WARN(EString("Skeleton '") + InLoadName + "' not yet on disk; will attempt import.");
		}
		else
		{
			PE_FAILED((ENGINE_ASSET_ERROR), ("Load skeleton asset failed."));
		}
		if (bHasImport)
		{
			EString TempImportFullPath(*InImportPath);
			TempImportFullPath = TempImportFullPath + (*InImportName) + (".") + (*InImportFileType);
			BOOL32 Result = SkeletonAssetManager->ImportSkeleton(
				InLoadName,
				TempImportFullPath,
				InLoadPath);
			if (Result)
			{
				if (!(SkeletonAssetManager->LoadSkeletonAsset(InLoadPath, InLoadName, OutAsset)))
				{
					PE_FAILED((ENGINE_ASSET_ERROR), ("Try load skeleton asset failed."));
				}
			}
			else
			{
				PE_FAILED((ENGINE_ASSET_ERROR), ("Try import skeleton asset failed."));
			}
		}
#else
		PE_FAILED((ENGINE_ASSET_ERROR), ("Load skeleton asset failed."));
#endif
	}

};
