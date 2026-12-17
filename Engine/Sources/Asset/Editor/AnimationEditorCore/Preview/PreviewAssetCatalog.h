#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <Base/DataStructure/Container/Array.h>

namespace PigeonEngine
{

	class ESkinnedMeshAsset;
	class ESkeletonAsset;
	class ESkeleton;
	class ESkeletonAnimationAsset;

	/*
	* Shared discovery/loading for preview meshes and skeletons. Asset manager caches keep
	* the returned pointers alive; the catalog itself only stores paths. The catalog filters
	* generated PAssets that are not registered in AssetSources and resolves the preferred
	* mesh against the requested skeleton so a preview cannot silently pair different rigs.
	*/
	class FPreviewAssetCatalog
	{
	public:
		void Refresh(const EString& InPreferredSkeleton);
		PE_NODISCARD const TArray<EString>& GetMeshPaths()const;
		PE_NODISCARD const TArray<EString>& GetSkeletonPaths()const;
		PE_NODISCARD const ESkinnedMeshAsset* LoadMesh(INT32 InIndex)const;
		PE_NODISCARD const ESkeletonAsset* LoadSkeleton(INT32 InIndex)const;
		PE_NODISCARD static INT32 FindSkeletonIndex(const TArray<EString>& InPaths, const EString& InSkeletonName);
		// True when the mesh's source pair names this skeleton (preferred) or its loaded
		// resource matches it by name/count. Unregistered meshes are not silently accepted.
		PE_NODISCARD BOOL32 IsMeshCompatible(INT32 InMeshIndex, const ESkeleton* InSkeleton) const;
		// Keeps InCurrentIndex when compatible, otherwise returns the first compatible mesh.
		PE_NODISCARD INT32 ResolveMeshIndexForSkeleton(INT32 InCurrentIndex, const ESkeleton* InSkeleton) const;
		PE_NODISCARD INT32 GetPreferredMeshIndex() const { return PreferredMeshIndex; }
		// Resolves the mesh -> skeleton pair from AssetSources. Empty means the mesh has no
		// registered source pair and callers should fall back to the loaded resource.
		PE_NODISCARD static EString ResolveSkeletonAssetForMesh(const EString& InMeshAssetName);
		// Animation assets compatible with a source skeleton, used by the RetargetPose
		// preview source selector. Only registered AssetSources entries are listed.
		void RefreshAnimationAssets(const EString& InSkeletonName);
		PE_NODISCARD const TArray<EString>& GetAnimationAssetNames() const;
		PE_NODISCARD const ESkeletonAnimationAsset* LoadAnimationAsset(INT32 InIndex) const;
	private:
		TArray<EString> MeshPaths;
		TArray<EString> AnimationAssetNames;
		TArray<EString> SkeletonPaths;
		INT32 PreferredMeshIndex = -1;
	};

}

#endif
