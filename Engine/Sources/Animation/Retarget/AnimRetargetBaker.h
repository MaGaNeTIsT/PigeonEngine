#pragma once

#include <Animation/Retarget/AnimRetargetSolver.h>

namespace PigeonEngine
{
	struct FAnimRetargetBakeOptions
	{
	public:
		EString				OutputAssetName;
		// Empty means every clip in the source asset.
		TArray<EString>		ClipNames;
		FLOAT				SampleRate = 30.0f;
		BOOL32				bReduceKeys = TRUE;
		BOOL32				bCopyNotifies = TRUE;
		BOOL32				bCopyFloatCurves = TRUE;
		BOOL32				bCopyTags = TRUE;
		BOOL32				bOverwrite = FALSE;
	};

	struct FAnimRetargetBakeResult
	{
	public:
		const class ESkeletonAnimationAsset*	Asset = nullptr;
		INT32										ClipCount = 0;
		INT32										KeyCount = 0;
		// Stable fingerprint of the definition, skeletons, source clips and options. BakeAndSave
		// writes it as a sidecar stamp so the demo can invalidate target-native MM bakes.
		UINT64										Fingerprint = 0u;
		// Additive bake copies the target reference clip into the output asset so the
		// existing Additive node can use it as the reference pose.
		EString										ReferenceClipName;
		INT32										ReferenceClipCount = 0;
		TArray<EString>							Warnings;
	};

	/*
	* Fingerprint of every input that can change an offline retarget bake. It only hashes
	* stable content (JSON, skeleton bones, clip identity/keys and options), so the value can
	* be compared across process restarts.
	*/
	UINT64 ComputeRetargetBakeFingerprint(const EAnimRetarget& InDefinition
		, const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
		, const ESkeletonAnimation& InSourceAnimation
		, const FAnimRetargetBakeOptions& InOptions
		, const ESkeletonAnimation* InTargetReferenceAnimation = nullptr);

	/*
	* Offline bake: samples a source animation asset, retargets every frame and writes a
	* target-skeleton animation resource. BakeResource keeps everything in memory for the
	* editor preview; BakeAndSave also publishes the PAsset.
	*/
	class FAnimRetargetBaker
	{
	public:
		BOOL32	BakeResource(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const EAnimRetarget& InDefinition, const ESkeletonAnimation& InSourceAnimation
			, const FAnimRetargetBakeOptions& InOptions, ESkeletonAnimation*& OutResource
			, FAnimRetargetBakeResult& OutResult, EString& OutError
			, const ESkeletonAnimation* InTargetReferenceAnimation = nullptr);
#if ENGINE_EDITOR_ONLY
		BOOL32	BakeAndSave(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const EAnimRetarget& InDefinition, const ESkeletonAnimation& InSourceAnimation
			, const FAnimRetargetBakeOptions& InOptions, FAnimRetargetBakeResult& OutResult
			, EString& OutError);
#endif

	private:
		BOOL32	BuildTargetClip(const ESkeleton& InSourceSkeleton, const ESkeleton& InTargetSkeleton
			, const FAnimRetargeter& InRetargeter, const ESkeletonAnimation& InSourceAnimation
			, const ESkeletonAnimationClip& InSourceClip, INT32 InSourceClipIndex
			, const FAnimRetargetBakeOptions& InOptions, ESkeletonAnimationClip& OutClip
			, INT32& OutKeyCount, TArray<EString>& OutWarnings
			, const ESkeletonAnimationClip* InSourceReferenceClip = nullptr
			, const ESkeletonAnimationClip* InTargetReferenceClip = nullptr
			, const ESkeletonBinding* InTargetReferenceBinding = nullptr
			, INT32 InSourceReferenceClipIndex = -1, INT32 InTargetReferenceClipIndex = -1
			, BOOL32 InIsSyncReferenceTime = FALSE) const;
	};
}
