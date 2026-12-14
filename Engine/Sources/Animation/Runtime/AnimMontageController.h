#pragma once

#include <Animation/Graph/AnimationGraphSlot.h>

namespace PigeonEngine
{

	/*
	* Owns the instance's montage layer stack. The stack address is what the fixed Slot node
	* and the graph external context point at, so this object is a stable value member of
	* EAnimInstance and must never be copied or moved. Playback/commit orchestration still
	* lives on the instance until the controller extraction is completed.
	*/
	class FAnimMontageController
	{
	public:
		FAnimMontageStack Stack;
	};

}
