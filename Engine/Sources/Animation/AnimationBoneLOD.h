#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class ESkeleton;

	namespace EAnimationBoneLOD
	{
		// Engine animation LOD count. 0 is full detail; higher levels remove outer bone layers
		// until the skeleton core is reached. It is intentionally independent from the raw
		// hierarchy-depth threshold used by the binding/container.
		constexpr INT32 MaxLevel = 12;

		// Longest root-to-leaf hierarchy depth of the skeleton (root depth 0).
		INT32 ComputeMaxBoneDepth(const ESkeleton& InSkeleton);

		// Maps an animation LOD level to the effective hierarchy-depth threshold:
		// level 0 -> 0 (all bones), level MaxLevel -> core depth (not all bones).
		INT32 ResolveDepthFromLevel(INT32 InLevel, INT32 InMaxBoneDepth);
	}

}
