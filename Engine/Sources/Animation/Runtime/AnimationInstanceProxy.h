#pragma once

#include <CoreMinimal.h>

#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Core/AnimationParameters.h>
#include <Animation/Core/SkeletonBinding.h>

namespace PigeonEngine
{

	/*
	* The evaluation-owned part of an anim instance.
	*
	* It holds the binding, the bone container, the pose graph and the shared parameter block,
	* so a future worker/proxy split can hand exactly these to the pose stage without touching
	* the component or the actor. Clip players, root motion, montage layers and the state
	* machine still live on EAnimInstance/its nodes; moving them here is part of the parallel
	* evaluation work, not this step.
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
