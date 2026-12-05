#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>

namespace PigeonEngine
{
	class PWorld;

	/*
	* Animation-core scenarios that do not depend on imported content: skeleton hierarchy,
	* pose-graph sampling and the animation tick phase. Runs from the framework sanity pass at
	* editor startup, before the first asset-load drain.
	*/
	namespace EAnimationSanityCheck
	{
		void RunAllChecks(PWorld* InWorld, UINT32& InOutFailedCount);
	}
}

#endif
