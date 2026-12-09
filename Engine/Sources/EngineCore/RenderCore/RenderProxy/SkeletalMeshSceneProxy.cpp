#include "SkeletalMeshSceneProxy.h"

#include <Development/Profiler.h>
#include <ShaderAsset/ShaderInstance.h>
#include <Shader/ShaderAssetBinding.h>
#include <MeshAsset/MeshAsset.h>
#include <RHI/IRCommandList.h>
#include <RenderProxy/PrimitiveSceneProxyFactory.h>

namespace PigeonEngine
{

	// The bones are the vertex factory's binding surface, and this proxy is the only publisher
	// of these two names (the material's vertex stage never writes them).
	static const FShaderBindingClaim g_SkeletalBindingClaims[] =
	{
		{ EName(PE_TEXT("BoneMatrices")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
		{ EName(PE_TEXT("BoneInverseTransposeMatrices")), EShaderBindingClaimPolicyType::SHADER_BINDING_CLAIM_ONLY_ONE },
	};
	PE_REGISTER_SHADER_BINDING_CLAIMS(g_SkeletalBindingClaims, EName(SHADER_BINDING_SCOPE_SKELETAL));

	static void RegisterClassTypes()
	{
		RegisterClassType<RSkeletalMeshSceneProxy, RMeshSceneProxy>();
		// The render thread builds this proxy itself, inside the frame's add command, so the
		// component never hands a game thread object across the boundary. The name is the one
		// PSkeletalMeshComponent reports through GetRenderProxyTypeName.
		RPrimitiveSceneProxyFactory::Register(EName(PE_TEXT("SkeletalMeshPrimitive"))
			, []() -> RPrimitiveSceneProxy* { return new RSkeletalMeshSceneProxy(); });
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	RSkeletalMeshSceneProxy::RSkeletalMeshSceneProxy()
		: MeshAsset(nullptr), SkeletonAsset(nullptr)
		, SkinnedLocalBound(Vector3::Zero(), Vector3::Zero(), FALSE)
	{
		SetPrimitiveCategoryMask(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_SKELETAL);
	}
	RSkeletalMeshSceneProxy::RSkeletalMeshSceneProxy(const PSkeletalMeshComponent* InComponent)
		: MeshAsset(nullptr), SkeletonAsset(nullptr)
		, SkinnedLocalBound(Vector3::Zero(), Vector3::Zero(), FALSE)
	{
		SetPrimitiveCategoryMask(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_SKELETAL);
		// The component is not stored: everything this proxy needs arrives through the snapshot,
		// so no game thread object is reachable from here. The argument stays so the create path
		// keeps its meaning while the scene finishes moving onto the factory.
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Create skeletal mesh scene proxy failed"), (!!InComponent));
	}
	RSkeletalMeshSceneProxy::RSkeletalMeshSceneProxy(const RSkeletalMeshSceneProxy& Other)
		: RMeshSceneProxy(Other), MeshAsset(Other.MeshAsset), SkeletonAsset(Other.SkeletonAsset)
		, SkinnedLocalBound(Other.SkinnedLocalBound)
	{
		SetPrimitiveCategoryMask(ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_SKELETAL);
	}
	RSkeletalMeshSceneProxy::~RSkeletalMeshSceneProxy()
	{
	}
	BOOL32 RSkeletalMeshSceneProxy::IsRenderValid() const
	{
		//TODO
		return TRUE;
	}
	BOOL32 RSkeletalMeshSceneProxy::GetWorldBound(Vector3& OutMin, Vector3& OutMax) const
	{
		if (SkinnedLocalBound.IsValid == FALSE)
		{
			return FALSE;
		}
		const Matrix4x4& LocalToWorld = GetLocalToWorldMatrix();
		Vector3 WorldMin(PE_FLOAT32_MAX, PE_FLOAT32_MAX, PE_FLOAT32_MAX);
		Vector3 WorldMax(-PE_FLOAT32_MAX, -PE_FLOAT32_MAX, -PE_FLOAT32_MAX);
		for (UINT32 CornerIndex = 0u; CornerIndex < 8u; CornerIndex++)
		{
			const Vector3 LocalCorner(
				(((CornerIndex & 1u) != 0u) ? SkinnedLocalBound.AABBMax.x : SkinnedLocalBound.AABBMin.x),
				(((CornerIndex & 2u) != 0u) ? SkinnedLocalBound.AABBMax.y : SkinnedLocalBound.AABBMin.y),
				(((CornerIndex & 4u) != 0u) ? SkinnedLocalBound.AABBMax.z : SkinnedLocalBound.AABBMin.z));
			const Vector3 WorldCorner = Matrix4x4TransformPosition(LocalToWorld, LocalCorner);
			WorldMin = MinVector3(WorldMin, WorldCorner);
			WorldMax = MaxVector3(WorldMax, WorldCorner);
		}
		OutMin = WorldMin;
		OutMax = WorldMax;
		return TRUE;
	}
	void RSkeletalMeshSceneProxy::UpdateSkeletonBindBound(const ESkeleton& InSkeleton)
	{
		SkeletonBindBound = EBoundAABB(Vector3::Zero(), Vector3::Zero(), FALSE);
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		if (Bones.Num() <= 0)
		{
			return;
		}
		TArray<Matrix4x4> ComponentMatrices;
		ComponentMatrices.SetNum(Bones.Num());
		TArray<BOOL32> Computed;
		Computed.SetNum(Bones.Num());
		for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
		{
			Computed[BoneIndex] = FALSE;
		}
		Vector3 Min(PE_FLOAT32_MAX, PE_FLOAT32_MAX, PE_FLOAT32_MAX);
		Vector3 Max(-PE_FLOAT32_MAX, -PE_FLOAT32_MAX, -PE_FLOAT32_MAX);
		// Skeletons are not required to store a parent before its children. Resolve in
		// dependency order instead of assuming Parent < BoneIndex.
		INT32 Remaining = Bones.Num();
		while (Remaining > 0)
		{
			BOOL32 bProgress = FALSE;
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				if (Computed[BoneIndex] != FALSE)
				{
					continue;
				}
				const EBoneData& Bone = Bones[BoneIndex];
				const BOOL32 bParentReady = ((Bone.Parent < 0) || (Bone.Parent >= Bones.Num())
					|| (Computed[Bone.Parent] != FALSE)) ? TRUE : FALSE;
				if (bParentReady == FALSE)
				{
					continue;
				}
				const Matrix4x4 Local = MakeMatrix4x4(Bone.DefaultPosition, Bone.DefaultRotation
					, Bone.DefaultScaling);
				ComponentMatrices[BoneIndex] = ((Bone.Parent >= 0) && (Bone.Parent < Bones.Num()))
					? Matrix4x4::MultiplyMatrix(Local, ComponentMatrices[Bone.Parent]) : Local;
				const Vector3 Position = Matrix4x4TransformPosition(ComponentMatrices[BoneIndex]
					, Vector3::Zero());
				Min = MinVector3(Min, Position);
				Max = MaxVector3(Max, Position);
				Computed[BoneIndex] = TRUE;
				Remaining -= 1;
				bProgress = TRUE;
			}
			if (bProgress == FALSE)
			{
				// A parent cycle: treat the remaining bones as roots rather than looping forever.
				for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
				{
					if (Computed[BoneIndex] == FALSE)
					{
						const EBoneData& Bone = Bones[BoneIndex];
						ComponentMatrices[BoneIndex] = MakeMatrix4x4(Bone.DefaultPosition
							, Bone.DefaultRotation, Bone.DefaultScaling);
						const Vector3 Position = Matrix4x4TransformPosition(ComponentMatrices[BoneIndex]
							, Vector3::Zero());
						Min = MinVector3(Min, Position);
						Max = MaxVector3(Max, Position);
						Computed[BoneIndex] = TRUE;
					}
				}
				break;
			}
		}
		const Vector3 Padding = (Max - Min) * 0.05f;
		SkeletonBindBound = EBoundAABB(Min - Padding, Max + Padding, TRUE);
	}

	void RSkeletalMeshSceneProxy::UpdateSkinnedLocalBoundFromBones(const ESkinnedMesh& InMesh)
	{
		// The authored bound is the base: a bone whose matrix has not been reported yet keeps the
		// mesh at least inside it, and the accumulation below can only grow the result.
		EBoundAABB BaseBound = InMesh.GetAdjustedBoundAABB();
		if (SkeletonBindBound.IsValid != FALSE)
		{
			BaseBound += SkeletonBindBound;
		}
		SkinnedLocalBound = BaseBound;
		if (BaseBound.IsValid == FALSE)
		{
			return;
		}
		for (UINT32 BoneIndex = 0u, BoneNum = BoneValues.Num<UINT32>(); BoneIndex < BoneNum; BoneIndex++)
		{
			const Matrix4x4& BoneMatrix = BoneValues[BoneIndex];
			for (UINT32 CornerIndex = 0u; CornerIndex < 8u; CornerIndex++)
			{
				const Vector3 LocalCorner(
					(((CornerIndex & 1u) != 0u) ? BaseBound.AABBMax.x : BaseBound.AABBMin.x),
					(((CornerIndex & 2u) != 0u) ? BaseBound.AABBMax.y : BaseBound.AABBMin.y),
					(((CornerIndex & 4u) != 0u) ? BaseBound.AABBMax.z : BaseBound.AABBMin.z));
				const Vector3 SkinnedCorner = Matrix4x4TransformPosition(BoneMatrix, LocalCorner);
				SkinnedLocalBound += EBoundAABB(SkinnedCorner, SkinnedCorner, TRUE);
			}
		}
	}
	void RSkeletalMeshSceneProxy::ApplyAssets(const FPrimitiveRenderAssetReport& InAssets)
	{
		MeshAsset = static_cast<const ESkinnedMeshAsset*>(InAssets.GetMeshAsset());
		SkeletonAsset = static_cast<const ESkeletonAsset*>(InAssets.GetSkeletonAsset());
		CompactBoneNum = 0u;
		ActiveBoneLODDepth = 0;
		PaletteMapping = FSkeletalPaletteMapping();
		PaletteMappingEntries.Empty();
		PaletteMappingGeneration += 1u;
		PaletteMappingCachedGeneration = 0xFFFFFFFFu;
		PaletteRebuildCount = 0u;
		PaletteRebuildsThisFrame = 0u;
		SkeletonToSnapshotIndex.Empty();
		SnapshotBoneContainerVersion = 0u;
		bRefreshInactivePalette = TRUE;
		ActivePaletteEntryNum = 0u;
		TotalPaletteEntryNum = 0u;
		// A different mesh invalidates the bound the previous one accumulated.
		SkinnedLocalBound = EBoundAABB(Vector3::Zero(), Vector3::Zero(), FALSE);
		SkeletonBindBound = EBoundAABB(Vector3::Zero(), Vector3::Zero(), FALSE);
		if ((SkeletonAsset) && (SkeletonAsset->GetStoragedResource()))
		{
			UpdateSkeletonBindBound(*SkeletonAsset->GetStoragedResource());
		}
		if ((MeshAsset) && (MeshAsset->GetStoragedResource()))
		{
			SkinnedLocalBound = MeshAsset->GetStoragedResource()->GetAdjustedBoundAABB();
			if (SkeletonBindBound.IsValid != FALSE)
			{
				SkinnedLocalBound += SkeletonBindBound;
			}
		}

		// The bone buffers are sized from the mesh's bind pose count, which is an asset level
		// fact, so it is settled here rather than per frame.
		if (MeshAsset)
		{
			const ESkinnedMesh* SkinnedMesh = MeshAsset->GetStoragedResource();
			const ESkinnedMeshRenderResource* MeshRenderResource = MeshAsset->GetRenderResource();
			if (SkinnedMesh)
			{
				const INT32 AuthoredBoneNum = SkinnedMesh->GetBindPoseValue().Num();
				const UINT32 EffectiveCompactBoneNum = ((MeshRenderResource) && (MeshRenderResource->GetCompactBoneNum() > 0u))
					? MeshRenderResource->GetCompactBoneNum() : static_cast<UINT32>(AuthoredBoneNum);
				const INT32 BoneNum = static_cast<INT32>(EffectiveCompactBoneNum);
				if (BoneNum > 0)
				{
					CompactBoneNum = EffectiveCompactBoneNum;
					SkeletonRenderResource.SetBoneNum(EffectiveCompactBoneNum);
					if (BoneNum != BoneValues.Num<INT32>())
					{
						BoneValues.SetNum(BoneNum);
						// A bone the first snapshot does not map yet must not transform a corner
						// with an all zero matrix; identity is the bind-skin palette row.
						for (UINT32 BoneIndex = 0u, BoneCount = BoneValues.Num<UINT32>(); BoneIndex < BoneCount; BoneIndex++)
						{
							BoneValues[BoneIndex] = Matrix4x4::Identity();
						}
					}
					// Keep the authored bound merged with SkeletonBindBound above. Overwriting it
					// here discarded the skeleton union for every mesh with compact bones.
				}
			}
		}

		// Resolve the palette mapping once, while the asset pair is known. Every later
		// skeleton update then walks a flat array instead of doing two string TMap lookups per
		// bone; a mapping whose name is missing on either side is dropped here.
		PaletteEntries.Empty();
		PaletteMappingEntries.Empty();
		SkeletonBoneParents.Empty();
		EntryIndexBySkeletonBone.Empty();
		if ((!!MeshAsset) && (!!SkeletonAsset) && (SkeletonAsset->IsResourceValid()))
		{
			const ESkinnedMesh* SkinnedMesh = MeshAsset->GetStoragedResource();
			const ESkeleton* Skeleton = SkeletonAsset->GetStoragedResource();
			if ((!!SkinnedMesh) && (!!Skeleton))
			{
				const ESkinnedMesh::EBindPoseValue& BindPoses = SkinnedMesh->GetBindPoseValue();
				const ESkinnedMesh::EBindPoseIndex& BindPoseMappings = SkinnedMesh->GetBindPoseIndex();
				const ESkinnedMeshRenderResource* MeshRenderResource = MeshAsset->GetRenderResource();
				const ESkeleton::EBonePart& SkeletonBones = Skeleton->GetBonePart();
				SkeletonBoneParents.SetNum(Skeleton->GetBoneCount());
				EntryIndexBySkeletonBone.SetNum(Skeleton->GetBoneCount());
				for (INT32 BoneIndex = 0; BoneIndex < Skeleton->GetBoneCount(); BoneIndex++)
				{
					SkeletonBoneParents[BoneIndex] = SkeletonBones[BoneIndex].Parent;
					EntryIndexBySkeletonBone[BoneIndex] = -1;
				}
				for (ESkinnedMesh::EBindPoseIndex::TConstIterator It = BindPoseMappings.Begin(); It != BindPoseMappings.End(); It++)
				{
					const Matrix4x4* BindPose = BindPoses.FindValueAsPtr(It->first);
					const USHORT* BoneIndexValue = Skeleton->GetBoneMapping().FindValueAsPtr(It->first);
					if (!BoneIndexValue)
					{
						// The mesh asset can be previewed against a different skeleton. A missing
						// bind bone is an asset mismatch, not a fatal render error; skip that bind
						// entry instead of dereferencing GetBoneIndex's editor failure path.
						continue;
					}
					const USHORT BoneIndex = (*BoneIndexValue);
					USHORT UploadSlot = It->second;
					if (MeshRenderResource)
					{
						UploadSlot = MeshRenderResource->GetCompactSlot(It->second);
						if (UploadSlot == static_cast<USHORT>(0xffffu))
						{
							continue;
						}
					}
					if ((!!BindPose) && (BoneIndex < Skeleton->GetBoneCount()))
					{
						INT32 BoneDepth = 0;
						INT32 ParentIndex = SkeletonBones[BoneIndex].Parent;
						INT32 Guard = 0;
						while ((ParentIndex >= 0) && (ParentIndex < SkeletonBones.Num()) && (Guard++ < SkeletonBones.Num()))
						{
							BoneDepth++;
							ParentIndex = SkeletonBones[ParentIndex].Parent;
						}
						FSkeletonPaletteEntry Entry;
						Entry.BindPose = BindPose;
						Entry.BoneIndex = BoneIndex;
						Entry.UploadSlot = UploadSlot;
						Entry.BoneDepth = BoneDepth;
						const INT32 PaletteEntryIndex = PaletteEntries.Num();
						PaletteEntries.Add(Entry);
						EntryIndexBySkeletonBone[BoneIndex] = PaletteEntryIndex;
						FSkeletalPaletteMappingEntry MappingEntry;
						MappingEntry.BoneIndex = BoneIndex;
						MappingEntry.UploadSlot = UploadSlot;
						MappingEntry.BoneDepth = BoneDepth;
						PaletteMappingEntries.Add(MappingEntry);
					}
				}
				// Bind skin is the identity palette. Inactive LOD slots must stay here until the
				// update path gives them an active ancestor; the mesh's bind/offset matrix is an
				// inverse bind and is only valid when multiplied by an animated bone-to-root.
				for (UINT32 BoneIndex = 0u, BoneCount = BoneValues.Num<UINT32>(); BoneIndex < BoneCount; BoneIndex++)
				{
					BoneValues[BoneIndex] = Matrix4x4::Identity();
				}
				TotalPaletteEntryNum = static_cast<UINT32>(PaletteEntries.Num());
			}
		}

		// The base half stores the report itself and rebuilds the pass slots, which is also what
		// resolves the program the skin variant compiles to.
		RMeshSceneProxy::ApplyAssets(InAssets);
	}

	// ---------------------------------------------------------------------------
	// The shared mesh draw path's view of this primitive
	// ---------------------------------------------------------------------------

	const EMesh* RSkeletalMeshSceneProxy::GetMeshColdData() const
	{
		return (MeshAsset ? MeshAsset->GetStoragedResource() : nullptr);
	}
	const EMeshRenderResource* RSkeletalMeshSceneProxy::GetMeshRenderResource() const
	{
		return (MeshAsset ? MeshAsset->GetRenderResource() : nullptr);
	}
	const RRHIVertexBuffer* RSkeletalMeshSceneProxy::GetSkinVertexStream(const BOOL32 InIsIndexStream) const
	{
		const ESkinnedMeshRenderResource* MeshRenderResource = static_cast<const ESkinnedMeshRenderResource*>(GetMeshRenderResource());
		if (!MeshRenderResource)
		{
			return nullptr;
		}
		// The pair is stored as (blend index, blend weight), which is the order the importer
		// writes it in and the order the shader declares the two streams in.
		const TArray<RRHIVertexBuffer>& SkinRenderResources = MeshRenderResource->GetSkinRenderResource();
		const UINT32 StreamIndex = (InIsIndexStream ? 0u : 1u);
		if (StreamIndex >= SkinRenderResources.Num<UINT32>())
		{
			return nullptr;
		}
		return &(SkinRenderResources[StreamIndex]);
	}
	BOOL32 RSkeletalMeshSceneProxy::HasSkinVertexStreams() const
	{
		const ESkinnedMeshRenderResource* MeshRenderResource = static_cast<const ESkinnedMeshRenderResource*>(GetMeshRenderResource());
		if (!MeshRenderResource)
		{
			return FALSE;
		}
		// The data side decides: a mesh whose render resource carries the pair is bound with the
		// pair, and its index stream is UINT16 x 4 while the shader declares uint4, which is
		// exactly what the pipeline state has to be told.
		return ((MeshRenderResource->GetSkinRenderResource().Num<UINT32>() >= 2u) ? TRUE : FALSE);
	}
	BOOL32 RSkeletalMeshSceneProxy::BindExtraResources(IRCommandList* InCommandList, const FPrimitivePassData& InData) const
	{
		if ((!InCommandList) || (!InData.Program))
		{
			return FALSE;
		}
		const EShaderStageEntry* VertexEntry = ResolveShaderStageEntry(*InData.Program, EShaderStageType::SHADER_STAGE_VERTEX);
		if (!VertexEntry)
		{
			return FALSE;
		}

		// The bones are named exactly as the shader source declares them and bound through the
		// vertex stage's own plan, so the register they land on is whatever the compiler assigned
		// - a literal pair would land on whatever else the program binds there. A program compiled
		// without the skin streams has no such binding and binds nothing.
		EShaderParameterSet& Parameters = const_cast<EShaderParameterSet&>(SkeletonParameters);
		const RRHIStructuredBuffer& MatrixBuffer = SkeletonRenderResource.GetRenderResource(
			ESkeletonRenderResource::SKELETON_RENDER_RESOURCE_MATRIX);
		const RRHIStructuredBuffer& InverseTransposeBuffer = SkeletonRenderResource.GetRenderResource(
			ESkeletonRenderResource::SKELETON_RENDER_RESOURCE_INVERSE_TRANSPOSE_MATRIX);
		Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("BoneMatrices")), &MatrixBuffer);
		Parameters.SetStructuredBuffer(EName(), EName(PE_TEXT("BoneInverseTransposeMatrices")), &InverseTransposeBuffer);

		BindShaderResources(InCommandList, Parameters, VertexEntry->BindingPlan, ERHIShaderStage::RHI_SHADER_STAGE_VERTEX
			, EName(SHADER_BINDING_SCOPE_SKELETAL));
		// Even a refused publish may have written part of the table, so the caller has to treat
		// the material bindings as stale either way.
		return TRUE;
	}
	void RSkeletalMeshSceneProxy::ApplyRuntimePayload(const FPrimitiveRenderSnapshot& InSnapshot)
	{
		PaletteRebuildsThisFrame = 0u;
		const INT32 NewActiveBoneLODDepth = EMath::Max(InSnapshot.AnimationBoneLODDepth, 0);
		if (NewActiveBoneLODDepth != ActiveBoneLODDepth)
		{
			ActiveBoneLODDepth = NewActiveBoneLODDepth;
			bRefreshInactivePalette = TRUE;
		}
		const BOOL32 bCompactSnapshot = ((InSnapshot.BoneToRootSkeletonIndices.Num() > 0) ? TRUE : FALSE);
		const BOOL32 bWasCompact = ((SkeletonToSnapshotIndex.Num() > 0) ? TRUE : FALSE);
		if ((bCompactSnapshot != bWasCompact)
			|| (InSnapshot.AnimationBoneContainerVersion != SnapshotBoneContainerVersion))
		{
			bRefreshInactivePalette = TRUE;
		}
		// Where the bones are this frame. Neither an asset nor a shader value, so it arrives with
		// the snapshot and lands in this proxy's own bone buffers.
		UpdateSkeletonRenderResource(InSnapshot.BoneToRootMatrices
			, InSnapshot.BoneToRootSkeletonIndices, InSnapshot.AnimationBoneContainerVersion);
	}

