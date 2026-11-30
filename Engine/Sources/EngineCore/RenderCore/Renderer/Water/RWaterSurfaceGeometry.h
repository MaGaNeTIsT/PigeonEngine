#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <RHI/RHIResources.h>
#include <MeshAsset/MeshAsset.h>

namespace PigeonEngine
{

	/*
	* The procedural water grid in component local space. Tessellation or area changes rebuild
	* it; another geometry algorithm only needs to replace this class.
	*/
	class RWaterSurfaceGeometry final
	{
	public:
		BOOL32	Ensure(IRRHIDevice* InRenderDevice, UINT32 InTessellationX, UINT32 InTessellationZ
			, FLOAT InAreaSizeX, FLOAT InAreaSizeZ);
		void	Release(IRRHIDevice* InRenderDevice);

	public:
		PE_NODISCARD BOOL32	IsValid() const;
		PE_NODISCARD UINT32	GetIndexCount() const { return IndexBuffer.IndexCount; }
		PE_NODISCARD const RRHIIndexBuffer*	GetIndexBuffer() const { return &IndexBuffer; }
		PE_NODISCARD const RRHIVertexBuffer*	GetVertexBuffer(EVertexResourceType InType) const;

	private:
		RRHIVertexBuffer	PositionBuffer;
		RRHIVertexBuffer	NormalBuffer;
		RRHIVertexBuffer	TangentBuffer;
		RRHIVertexBuffer	UVBuffer;
		RRHIIndexBuffer		IndexBuffer;
		UINT32				TessellationX	= 0u;
		UINT32				TessellationZ	= 0u;
		FLOAT				AreaSizeX		= 0.f;
		FLOAT				AreaSizeZ		= 0.f;
	};

}	// namespace PigeonEngine
