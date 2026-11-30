#include "RWaterSurfaceGeometry.h"

namespace PigeonEngine
{

	static BOOL32 CreateVertexBuffer(IRRHIDevice* InRenderDevice, RRHIVertexBuffer& OutBuffer
		, const void* InData, const UINT64 InByteSize, const UINT32 InStride, const UINT32 InVertexCount)
	{
		if ((!InRenderDevice) || (!InData) || (InByteSize == 0u))
		{
			return FALSE;
		}
		RRHISubresourceData SubData(reinterpret_cast<const UINT8*>(InData), InByteSize, 0u, 0u);
		if (!OutBuffer.Create(InRenderDevice
			, RBufferDesc(InByteSize, static_cast<UINT8>(RBindFlagType::BIND_VERTEX_BUFFER), 0u)
			, &SubData))
		{
			return FALSE;
		}
		OutBuffer.Stride = InStride;
		OutBuffer.VertexCount = InVertexCount;
		return TRUE;
	}

	BOOL32 RWaterSurfaceGeometry::Ensure(IRRHIDevice* InRenderDevice, const UINT32 InTessellationX
		, const UINT32 InTessellationZ, const FLOAT InAreaSizeX, const FLOAT InAreaSizeZ)
	{
		if (!InRenderDevice)
		{
			return FALSE;
		}
		const UINT32 UsedTessellationX = EMath::Max(1u, InTessellationX);
		const UINT32 UsedTessellationZ = EMath::Max(1u, InTessellationZ);
		if ((IsValid() != FALSE) && (TessellationX == UsedTessellationX) && (TessellationZ == UsedTessellationZ)
			&& (AreaSizeX == InAreaSizeX) && (AreaSizeZ == InAreaSizeZ))
		{
			return TRUE;
		}

		Release(InRenderDevice);

		const UINT32 VertexNumX = UsedTessellationX + 1u;
		const UINT32 VertexNumZ = UsedTessellationZ + 1u;
		const UINT32 VertexNum = VertexNumX * VertexNumZ;

		TArray<Vector3> Positions;
		TArray<Vector3> Normals;
		TArray<Vector4> Tangents;
		TArray<Vector2> UVs;
		Positions.SetNum(VertexNum);
		Normals.SetNum(VertexNum);
		Tangents.SetNum(VertexNum);
		UVs.SetNum(VertexNum);
		for (UINT32 ZIndex = 0u; ZIndex < VertexNumZ; ZIndex++)
		{
			const FLOAT V = static_cast<FLOAT>(ZIndex) / static_cast<FLOAT>(UsedTessellationZ);
			const FLOAT LocalZ = (V - 0.5f) * InAreaSizeZ;
			for (UINT32 XIndex = 0u; XIndex < VertexNumX; XIndex++)
			{
				const FLOAT U = static_cast<FLOAT>(XIndex) / static_cast<FLOAT>(UsedTessellationX);
				const UINT32 VertexIndex = (ZIndex * VertexNumX) + XIndex;
				Positions[VertexIndex] = Vector3((U - 0.5f) * InAreaSizeX, 0.f, LocalZ);
				Normals[VertexIndex] = Vector3(0.f, 1.f, 0.f);
				Tangents[VertexIndex] = Vector4(1.f, 0.f, 0.f, 1.f);
				UVs[VertexIndex] = Vector2(U, V);
			}
		}

		TArray<UINT32> Indices;
		Indices.Reserve(UsedTessellationX * UsedTessellationZ * 6u);
		for (UINT32 ZIndex = 0u; ZIndex < UsedTessellationZ; ZIndex++)
		{
			for (UINT32 XIndex = 0u; XIndex < UsedTessellationX; XIndex++)
			{
				const UINT32 Vertex00 = (ZIndex * VertexNumX) + XIndex;
				const UINT32 Vertex10 = Vertex00 + 1u;
				const UINT32 Vertex01 = Vertex00 + VertexNumX;
				const UINT32 Vertex11 = Vertex01 + 1u;
				Indices.Add(Vertex00);
				Indices.Add(Vertex01);
				Indices.Add(Vertex10);
				Indices.Add(Vertex10);
				Indices.Add(Vertex01);
				Indices.Add(Vertex11);
			}
		}

		if (!CreateVertexBuffer(InRenderDevice, PositionBuffer, Positions.GetData()
			, static_cast<UINT64>(sizeof(Vector3)) * VertexNum, static_cast<UINT32>(sizeof(Vector3)), VertexNum))
		{
			Release(InRenderDevice);
			return FALSE;
		}
		if (!CreateVertexBuffer(InRenderDevice, NormalBuffer, Normals.GetData()
			, static_cast<UINT64>(sizeof(Vector3)) * VertexNum, static_cast<UINT32>(sizeof(Vector3)), VertexNum))
		{
			Release(InRenderDevice);
			return FALSE;
		}
		if (!CreateVertexBuffer(InRenderDevice, TangentBuffer, Tangents.GetData()
			, static_cast<UINT64>(sizeof(Vector4)) * VertexNum, static_cast<UINT32>(sizeof(Vector4)), VertexNum))
		{
			Release(InRenderDevice);
			return FALSE;
		}
		if (!CreateVertexBuffer(InRenderDevice, UVBuffer, UVs.GetData()
			, static_cast<UINT64>(sizeof(Vector2)) * VertexNum, static_cast<UINT32>(sizeof(Vector2)), VertexNum))
		{
			Release(InRenderDevice);
			return FALSE;
		}

		const UINT64 IndexByteSize = static_cast<UINT64>(sizeof(UINT32)) * static_cast<UINT64>(Indices.Num<UINT32>());
		RRHISubresourceData IndexSubData(reinterpret_cast<const UINT8*>(Indices.GetData()), IndexByteSize, 0u, 0u);
		if (!IndexBuffer.Create(InRenderDevice
			, RBufferDesc(IndexByteSize, static_cast<UINT8>(RBindFlagType::BIND_INDEX_BUFFER), static_cast<UINT32>(sizeof(UINT32)))
			, &IndexSubData))
		{
			Release(InRenderDevice);
			return FALSE;
		}
		IndexBuffer.IndexCount = Indices.Num<UINT32>();
		IndexBuffer.Format = ERHIIndexFormat::RHI_INDEX_FORMAT_UINT32;

		TessellationX = UsedTessellationX;
		TessellationZ = UsedTessellationZ;
		AreaSizeX = InAreaSizeX;
		AreaSizeZ = InAreaSizeZ;
		return TRUE;
	}