	BOOL32 RSkeletalMeshSceneProxy::GetAnimationPaletteStats(FAnimationPaletteStats& OutStats) const
	{
		OutStats.ActiveEntryNum = ActivePaletteEntryNum;
		OutStats.TotalEntryNum = TotalPaletteEntryNum;
		OutStats.RebuildCount = PaletteRebuildsThisFrame;
		OutStats.bCompact = ((PaletteMapping.Mode == ESkeletalPaletteMappingMode::Compact) ? TRUE : FALSE);
		return (TotalPaletteEntryNum > 0u) ? TRUE : FALSE;
	}

	// ---------------------------------------------------------------------------
	// Bones
	// ---------------------------------------------------------------------------

	void RSkeletalMeshSceneProxy::UpdateSkeletonRenderResource(const TArray<Matrix4x4>& InBoneToRootMatrices
		, const TArray<USHORT>& InBoneToRootSkeletonIndices, UINT32 InBoneContainerVersion)
	{
		PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_SKELETON_PALETTE);

		// The upload runs on every back end: the buffers it fills are bound through the shader's
		// own plan, which both back ends read the same way.
		if (!!SkeletonAsset)
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Skeleton render resource is not valid."), (SkeletonRenderResource.IsRenderResourceValid()));
			if (SkeletonRenderResource.IsRenderResourceValid())
			{
				Check((SkeletonAsset->IsResourceValid()), (ENGINE_RENDER_CORE_ERROR));
				const ESkeleton* Skeleton = SkeletonAsset->GetStoragedResource();
				Check((Skeleton->GetBoneCount() > 0u), (ENGINE_RENDER_CORE_ERROR));

				Check((!!MeshAsset), (ENGINE_RENDER_CORE_ERROR));
				Check((MeshAsset->GetStoragedResource()), (ENGINE_RENDER_CORE_ERROR));
				const ESkinnedMesh* SkinnedMesh = MeshAsset->GetStoragedResource();
				Check((!!SkinnedMesh), (ENGINE_RENDER_CORE_ERROR));
				const ESkinnedMesh::EBindPoseValue& BindPoses = SkinnedMesh->GetBindPoseValue();

				const BOOL32 bRequestedCompact = ((InBoneToRootSkeletonIndices.Num() > 0) ? TRUE : FALSE);
				BOOL32 bCompact = bRequestedCompact;
				if (bCompact)
				{
					// A compact snapshot is authoritative only when its mapping is well formed.
					// Shipping builds have no Check body, so this is a real fail-closed guard.
					if ((InBoneToRootSkeletonIndices.Num() != InBoneToRootMatrices.Num())
						|| (InBoneToRootSkeletonIndices.Num() > 0xffff))
					{
						bCompact = FALSE;
					}
					else
					{
						for (INT32 CompactIndex = 0; CompactIndex < InBoneToRootSkeletonIndices.Num(); CompactIndex++)
						{
							if (InBoneToRootSkeletonIndices[CompactIndex] >= Skeleton->GetBoneCount())
							{
								bCompact = FALSE;
								break;
							}
						}
					}
				}

				if (!bCompact)
				{
					// Dense legacy path: the matrix array is indexed by skeleton bone.
					if (bRequestedCompact)
					{
						// A malformed compact snapshot cannot be reinterpreted as dense; fail
						// closed by treating every palette entry as inactive/bind.
						SkeletonToSnapshotIndex.Empty();
						SnapshotBoneContainerVersion = 0u;
						bRefreshInactivePalette = TRUE;
					}
					else
					{
						SkeletonToSnapshotIndex.Empty();
						SnapshotBoneContainerVersion = 0u;
						Check((BindPoses.Num() <= InBoneToRootMatrices.Num()), (ENGINE_RENDER_CORE_ERROR));
					}
				}
				else
				{
					Check((InBoneToRootSkeletonIndices.Num() == InBoneToRootMatrices.Num()), (ENGINE_RENDER_CORE_ERROR));
					Check((InBoneToRootSkeletonIndices.Num() <= 0xffff), (ENGINE_RENDER_CORE_ERROR));
					if ((InBoneContainerVersion != SnapshotBoneContainerVersion)
						|| (SkeletonToSnapshotIndex.Num() != Skeleton->GetBoneCount()))
					{
						SkeletonToSnapshotIndex.SetNum(Skeleton->GetBoneCount());
						for (INT32 BoneIndex = 0; BoneIndex < SkeletonToSnapshotIndex.Num(); BoneIndex++)
						{
							SkeletonToSnapshotIndex[BoneIndex] = -1;
						}
						for (INT32 CompactIndex = 0; CompactIndex < InBoneToRootSkeletonIndices.Num(); CompactIndex++)
						{
							const INT32 SkeletonIndex = InBoneToRootSkeletonIndices[CompactIndex];
							if ((SkeletonIndex >= 0) && (SkeletonIndex < SkeletonToSnapshotIndex.Num())
								&& (SkeletonToSnapshotIndex[SkeletonIndex] < 0))
							{
								SkeletonToSnapshotIndex[SkeletonIndex] = CompactIndex;
							}
						}
						SnapshotBoneContainerVersion = InBoneContainerVersion;
					}
				}

				Check(((BindPoses.Num() > 0) && (BindPoses.Num() == SkinnedMesh->GetBindPoseIndex().Num())), (ENGINE_RENDER_CORE_ERROR));
				Check((CompactBoneNum == BoneValues.Num<UINT32>()), (ENGINE_RENDER_CORE_ERROR));

				// The name lookup happened once in ApplyAssets; this is the flat walk it bought.
				if (PaletteEntries.Num() > 0)
				{
					const ESkeletalPaletteMappingMode MappingMode = ((bRequestedCompact == FALSE)
						? ESkeletalPaletteMappingMode::Dense
						: ((bCompact != FALSE) ? ESkeletalPaletteMappingMode::Compact
							: ESkeletalPaletteMappingMode::FailClosed));
					const BOOL32 bMappingCacheHit = ((PaletteMappingCachedGeneration == PaletteMappingGeneration)
						&& (PaletteMappingCachedMode == MappingMode)
						&& (PaletteMappingCachedContainerVersion == InBoneContainerVersion)
						&& (PaletteMappingCachedSkeletonBoneNum == Skeleton->GetBoneCount())
						&& (PaletteMappingCachedSnapshotMatrixNum == InBoneToRootMatrices.Num())
						&& (PaletteMappingCachedLODDepth == ActiveBoneLODDepth)
						&& (PaletteMappingCachedLookupNum == SkeletonToSnapshotIndex.Num())) ? TRUE : FALSE;
					if (bMappingCacheHit == FALSE)
					{
						PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_SKELETON_PALETTE_MAPPING);
						BuildSkeletalPaletteMapping(PaletteMappingEntries, SkeletonToSnapshotIndex
							, SkeletonBoneParents, EntryIndexBySkeletonBone
							, bCompact, bRequestedCompact, ActiveBoneLODDepth
							, InBoneToRootMatrices.Num(), BoneValues.Num(), PaletteMapping);
						// Rebuild the inactive staging baseline once. The per-frame path then
						// overwrites active and ancestor-following slots; inactive slots stay at
						// identity (bind skin), never at the mesh inverse bind/offset matrix.
						for (UINT32 SlotIndex = 0u, SlotNum = BoneValues.Num<UINT32>(); SlotIndex < SlotNum; SlotIndex++)
						{
							BoneValues[SlotIndex] = Matrix4x4::Identity();
						}
						PaletteMappingCachedGeneration = PaletteMappingGeneration;
						PaletteMappingCachedMode = MappingMode;
						PaletteMappingCachedContainerVersion = InBoneContainerVersion;
						PaletteMappingCachedSkeletonBoneNum = Skeleton->GetBoneCount();
						PaletteMappingCachedSnapshotMatrixNum = InBoneToRootMatrices.Num();
						PaletteMappingCachedLODDepth = ActiveBoneLODDepth;
						PaletteMappingCachedLookupNum = SkeletonToSnapshotIndex.Num();
						PaletteRebuildCount += 1u;
						PaletteRebuildsThisFrame += 1u;
						bRefreshInactivePalette = TRUE;
					}

					for (INT32 ActiveIndex = 0; ActiveIndex < PaletteMapping.ActiveEntryIndices.Num(); ActiveIndex++)
					{
						const INT32 EntryIndex = PaletteMapping.ActiveEntryIndices[ActiveIndex];
						const INT32 SnapshotIndex = PaletteMapping.ResolvedSnapshotIndex[EntryIndex];
						if ((EntryIndex < 0) || (EntryIndex >= PaletteEntries.Num())
							|| (SnapshotIndex < 0) || (SnapshotIndex >= InBoneToRootMatrices.Num()))
						{
							continue;
						}
						const FSkeletonPaletteEntry& Entry = PaletteEntries[EntryIndex];
						if (Entry.UploadSlot >= BoneValues.Num<USHORT>())
						{
							continue;
						}
						BoneValues[Entry.UploadSlot] = InBoneToRootMatrices[SnapshotIndex] * (*Entry.BindPose);
					}
					// Inactive subtrees follow the nearest active ancestor. Copying its final
					// palette row is the rigid bind-relative transform and keeps mixed-weight
					// vertices attached instead of collapsing them into inverse-bind space.
					for (INT32 EntryIndex = 0; EntryIndex < PaletteMapping.FallbackEntryIndices.Num(); EntryIndex++)
					{
						const INT32 FallbackIndex = PaletteMapping.FallbackEntryIndices[EntryIndex];
						if ((FallbackIndex < 0) || (EntryIndex >= PaletteEntries.Num())
							|| (FallbackIndex >= PaletteEntries.Num()))
						{
							continue;
						}
						const FSkeletonPaletteEntry& Entry = PaletteEntries[EntryIndex];
						const FSkeletonPaletteEntry& Fallback = PaletteEntries[FallbackIndex];
						if ((Entry.UploadSlot < BoneValues.Num<USHORT>())
							&& (Fallback.UploadSlot < BoneValues.Num<USHORT>()))
						{
							BoneValues[Entry.UploadSlot] = BoneValues[Fallback.UploadSlot];
						}
					}
					ActivePaletteEntryNum = PaletteMapping.ActiveEntryNum + PaletteMapping.FallbackEntryNum;
					// Off by default: the authored BoundScale / BoundExtend pair is the shipping
					// bound, and this per bone accumulation is a validation aid rather than a cost
					// every animated character pays.
					if PE_CONSTEXPR (EEngineSettings::ENGINE_SKELETAL_BOUND_FROM_BONES != FALSE)
					{
						UpdateSkinnedLocalBoundFromBones(*SkinnedMesh);
					}
					else
					{
						// The authored pair is O(1) to apply and reading it here keeps the proxy in
						// step with an asset whose adjustment changed after it was installed.
						SkinnedLocalBound = SkinnedMesh->GetAdjustedBoundAABB();
						if (SkeletonBindBound.IsValid != FALSE)
						{
							SkinnedLocalBound += SkeletonBindBound;
						}
					}
					const BOOL32 bUseActiveMask = ((MappingMode == ESkeletalPaletteMappingMode::Compact)
						|| (ActiveBoneLODDepth > 0)) ? TRUE : FALSE;
					SkeletonRenderResource.UpdateRenderResource(BoneValues
						, (bUseActiveMask ? &PaletteMapping.ActiveSlots : nullptr), bRefreshInactivePalette
						, &PaletteMapping.FallbackSlotSources);
					bRefreshInactivePalette = FALSE;
				}
#if ENGINE_EDITOR_ONLY
				else
				{
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("Updating skeleton render resource failed."));
				}
#endif
			}
		}
	}

} // namespace PigeonEngine
