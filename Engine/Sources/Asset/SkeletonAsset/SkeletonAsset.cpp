#include "SkeletonAsset.h"
#include <Asset/AssetLoadManager.h>
#include <Asset/AssetSourceRegistry.h>
#include <Development/Profiler.h>
#include <RHI/IRRHIDevice.h>
#include <Main/MainManager.h>
#include <RenderResourceLifetime.h>
#include <Config/EngineConfig.h>
#include <RenderConfig/RenderConfig.h>
#if ENGINE_EDITOR_ONLY
#include <Development/EditorLogManager.h>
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

	/*
	* Normal matrix for a rigid/uniformly scaled bone: inverse-transpose of the upper-left 3x3.
	* Returns FALSE for non-uniform scale/shear or a singular linear part so the caller can use
	* the full 4x4 path (or fall back to identity).
	*/
	BOOL32 BuildSkeletalUniformNormalMatrix(const Matrix4x4& InMatrix, Matrix4x4& OutMatrix)
	{
		const Vector3 Row0(InMatrix._11, InMatrix._12, InMatrix._13);
		const Vector3 Row1(InMatrix._21, InMatrix._22, InMatrix._23);
		const Vector3 Row2(InMatrix._31, InMatrix._32, InMatrix._33);
		const FLOAT Len0 = Vector3::Dot(Row0, Row0);
		const FLOAT Len1 = Vector3::Dot(Row1, Row1);
		const FLOAT Len2 = Vector3::Dot(Row2, Row2);
		const FLOAT MaxLen = EMath::Max(Len0, EMath::Max(Len1, Len2));
		if ((!EMath::IsFinite(MaxLen)) || (MaxLen <= 1.0e-12f))
		{
			return FALSE;
		}
		const FLOAT Tolerance = MaxLen * 1.0e-4f;
		if ((EMath::Abs(Len0 - Len1) > Tolerance) || (EMath::Abs(Len1 - Len2) > Tolerance)
			|| (EMath::Abs(Vector3::Dot(Row0, Row1)) > Tolerance)
			|| (EMath::Abs(Vector3::Dot(Row0, Row2)) > Tolerance)
			|| (EMath::Abs(Vector3::Dot(Row1, Row2)) > Tolerance))
		{
			return FALSE;
		}

		const FLOAT M11 = InMatrix._11;
		const FLOAT M12 = InMatrix._12;
		const FLOAT M13 = InMatrix._13;
		const FLOAT M21 = InMatrix._21;
		const FLOAT M22 = InMatrix._22;
		const FLOAT M23 = InMatrix._23;
		const FLOAT M31 = InMatrix._31;
		const FLOAT M32 = InMatrix._32;
		const FLOAT M33 = InMatrix._33;
		const FLOAT Determinant = (M11 * ((M22 * M33) - (M23 * M32)))
			- (M12 * ((M21 * M33) - (M23 * M31)))
			+ (M13 * ((M21 * M32) - (M22 * M31)));
		if ((!EMath::IsFinite(Determinant)) || (EMath::Abs(Determinant) <= 1.0e-8f))
		{
			return FALSE;
		}
		const FLOAT InvDet = 1.0f / Determinant;
		// Algebraic inverse, then transposed for the normal matrix (row-vector convention).
		const FLOAT Inv11 = ((M22 * M33) - (M23 * M32)) * InvDet;
		const FLOAT Inv12 = ((M13 * M32) - (M12 * M33)) * InvDet;
		const FLOAT Inv13 = ((M12 * M23) - (M13 * M22)) * InvDet;
		const FLOAT Inv21 = ((M23 * M31) - (M21 * M33)) * InvDet;
		const FLOAT Inv22 = ((M11 * M33) - (M13 * M31)) * InvDet;
		const FLOAT Inv23 = ((M13 * M21) - (M11 * M23)) * InvDet;
		const FLOAT Inv31 = ((M21 * M32) - (M22 * M31)) * InvDet;
		const FLOAT Inv32 = ((M12 * M31) - (M11 * M32)) * InvDet;
		const FLOAT Inv33 = ((M11 * M22) - (M12 * M21)) * InvDet;
		OutMatrix = Matrix4x4::Identity();
		OutMatrix._11 = Inv11;
		OutMatrix._12 = Inv21;
		OutMatrix._13 = Inv31;
		OutMatrix._21 = Inv12;
		OutMatrix._22 = Inv22;
		OutMatrix._23 = Inv32;
		OutMatrix._31 = Inv13;
		OutMatrix._32 = Inv23;
		OutMatrix._33 = Inv33;
		return TRUE;
	}

	static void CompactRemoveBoneSubtree(ESkeleton::EBonePart& InOutDatas, TMap<EString, USHORT>& InOutMapping, USHORT InBoneIndex)
	{
		const INT32 BoneNum = InOutDatas.Num();
		if ((BoneNum <= 0) || (static_cast<INT32>(InBoneIndex) >= BoneNum))
		{
			return;
		}

		TArray<BOOL32> Removed;
		Removed.SetNum(BoneNum);
		for (INT32 Index = 0; Index < BoneNum; Index++)
		{
			Removed[Index] = FALSE;
		}

		TArray<INT32> Queue;
		Queue.Add(static_cast<INT32>(InBoneIndex));
		Removed[InBoneIndex] = TRUE;
		for (INT32 QueueIndex = 0; QueueIndex < Queue.Num(); QueueIndex++)
		{
			const INT32 Current = Queue[QueueIndex];
			const TArray<SHORT>& Children = InOutDatas[Current].Children;
			for (INT32 ChildIndex = 0; ChildIndex < Children.Num(); ChildIndex++)
			{
				const INT32 Child = static_cast<INT32>(Children[ChildIndex]);
				if ((Child >= 0) && (Child < BoneNum) && (!Removed[Child]))
				{
					Removed[Child] = TRUE;
					Queue.Add(Child);
				}
			}
		}

		TArray<SHORT> OldToNew;
		OldToNew.SetNum(BoneNum);
		INT32 NextIndex = 0;
		for (INT32 Index = 0; Index < BoneNum; Index++)
		{
			if (Removed[Index])
			{
				OldToNew[Index] = -1;
			}
			else
			{
				OldToNew[Index] = static_cast<SHORT>(NextIndex++);
			}
		}

		ESkeleton::EBonePart Compacted;
		Compacted.Reserve(NextIndex);
		InOutMapping.Empty();
		for (INT32 OldIndex = 0; OldIndex < BoneNum; OldIndex++)
		{
			if (Removed[OldIndex])
			{
				continue;
			}
			EBoneData Bone = InOutDatas[OldIndex];
			Bone.Index = OldToNew[OldIndex];
			Bone.Parent = ((Bone.Parent >= 0) && (Bone.Parent < BoneNum)) ? OldToNew[Bone.Parent] : -1;
			TArray<SHORT> NewChildren;
			for (INT32 ChildIndex = 0; ChildIndex < Bone.Children.Num(); ChildIndex++)
			{
				const INT32 OldChild = static_cast<INT32>(Bone.Children[ChildIndex]);
				if ((OldChild >= 0) && (OldChild < BoneNum) && (OldToNew[OldChild] >= 0))
				{
					NewChildren.Add(OldToNew[OldChild]);
				}
			}
			Bone.Children = NewChildren;
			Compacted.Add(Bone);
			InOutMapping.Add(Bone.Name, static_cast<USHORT>(Bone.Index));
		}
		InOutDatas = Compacted;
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
		// The miss path must be safe in every build. Shipping compiles out PE_CHECK/PE_FAILED,
		// so the previous editor-only guard dereferenced a null lookup result there.
		const USHORT* BoneIndex = BoneMapping.FindValueAsPtr(InBoneName);
		if (BoneIndex)
		{
			return (*BoneIndex);
		}
#if ENGINE_EDITOR_ONLY
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + SkeletonName + "] skeleton.";
			PE_FAILED((ENGINE_ASSET_ERROR), (*ErrorInfo));
		}
