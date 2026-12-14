#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	struct FAnimWorldRayHit
	{
	public:
		BOOL32	bHit = FALSE;
		Vector3	Position = Vector3::Zero();
		Vector3	Normal = Vector3::YVector();
	};

	/*
	* World queries the animation runtime needs. The skeletal mesh component implements this
	* over the physics scene so the animation module does not link against a specific physics
	* back-end.
	*/
	class IAnimWorldQuery
	{
	public:
		virtual ~IAnimWorldQuery() = default;
		// Casts InDirection from InOrigin against static ground geometry.
		PE_NODISCARD virtual BOOL32 RaycastGround(const Vector3& InOrigin
			, const Vector3& InDirection, FLOAT InMaxDistance, FAnimWorldRayHit& OutHit) const = 0;
	};

}
