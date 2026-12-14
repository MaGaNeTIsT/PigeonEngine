#pragma once

#include <CoreMinimal.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Core/AnimationParameters.h>
#include <Animation/Core/SkeletonBinding.h>

namespace PigeonEngine
{

	/*
	* Evaluation-facing core of an anim instance: binding, bone container, pose graph and the
	* shared parameter block. Advance (game thread) advances clocks, gameplay state and node
	* wiring. EvaluatePose is const, reads this state plus immutable node/asset data, writes
	* only the output bone pool and per-instance mutable scratch, and returns root motion
	* through an out parameter. A worker may evaluate one proxy at a time; the game thread
	* waits before the next Advance/Commit and before render snapshots read the pool.
	*
	* Value member of EAnimInstance on purpose: its address is what graph nodes keep as raw
	* pointers, and EAnimInstance is non-copyable/non-movable.
	*/
	struct FAnimInstanceProxy
	{
	public:
		ESkeletonBinding	Binding;
		FBoneContainer		BoneContainer;
		FAnimGraphInstance	Graph;
		FAnimParameterBlock	Parameters;

	public:
		void Unbind();
	};

}
