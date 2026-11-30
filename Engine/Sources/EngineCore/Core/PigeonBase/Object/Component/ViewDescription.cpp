#include "ViewDescription.h"

namespace PigeonEngine
{

	void BuildViewProjection(FRenderViewDescription& InOutDescription)
	{
		const ECameraViewInfo& ViewInfo = InOutDescription.ViewInfo;
		EViewMatrix& ViewMatrix = InOutDescription.ViewMatrix;

		if (InOutDescription.ProjectionType == EViewProjectionType::VIEW_PROJECTION_ORTHOGRAPHIC)
		{
			const FLOAT HalfWidth = InOutDescription.OrthoExtents.x * 0.5f;
			const FLOAT HalfHeight = InOutDescription.OrthoExtents.y * 0.5f;
			// The bounds are view space: a top down view whose local X and Y are world X and Z
			// covers the region the extents state, which is what a ground capture needs.
			ViewMatrix.GenerateOrthographicProjectPart(-HalfWidth, HalfHeight, HalfWidth, -HalfHeight
				, ViewInfo.NearDist, ViewInfo.FarDist);
			InOutDescription.ViewFrustum.GenerateOrthographicFrustumInfo(-HalfWidth, HalfHeight, HalfWidth, -HalfHeight
				, ViewInfo.NearDist, ViewInfo.FarDist);
		}
		else
		{
			const EViewport& Viewport = ViewInfo.Viewport;
			const FLOAT AspectRatio = ((Viewport.Height != 0.f) ? (Viewport.Width / Viewport.Height) : 1.f);
			ViewMatrix.GeneratePerspectiveProjectPart(Viewport, ViewInfo.FovAngleY, ViewInfo.NearDist, ViewInfo.FarDist);
			InOutDescription.ViewFrustum.GeneratePerspectiveFrustumInfo(ViewInfo.FovAngleY, AspectRatio
				, ViewInfo.NearDist, ViewInfo.FarDist);
		}

		ViewMatrix.GenerateViewPart(InOutDescription.Transform.WorldLocation, InOutDescription.Transform.WorldRotation);
		ViewMatrix.GenerateFinalMatrix();

		// The frustum is generated in view space and the cull tests in world space. The corner
		// transform is in place, so it runs on the corners this build just generated.
		InOutDescription.ViewFrustum.GeneratePlaneWorldSpace(InOutDescription.Transform.WorldLocation, InOutDescription.Transform.WorldRotation);
		InOutDescription.ViewFrustum.GenerateSeparatingProjectionWorldSpace();
	}

}	// namespace PigeonEngine
