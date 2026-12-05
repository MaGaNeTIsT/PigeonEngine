#pragma once

#include <CoreMinimal.h>
#include "MeshSceneProxy.h"
#include <SkeletonAsset/SkeletonAsset.h>
#include <Animation/Core/SkeletalPaletteMapping.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>

namespace PigeonEngine
{

	class ESkinnedMeshAsset;
	class ESkeletonAsset;

	/*
	* The skinned mesh primitive. Everything it does not state here comes from the mesh base and
	* the primitive base: the fallback material, the index buffer and the vertex streams resolved
	* from the shader's input layout, the submesh walk, the engine blocks and the draw sequence.
	*
	* What is left is the two asset handles it resolved from the report, the skin streams it adds
	* to the shared vertex binding, and the bones - the one kind of state that is neither an asset
	* nor a shader value, which is why it travels as snapshot payload.
	*/
	class RSkeletalMeshSceneProxy : public RMeshSceneProxy
	{
	public:
		RSkeletalMeshSceneProxy(const PSkeletalMeshComponent* InComponent);
	public:
		virtual BOOL32	IsRenderValid() const override;
		// The cull bound of a deformed mesh.
		//
		// By default this is the mesh asset's authored bound: the imported bind pose bound grown
		// by the asset's BoundExtend and BoundScale. The pair lives on the asset, so every
		// component referencing the mesh shares one conservative volume; it is the artist's
		// statement that no animation leaves it, which is what keeps the per bone cost off the
		// frame.
		//
		// ENGINE_SKELETAL_BOUND_FROM_BONES turns the measured variant on for validation: that
		// one unions every bone's skinned copy of the bound in mesh space, which is conservative
		// for linear blend skinning because a skinned vertex is a convex combination of the
		// bind pose corners under its bones, but costs one transform per bone.
		virtual BOOL32	GetWorldBound(Vector3& OutMin, Vector3& OutMax) const override;
	public:
		// Caches the typed handles the mesh hooks answer with, and sizes the bone buffers from
		// the mesh's bind pose count, which is an asset level fact rather than a per frame one.
		virtual void	ApplyAssets(const FPrimitiveRenderAssetReport& InAssets) override;
		// Recomputes the bone matrices from the reported bone to root matrices and uploads them.
		void			UpdateSkeletonRenderResource(const TArray<Matrix4x4>& InBoneToRootMatrices
			, const TArray<USHORT>& InBoneToRootSkeletonIndices, UINT32 InBoneContainerVersion);
	protected:
		// Rebuilds SkinnedLocalBound from the mesh's adjusted bound and the current skinning
		// matrices. Only called when ENGINE_SKELETAL_BOUND_FROM_BONES is on.
		void			UpdateSkinnedLocalBoundFromBones(const ESkinnedMesh& InMesh);
		// Conservative bind-pose AABB from the skeleton joints. Used as a culling fallback when
		// the imported skinned bound is in a different space (e.g. the Goblin FBX).
		void			UpdateSkeletonBindBound(const ESkeleton& InSkeleton);
	protected:
		// The two asset handles the shared mesh draw path needs, plus the skin pair it binds in
		// addition to the attribute streams.
		virtual const EMesh*				GetMeshColdData() const override;
		virtual const EMeshRenderResource*	GetMeshRenderResource() const override;
		virtual const RRHIVertexBuffer*	GetSkinVertexStream(const BOOL32 InIsIndexStream) const override;
		virtual BOOL32	HasSkinVertexStreams() const override;
		// The bones are bound here, after the shared material and geometry bindings. They live in
		// this proxy's own parameter set rather than in the material's: two proxies may share one
		// material instance, and two skeletons sharing one bone buffer would overwrite each
		// other's matrices.
		virtual BOOL32	BindExtraResources(IRCommandList* InCommandList, const FPrimitivePassData& InData) const override;
		// The bone matrices arrive as snapshot payload rather than as an asset or a value.
		virtual void	ApplyRuntimePayload(const FPrimitiveRenderSnapshot& InSnapshot) override;
		virtual BOOL32	GetAnimationPaletteStats(FAnimationPaletteStats& OutStats) const override;
	protected:
		// One entry of the fixed palette mapping. Built once per asset pair in ApplyAssets:
		// the old per-frame path looked up the mesh's bind pose and the skeleton's bone index
		// by string for every bone, twice per character per update. The pointers stay valid
		// while the assets do, which is the same lifetime this proxy already relies on.
		struct FSkeletonPaletteEntry
		{
			const Matrix4x4*	BindPose	= nullptr;
			USHORT				BoneIndex	= 0u;
			USHORT				UploadSlot	= 0u;
			INT32				BoneDepth	= 0;
		};
	protected:
		const ESkinnedMeshAsset*		MeshAsset;
		const ESkeletonAsset*			SkeletonAsset;
		ESkeletonRenderResource			SkeletonRenderResource;
		EBoundAABB						SkeletonBindBound;
		TArray<Matrix4x4>				BoneValues;
		// Compact palette count baked into the mesh render resource; equal to the authored
		// bind-pose count for meshes with no unused slots.
		UINT32							CompactBoneNum = 0u;
		// Flat bind pose slot -> (skeleton bone, palette slot, hierarchy depth) map, resolved
		// when the assets were applied rather than on every skeleton update.
		TArray<FSkeletonPaletteEntry>	PaletteEntries;
		// Skeleton bone -> parent bone, and skeleton bone -> PaletteEntries index. Used to make
		// an inactive slot follow its nearest active ancestor instead of collapsing to inverse bind.
		TArray<INT32>					SkeletonBoneParents;
		TArray<INT32>					EntryIndexBySkeletonBone;
		// Skeleton bone -> index in the compact snapshot matrix array; -1 when the bone is not
		// present. Empty in the dense legacy path.
		TArray<INT32>					SkeletonToSnapshotIndex;
		UINT32							SnapshotBoneContainerVersion = 0u;
		// Effective animation bone LOD depth from the latest snapshot; 0 keeps every bone.
		INT32							ActiveBoneLODDepth = 0;
		// Resolved per-update palette mapping. The proxy rebuilds it only when the mapping key
		// changes; the steady-state path walks ActiveEntryIndices and multiplies only those.
		FSkeletalPaletteMapping			PaletteMapping;
		TArray<FSkeletalPaletteMappingEntry>	PaletteMappingEntries;
		UINT32							PaletteMappingGeneration = 0u;
		ESkeletalPaletteMappingMode		PaletteMappingCachedMode = ESkeletalPaletteMappingMode::None;
		UINT32							PaletteMappingCachedContainerVersion = 0u;
		INT32							PaletteMappingCachedSkeletonBoneNum = 0;
		INT32							PaletteMappingCachedSnapshotMatrixNum = 0;
		INT32							PaletteMappingCachedLODDepth = 0;
		INT32							PaletteMappingCachedLookupNum = 0;
		UINT32							PaletteMappingCachedGeneration = 0xFFFFFFFFu;
		UINT32							PaletteRebuildCount = 0u;
		UINT32							PaletteRebuildsThisFrame = 0u;
		// The first update after a depth/asset change must refresh inactive staging bytes.
		BOOL32							bRefreshInactivePalette = TRUE;
		UINT32							ActivePaletteEntryNum = 0u;
		UINT32							TotalPaletteEntryNum = 0u;
		// The mesh's cull bound in mesh space. The authored adjustment is what fills it; the
		// measured-from-bones variant replaces it only when ENGINE_SKELETAL_BOUND_FROM_BONES is
		// on. Keeping it here makes GetWorldBound eight corner transforms either way.
		EBoundAABB						SkinnedLocalBound;
		// The bone streams as named values.
		EShaderParameterSet				SkeletonParameters;

		RENDER_PROXY_CLASS_BODY(RSkeletalMeshSceneProxy)

	};

};