#endif
		return (static_cast<USHORT>(-1));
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
		CompactRemoveBoneSubtree(this->Bones, this->BoneMapping, InBoneIndex);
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
			UploadScratch[ResourceIndex] = EMemory::Move(InOutOther.UploadScratch[ResourceIndex]);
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
		UpdateRenderResource(InMatrices, nullptr, TRUE);
	}

	void ESkeletonRenderResource::UpdateRenderResource(const TArray<Matrix4x4>& InMatrices
		, const TArray<UINT8>* InActiveSlots, BOOL32 InIsRefreshInactive
		, const TArray<USHORT>* InFallbackSlotSources)
	{
		const UINT32 InMatrixNum = InMatrices.Num<UINT32>();
#if ENGINE_EDITOR_ONLY
		if ((InMatrixNum > 0u) && (InMatrixNum <= RCommonSettings::RENDER_MESH_BONE_NUM_MAX))
#endif
		{
			Check((IsRenderResourceValid()), (ENGINE_ASSET_ERROR));
			Check((BoneNum == InMatrices.Num<UINT32>()), (ENGINE_ASSET_ERROR));
			Check(((!InActiveSlots) || (InActiveSlots->Num<UINT32>() == BoneNum)), (ENGINE_ASSET_ERROR));
			const UINT32 MatrixSize = sizeof(Matrix4x4) * InMatrixNum;
			TArray<Matrix4x4>& UploadMatrices = UploadScratch[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX];
			TArray<Matrix4x4>& UploadInverseTranspose = UploadScratch[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_INVERSE_TRANSPOSE_MATRIX];
			// SetNum keeps the capacity the previous update allocated, so a steady state update
			// reuses both staging arrays instead of allocating per frame.
			UploadMatrices.SetNum(InMatrixNum);
			UploadInverseTranspose.SetNum(InMatrixNum);
			const UINT32 FallbackNum = ((InFallbackSlotSources) ? InFallbackSlotSources->Num<UINT32>() : 0u);
			auto IsFallbackSlot = [InFallbackSlotSources, FallbackNum](UINT32 InSlot) -> BOOL32
			{
				return (((InFallbackSlotSources) && (InSlot < FallbackNum)
					&& ((*InFallbackSlotSources)[InSlot] != 0xFFFFu)) ? TRUE : FALSE);
			};
			for (UINT32 i = 0u; i < InMatrixNum; i++)
			{
				const BOOL32 bActive = ((!InActiveSlots) || ((*InActiveSlots)[i] != 0u)) ? TRUE : FALSE;
				if ((bActive == FALSE) && (InIsRefreshInactive == FALSE))
				{
					continue;
				}
				if (IsFallbackSlot(i) != FALSE)
				{
					// Copied from the active ancestor after this pass; avoids inverting an
					// identical palette row.
					continue;
				}
				UploadMatrices[i] = InMatrices[i];
				Matrix4x4 InverseTranspose = Matrix4x4::Identity();
				if (BuildSkeletalUniformNormalMatrix(UploadMatrices[i], InverseTranspose) == FALSE)
				{
					Vector4 Determinant;
					const Matrix4x4 FullInverse = InverseMatrix4x4(UploadMatrices[i], &Determinant);
					if ((EMath::IsFinite(Determinant.x)) && (EMath::Abs(Determinant.x) > 1.0e-8f))
					{
						InverseTranspose = FullInverse;
					}
					// A singular bone keeps the identity normal matrix instead of NaNs.
				}
				UploadInverseTranspose[i] = TranslateUploadMatrixType(InverseTranspose);
				UploadMatrices[i] = TranslateUploadTransposeMatrixType(UploadMatrices[i]);
			}
			if ((InFallbackSlotSources) && (FallbackNum > 0u))
			{
				const UINT32 CopyNum = EMath::Min(InMatrixNum, FallbackNum);
				for (UINT32 i = 0u; i < CopyNum; i++)
				{
					const USHORT SourceSlot = (*InFallbackSlotSources)[i];
					if ((SourceSlot == 0xFFFFu) || (SourceSlot >= InMatrixNum))
					{
						continue;
					}
					UploadMatrices[i] = UploadMatrices[SourceSlot];
					UploadInverseTranspose[i] = UploadInverseTranspose[SourceSlot];
				}
			}
			IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
			RenderResource[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_MATRIX].Upload(
				RenderDevice, UploadMatrices.GetData(), MatrixSize, 0u);
			RenderResource[ESkeletonRenderResourceType::SKELETON_RENDER_RESOURCE_INVERSE_TRANSPOSE_MATRIX].Upload(
				RenderDevice, UploadInverseTranspose.GetData(), MatrixSize, 0u);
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
		, CompactLocalPose(Other.CompactLocalPose)
		, CompactBoneToRootTransforms(Other.CompactBoneToRootTransforms)
		, CompactParentIndices(Other.CompactParentIndices)
		, CompactToSkeletonIndices(Other.CompactToSkeletonIndices)
		, CompactBoneContainerVersion(Other.CompactBoneContainerVersion)
		, bDensePoseCurrent(Other.bDensePoseCurrent)
	{
	}
	ESkeletonBoneMemoryPool::~ESkeletonBoneMemoryPool()
	{
	}
	ESkeletonBoneMemoryPool& ESkeletonBoneMemoryPool::operator=(const ESkeletonBoneMemoryPool& Other)
	{
		RawSkeletonPtr			= Other.RawSkeletonPtr;
		SkeletonRootTransform	= Other.SkeletonRootTransform;
		BoneRelativeTransforms	= Other.BoneRelativeTransforms;
		BoneToRootTransforms	= Other.BoneToRootTransforms;
		CompactLocalPose		= Other.CompactLocalPose;
		CompactBoneToRootTransforms = Other.CompactBoneToRootTransforms;
		CompactParentIndices	= Other.CompactParentIndices;
		CompactToSkeletonIndices = Other.CompactToSkeletonIndices;
		CompactBoneContainerVersion = Other.CompactBoneContainerVersion;
		bDensePoseCurrent		= Other.bDensePoseCurrent;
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
		InvalidateCompactPose();
		bDensePoseCurrent = TRUE;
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
		RecurseDenseToRootTransforms();
	}
	void ESkeletonBoneMemoryPool::RecurseDenseToRootTransforms() const
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_BONE_TO_ROOT);
		if (!RawSkeletonPtr)
		{
			return;
		}
#if ENGINE_EDITOR_ONLY
		if (IsValid())
#endif
		{
			TArray<EBoneTransform>& UsedRelativeTransforms = BoneRelativeTransforms;
			TArray<Matrix4x4>& UsedToRootTransforms = BoneToRootTransforms;
			// The pool stores transposed world matrices (joint position in column 3). The seed
			// has to use the same convention; it was previously left untransposed, which was only
			// harmless while the component root transform stayed identity.
			const Matrix4x4 RootMatrix = SkeletonRootTransform.ToMatrix4x4().Transpose();
			auto EvaluateBone = [&UsedRelativeTransforms, &UsedToRootTransforms](const EBoneData& InBoneData
				, Matrix4x4& InBoneMatrix)->Matrix4x4
			{
				const INT32 BoneIndex = static_cast<INT32>(InBoneData.Index);
				// A corrupt or partially imported skeleton must not turn into an out-of-bounds
				// write in Shipping, where PE_CHECK/Check compile to nothing.
				if ((BoneIndex < 0) || (BoneIndex >= UsedRelativeTransforms.Num()) || (BoneIndex >= UsedToRootTransforms.Num()))
				{
					return InBoneMatrix;
				}
				const EBoneTransform& TempRelativeBoneTransform = UsedRelativeTransforms[BoneIndex];
				UsedToRootTransforms[BoneIndex] = TempRelativeBoneTransform.ToMatrix4x4().Transpose();
				UsedToRootTransforms[BoneIndex] = InBoneMatrix * UsedToRootTransforms[BoneIndex];
				return (UsedToRootTransforms[BoneIndex]);
			};
			auto ContinueBone = [](const EBoneData& InBoneData, const Matrix4x4& InBoneMatrix)->BOOL32
			{
				(void)InBoneData;
				(void)InBoneMatrix;
				return TRUE;
			};

			// Skeletons are allowed to have more than one root (an editor-authored rig, a prop
			// with several separate chains). Walking from index 0 alone silently left every other
			// root's chain at a stale matrix.
			const ESkeleton::EBonePart& Bones = RawSkeletonPtr->GetBonePart();
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				if ((Bones[BoneIndex].Index >= 0) && (Bones[BoneIndex].Parent < 0))
				{
					BackwardRecursionBone(static_cast<SHORT>(BoneIndex), RootMatrix, EvaluateBone, ContinueBone);
				}
			}
			bDensePoseCurrent = TRUE;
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
	BOOL32 ESkeletonBoneMemoryPool::ValidateCompactMapping(const TArray<INT32>& InCompactParents
		, const TArray<INT32>& InCompactToSkeleton, INT32 InBoneNum, UINT32 InContainerVersion) const
	{
		if ((!RawSkeletonPtr) || (InContainerVersion == 0u) || (InBoneNum <= 0)
			|| (InCompactParents.Num() != InBoneNum) || (InCompactToSkeleton.Num() != InBoneNum))
		{
			return FALSE;
		}
		const INT32 SkeletonBoneNum = RawSkeletonPtr->GetBoneCount();
		for (INT32 CompactIndex = 0; CompactIndex < InBoneNum; CompactIndex++)
		{
			const INT32 ParentIndex = InCompactParents[CompactIndex];
			const INT32 SkeletonIndex = InCompactToSkeleton[CompactIndex];
			if ((ParentIndex < -1) || (ParentIndex >= InBoneNum)
				|| (SkeletonIndex < 0) || (SkeletonIndex >= SkeletonBoneNum))
			{
				return FALSE;
			}
		}
		// A parent pointer can be in any skeleton order; catch cycles before writing matrices.
		CompactBuildState.SetNum(InBoneNum);
		for (INT32 Index = 0; Index < InBoneNum; Index++)
		{
			CompactBuildState[Index] = 0u;
		}
		for (INT32 Index = 0; Index < InBoneNum; Index++)
		{
			if (CompactBuildState[Index] == 2u)
			{
				continue;
			}
			CompactBuildChain.SetNum(0);
			INT32 Current = Index;
			while ((Current >= 0) && (CompactBuildState[Current] == 0u))
			{
				CompactBuildState[Current] = 1u;
				CompactBuildChain.Add(Current);
				Current = InCompactParents[Current];
			}
			if ((Current >= 0) && (CompactBuildState[Current] == 1u))
			{
				return FALSE;
			}
			for (INT32 ChainIndex = 0; ChainIndex < CompactBuildChain.Num(); ChainIndex++)
			{
				CompactBuildState[CompactBuildChain[ChainIndex]] = 2u;
			}
		}
		return TRUE;
	}

	void ESkeletonBoneMemoryPool::BuildCompactBoneToRootMatrices(const TArray<EBoneTransform>& InCompactLocalPose
		, const TArray<INT32>& InCompactParents)
	{
		const INT32 BoneNum = InCompactLocalPose.Num();
		CompactBoneToRootTransforms.SetNum(BoneNum);
		CompactBuildState.SetNum(BoneNum);
		for (INT32 Index = 0; Index < BoneNum; Index++)
		{
			CompactBuildState[Index] = 0u;
		}
		const Matrix4x4 RootMatrix = SkeletonRootTransform.ToMatrix4x4().Transpose();
		for (INT32 Index = 0; Index < BoneNum; Index++)
		{
			if (CompactBuildState[Index] == 2u)
			{
				continue;
			}
			CompactBuildChain.SetNum(0);
			INT32 Current = Index;
			while ((Current >= 0) && (CompactBuildState[Current] == 0u))
			{
				CompactBuildState[Current] = 1u;
				CompactBuildChain.Add(Current);
				Current = InCompactParents[Current];
			}
			Matrix4x4 ParentMatrix = ((Current >= 0) ? CompactBoneToRootTransforms[Current] : RootMatrix);
			for (INT32 ChainIndex = CompactBuildChain.Num() - 1; ChainIndex >= 0; ChainIndex--)
			{
				const INT32 CompactIndex = CompactBuildChain[ChainIndex];
				CompactBoneToRootTransforms[CompactIndex]
					= ParentMatrix * InCompactLocalPose[CompactIndex].ToMatrix4x4().Transpose();
				ParentMatrix = CompactBoneToRootTransforms[CompactIndex];
				CompactBuildState[CompactIndex] = 2u;
			}
		}
	}

	BOOL32 ESkeletonBoneMemoryPool::BuildCompactPose(const TArray<EBoneTransform>& InCompactLocalPose
		, const TArray<INT32>& InCompactParents, const TArray<INT32>& InCompactToSkeleton
		, UINT32 InContainerVersion)
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_BONE_TO_ROOT_COMPACT);
		const INT32 BoneNum = InCompactLocalPose.Num();
		// The container version identifies the mapping, so parents/indices only need copying
		// when it changes; the local pose itself is copied every evaluated frame.
		const BOOL32 bMappingCurrent = ((CompactBoneContainerVersion == InContainerVersion)
			&& (CompactParentIndices.Num() == BoneNum)
			&& (CompactToSkeletonIndices.Num() == BoneNum)) ? TRUE : FALSE;
		if (bMappingCurrent == FALSE)
		{
			if (!ValidateCompactMapping(InCompactParents, InCompactToSkeleton, BoneNum, InContainerVersion))
			{
				InvalidateCompactPose();
				return FALSE;
			}
			CompactParentIndices.SetNum(BoneNum);
			CompactToSkeletonIndices.SetNum(BoneNum);
			for (INT32 Index = 0; Index < BoneNum; Index++)
			{
				CompactParentIndices[Index] = InCompactParents[Index];
				CompactToSkeletonIndices[Index] = InCompactToSkeleton[Index];
			}
			CompactBoneContainerVersion = InContainerVersion;
		}
		CompactLocalPose.SetNum(BoneNum);
		for (INT32 Index = 0; Index < BoneNum; Index++)
		{
			CompactLocalPose[Index] = InCompactLocalPose[Index];
		}
		BuildCompactBoneToRootMatrices(CompactLocalPose, CompactParentIndices);
		bDensePoseCurrent = FALSE;
		return TRUE;
	}

	BOOL32 ESkeletonBoneMemoryPool::RebuildCompactPoseFromLocals(const TArray<EBoneTransform>& InCompactLocalPose)
	{
		if (!HasValidCompactPose(CompactBoneContainerVersion, InCompactLocalPose.Num()))
		{
			InvalidateCompactPose();
			return FALSE;
		}
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_BONE_TO_ROOT_COMPACT);
		CompactLocalPose.SetNum(InCompactLocalPose.Num());
		for (INT32 Index = 0; Index < InCompactLocalPose.Num(); Index++)
		{
			CompactLocalPose[Index] = InCompactLocalPose[Index];
		}
		BuildCompactBoneToRootMatrices(CompactLocalPose, CompactParentIndices);
		bDensePoseCurrent = FALSE;
		return TRUE;
	}

	void ESkeletonBoneMemoryPool::InvalidateCompactPose()
	{
		CompactLocalPose.Empty();
		CompactBoneToRootTransforms.Empty();
		CompactParentIndices.Empty();
		CompactToSkeletonIndices.Empty();
		CompactBoneContainerVersion = 0u;
	}

	BOOL32 ESkeletonBoneMemoryPool::HasValidCompactPose(UINT32 InContainerVersion, INT32 InCompactBoneNum) const
	{
		return ((RawSkeletonPtr) && (InContainerVersion != 0u)
			&& (CompactBoneContainerVersion == InContainerVersion)
			&& (InCompactBoneNum > 0) && (CompactLocalPose.Num() == InCompactBoneNum)
			&& (CompactBoneToRootTransforms.Num() == InCompactBoneNum)
			&& (CompactParentIndices.Num() == InCompactBoneNum)
			&& (CompactToSkeletonIndices.Num() == InCompactBoneNum)) ? TRUE : FALSE;
	}

	const TArray<EBoneTransform>& ESkeletonBoneMemoryPool::GetCompactLocalPose() const
	{
		return CompactLocalPose;
	}

	const TArray<Matrix4x4>& ESkeletonBoneMemoryPool::GetCompactBoneToRootTransforms() const
	{
		return CompactBoneToRootTransforms;
	}

	const TArray<INT32>& ESkeletonBoneMemoryPool::GetCompactToSkeletonIndices() const
	{
		return CompactToSkeletonIndices;
	}

	UINT32 ESkeletonBoneMemoryPool::GetCompactBoneContainerVersion() const
	{
		return CompactBoneContainerVersion;
	}

	void ESkeletonBoneMemoryPool::EnsureDensePoseCurrent() const
	{
		if (bDensePoseCurrent != FALSE)
		{
			return;
		}
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_DENSE_MATERIALIZE);
		if (!RawSkeletonPtr)
		{
			bDensePoseCurrent = TRUE;
			return;
		}
		const ESkeleton::EBonePart& Bones = RawSkeletonPtr->GetBonePart();
		if ((CompactBoneContainerVersion == 0u)
			|| (CompactLocalPose.Num() != CompactToSkeletonIndices.Num())
			|| (CompactLocalPose.Num() != CompactBoneToRootTransforms.Num()))
		{
			// No usable compact source. Rebuild the bind pose rather than exposing stale
			// dense matrices from before the cache was invalidated.
			BoneRelativeTransforms.SetNum(Bones.Num());
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				const EBoneData& Bone = Bones[BoneIndex];
				BoneRelativeTransforms[BoneIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
			}
			BoneToRootTransforms.SetNum(Bones.Num());
			RecurseDenseToRootTransforms();
			return;
		}
		BoneRelativeTransforms.SetNum(Bones.Num());
		for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
		{
			const EBoneData& Bone = Bones[BoneIndex];
			BoneRelativeTransforms[BoneIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
		}
		for (INT32 CompactIndex = 0; CompactIndex < CompactLocalPose.Num(); CompactIndex++)
		{
			const INT32 SkeletonIndex = CompactToSkeletonIndices[CompactIndex];
			if ((SkeletonIndex >= 0) && (SkeletonIndex < BoneRelativeTransforms.Num()))
			{
				BoneRelativeTransforms[SkeletonIndex] = CompactLocalPose[CompactIndex];
			}
		}
		BoneToRootTransforms.SetNum(Bones.Num());
		RecurseDenseToRootTransforms();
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
		EnsureDensePoseCurrent();
		return BoneRelativeTransforms;
	}
	TArray<EBoneTransform>& ESkeletonBoneMemoryPool::GetBoneRelativeTransforms()
	{
		EnsureDensePoseCurrent();
		return BoneRelativeTransforms;
	}
	const TArray<Matrix4x4>& ESkeletonBoneMemoryPool::GetBoneToRootTransforms() const
	{
		EnsureDensePoseCurrent();
		return BoneToRootTransforms;
	}
	TArray<Matrix4x4>& ESkeletonBoneMemoryPool::GetBoneToRootTransforms()
	{
		EnsureDensePoseCurrent();
		return BoneToRootTransforms;
	}
	const Matrix4x4& ESkeletonBoneMemoryPool::GetBoneToRootTransform(const EString& InBoneName) const
	{
		CheckSlow(IsValid());
		EnsureDensePoseCurrent();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneToRootTransforms.Num()))
		{
			return (BoneToRootTransforms[BoneIndex]);
		}
