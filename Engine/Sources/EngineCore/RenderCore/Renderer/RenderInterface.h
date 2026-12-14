#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class PCameraComponent;
	class PCaptureComponent;
	class PSkyLightComponent;
	class PDirectionalLightComponent;
	class PLocalLightComponent;
	class PPrimitiveComponent;
	class PStaticMeshComponent;
	class PSkeletalMeshComponent;
	class PBezierGrassComponent;

	class RSceneInterface
	{
	public:
		virtual void	ClearAll()			= 0;
		virtual void	UnbindErrorCheck()	= 0;
	public:
		virtual void	AddCamera(PCameraComponent* InComponent)						= 0;
		virtual void	RemoveCamera(PCameraComponent* InComponent)						= 0;
		virtual void	UpdateCamera(PCameraComponent* InComponent)						= 0;

		// A capture view. It lands in the same view list as a camera; what differs is the
		// description it publishes and that its image is a view asset rather than the device's.
		virtual void	AddCaptureView(PCaptureComponent* InComponent)					= 0;
		virtual void	RemoveCaptureView(PCaptureComponent* InComponent)				= 0;
		virtual void	UpdateCaptureView(PCaptureComponent* InComponent)				= 0;

		virtual void	AddSkyLight(PSkyLightComponent* InComponent)					= 0;
		virtual void	RemoveSkyLight(PSkyLightComponent* InComponent)					= 0;
		virtual void	UpdateSkyLight(PSkyLightComponent* InComponent)					= 0;

		virtual void	AddDirectionalLight(PDirectionalLightComponent* InComponent)	= 0;
		virtual void	RemoveDirectionalLight(PDirectionalLightComponent* InComponent)	= 0;
		virtual void	UpdateDirectionalLight(PDirectionalLightComponent* InComponent)	= 0;

		// A point light and a spot light are one entry point each way, because they share one
		// render list: the element carries its type, so nothing above the shading has to know
		// which of the two it is moving around.
		virtual void	AddLocalLight(PLocalLightComponent* InComponent)				= 0;
		virtual void	RemoveLocalLight(PLocalLightComponent* InComponent)				= 0;
		virtual void	UpdateLocalLight(PLocalLightComponent* InComponent)				= 0;

		virtual void	AddStaticMesh(PStaticMeshComponent* InComponent)				= 0;
		virtual void	RemoveStaticMesh(PStaticMeshComponent* InComponent)				= 0;
		virtual void	UpdateStaticMesh(PStaticMeshComponent* InComponent)				= 0;

		virtual void	AddSkeletalMesh(PSkeletalMeshComponent* InComponent)			= 0;
		virtual void	RemoveSkeletalMesh(PSkeletalMeshComponent* InComponent)			= 0;
		virtual void	UpdateSkeletalMesh(PSkeletalMeshComponent* InComponent)			= 0;

		virtual void	AddBezierGrass(PBezierGrassComponent* InComponent)				= 0;
		virtual void	RemoveBezierGrass(PBezierGrassComponent* InComponent)			= 0;
		virtual void	UpdateBezierGrass(PBezierGrassComponent* InComponent)			= 0;

		// The generic primitive path. A primitive reports what it is made of in a value
		// snapshot, and the render thread builds its proxy from that snapshot. New primitive
		// kinds use these instead of a typed entry point.
		virtual void	AddPrimitive(PPrimitiveComponent* InComponent)					= 0;
		virtual void	RemovePrimitive(PPrimitiveComponent* InComponent)				= 0;
		virtual void	UpdatePrimitive(PPrimitiveComponent* InComponent)				= 0;

		// The world level water switches. Enabled stops the whole stage - simulation, ground
		// capture and the surface draw - while the body resources stay allocated. A paused
		// body keeps its last valid image unless DrawPausedOutput is off; then it draws nothing.
		virtual void	SetWaterDrawPausedOutput(BOOL32 InIsEnabled)					= 0;
		virtual void	SetWaterEnabled(BOOL32 InIsEnabled)								= 0;
	public:
		RSceneInterface() {}
		RSceneInterface(const RSceneInterface& Other) {}
		virtual ~RSceneInterface() {}
		RSceneInterface& operator=(const RSceneInterface& Other) { return (*this); }
	};

};