	void RWaterSurfaceGeometry::Release(IRRHIDevice* InRenderDevice)
	{
		PositionBuffer.ReleaseGPU(InRenderDevice);
		NormalBuffer.ReleaseGPU(InRenderDevice);
		TangentBuffer.ReleaseGPU(InRenderDevice);
		UVBuffer.ReleaseGPU(InRenderDevice);
		IndexBuffer.ReleaseGPU(InRenderDevice);
		TessellationX = 0u;
		TessellationZ = 0u;
		AreaSizeX = 0.f;
		AreaSizeZ = 0.f;
	}

	BOOL32 RWaterSurfaceGeometry::IsValid() const
	{
		return (((TessellationX > 0u) && (TessellationZ > 0u)) ? TRUE : FALSE);
	}

	const RRHIVertexBuffer* RWaterSurfaceGeometry::GetVertexBuffer(const EVertexResourceType InType) const
	{
		switch (InType)
		{
		case EVertexResourceType::VERTEX_RESOURCE_TYPE_POSITION:
			return &PositionBuffer;
		case EVertexResourceType::VERTEX_RESOURCE_TYPE_NORMAL:
			return &NormalBuffer;
		case EVertexResourceType::VERTEX_RESOURCE_TYPE_TANGENT:
			return &TangentBuffer;
		case EVertexResourceType::VERTEX_RESOURCE_TYPE_UV:
			return &UVBuffer;
		default:
			return nullptr;
		}
	}

}	// namespace PigeonEngine