#if ENGINE_EDITOR_ONLY
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
		return (Matrix4x4::Identity());
	}
	const EBoneTransform& ESkeletonBoneMemoryPool::GetBoneRelativeTransform(const EString& InBoneName) const
	{
		CheckSlow(IsValid());
		EnsureDensePoseCurrent();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
		{
			return (BoneRelativeTransforms[BoneIndex]);
		}
#if ENGINE_EDITOR_ONLY
		{
			EString ErrorInfo("Can not find [");
			ErrorInfo = ErrorInfo + InBoneName + "] bone in [" + (RawSkeletonPtr ? RawSkeletonPtr->GetSkeletonName() : "null") + "] skeleton.";
			PE_FAILED((ENGINE_UNKNOWN_ERROR), (*ErrorInfo));
		}
#endif
		return (EBoneTransform::Identity());
	}
	void ESkeletonBoneMemoryPool::SetRootTransform(const Vector3& InPosition, const Quaternion& InRotation, const Vector3& InScaling)
	{
		SkeletonRootTransform.Position = InPosition;
		SkeletonRootTransform.Rotation = InRotation;
		SkeletonRootTransform.Scaling = InScaling;
		if (HasValidCompactPose(CompactBoneContainerVersion, CompactLocalPose.Num()))
		{
			BuildCompactBoneToRootMatrices(CompactLocalPose, CompactParentIndices);
			bDensePoseCurrent = FALSE;
		}
	}
	void ESkeletonBoneMemoryPool::SetBoneRelativePosition(const EString& InBoneName, const Vector3& InPosition)
	{
		CheckSlow(IsValid());
		EnsureDensePoseCurrent();
		InvalidateCompactPose();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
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
		EnsureDensePoseCurrent();
		InvalidateCompactPose();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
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
		EnsureDensePoseCurrent();
		InvalidateCompactPose();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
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
		EnsureDensePoseCurrent();
		InvalidateCompactPose();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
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
		EnsureDensePoseCurrent();
		InvalidateCompactPose();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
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
		EnsureDensePoseCurrent();
		InvalidateCompactPose();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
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
		EnsureDensePoseCurrent();
		InvalidateCompactPose();
		const INT32 BoneIndex = (RawSkeletonPtr
			? static_cast<INT32>(RawSkeletonPtr->GetBoneIndex(InBoneName))
			: static_cast<INT32>(static_cast<USHORT>(-1)));
		if ((BoneIndex >= 0) && (BoneIndex < BoneRelativeTransforms.Num()))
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
	BOOL32 ESkeletonAssetManager::ReloadSkeletonAsset(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAsset*& OutSkeletonAsset, EString& OutError)
	{
		OutSkeletonAsset = nullptr;
		OutError = EString();
		EString TempFullPathName(InLoadPath);
		TempFullPathName = TempFullPathName + InLoadName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;

		ESkeletonAsset* FreshAsset = LoadSkeletonAsset(InLoadPath, InLoadName, FALSE);
		if (!FreshAsset)
		{
			OutError = EString(PE_TEXT("Failed to load skeleton asset from disk: ")) + TempFullPathName;
			return FALSE;
		}
		if (!FreshAsset->InitResource())
		{
			delete FreshAsset;
			OutError = EString(PE_TEXT("Skeleton asset has no valid resource: ")) + TempFullPathName;
			return FALSE;
		}

		ESkeletonAsset* OldAsset = SkeletonAssetDataManager.Detach(TempFullPathName);
		if (SkeletonAssetDataManager.Add(TempFullPathName, FreshAsset, FALSE) == 0u)
		{
			if (OldAsset && (SkeletonAssetDataManager.Add(TempFullPathName, OldAsset, FALSE) == 0u))
			{
				SkeletonAssetDataManager.RetireDetached(OldAsset);
			}
			delete FreshAsset;
			OutError = EString(PE_TEXT("Failed to publish reloaded skeleton asset: ")) + TempFullPathName;
			return FALSE;
		}
		SkeletonAssetDataManager.RetireDetached(OldAsset);
		OutSkeletonAsset = FreshAsset;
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
#if ENGINE_EDITOR_ONLY
		if (!ImportSource.IsValid())
		{
			(void)EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::SKELETON, InLoadName, ImportSource);
		}
#endif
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
	BOOL32 ESkeletonAssetManager::SaveSkeletonAsset(const EString& InSavePath, const EString& InSaveName
		, const ESkeletonAsset* InSkeletonAsset, EString& OutError)
	{
		OutError = EString();
		EString TempFullPathName(InSavePath);
		TempFullPathName = TempFullPathName + InSaveName + EEngineSettings::ENGINE_ASSET_NAME_TYPE;
		if (TempFullPathName.Length() < 10u)
		{
			OutError = EString(PE_TEXT("Invalid skeleton asset save path: ")) + TempFullPathName;
			return FALSE;
		}
		if (!InSkeletonAsset)
		{
			OutError = EString(PE_TEXT("Cannot save a null skeleton asset: ")) + TempFullPathName;
			return FALSE;
		}
		const ESkeleton* SavedSkeletonResource = InSkeletonAsset->GetStoragedResource();
		if ((!SavedSkeletonResource) || (!(SavedSkeletonResource->IsResourceValid())))
		{
			OutError = EString(PE_TEXT("Skeleton asset has no valid resource: ")) + TempFullPathName;
			return FALSE;
		}
		if (!SaveSkeletonResource(InSavePath, InSaveName, SavedSkeletonResource))
		{
			OutError = EString(PE_TEXT("Failed to write skeleton asset: ")) + TempFullPathName;
			return FALSE;
		}
		return TRUE;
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
		// Zero first: fixed-width string fields only overwrite the bytes a short name uses.
		// Without this the unused tail is whatever the allocator returned, and a name truncated
		// at its maximum would not be terminated at all.
		BYTE* OutputMem = new BYTE[OutputMemSize]();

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
			if (NameLength >= NameLengthMax)\
			{\
				TempPtr[NameLengthMax - 1u] = '\0';\
			}\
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

		if (EFileHelper::SaveBytesToFileAtomic(TempFullPathName, OutputMem, OutputMemSize))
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


	BOOL32 ESkeletonAssetManager::AcquireSkeletonAsset(const EString& InLoadPath, const EString& InLoadName
		, const ESkeletonAsset*& OutAsset, TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>>& OutLease)
	{
		OutAsset = nullptr;
		OutLease.reset();
		const ESkeletonAsset* LoadedAsset = nullptr;
		if ((!LoadSkeletonAsset(InLoadPath, InLoadName, LoadedAsset)) || (!LoadedAsset))
		{
			return FALSE;
		}
		const EString FullPathName = MakeAssetFullPathName(InLoadPath, InLoadName);
		ESkeletonAsset* RetainedAsset = SkeletonAssetDataManager.FindAndRetain(FullPathName);
		if (!RetainedAsset)
		{
			return FALSE;
		}
		OutAsset = RetainedAsset;
		OutLease.reset(new TAssetLease<ESkeletonAsset, ESkeletonAssetManager>(this, RetainedAsset));
		return TRUE;
	}

	BOOL32 ESkeletonAssetManager::AcquireSkeletonLeaseByResource(const ESkeleton* InResource
		, TUniquePtr<TAssetLease<ESkeletonAsset, ESkeletonAssetManager>>& OutLease)
	{
		OutLease.reset();
		if (!InResource)
		{
			return FALSE;
		}
		TArray<ESkeletonAsset*> Assets;
		SkeletonAssetDataManager.GenerateValueArray(Assets);
		TArray<ESkeletonAsset*> RetiredAssets;
		SkeletonAssetDataManager.GenerateRetiredValueArray(RetiredAssets);
		for (INT32 RetiredIndex = 0; RetiredIndex < RetiredAssets.Num(); RetiredIndex++)
		{
			Assets.Add(RetiredAssets[RetiredIndex]);
		}
		for (INT32 Index = 0; Index < Assets.Num(); Index++)
		{
			ESkeletonAsset* Asset = Assets[Index];
			if ((Asset) && (Asset->GetStoragedResource() == InResource)
				&& (SkeletonAssetDataManager.RetainAsset(Asset)))
			{
				OutLease.reset(new TAssetLease<ESkeletonAsset, ESkeletonAssetManager>(this, Asset));
				return TRUE;
			}
		}
		return FALSE;
	}

	void ESkeletonAssetManager::ReleaseAssetRetain(ESkeletonAsset* InAsset)
	{
		SkeletonAssetDataManager.ReleaseAssetRetain(InAsset);
	}
};
