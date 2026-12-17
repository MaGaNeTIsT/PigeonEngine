#pragma once

#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Retarget/AnimRetarget.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/SkeletonBinding.h>

namespace PigeonEngine
{

	struct FAnimGraphExternalContext;

	/*
	* Graph Retarget node. Clip mode samples a clip on another skeleton and solves it into the
	* graph's target skeleton. Pose-input mode (RetargetPose) instead consumes the full
	* source-skeleton pose the instance injected through FAnimGraphExternalContext.
	*
	* Both modes own a retargeter; the runtime keeps the source skeleton/retarget asset alive.
	*/
	class FAnimNode_GraphRetarget final : public FAnimNode
	{
	public:
		BOOL32 Configure(const EAnimGraphNode& InNode, const ESkeleton* InSourceSkeleton
			, const ESkeleton* InTargetSkeleton, const ESkeletonAnimation* InSourceAnimation
			, const EAnimRetarget* InRetarget, EString& OutError);
		BOOL32 ConfigurePoseInput(const EAnimGraphNode& InNode, const ESkeleton* InSourceSkeleton
			, const ESkeleton* InTargetSkeleton, const EAnimRetarget* InRetarget
			, const FAnimGraphExternalContext* InContext, EString& OutError);
		virtual void Update(const FAnimUpdateContext& InContext) override;
		virtual void Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const override;
		virtual void Pause() override;
		virtual void Resume() override;
		virtual void Stop() override;
		virtual void SetPlayRate(FLOAT InPlayRate) override;
		virtual void SetPositionSeconds(FLOAT InPositionSeconds) override;
		PE_NODISCARD BOOL32 IsPlaying() const override;
		virtual void GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const override;

	private:
		void SampleAndRetarget(BOOL32 bInApplyRootMotion = FALSE) const;
		void RetargetScratchPose() const;
		void UpdateSourcePoseInput() const;

	private:
		const ESkeleton*		SourceSkeleton = nullptr;
		const ESkeleton*		TargetSkeleton = nullptr;
		const ESkeletonAnimationClip*	Clip = nullptr;
		INT32					ClipIndex = -1;
		ESkeletonBinding		SourceBinding;
		EAnimationClipPlayer	SourcePlayer;
		FAnimRetargeter			Retargeter;
		mutable FAnimPose		SourceScratch;
		mutable FAnimPose		RetargetedPose;
		const FAnimGraphExternalContext*	ExternalContext = nullptr;
		BOOL32					bPoseInput = FALSE;
		mutable BOOL32			bWarnedSourcePoseMismatch = FALSE;
		mutable UINT32			ConsumedSourcePoseVersion = 0xFFFFFFFFu;
		mutable BOOL32			bLastRootMotionEnabled = FALSE;
	};

}
