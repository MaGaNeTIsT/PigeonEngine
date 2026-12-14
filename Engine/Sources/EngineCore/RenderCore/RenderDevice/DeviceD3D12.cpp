#include "DeviceD3D12.h"
#include "D3D12Native.h"
#include "CommandListD3D12.h"
#include "CommandExecutorD3D12.h"
#include "CommandPacketsD3D12.h"
#include "DXGIFormatTranslate.h"
#include <CoreMinimal.h>
#include <Config/EngineConfig.h>
#include <Development/Profiler.h>
#include <RHI/RRHIBindlessManager.h>
// Unconditional on purpose: the header defines PE_LOG_* as no-ops outside editor builds, and
// this file logs from paths that are compiled in every configuration.
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{
	// CD3DX12 replacements (d3dx12.h not available in this SDK)
	static inline D3D12_CPU_DESCRIPTOR_HANDLE OffsetCPUHandle(D3D12_CPU_DESCRIPTOR_HANDLE InBase, UINT32 InOffset, UINT32 InDescriptorSize) noexcept
	{
		D3D12_CPU_DESCRIPTOR_HANDLE Result = InBase;
		Result.ptr += static_cast<SIZE_T>(InOffset) * static_cast<SIZE_T>(InDescriptorSize);
		return Result;
	}
	static inline D3D12_GPU_DESCRIPTOR_HANDLE OffsetGPUHandle(D3D12_GPU_DESCRIPTOR_HANDLE InBase, UINT32 InOffset, UINT32 DescriptorSize) noexcept
	{
		D3D12_GPU_DESCRIPTOR_HANDLE Result = InBase;
		Result.ptr += static_cast<UINT64>(InOffset) * static_cast<UINT64>(DescriptorSize);
		return Result;
	}

	// One shot 80% warning for a fixed descriptor budget. A pool that grows does not need one:
	// its capacity is only the chunks it happens to hold, and the next allocation adds a chunk.
	static void WarnDescriptorBudget(const CHAR* InPoolName, const UINT32 InUsed, const UINT32 InCapacity, BOOL32& bInOutWarned)
	{
		if ((bInOutWarned != FALSE) || (InCapacity == 0u))
		{
			return;
		}
		if ((static_cast<UINT64>(InUsed) * 5ull) < (static_cast<UINT64>(InCapacity) * 4ull))
		{
			return;
		}
		bInOutWarned = TRUE;
		EString Message(PE_TEXT("[DeviceD3D12] Descriptor budget '"));
		Message += InPoolName;
		Message += EString(PE_TEXT("' is at ")) + ToString(InUsed)
			+ EString(PE_TEXT("/")) + ToString(InCapacity) + EString(PE_TEXT(" (>= 80%)."));
		PE_LOG_WARN(Message);
	}

	// =========================================================================
	// Static translation helpers
	// =========================================================================

	void RDeviceD3D12::TranslateResourceFormat(DXGI_FORMAT& OutFormat, RFormatType InFormat) noexcept
	{
		// The table is not in this file: it is shared with the D3D11 back-end
		// (RenderDevice/DXGIFormatTranslate), because two copies of it is how a format ends
		// up supported on one API and missing on the other. A format the table does not
		// carry is reported there instead of turning into DXGI_FORMAT_UNKNOWN in silence.
		RDXGIFormatTranslate::TranslateToDXGI(OutFormat, InFormat);
	}

	// Returns a pointer into a static literal table, never a temporary: the API keeps the pointer
	// until CreatePipelineState, and an EString returned by value would be destroyed at the end of
	// the calling expression (which is what this used to do).
	static const CHAR* GetSemanticName(RShaderSemanticType InType) noexcept
	{
		// Semantic types are bitflags; find the set bit index to look up the name.
		constexpr const UINT16 SemanticLookup[] =
		{
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_PSIZE),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_POSITIONT),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_BINORMAL),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_BLENDWEIGHT),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_BLENDINDICES),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_COLOR),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_TANGENT),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_NORMAL),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_POSITION),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_TEXCOORD),
		};
		static const CHAR* const SemanticNames[] =
		{
			"PSIZE",
			"POSITIONT",
			"BINORMAL",
			"BLENDWEIGHT",
			"BLENDINDICES",
			"COLOR",
			"TANGENT",
			"NORMAL",
			"POSITION",
			"TEXCOORD"
		};
		constexpr UINT32 SemanticCount = PE_ARRAYSIZE(SemanticLookup);
		const UINT16 Value = static_cast<UINT16>(InType) & 0xffc0u;
		for (UINT32 i = 0u; i < SemanticCount; i++)
		{
			if (Value == SemanticLookup[i])
			{
				return SemanticNames[i];
			}
		}
		Check((FALSE), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Semantic")));
		return "UNKNOWN";
	}

	static UINT32 GetSemanticIndex(RShaderSemanticType InType) noexcept
	{
		constexpr const UINT16 SemanticLookup[] =
		{
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_PSIZE),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_POSITIONT),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_BINORMAL),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_BLENDWEIGHT),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_BLENDINDICES),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_COLOR),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_TANGENT),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_NORMAL),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_POSITION),
			static_cast<UINT16>(RShaderSemanticType::SHADER_SEMANTIC_TEXCOORD),
		};
		constexpr UINT32 SemanticCount = PE_ARRAYSIZE(SemanticLookup);
		const UINT32 Index = static_cast<UINT32>(InType) & 0xfu;
		const UINT16 Value = static_cast<UINT16>(InType) & 0xffc0u;
		for (UINT32 i = 0u; i < SemanticCount; i++)
		{
			if (Value == SemanticLookup[i])
			{
				return Index;
			}
		}
		Check((FALSE), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Semantic")));
		constexpr UINT32 MaxUint32 = static_cast<UINT32>(-1);
		return MaxUint32;
	}

	// Maps one input element to the API format that reads its bytes. The scalar width
	// (MemberStride) picks the channel size and MemberNum the component count, so the same
	// descriptor can describe 32 bit floats, 16 bit half floats and packed normalized bytes.
	// A width of 0 means "the class's natural one" (32 bit for float / int / uint, 8 bit for
	// normalized), which keeps a descriptor built before the width was part of the layout working
	// exactly as it did.
	// Combinations the API has no format for (8 bit float, 3 channel 8 / 16 bit, 32 bit
	// normalized) answer UNKNOWN; the caller refuses the pipeline instead of handing the driver a
	// format that would read the wrong bytes.
	static DXGI_FORMAT InputLayoutMemberFormatToDXGIFormat(RInputLayoutFormatType InFormat, UINT32 InMemberStride, UINT32 InMemberNum) noexcept
	{
		// Rows are the four format classes in RInputLayoutFormatType order, columns the component
		// count 0..4; entry [class][count].
		constexpr DXGI_FORMAT OneByteFormats[4][5] =
		{
			// 8 bit floats do not exist.
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_UNKNOWN,		DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_UNKNOWN },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R8_SINT,	DXGI_FORMAT_R8G8_SINT,		DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R8G8B8A8_SINT },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R8_UINT,	DXGI_FORMAT_R8G8_UINT,		DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R8G8B8A8_UINT },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R8_UNORM,	DXGI_FORMAT_R8G8_UNORM,		DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R8G8B8A8_UNORM }
		};
		constexpr DXGI_FORMAT TwoByteFormats[4][5] =
		{
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16_FLOAT,	DXGI_FORMAT_R16G16_FLOAT,	DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16G16B16A16_FLOAT },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16_SINT,	DXGI_FORMAT_R16G16_SINT,	DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16G16B16A16_SINT },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16_UINT,	DXGI_FORMAT_R16G16_UINT,	DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16G16B16A16_UINT },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16_UNORM,	DXGI_FORMAT_R16G16_UNORM,	DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R16G16B16A16_UNORM }
		};
		constexpr DXGI_FORMAT FourByteFormats[4][5] =
		{
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R32_FLOAT,	DXGI_FORMAT_R32G32_FLOAT,	DXGI_FORMAT_R32G32B32_FLOAT,	DXGI_FORMAT_R32G32B32A32_FLOAT },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R32_SINT,	DXGI_FORMAT_R32G32_SINT,	DXGI_FORMAT_R32G32B32_SINT,		DXGI_FORMAT_R32G32B32A32_SINT },
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_R32_UINT,	DXGI_FORMAT_R32G32_UINT,	DXGI_FORMAT_R32G32B32_UINT,		DXGI_FORMAT_R32G32B32A32_UINT },
			// 32 bit normalized data is not a thing the API can read.
			{ DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_UNKNOWN,	DXGI_FORMAT_UNKNOWN,		DXGI_FORMAT_UNKNOWN,			DXGI_FORMAT_UNKNOWN }
		};

		const UINT32 FormatIndex = ((InFormat < RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_COUNT)
			? static_cast<UINT32>(InFormat) : static_cast<UINT32>(RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_COUNT));
		const UINT32 ComponentIndex = ((InMemberNum < 4u) ? InMemberNum : 4u);

		const UINT32 Stride = ((InMemberStride == 0u)
			? ((InFormat == RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UNORM) ? 1u : 4u)
			: InMemberStride);
		switch (Stride)
		{
		case 1u:
			return ((FormatIndex < 4u) ? OneByteFormats[FormatIndex][ComponentIndex] : DXGI_FORMAT_UNKNOWN);
		case 2u:
			return ((FormatIndex < 4u) ? TwoByteFormats[FormatIndex][ComponentIndex] : DXGI_FORMAT_UNKNOWN);
		case 4u:
			return ((FormatIndex < 4u) ? FourByteFormats[FormatIndex][ComponentIndex] : DXGI_FORMAT_UNKNOWN);
		default:
			return DXGI_FORMAT_UNKNOWN;
		}
	}

	static D3D12_COMPARISON_FUNC TranslateComparisonFunc(RComparisonFunctionType InFunc) noexcept
	{
		constexpr D3D12_COMPARISON_FUNC D3DComparisonFunc[] =
		{
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_ALWAYS,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_NEVER,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_LESS,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_EQUAL,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_LESS_EQUAL,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_GREATER,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_NOT_EQUAL,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_GREATER_EQUAL,
			D3D12_COMPARISON_FUNC::D3D12_COMPARISON_FUNC_ALWAYS
		};
		const UINT8 Func = static_cast<UINT8>(InFunc);
		Check(((Func > 0u) && (Func < (PE_ARRAYSIZE(D3DComparisonFunc)))), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Comparison Func")));
		return (D3DComparisonFunc[Func]);
	}

	static UINT64 CombineHashBlendDesc(const RBlendDesc& InBlend) noexcept
	{
		UINT64 Hash;
		auto HashCombine = [&Hash](UINT64 InValue)
		{
			Hash ^= InValue + 0x9e3779b97f4a7c15ull + (Hash << 6) + (Hash >> 2);
		};

		auto StateHashCombine = [&Hash, &HashCombine](const RBlendState& InState)
		{
			HashCombine(InState.BlendEnable ? 1ull : 0ull);
			HashCombine(static_cast<UINT64>(InState.SrcBlend));
			HashCombine(static_cast<UINT64>(InState.DstBlend));
			HashCombine(static_cast<UINT64>(InState.BlendOp));
			HashCombine(static_cast<UINT64>(InState.SrcBlendAlpha));
			HashCombine(static_cast<UINT64>(InState.DstBlendAlpha));
			HashCombine(static_cast<UINT64>(InState.BlendOpAlpha));
			HashCombine(static_cast<UINT64>(InState.RenderTargetWriteMask));
		};

		HashCombine(((InBlend.AlphaToCoverageEnable) ? 2ull : 1ull) | ((InBlend.IndependentBlendEnable) ? 8ull : 4ull));

		const INT32 NumBlendStates = InBlend.BlendStates.Num<INT32>();
		if (NumBlendStates > 0)
		{
			StateHashCombine(InBlend.BlendStates[0]);
		}
		if (InBlend.IndependentBlendEnable)
		{
			for (INT32 Idx = 1; Idx < NumBlendStates; Idx++)
			{
				StateHashCombine(InBlend.BlendStates[Idx]);
			}
		}

		return Hash;
	}

	void RDeviceD3D12::TranslateInputElementDesc(D3D12_INPUT_ELEMENT_DESC& OutDesc, const RInputLayoutDesc& InDesc) noexcept
	{
		// Literal from a static table: it stays valid until the pipeline state is created, which is
		// how long the API keeps this pointer.
		OutDesc.SemanticName = GetSemanticName(InDesc.SemanticName);
		OutDesc.SemanticIndex = GetSemanticIndex(InDesc.SemanticName);
		OutDesc.Format = InputLayoutMemberFormatToDXGIFormat(InDesc.MemberFormat, InDesc.MemberStride, InDesc.MemberNum);
		OutDesc.InputSlot = InDesc.InputSlot;
		// The caller may declare where the element sits inside its vertex, which is what an
		// interleaved or padded stream needs; the sentinel means the API's own appending rule.
		OutDesc.AlignedByteOffset = ((InDesc.UsesAppendOffset() != FALSE)
			? D3D12_APPEND_ALIGNED_ELEMENT : static_cast<UINT>(InDesc.AlignedByteOffset));
		OutDesc.InputSlotClass = (InDesc.InputSlotClass == RInputClassificationType::INPUT_PER_INSTANCE_DATA)
			? D3D12_INPUT_CLASSIFICATION::D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA
			: D3D12_INPUT_CLASSIFICATION::D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
		OutDesc.InstanceDataStepRate = InDesc.InstanceDataStepRate;
	}

	void RDeviceD3D12::TranslatePrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY& OutTopology, RPrimitiveTopologyType InTopology) noexcept
	{
		constexpr const D3D_PRIMITIVE_TOPOLOGY TopologyList[] =
		{
			D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_UNDEFINED,
			D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_POINTLIST,
			D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_LINELIST,
			D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_LINESTRIP,
			D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST,
			D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
		};
		OutTopology = D3D_PRIMITIVE_TOPOLOGY::D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
		const UINT8 TopologyIdx = static_cast<UINT8>(InTopology);
		constexpr UINT32 NumTopologyList = PE_ARRAYSIZE(TopologyList);
		if (TopologyIdx < NumTopologyList)
		{
			OutTopology = TopologyList[TopologyIdx];
		}
	}

	void RDeviceD3D12::TranslateResourceStates(D3D12_RESOURCE_STATES& OutStates, UINT16 InStates) noexcept
	{
		OutStates = D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_COMMON;
		if (InStates == static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_COMMON))
		{
			OutStates = D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_COMMON;
			return;
		}
		UINT32 Result = D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_COMMON;
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_VERTEX_BUFFER))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_INDEX_BUFFER))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_INDEX_BUFFER;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_CONSTANT_BUFFER))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_RENDER_TARGET;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_WRITE))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_DEPTH_WRITE;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_READ))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_DEPTH_READ;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_COPY_SOURCE))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_COPY_SOURCE;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_COPY_DEST))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_COPY_DEST;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_PRESENT))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_PRESENT;
		}
		if (InStates & static_cast<UINT16>(ERHIResourceState::RHI_RESOURCE_STATE_INDIRECT_ARGUMENT))
		{
			Result |= D3D12_RESOURCE_STATES::D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
		}
		OutStates = static_cast<D3D12_RESOURCE_STATES>(Result);
	}

	void RDeviceD3D12::TranslateCullMode(D3D12_CULL_MODE& OutCull, RCullModeType InCull) noexcept
	{
		switch (InCull)
		{
			case RCullModeType::CULL_NONE:
				OutCull = D3D12_CULL_MODE::D3D12_CULL_MODE_NONE;
				break;
			case RCullModeType::CULL_FRONT:
				OutCull = D3D12_CULL_MODE::D3D12_CULL_MODE_FRONT;
				break;
			case RCullModeType::CULL_BACK:
				OutCull = D3D12_CULL_MODE::D3D12_CULL_MODE_BACK;
				break;
			default:
				Check((FALSE), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Cull Mode")));
				break;
		}
	}

	void RDeviceD3D12::TranslateFillMode(D3D12_FILL_MODE& OutFill, RFillModeType InFill) noexcept
	{
		switch (InFill)
		{
			case RFillModeType::FILL_WIREFRAME:
				OutFill = D3D12_FILL_MODE::D3D12_FILL_MODE_WIREFRAME;
				break;
			case RFillModeType::FILL_SOLID:
				OutFill = D3D12_FILL_MODE::D3D12_FILL_MODE_SOLID;
				break;
			default:
				Check((FALSE), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Fill Mode")));
				break;
		}
	}

	void RDeviceD3D12::TranslateRenderTargetBlendDesc(D3D12_BLEND_DESC& OutBlend, const RBlendDesc& InBlend) noexcept
	{
		const INT32 BlendStateNum = InBlend.BlendStates.Num<INT32>();
		if ((BlendStateNum <= 0) || (BlendStateNum > 8))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create blend state check failed.")));
			return;
		}

		auto TranslateD3DBlendState = [](D3D12_RENDER_TARGET_BLEND_DESC& OutBlend, const RBlendState& InBlendState)->void
		{
			{
				OutBlend.BlendEnable				= (InBlendState.BlendEnable ? TRUE : FALSE);
				OutBlend.LogicOpEnable				= FALSE;		// TODO
				OutBlend.SrcBlend					= D3D12_BLEND::D3D12_BLEND_ONE;
				OutBlend.DestBlend					= D3D12_BLEND::D3D12_BLEND_ZERO;
				OutBlend.BlendOp					= D3D12_BLEND_OP::D3D12_BLEND_OP_ADD;
				OutBlend.SrcBlendAlpha				= D3D12_BLEND::D3D12_BLEND_ONE;
				OutBlend.DestBlendAlpha				= D3D12_BLEND::D3D12_BLEND_ZERO;
				OutBlend.BlendOpAlpha				= D3D12_BLEND_OP::D3D12_BLEND_OP_ADD;
				OutBlend.LogicOp					= D3D12_LOGIC_OP::D3D12_LOGIC_OP_CLEAR;	// TODO
				OutBlend.RenderTargetWriteMask		= D3D12_COLOR_WRITE_ENABLE::D3D12_COLOR_WRITE_ENABLE_ALL;
			}

			if (InBlendState.BlendEnable)
			{
				auto TranslateBlendOption = [](RBlendOptionType InOpt) -> D3D12_BLEND
				{
					constexpr D3D12_BLEND D3DBlend[] =
					{
						D3D12_BLEND::D3D12_BLEND_ZERO,
						D3D12_BLEND::D3D12_BLEND_ZERO,
						D3D12_BLEND::D3D12_BLEND_ONE,
						D3D12_BLEND::D3D12_BLEND_SRC_COLOR,
						D3D12_BLEND::D3D12_BLEND_INV_SRC_COLOR,
						D3D12_BLEND::D3D12_BLEND_SRC_ALPHA,
						D3D12_BLEND::D3D12_BLEND_INV_SRC_ALPHA,
						D3D12_BLEND::D3D12_BLEND_DEST_ALPHA,
						D3D12_BLEND::D3D12_BLEND_INV_DEST_ALPHA,
						D3D12_BLEND::D3D12_BLEND_DEST_COLOR,
						D3D12_BLEND::D3D12_BLEND_INV_DEST_COLOR,
						D3D12_BLEND::D3D12_BLEND_SRC_ALPHA_SAT,
						D3D12_BLEND::D3D12_BLEND_BLEND_FACTOR,
						D3D12_BLEND::D3D12_BLEND_INV_BLEND_FACTOR
					};
					// Referenced by the Check below only, which compiles to nothing in Shipping.
					[[maybe_unused]] constexpr UINT32 NumD3DBlends = PE_ARRAYSIZE(D3DBlend);
					const UINT8 BlendOpt = static_cast<UINT8>(InOpt);
					Check(((BlendOpt > 0u) && (BlendOpt < NumD3DBlends)), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Blend Type")));
					return (D3DBlend[BlendOpt]);
				};
				auto TranslateBlendOp = [](RBlendOperationType InOp) -> D3D12_BLEND_OP
				{
					constexpr D3D12_BLEND_OP D3DBlendOp[] =
					{
						D3D12_BLEND_OP::D3D12_BLEND_OP_ADD,
						D3D12_BLEND_OP::D3D12_BLEND_OP_ADD,
						D3D12_BLEND_OP::D3D12_BLEND_OP_SUBTRACT,
						D3D12_BLEND_OP::D3D12_BLEND_OP_REV_SUBTRACT,
						D3D12_BLEND_OP::D3D12_BLEND_OP_MIN,
						D3D12_BLEND_OP::D3D12_BLEND_OP_MAX
					};
					// Referenced by the Check below only, which compiles to nothing in Shipping.
					[[maybe_unused]] constexpr UINT32 NumD3DBlendOps = PE_ARRAYSIZE(D3DBlendOp);
					const UINT8 BlendOp = static_cast<UINT8>(InOp);
					Check(((BlendOp > 0u) && (BlendOp < NumD3DBlendOps)), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Blend Op Type")));
					return (D3DBlendOp[BlendOp]);
				};
				OutBlend.SrcBlend = TranslateBlendOption(InBlendState.SrcBlend);
				OutBlend.DestBlend = TranslateBlendOption(InBlendState.DstBlend);
				OutBlend.BlendOp = TranslateBlendOp(InBlendState.BlendOp);
				OutBlend.SrcBlendAlpha = TranslateBlendOption(InBlendState.SrcBlendAlpha);
				OutBlend.DestBlendAlpha = TranslateBlendOption(InBlendState.DstBlendAlpha);
				OutBlend.BlendOpAlpha = TranslateBlendOp(InBlendState.BlendOpAlpha);
			}

			{
				UINT8 Mask = 0u;
				if (InBlendState.RenderTargetWriteMask & static_cast<UINT8>(RColorWriteMaskType::COLOR_WRITE_MASK_RED))
				{
					Mask |= D3D12_COLOR_WRITE_ENABLE::D3D12_COLOR_WRITE_ENABLE_RED;
				}
				if (InBlendState.RenderTargetWriteMask & static_cast<UINT8>(RColorWriteMaskType::COLOR_WRITE_MASK_GREEN))
				{
					Mask |= D3D12_COLOR_WRITE_ENABLE::D3D12_COLOR_WRITE_ENABLE_GREEN;
				}
				if (InBlendState.RenderTargetWriteMask & static_cast<UINT8>(RColorWriteMaskType::COLOR_WRITE_MASK_BLUE))
				{
					Mask |= D3D12_COLOR_WRITE_ENABLE::D3D12_COLOR_WRITE_ENABLE_BLUE;
				}
				if (InBlendState.RenderTargetWriteMask & static_cast<UINT8>(RColorWriteMaskType::COLOR_WRITE_MASK_ALPHA))
				{
					Mask |= D3D12_COLOR_WRITE_ENABLE::D3D12_COLOR_WRITE_ENABLE_ALPHA;
				}
				OutBlend.RenderTargetWriteMask = Mask;
			}
		};

		{
			::ZeroMemory(&OutBlend, sizeof(OutBlend));
			OutBlend.AlphaToCoverageEnable = InBlend.AlphaToCoverageEnable;
			OutBlend.IndependentBlendEnable = InBlend.IndependentBlendEnable;
			TranslateD3DBlendState(OutBlend.RenderTarget[0], InBlend.BlendStates[0]);
			if (OutBlend.IndependentBlendEnable)
			{
				for (INT32 Idx = 1; Idx < BlendStateNum; Idx++)
				{
					TranslateD3DBlendState(OutBlend.RenderTarget[Idx], InBlend.BlendStates[Idx]);
				}
			}
		}
	}

	void RDeviceD3D12::TranslateDepthStencilDesc(D3D12_DEPTH_STENCIL_DESC& OutDS, const RDepthState& InDepth, const RStencilState& InStencil) noexcept
	{
		OutDS.DepthEnable = (InDepth.DepthEnable ? TRUE : FALSE);

		constexpr D3D12_DEPTH_WRITE_MASK D3DDepthWriteMask[] =
		{
			D3D12_DEPTH_WRITE_MASK::D3D12_DEPTH_WRITE_MASK_ZERO,
			D3D12_DEPTH_WRITE_MASK::D3D12_DEPTH_WRITE_MASK_ALL
		};

		{
			const UINT8 DepthWriteMask = static_cast<UINT8>(InDepth.DepthWriteMask);
			Check((DepthWriteMask < (PE_ARRAYSIZE(D3DDepthWriteMask))), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Depth Write Mask")));
			OutDS.DepthWriteMask = D3DDepthWriteMask[DepthWriteMask];
		}

		OutDS.DepthFunc = TranslateComparisonFunc(InDepth.DepthFunc);

		OutDS.StencilEnable = (InStencil.StencilEnable ? TRUE : FALSE);
		OutDS.StencilReadMask = InStencil.StencilReadMask;
		OutDS.StencilWriteMask = InStencil.StencilWriteMask;

		auto TranslateStencilOp = [](RStencilOperationType InOp) -> D3D12_STENCIL_OP
		{
			constexpr D3D12_STENCIL_OP D3DStencilOp[] =
			{
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_KEEP,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_KEEP,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_ZERO,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_REPLACE,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_INCR_SAT,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_DECR_SAT,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_INVERT,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_INCR,
				D3D12_STENCIL_OP::D3D12_STENCIL_OP_DECR
			};
			const UINT8 Op = static_cast<UINT8>(InOp);
			Check(((Op > 0u) && (Op < (PE_ARRAYSIZE(D3DStencilOp)))), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Stencil Op")));
			return (D3DStencilOp[Op]);
		};

		{
			OutDS.FrontFace.StencilFailOp = TranslateStencilOp(InStencil.FrontFace.StencilFailOp);
			OutDS.FrontFace.StencilDepthFailOp = TranslateStencilOp(InStencil.FrontFace.StencilDepthFailOp);
			OutDS.FrontFace.StencilPassOp = TranslateStencilOp(InStencil.FrontFace.StencilPassOp);
			OutDS.FrontFace.StencilFunc = TranslateComparisonFunc(InStencil.FrontFace.StencilFunc);
			OutDS.BackFace.StencilFailOp = TranslateStencilOp(InStencil.BackFace.StencilFailOp);
			OutDS.BackFace.StencilDepthFailOp = TranslateStencilOp(InStencil.BackFace.StencilDepthFailOp);
			OutDS.BackFace.StencilPassOp = TranslateStencilOp(InStencil.BackFace.StencilPassOp);
			OutDS.BackFace.StencilFunc = TranslateComparisonFunc(InStencil.BackFace.StencilFunc);
		}
	}

	void RDeviceD3D12::TranslateSamplerDesc(D3D12_SAMPLER_DESC& OutSampler, const RSamplerState& InSampler) noexcept
	{
		constexpr D3D12_FILTER D3DFilter[] =
		{
			D3D12_FILTER::D3D12_FILTER_MIN_MAG_MIP_POINT,
			D3D12_FILTER::D3D12_FILTER_MIN_MAG_MIP_POINT,
			D3D12_FILTER::D3D12_FILTER_MIN_MAG_MIP_LINEAR,
			D3D12_FILTER::D3D12_FILTER_ANISOTROPIC
		};
		const UINT8 Filter = static_cast<UINT8>(InSampler.Filter);
		Check(((Filter > 0u) && (Filter < (PE_ARRAYSIZE(D3DFilter)))), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Filter Type")));
		OutSampler.Filter = D3DFilter[Filter];

		auto TranslateAddressMode = [](RTextureAddressModeType InMode) -> D3D12_TEXTURE_ADDRESS_MODE
		{
			constexpr D3D12_TEXTURE_ADDRESS_MODE D3DTexAddrMode[] =
			{
				D3D12_TEXTURE_ADDRESS_MODE::D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
				D3D12_TEXTURE_ADDRESS_MODE::D3D12_TEXTURE_ADDRESS_MODE_WRAP,
				D3D12_TEXTURE_ADDRESS_MODE::D3D12_TEXTURE_ADDRESS_MODE_MIRROR,
				D3D12_TEXTURE_ADDRESS_MODE::D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
				D3D12_TEXTURE_ADDRESS_MODE::D3D12_TEXTURE_ADDRESS_MODE_BORDER,
				D3D12_TEXTURE_ADDRESS_MODE::D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE
			};
			const UINT8 Mode = static_cast<UINT8>(InMode);
			Check(((Mode > 0u) && (Mode < (PE_ARRAYSIZE(D3DTexAddrMode)))), (ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Unknown Filter Type")));
			return (D3DTexAddrMode[Mode]);
		};
		OutSampler.AddressU = TranslateAddressMode(InSampler.AddressU);
		OutSampler.AddressV = TranslateAddressMode(InSampler.AddressV);
		OutSampler.AddressW = TranslateAddressMode(InSampler.AddressW);
		OutSampler.MipLODBias = InSampler.MipLODBias;
		OutSampler.MaxAnisotropy = InSampler.MaxAnisotropy;
		// D3D12 honors a comparison function only for the comparison filter variants, and the
		// engine filter enum has none, so a non-NEVER function would be dropped silently here
		// (STATE_CREATION WARNING #1361). The desc is the caller's to get right.
		Check((InSampler.ComparisonFunc == RComparisonFunctionType::COMPARISON_NEVER),
			(ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Sampler comparison function is set on a filter without a comparison variant.")));
		OutSampler.ComparisonFunc = TranslateComparisonFunc(InSampler.ComparisonFunc);
		OutSampler.BorderColor[0] = InSampler.BorderColor.r;
		OutSampler.BorderColor[1] = InSampler.BorderColor.g;
		OutSampler.BorderColor[2] = InSampler.BorderColor.b;
		OutSampler.BorderColor[3] = InSampler.BorderColor.a;
		OutSampler.MinLOD = InSampler.MinLOD;
		OutSampler.MaxLOD = InSampler.MaxLOD;
	}

	void RDeviceD3D12::TranslateRenderTargetClearValue(D3D12_CLEAR_VALUE& OutClear, RFormatType InFormat, const Color4& InColor) noexcept
	{
		TranslateResourceFormat(OutClear.Format, InFormat);
		// Colour only. The depth/stencil union member shares this storage; see the note on the
		// declarations in the header.
		OutClear.Color[0] = InColor.r;
		OutClear.Color[1] = InColor.g;
		OutClear.Color[2] = InColor.b;
		OutClear.Color[3] = InColor.a;
	}

	void RDeviceD3D12::TranslateDepthStencilClearValue(D3D12_CLEAR_VALUE& OutClear, RFormatType InFormat, FLOAT InDepth, UINT8 InStencil) noexcept
	{
		TranslateResourceFormat(OutClear.Format, InFormat);
		// Depth and stencil only, for the same reason. The caller patches the format to the typed
		// depth format when the texture was created typeless.
		OutClear.DepthStencil.Depth = InDepth;
		OutClear.DepthStencil.Stencil = InStencil;
	}

	UINT64 RDeviceD3D12::HashPipelineStateDesc(const RRHIGraphicsPipelineDesc& InDesc, UINT64 InLayoutHash) noexcept
	{
		UINT64 Hash = 0u;

		auto HashCombine = [&Hash](UINT64 InValue)
		{
			Hash ^= InValue + 0x9e3779b97f4a7c15ull + (Hash << 6) + (Hash >> 2);
		};

		// The root signature is part of the PSO: two descs that differ only in their
		// parameter layout are different pipelines, so the layout identity joins the key.
		HashCombine(InLayoutHash);

		union EPtrUint64
		{
			UINT64		_Uint64;
			void*		_Ptr;
		};

		EPtrUint64 HashVS;
		HashVS._Ptr = InDesc.VertexShader;
		EPtrUint64 HashPS;
		HashPS._Ptr = InDesc.PixelShader;

		HashCombine(HashVS._Uint64);
		HashCombine(HashPS._Uint64);

		if (InDesc.VertexShader)
		{
			HashCombine(static_cast<const IRD3D12Shader*>(InDesc.VertexShader)->GetByteCodeSize());
		}
		if (InDesc.PixelShader)
		{
			HashCombine(static_cast<const IRD3D12Shader*>(InDesc.PixelShader)->GetByteCodeSize());
		}

		// Fixed-function state
		HashCombine(static_cast<UINT64>(InDesc.Rasterizer.CullMode));
		HashCombine(static_cast<UINT64>(InDesc.Rasterizer.FillMode));
		HashCombine(static_cast<UINT64>(InDesc.Rasterizer.ScissorEnable));
		HashCombine(CombineHashBlendDesc(InDesc.Blend));
		HashCombine(static_cast<UINT64>(InDesc.Depth.DepthEnable));
		HashCombine(static_cast<UINT64>(InDesc.Depth.DepthWriteMask));
		HashCombine(static_cast<UINT64>(InDesc.Depth.DepthFunc));
		HashCombine(static_cast<UINT64>(InDesc.Stencil.StencilEnable));
		HashCombine(static_cast<UINT64>(InDesc.Stencil.StencilReadMask));
		HashCombine(static_cast<UINT64>(InDesc.Stencil.StencilWriteMask));
		HashCombine(static_cast<UINT64>(InDesc.PrimitiveTopology));

		// Render-target / depth-stencil format set. Only the slots the PSO factory
		// consumes take part in the key, so a desc hashes to the PSO it will create.
		const UINT32 HashedRenderTargetCount = (InDesc.RenderTargetCount > D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT)
			? D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT : InDesc.RenderTargetCount;
		HashCombine(static_cast<UINT64>(HashedRenderTargetCount));
		for (UINT32 i = 0u; i < HashedRenderTargetCount; i++)
		{
			HashCombine(static_cast<UINT64>(InDesc.RenderTargetFormats[i]));
		}
		HashCombine(static_cast<UINT64>(InDesc.DepthBits));
		HashCombine(static_cast<UINT64>(InDesc.HasStencil));
		HashCombine(static_cast<UINT64>(InDesc.SampleCount));
		HashCombine(static_cast<UINT64>(InDesc.SampleQuality));

		// Input layout - hash every contributing field so different vertex
		// formats with the same semantics don't collide.
		HashCombine(static_cast<UINT64>(InDesc.InputLayoutCount));
		if (InDesc.InputLayouts && InDesc.InputLayoutCount > 0u)
		{
			for (UINT32 i = 0u; i < InDesc.InputLayoutCount; i++)
			{
				const RInputLayoutDesc& Layout = InDesc.InputLayouts[i];
				HashCombine(static_cast<UINT64>(Layout.SemanticName));
				HashCombine(static_cast<UINT64>(Layout.MemberFormat));
				HashCombine(static_cast<UINT64>(Layout.MemberNum));
				HashCombine(static_cast<UINT64>(Layout.MemberStride));
				HashCombine(static_cast<UINT64>(Layout.InputSlot));
				HashCombine(static_cast<UINT64>(Layout.InputSlotClass));
				HashCombine(static_cast<UINT64>(Layout.InstanceDataStepRate));
				HashCombine(static_cast<UINT64>(Layout.AlignedByteOffset));
			}
		}
		return Hash;
	}

	// =========================================================================
	// Core D3D12 infrastructure
	// =========================================================================

	// The back-end neutral shader model as the D3D12 API spells it. The two vocabularies are
	// deliberately separate (RHITypes.h is what every back end shares), so the translation lives
	// here, next to the API it translates into. A model this back end cannot consume has no
	// translation: 5.0 in particular has no DXIL form at all, which is why the shader target
	// tables never pair it with D3D12.
	static BOOL8 TranslateRHIShaderModelToD3D(const ERHIShaderModelType InShaderModel, D3D_SHADER_MODEL& OutShaderModel) noexcept
	{
		switch (InShaderModel)
		{
		case ERHIShaderModelType::RHI_SM_6_0:
		{
			OutShaderModel = D3D_SHADER_MODEL_6_0;
			return TRUE;
		}
		case ERHIShaderModelType::RHI_SM_6_6:
		{
			OutShaderModel = D3D_SHADER_MODEL_6_6;
			return TRUE;
		}
		default:
		{
			break;
		}
		}
		return FALSE;
	}

#if !(ENGINE_SHIPPING_MODE)
	// The API's shader model as the token the engine writes everywhere else ("6_6"). It exists
	// for the one message that has to name what a device reports, so it is editor only: in a
	// shipping build the log macros compile away, and a helper only they reference would be the
	// unused function the compiler warns about.
	static EString MakeShaderModelSupportText(const D3D_SHADER_MODEL InShaderModel) noexcept
	{
		switch (InShaderModel)
		{
		case D3D_SHADER_MODEL_5_1:
		{
			return EString(PE_TEXT("5_1"));
		}
		case D3D_SHADER_MODEL_6_0:
		{
			return EString(PE_TEXT("6_0"));
		}
		case D3D_SHADER_MODEL_6_1:
		{
			return EString(PE_TEXT("6_1"));
		}
		case D3D_SHADER_MODEL_6_2:
		{
			return EString(PE_TEXT("6_2"));
		}
		case D3D_SHADER_MODEL_6_3:
		{
			return EString(PE_TEXT("6_3"));
		}
		case D3D_SHADER_MODEL_6_4:
		{
			return EString(PE_TEXT("6_4"));
		}
		case D3D_SHADER_MODEL_6_5:
		{
			return EString(PE_TEXT("6_5"));
		}
		case D3D_SHADER_MODEL_6_6:
		{
			return EString(PE_TEXT("6_6"));
		}
		case D3D_SHADER_MODEL_6_7:
		{
			return EString(PE_TEXT("6_7"));
		}
		case D3D_SHADER_MODEL_6_8:
		{
			return EString(PE_TEXT("6_8"));
		}
		case D3D_SHADER_MODEL_6_9:
		{
			return EString(PE_TEXT("6_9"));
		}
		default:
		{
			break;
		}
		}
		return EString(PE_TEXT("an earlier shader model"));
	}
#endif	// !(ENGINE_SHIPPING_MODE)

	BOOL8 RDeviceD3D12::CheckShaderModelSupport() noexcept
	{
		// Every artifact of this build is compiled at the configured shader model, so the device
		// has to be able to consume it: a DXIL container built for 6.6 does not load on a device
		// that stops at 6.5, and that failure would otherwise surface as a pipeline state
		// creation error inside a draw. The configured value is the same single source the
		// target resolution reads (EEngineSettings); here it is asked as a hardware requirement
		// rather than resolved into a target, because only the device can answer it.
		const ERHIShaderModelType RequiredModel = static_cast<ERHIShaderModelType>(EEngineSettings::ENGINE_SHADERMODEL_VERSION);
		D3D_SHADER_MODEL RequiredApiModel = D3D_SHADER_MODEL_6_0;
		if (!TranslateRHIShaderModelToD3D(RequiredModel, RequiredApiModel))
		{
			// Reachable only by configuring a pair the shader target tables refuse as well; the
			// message names the same place those tables are.
			PE_LOG_ERROR(EString(PE_TEXT("[DeviceD3D12] The configured shader model is not one this back end consumes; see the shader target tables.")));
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: the configured shader model has no DXIL form.")));
			return FALSE;
		}

		// The runtime lowers this field to the highest model it supports, so the answer is what
		// the device, its driver and the D3D12 runtime behind them can actually run.
		D3D12_FEATURE_DATA_SHADER_MODEL ShaderModelSupport = {};
		ShaderModelSupport.HighestShaderModel = RequiredApiModel;
		if (FAILED(Device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &ShaderModelSupport, sizeof(ShaderModelSupport))))
		{
			PE_LOG_ERROR(EString(PE_TEXT("[DeviceD3D12] The runtime cannot report its highest supported shader model, so the configured one cannot be validated.")));
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: D3D12_FEATURE_SHADER_MODEL is not answerable on this runtime.")));
			return FALSE;
		}
		if (ShaderModelSupport.HighestShaderModel < RequiredApiModel)
		{
#if !(ENGINE_SHIPPING_MODE)
			// 6.6 in particular needs a recent driver and runtime, which is what the bindless path
			// rides on: a device that cannot report the configured model cannot run it either.
			PE_LOG_ERROR(EString(PE_TEXT("[DeviceD3D12] The device supports at most shader model ")) + MakeShaderModelSupportText(ShaderModelSupport.HighestShaderModel)
				+ EString(PE_TEXT(", and this build is compiled for ")) + MakeShaderModelSupportText(RequiredApiModel)
				+ EString(PE_TEXT(". Lower ENGINE_SHADERMODEL_VERSION or run on a device whose driver and runtime report the configured model.")));
#endif	// !(ENGINE_SHIPPING_MODE)
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: the device does not support the configured shader model.")));
			return FALSE;
		}

		// Directly indexed descriptors - what the bindless path compiles to - are a hardware
		// capability as well as a shader one. A device whose resource binding tier cannot express
		// them accepts the root signature and then refuses every pipeline state that carries the
		// heap flags, which is an E_INVALIDARG with no other visible cause, so the tier is said
		// once here rather than discovered from that.
		D3D12_FEATURE_DATA_D3D12_OPTIONS DeviceOptions = {};
		if (SUCCEEDED(Device->CheckFeatureSupport(D3D12_FEATURE::D3D12_FEATURE_D3D12_OPTIONS, &DeviceOptions, sizeof(DeviceOptions))))
		{
			if (DeviceOptions.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER::D3D12_RESOURCE_BINDING_TIER_3)
			{
				PE_LOG_WARN(EString(PE_TEXT("[DeviceD3D12] Directly indexed descriptors need resource binding tier 3; a bindless layout cannot be honoured on this device.")));
			}
		}
		return TRUE;
	}

	/*
	* Reports what the debug layer said about a call that just failed.
	*
	* The layer's message is the only source that says which parameter of the call is wrong: an
	* HRESULT cannot, and for a pipeline state the cause is often a property of the shader rather
	* than of the code that built the description. This is the one place that reads the layer's
	* queue, so every failure path reports it the same way.
	*
	* Nothing is reported when the layer is off: the queue is the layer's, and without it there is
	* nothing to drain, which is what keeps a build without validation from paying for this.
	*/
	void RDeviceD3D12::ReportDebugLayerMessages(const EString& InContext)
	{
		if (!DebugInfoQueue)
		{
			return;
		}
		const UINT64 MessageCount = DebugInfoQueue->GetNumStoredMessages();
		TArray<UINT8> MessageBytes;
		for (UINT64 MessageIndex = 0ull; MessageIndex < MessageCount; MessageIndex++)
		{
			SIZE_T MessageSize = 0u;
			if (FAILED(DebugInfoQueue->GetMessage(MessageIndex, nullptr, &MessageSize)) || (MessageSize == 0u))
			{
				continue;
			}
			MessageBytes.SetNum(static_cast<UINT32>(MessageSize));
			D3D12_MESSAGE* Message = reinterpret_cast<D3D12_MESSAGE*>(MessageBytes.GetData());
			if (FAILED(DebugInfoQueue->GetMessage(MessageIndex, Message, &MessageSize)) || (!Message->pDescription))
			{
				continue;
			}
			PE_LOG_ERROR(InContext + EString(PE_TEXT(": ")) + EString(Message->pDescription));
		}
		DebugInfoQueue->ClearStoredMessages();
	}

	BOOL8 RDeviceD3D12::CreateDeviceAndQueue()
	{
		UINT32 DxgiFactoryFlags = 0u;
		if (bEnableDebugLayer)
		{
			Microsoft::WRL::ComPtr<ID3D12Debug> DebugController;
			if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(DebugController.GetAddressOf()))))
			{
				DebugController->EnableDebugLayer();
				if (bEnableGPUValidation)
				{
					Microsoft::WRL::ComPtr<ID3D12Debug1> DebugController1;
					if (SUCCEEDED(DebugController.As(&DebugController1)))
					{
						DebugController1->SetEnableGPUBasedValidation(TRUE);
					}
				}
			}
			DxgiFactoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
		}

		Microsoft::WRL::ComPtr<IDXGIFactory4> Factory;
		if (FAILED(CreateDXGIFactory2(DxgiFactoryFlags, IID_PPV_ARGS(Factory.GetAddressOf()))))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: CreateDXGIFactory2 failed.")));
			return FALSE;
		}

		// Select adapter (prefer dedicated GPU)
		Microsoft::WRL::ComPtr<IDXGIAdapter1> Adapter;
		{
			Microsoft::WRL::ComPtr<IDXGIAdapter1> CandidateAdapter;
			SIZE_T MaxDedicatedVideoMemory = 0u;
			for (UINT32 AdapterIndex = 0u;
				Factory->EnumAdapters1(AdapterIndex, CandidateAdapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND;
				++AdapterIndex)
			{
				DXGI_ADAPTER_DESC1 Desc;
				CandidateAdapter->GetDesc1(&Desc);
				if (Desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
				{
					continue;
				}
				if (Desc.DedicatedVideoMemory > MaxDedicatedVideoMemory)
				{
					MaxDedicatedVideoMemory = Desc.DedicatedVideoMemory;
					Adapter = CandidateAdapter;
				}
			}
		}
		if (!Adapter)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: No suitable adapter found.")));
			return FALSE;
		}

		if (FAILED(D3D12CreateDevice(Adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(Device.ReleaseAndGetAddressOf()))))
		{
			// Fallback to 11_0
			if (FAILED(D3D12CreateDevice(Adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(Device.ReleaseAndGetAddressOf()))))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: D3D12CreateDevice failed.")));
				return FALSE;
			}
		}

		// The debug layer reports every validation problem and, by default, breaks on the first
		// error. The engine has its own failure path and its own log, so the break is turned off
		// here and the queue is kept for ReportDebugLayerMessages, which drains it where a call
		// fails. A device without the layer keeps a null queue and the report is a no-op.
		if (bEnableDebugLayer)
		{
			if (SUCCEEDED(Device.As(&DebugInfoQueue)))
			{
				DebugInfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY::D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
				DebugInfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY::D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
				PE_LOG_LOG(EString(PE_TEXT("[DeviceD3D12] The D3D12 debug layer is on; a refused call reports its messages.")));
			}
		}

		// Command queue
		D3D12_COMMAND_QUEUE_DESC QueueDesc = {};
		QueueDesc.Type     = D3D12_COMMAND_LIST_TYPE_DIRECT;
		QueueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
		QueueDesc.Flags    = D3D12_COMMAND_QUEUE_FLAG_NONE;
		if (FAILED(Device->CreateCommandQueue(&QueueDesc, IID_PPV_ARGS(CommandQueue.ReleaseAndGetAddressOf()))))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: CreateCommandQueue failed.")));
			return FALSE;
		}

		// Prevent DXGI from intercepting Alt+Enter
		{
			Factory->MakeWindowAssociation(nullptr, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
		}

		return TRUE;
	}

	BOOL8 RDeviceD3D12::CreateSwapChain(HWND InWindowHandle)
	{
		Microsoft::WRL::ComPtr<IDXGIFactory4> Factory;
		if (FAILED(CreateDXGIFactory2(0u, IID_PPV_ARGS(Factory.GetAddressOf()))))
		{
			return FALSE;
		}

		DXGI_SWAP_CHAIN_DESC1 SwapChainDesc = {};
		SwapChainDesc.Width              = (BackBufferWidth > 0u) ? BackBufferWidth : 1920u;
		SwapChainDesc.Height             = (BackBufferHeight > 0u) ? BackBufferHeight : 1080u;
		SwapChainDesc.Format             = DXGI_FORMAT_R8G8B8A8_UNORM;
		{
			DXGI_FORMAT Fmt;
			TranslateResourceFormat(Fmt, BackBufferFormat);
			if (Fmt != DXGI_FORMAT_UNKNOWN)
			{
				SwapChainDesc.Format = Fmt;
			}
		}
		SwapChainDesc.Stereo             = FALSE;
		SwapChainDesc.SampleDesc.Count   = 1u;
		SwapChainDesc.SampleDesc.Quality = 0u;
		SwapChainDesc.BufferUsage        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		SwapChainDesc.BufferCount        = BackBufferCount;
		SwapChainDesc.Scaling            = DXGI_SCALING_NONE;
		SwapChainDesc.SwapEffect         = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		SwapChainDesc.AlphaMode          = DXGI_ALPHA_MODE_UNSPECIFIED;
		SwapChainDesc.Flags              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;

		Microsoft::WRL::ComPtr<IDXGISwapChain1> SwapChain1;
		if (FAILED(Factory->CreateSwapChainForHwnd(CommandQueue.Get(), InWindowHandle,
			&SwapChainDesc, nullptr, nullptr, SwapChain1.GetAddressOf())))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: CreateSwapChainForHwnd failed.")));
			return FALSE;
		}

		if (FAILED(SwapChain1.As(&SwapChain)))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: QueryInterface IDXGISwapChain3 failed.")));
			return FALSE;
		}

		// Store effective dimensions
		DXGI_SWAP_CHAIN_DESC1 EffectiveDesc;
		SwapChain->GetDesc1(&EffectiveDesc);
		BackBufferWidth  = EffectiveDesc.Width;
		BackBufferHeight = EffectiveDesc.Height;

		return TRUE;
	}

	void RDeviceD3D12::BuildDescriptorLayout() noexcept
	{
		// A shader indexes one heap, so the heap is a fixed layout and its capacities come from
		// the device's descriptor pool configuration. A value that cannot describe a usable
		// heap is raised to the smallest one that can, and reported: the engine layer only
		// passes these numbers through, so a zero here is a configuration bug rather than a
		// runtime condition.
		BindlessSRVCapacity = DescriptorPoolConfig.BindlessSrvCapacity;
		if (BindlessSRVCapacity == 0u)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: the configured bindless SRV capacity is zero; using one descriptor.")));
			BindlessSRVCapacity = 1u;
		}
		BindlessUAVCapacity = DescriptorPoolConfig.BindlessUavCapacity;
		if (BindlessUAVCapacity == 0u)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: the configured bindless UAV capacity is zero; using one descriptor.")));
			BindlessUAVCapacity = 1u;
		}
		SlotTableStridePerFrame = DescriptorPoolConfig.SlotSetArenaStride;
		if (SlotTableStridePerFrame <= SLOT_SET_ARENA_OFFSET)
		{
			// The arena keeps its first SLOT_SET_ARENA_OFFSET descriptors out of reach so a stray
			// index lands in front of the sets; a stride that does not leave room for at least
			// one set is not an arena.
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: the configured descriptor set arena stride is too small; using the smallest usable one.")));
			SlotTableStridePerFrame = SLOT_SET_ARENA_OFFSET + 1u;
		}

		// The regions tile the heap exactly: a gap is capacity nobody can use, and an overlap
		// hands one descriptor to two owners.
		BindlessSRVBaseIndex   = NULL_SENTINEL_CAPACITY;
		BindlessUAVBaseIndex   = BindlessSRVBaseIndex + BindlessSRVCapacity;
		SlotSetArenaRegionBase = BindlessUAVBaseIndex + BindlessUAVCapacity;
		CBVSRVUAVHeapSize      = SlotSetArenaRegionBase + (SlotTableStridePerFrame * FRAME_IN_FLIGHT * MAX_RECORDERS);

		SamplerHeapSize = DescriptorPoolConfig.SamplerHeapCapacity;
		const UINT32 MinimumSamplerHeapSize = SLOT_SAMPLER_STRIDE_PER_FRAME * FRAME_IN_FLIGHT;
		if (SamplerHeapSize < MinimumSamplerHeapSize)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: the configured sampler heap cannot hold both frame tables; using the smallest usable one.")));
			SamplerHeapSize = MinimumSamplerHeapSize;
		}
	}

	BOOL8 RDeviceD3D12::CreateDescriptorHeaps()
	{
		// RTV heap: the swap chain's back buffers take fixed slots [0, BackBufferCount). Every
		// other render target descriptor comes from the RTV chunk pool.
		{
			D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = {};
			HeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
			HeapDesc.NumDescriptors = EMath::Max(BackBufferCount, 1u);
			HeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
			if (FAILED(Device->CreateDescriptorHeap(&HeapDesc, IID_PPV_ARGS(RTVHeap.ReleaseAndGetAddressOf()))))
			{
				return FALSE;
			}
			RTVDescriptorSize = Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
		}

		// CBV_SRV_UAV heap (shader-visible for bindless)
		{
			D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = {};
			HeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
			HeapDesc.NumDescriptors = CBVSRVUAVHeapSize;
			HeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
			if (FAILED(Device->CreateDescriptorHeap(&HeapDesc, IID_PPV_ARGS(CBVSRVUAVHeap.ReleaseAndGetAddressOf()))))
			{
				return FALSE;
			}
			CBVSRVUAVDescriptorSize = Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		}

		// Sampler heap (shader-visible). Only the per-frame sampler tables live here; a sampler a
		// resource owns is a CPU-only staging descriptor that the command list copies into the
		// frame table when a draw binds it.
		{
			D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = {};
			HeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
			HeapDesc.NumDescriptors = SamplerHeapSize;
			HeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
			if (FAILED(Device->CreateDescriptorHeap(&HeapDesc, IID_PPV_ARGS(SamplerHeap.ReleaseAndGetAddressOf()))))
			{
				return FALSE;
			}
			SamplerDescriptorSize = Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
		}

		// Prime the set arenas with null views. Every SRV a frame binds is copied in on top of
		// one of these, so a slot a pass reads without having bound anything reads zero instead
		// of whatever an earlier frame left in that descriptor - descriptors are not cleared
		// between frames, and a stale one can point at a resource that has since been released.
		// A set's UAV table is expected to be filled by the pass that binds it: a UAV read from
		// an unwritten slot is a pass bug, and the descriptor kind mismatch surfaces it instead
		// of quietly reading an old resource.
		{
			// The arenas live at the top of the heap, so what is primed here is that region. The
			// bottom of the heap is the separate null sentinel region primed just below.
			const UINT32 ArenaSlotNum = SlotTableStridePerFrame * FRAME_IN_FLIGHT * MAX_RECORDERS;
			for (UINT32 SlotIndex = 0u; SlotIndex < ArenaSlotNum; SlotIndex++)
			{
				WriteNullShaderResourceView(SlotSetArenaRegionBase + SlotIndex);
			}
		}

		// The sentinel region is what a bindless index field that was never published reads: the
		// compiler gives every generated index field a default of 0, so a binding without a value
		// names slot 0 unless the publisher writes one. Priming it turns that read into a defined
		// zero instead of an uninitialized descriptor, which D3D12 leaves undefined.
		for (UINT32 SentinelIndex = 0u; SentinelIndex < NULL_SENTINEL_CAPACITY; SentinelIndex++)
		{
			WriteNullShaderResourceView(SentinelIndex);
		}

		return TRUE;
	}

	void RDeviceD3D12::TranslateRootParameterVisibility(D3D12_SHADER_VISIBILITY& OutVisibility, ERHIShaderVisibility InVisibility) noexcept
	{
		switch (InVisibility)
		{
		case ERHIShaderVisibility::RHI_SHADER_VISIBILITY_VERTEX:
			OutVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
			break;
		case ERHIShaderVisibility::RHI_SHADER_VISIBILITY_PIXEL:
			OutVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
			break;
		case ERHIShaderVisibility::RHI_SHADER_VISIBILITY_COMPUTE:
			// A compute root signature has no stage visibility: the field exists for
			// graphics pipelines and has to be ALL for compute to see the parameter.
			OutVisibility = D3D12_SHADER_VISIBILITY_ALL;
			break;
		default:
			OutVisibility = D3D12_SHADER_VISIBILITY_ALL;
			break;
		}
	}

	void RDeviceD3D12::BuildLayoutInfo(const RRHIRootSignatureDesc& InDesc, RRHIPipelineLayoutInfo& OutLayoutInfo) noexcept
	{
		OutLayoutInfo = RRHIPipelineLayoutInfo{};
		const UINT32 ParameterCount = InDesc.Parameters.Num<UINT32>();
		OutLayoutInfo.ParameterCount = ParameterCount;

		for (UINT32 i = 0u; i < ParameterCount; i++)
		{
			const RRHIRootParameterDesc& Parameter = InDesc.Parameters[i];
			switch (Parameter.Type)
			{
			case ERHIRootParameterType::RHI_ROOT_PARAMETER_CBV:
				// Constant buffers occupy the low roots in register order, so the run of
				// CBV parameters from root 0 is exactly what the binding side binds.
				if (OutLayoutInfo.ConstantBufferCount == i)
				{
					OutLayoutInfo.ConstantBufferCount = i + 1u;
				}
				break;
			case ERHIRootParameterType::RHI_ROOT_PARAMETER_32BIT_CONSTANTS:
				if (OutLayoutInfo.Constants32BitRoot == RHI_INVALID_ROOT_INDEX)
				{
					OutLayoutInfo.Constants32BitRoot  = i;
					OutLayoutInfo.Constants32BitCount = Parameter.Num32BitValues;
				}
				break;
			case ERHIRootParameterType::RHI_ROOT_PARAMETER_TABLE:
				switch (Parameter.Range.Type)
				{
				case ERHIDescriptorRangeType::RHI_DESCRIPTOR_RANGE_UAV:
					if (OutLayoutInfo.UAVTableRoot == RHI_INVALID_ROOT_INDEX)
					{
						OutLayoutInfo.UAVTableRoot = i;
						OutLayoutInfo.UAVTableSize = Parameter.Range.NumDescriptors;
					}
					break;
				case ERHIDescriptorRangeType::RHI_DESCRIPTOR_RANGE_SAMPLER:
					if (OutLayoutInfo.SamplerTableRoot == RHI_INVALID_ROOT_INDEX)
					{
						OutLayoutInfo.SamplerTableRoot = i;
						OutLayoutInfo.SamplerTableSize = Parameter.Range.NumDescriptors;
					}
					break;
				default:
					if (OutLayoutInfo.SRVTableRoot == RHI_INVALID_ROOT_INDEX)
					{
						OutLayoutInfo.SRVTableRoot = i;
						OutLayoutInfo.SRVTableSize = Parameter.Range.NumDescriptors;
					}
					break;
				}
				break;
			default:
				break;
			}
		}
	}

	BOOL8 RDeviceD3D12::CreateRootSignature(const RRHIRootSignatureDesc& InDesc, IRRHIRootSignature** OutSignature) noexcept
	{
		if (!OutSignature || !Device)
		{
			return FALSE;
		}

		const UINT64 LayoutHash = ((InDesc.LayoutHash != 0ull) ? InDesc.LayoutHash : HashRHIRootSignatureDesc(InDesc));

		// Signatures are shared objects: the layout hash is the identity, so asking for a
		// layout that is already live returns the object that is already bound to PSOs.
		RD3D12RootSignature* Cached = nullptr;
		RootSignatureCache.FindValue(LayoutHash, Cached);
		if (Cached != nullptr)
		{
			*OutSignature = Cached;
			return TRUE;
		}

		const UINT32 ParameterCount = InDesc.Parameters.Num<UINT32>();

		TArray<D3D12_ROOT_PARAMETER> RootParameters;
		RootParameters.SetNum(ParameterCount);
		// One range per parameter, indexed by parameter index: only table parameters use
		// their entry, and taking a range's address after the array is fully sized keeps
		// the pointer valid for the serialize call below.
		TArray<D3D12_DESCRIPTOR_RANGE> DescriptorRanges;
		DescriptorRanges.SetNum(ParameterCount);
		// Version 1.1 copies of the same parameters, filled only when the signature has to carry
		// the heap directly indexed flags: those two flags do not exist in version 1.0, and the
		// 1.0 serializer accepts them and drops them, which surfaces much later as a pipeline
		// state that refuses the shaders reading the descriptor heap.
		TArray<D3D12_ROOT_PARAMETER1> RootParameters1;
		RootParameters1.SetNum(ParameterCount);
		TArray<D3D12_DESCRIPTOR_RANGE1> DescriptorRanges1;
		DescriptorRanges1.SetNum(ParameterCount);

		// Root parameter budget. D3D12 rejects a signature that costs more than
		// D3D12_MAX_ROOT_COST DWORDs: a descriptor table costs one, a root CBV two, and a
		// 32 bit constant block one per value.
		UINT32 RootCost = 0u;

		for (UINT32 i = 0u; i < ParameterCount; i++)
		{
			const RRHIRootParameterDesc& Source = InDesc.Parameters[i];
			D3D12_ROOT_PARAMETER& Target = RootParameters[i];
			TranslateRootParameterVisibility(Target.ShaderVisibility, Source.Visibility);

			switch (Source.Type)
			{
			case ERHIRootParameterType::RHI_ROOT_PARAMETER_CBV:
				Target.ParameterType             = D3D12_ROOT_PARAMETER_TYPE::D3D12_ROOT_PARAMETER_TYPE_CBV;
				Target.Descriptor.ShaderRegister = Source.ShaderRegister;
				Target.Descriptor.RegisterSpace  = Source.RegisterSpace;
				RootCost += 2u;
				break;
			case ERHIRootParameterType::RHI_ROOT_PARAMETER_TABLE:
			{
				D3D12_DESCRIPTOR_RANGE& Range = DescriptorRanges[i];
				switch (Source.Range.Type)
				{
				case ERHIDescriptorRangeType::RHI_DESCRIPTOR_RANGE_UAV:
					Range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE::D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
					break;
				case ERHIDescriptorRangeType::RHI_DESCRIPTOR_RANGE_SAMPLER:
					Range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE::D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
					break;
				default:
					Range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE::D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
					break;
				}
				Range.NumDescriptors                    = Source.Range.NumDescriptors;
				Range.BaseShaderRegister                = Source.Range.BaseShaderRegister;
				Range.RegisterSpace                     = Source.Range.RegisterSpace;
				// DescriptorRanges are appended, so a table's descriptors follow each other and a
				// resource's offset inside its table equals its register slot.
				Range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

				Target.ParameterType                       = D3D12_ROOT_PARAMETER_TYPE::D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
				Target.DescriptorTable.NumDescriptorRanges = 1u;
				Target.DescriptorTable.pDescriptorRanges   = &Range;
				RootCost += 1u;
				break;
			}
			case ERHIRootParameterType::RHI_ROOT_PARAMETER_32BIT_CONSTANTS:
				// A root constant block is 1..D3D12_MAX_ROOT_COST DWORDs wide; an empty block
				// would only fail inside the serializer with a message that hides the cause,
				// so it is rejected here with the actual reason.
				if ((Source.Num32BitValues == 0u) || (Source.Num32BitValues > D3D12_MAX_ROOT_COST))
				{
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: root 32-bit constant block width is out of range.")));
					return FALSE;
				}
				Target.ParameterType            = D3D12_ROOT_PARAMETER_TYPE::D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
				Target.Constants.ShaderRegister = Source.ShaderRegister;
				Target.Constants.RegisterSpace  = Source.RegisterSpace;
				Target.Constants.Num32BitValues = Source.Num32BitValues;
				RootCost += Source.Num32BitValues;
				break;
			default:
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Root signature parameter type is not translatable.")));
				return FALSE;
			}
		}

		if (InDesc.bHeapDirectlyIndexed)
		{
			// A mechanical 1.0 -> 1.1 conversion: both forms describe the same root, and the 1.1
			// structures only add a flags word that this engine leaves empty.
			for (UINT32 ParameterIndex = 0u; ParameterIndex < ParameterCount; ParameterIndex++)
			{
				const D3D12_ROOT_PARAMETER& Source = RootParameters[ParameterIndex];
				D3D12_ROOT_PARAMETER1& Target = RootParameters1[ParameterIndex];
				Target.ParameterType	= Source.ParameterType;
				Target.ShaderVisibility	= Source.ShaderVisibility;
				switch (Source.ParameterType)
				{
				case D3D12_ROOT_PARAMETER_TYPE::D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE:
				{
					const D3D12_DESCRIPTOR_RANGE& SourceRange = DescriptorRanges[ParameterIndex];
					D3D12_DESCRIPTOR_RANGE1& TargetRange = DescriptorRanges1[ParameterIndex];
					TargetRange.RangeType							= SourceRange.RangeType;
					TargetRange.NumDescriptors						= SourceRange.NumDescriptors;
					TargetRange.BaseShaderRegister					= SourceRange.BaseShaderRegister;
					TargetRange.RegisterSpace						= SourceRange.RegisterSpace;
					TargetRange.Flags								= D3D12_DESCRIPTOR_RANGE_FLAGS::D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
					TargetRange.OffsetInDescriptorsFromTableStart	= SourceRange.OffsetInDescriptorsFromTableStart;
					Target.DescriptorTable.NumDescriptorRanges		= 1u;
					Target.DescriptorTable.pDescriptorRanges		= &TargetRange;
					break;
				}
				case D3D12_ROOT_PARAMETER_TYPE::D3D12_ROOT_PARAMETER_TYPE_CBV:
					Target.Descriptor.ShaderRegister	= Source.Descriptor.ShaderRegister;
					Target.Descriptor.RegisterSpace		= Source.Descriptor.RegisterSpace;
					Target.Descriptor.Flags				= D3D12_ROOT_DESCRIPTOR_FLAGS::D3D12_ROOT_DESCRIPTOR_FLAG_NONE;
					break;
				default:
					Target.Constants = Source.Constants;
					break;
				}
			}
		}

		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("D3D12: root signature layout exceeds the API's root parameter budget.")),
			(RootCost <= D3D12_MAX_ROOT_COST));
		if (RootCost > D3D12_MAX_ROOT_COST)
		{
			return FALSE;
		}

		D3D12_ROOT_SIGNATURE_DESC SignatureDesc = {};
		SignatureDesc.NumParameters     = ParameterCount;
		SignatureDesc.pParameters       = ((ParameterCount > 0u) ? RootParameters.GetData() : nullptr);
		SignatureDesc.NumStaticSamplers = 0u;
		SignatureDesc.pStaticSamplers   = nullptr;
		SignatureDesc.Flags             = D3D12_ROOT_SIGNATURE_FLAGS::D3D12_ROOT_SIGNATURE_FLAG_NONE;
		if (InDesc.bAllowInputAssembler)
		{
			SignatureDesc.Flags |= D3D12_ROOT_SIGNATURE_FLAGS::D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
		}
		if (InDesc.bHeapDirectlyIndexed)
		{
			SignatureDesc.Flags |= D3D12_ROOT_SIGNATURE_FLAGS::D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED;
			SignatureDesc.Flags |= D3D12_ROOT_SIGNATURE_FLAGS::D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;
		}

		Microsoft::WRL::ComPtr<ID3DBlob> Serialized;
		Microsoft::WRL::ComPtr<ID3DBlob> Error;
		HRESULT SerializeResult = E_FAIL;
		if (InDesc.bHeapDirectlyIndexed)
		{
			// Only the versioned serializer can emit a 1.1 signature, and only a 1.1 signature can
			// grant the two heap directly indexed capabilities the flags above ask for.
			D3D12_ROOT_SIGNATURE_DESC1 VersionedRootDesc = {};
			VersionedRootDesc.NumParameters		= ParameterCount;
			VersionedRootDesc.pParameters		= ((ParameterCount > 0u) ? RootParameters1.GetData() : nullptr);
			VersionedRootDesc.NumStaticSamplers	= 0u;
			VersionedRootDesc.pStaticSamplers	= nullptr;
			VersionedRootDesc.Flags				= SignatureDesc.Flags;

			D3D12_VERSIONED_ROOT_SIGNATURE_DESC VersionedDesc = {};
			VersionedDesc.Version	= D3D_ROOT_SIGNATURE_VERSION::D3D_ROOT_SIGNATURE_VERSION_1_1;
			VersionedDesc.Desc_1_1	= VersionedRootDesc;
			SerializeResult = D3D12SerializeVersionedRootSignature(&VersionedDesc,
				Serialized.GetAddressOf(), Error.GetAddressOf());
		}
		else
		{
			SerializeResult = D3D12SerializeRootSignature(&SignatureDesc, D3D_ROOT_SIGNATURE_VERSION::D3D_ROOT_SIGNATURE_VERSION_1,
				Serialized.GetAddressOf(), Error.GetAddressOf());
		}
		if (FAILED(SerializeResult))
		{
			if (Error)
			{
				OutputDebugStringA(static_cast<const char*>(Error->GetBufferPointer()));
			}
			ReportDebugLayerMessages(EString(PE_TEXT("root signature serialization")));
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: root signature serialization failed for a generated layout.")));
			return FALSE;
		}

		RD3D12RootSignature* Wrapper = new RD3D12RootSignature();
		if (FAILED(Device->CreateRootSignature(0u, Serialized->GetBufferPointer(), Serialized->GetBufferSize(),
			IID_PPV_ARGS(Wrapper->Signature.ReleaseAndGetAddressOf()))))
		{
			ReportDebugLayerMessages(EString(PE_TEXT("CreateRootSignature")));
			delete Wrapper;
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: CreateRootSignature failed for a generated layout.")));
			return FALSE;
		}

		Wrapper->LayoutHash = LayoutHash;
		BuildLayoutInfo(InDesc, Wrapper->LayoutInfo);

		RootSignaturePool.Add(Wrapper);
		RootSignatureCache.Add(LayoutHash, Wrapper);
		*OutSignature = Wrapper;
		return TRUE;
	}

	void RDeviceD3D12::DestroyRootSignature(IRRHIRootSignature* InSignature) noexcept
	{
		if (!InSignature)
		{
			return;
		}

		RD3D12RootSignature* Signature = static_cast<RD3D12RootSignature*>(InSignature);
		RootSignatureCache.Remove(Signature->LayoutHash);
		for (INT32 i = static_cast<INT32>(RootSignaturePool.Num()) - 1; i >= 0; i--)
		{
			if (RootSignaturePool[i] == Signature)
			{
				RootSignaturePool.RemoveAt(i);
				// The wrapper is the caller's to release (see the interface contract: it
				// must not be called while live PSOs still reference the layout). A PSO
				// holds its own reference to the native signature, so a destroy that
				// races a live PSO keeps the native object alive rather than dangling.
				delete Signature;
				break;
			}
		}
	}

	BOOL8 RDeviceD3D12::CreateFrameFence()
	{
		FrameFenceEvent = CreateEventEx(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
		if (!FrameFenceEvent)
		{
			return FALSE;
		}
		if (FAILED(Device->CreateFence(0u, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(FrameFence.ReleaseAndGetAddressOf()))))
		{
			return FALSE;
		}
		for (UINT32 i = 0u; i < FRAME_IN_FLIGHT; i++)
		{
			FrameFenceValues[i] = 0ull;
		}
		// The fence value space belongs to the fence object: a re-initialized device gets a new
		// fence that starts at zero. Every value the previous generation handed out has to be
		// forgotten with the old fence - the pending upload batch value in particular, because
		// the next UploadTexture waits for it before it may reuse the upload list. Waiting on an
		// old value against a new fence blocks until a submission that never happens, and the
		// render thread is the only one that would submit.
		GlobalFenceCounter = 0ull;
		CurrentFrameIndex = 0u;
		FrameInFlightCount = FRAME_IN_FLIGHT;
		return TRUE;
	}

	BOOL8 RDeviceD3D12::CreateUploadHeap()
	{
		// A cold content cook queues the uploads of every asset a level references before the
		// first frame boundary resets the ring; 64 MB was not enough for the water + animation
		// content set, so the ring is sized for the largest editor working set instead.
		UploadHeapSize = 256ull * 1024ull * 1024ull; // 256 MB
		// One region per slot, aligned down to the texture placement alignment so every
		// slot's first byte is a legal home for a placed footprint.
		UploadHeapSlotSize = (UploadHeapSize / FRAME_IN_FLIGHT) & ~static_cast<UINT64>(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1u);
		for (UINT32 SlotIndex = 0u; SlotIndex < FRAME_IN_FLIGHT; SlotIndex++)
		{
			UploadHeapOffset[SlotIndex] = 0ull;
			UploadHeapHighWater[SlotIndex] = 0ull;
		}

		D3D12_HEAP_PROPERTIES HeapProps = {};
		HeapProps.Type = D3D12_HEAP_TYPE_UPLOAD;

		D3D12_RESOURCE_DESC ResourceDesc = {};
		ResourceDesc.Dimension          = D3D12_RESOURCE_DIMENSION_BUFFER;
		ResourceDesc.Alignment          = 0u;
		ResourceDesc.Width              = UploadHeapSize;
		ResourceDesc.Height             = 1u;
		ResourceDesc.DepthOrArraySize   = 1u;
		ResourceDesc.MipLevels          = 1u;
		ResourceDesc.Format             = DXGI_FORMAT_UNKNOWN;
		ResourceDesc.SampleDesc.Count   = 1u;
		ResourceDesc.Layout             = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		ResourceDesc.Flags              = D3D12_RESOURCE_FLAG_NONE;

		if (FAILED(Device->CreateCommittedResource(
			&HeapProps,
			D3D12_HEAP_FLAG_NONE,
			&ResourceDesc,
			D3D12_RESOURCE_STATE_GENERIC_READ,
			nullptr,
			IID_PPV_ARGS(UploadHeap.ReleaseAndGetAddressOf()))))
		{
			return FALSE;
		}

		UploadHeap->Map(0u, nullptr, &UploadHeapBase);

		// The per-slot upload lists are created on first use, against the slot's own
		// allocator, and reset once the slot retired.
		return TRUE;
	}

	void RDeviceD3D12::CreateBackBufferViews()
	{
		// Re-seat the recording index on the buffer the swap chain is about to present from.
		// Init and resize both come through here, and both leave the swap chain at index 0 or
		// wherever the runtime put it.
		RecordingBackBufferIndex = SwapChain->GetCurrentBackBufferIndex();

		// Back buffers occupy fixed slots [0, BackBufferCount) of their own heap. Render targets
		// created through CreateTexture take descriptors from the RTV chunk pool instead, so the
		// two never share a heap.
		for (UINT32 i = 0u; i < BackBufferCount; i++)
		{
			RD3D12Texture* Buffer = new RD3D12Texture();
			BackBuffers.Add(Buffer);

			Buffer->Width  = BackBufferWidth;
			Buffer->Height = BackBufferHeight;
			Buffer->Depth  = 1u;
			Buffer->MipLevels = 1u;
			Buffer->ArraySize = 1u;
			Buffer->Format    = BackBufferFormat;
			Buffer->BindFlags = static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET);
			// The swap chain buffer is not created through CreateTexture, so its view formats are
			// recorded here instead: without them a pass that draws straight into the back buffer
			// would be the one target the render target / pipeline state comparison cannot check.
			// DXGI creates the buffer with the swap chain format, and the RTV below is created
			// with no desc, which means "the resource's own format".
			Buffer->ViewFormats.Resource = BackBufferFormat;
			Buffer->ViewFormats.RTV      = BackBufferFormat;
			Buffer->DefaultState = D3D12_RESOURCE_STATE_PRESENT;
			Buffer->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_PRESENT);

			D3D12_CPU_DESCRIPTOR_HANDLE RTVStart = RTVHeap->GetCPUDescriptorHandleForHeapStart();
			Buffer->RTVHandle = OffsetCPUHandle(RTVStart, static_cast<INT32>(i), static_cast<INT32>(RTVDescriptorSize));

			HRESULT hr = SwapChain->GetBuffer(i, IID_PPV_ARGS(Buffer->Resource.ReleaseAndGetAddressOf()));
			if (SUCCEEDED(hr))
			{
				Device->CreateRenderTargetView(Buffer->Resource.Get(), nullptr, Buffer->RTVHandle);
			}
		}
	}

	void RDeviceD3D12::ReleaseBackBufferViews()
	{
		for (INT32 i = 0; i < BackBuffers.Num(); i++)
		{
			delete BackBuffers[i];
		}
		BackBuffers.Empty();
	}

	void RDeviceD3D12::MarkDeviceLost(const CHAR* InContext, const HRESULT InReason) noexcept
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}
		bDeviceLost.Store(TRUE);
		HRESULT RemovedReason = InReason;
		if (Device)
		{
			const HRESULT DeviceReason = Device->GetDeviceRemovedReason();
			if (FAILED(DeviceReason))
			{
				RemovedReason = DeviceReason;
			}
		}
		// Everything that could still say why is part of the line: the call that observed it,
		// the removed reason the device reports, and the frame the engine was on.
		PE_LOG_ERROR(EString(PE_TEXT("[DeviceD3D12] Device lost during '")) + EString(InContext)
			+ EString(PE_TEXT("'. HRESULT=")) + ToString(static_cast<INT32>(InReason))
			+ EString(PE_TEXT(", removed reason=")) + ToString(static_cast<INT32>(RemovedReason))
			+ EString(PE_TEXT(", frame=")) + ToString(CurrentFrameIndex)
			+ EString(PE_TEXT(". The engine will shut down.")));
	}

	void RDeviceD3D12::CheckDeviceLost(const CHAR* InContext) noexcept
	{
		if ((bDeviceLost.Load() != FALSE) || (!Device))
		{
			return;
		}
		const HRESULT RemovedReason = Device->GetDeviceRemovedReason();
		if (FAILED(RemovedReason))
		{
			MarkDeviceLost(InContext, RemovedReason);
		}
	}

#if ENGINE_EDITOR_ONLY
	void RDeviceD3D12::SimulateDeviceLost() noexcept
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}
		if (Device)
		{
			// RemoveDevice is on ID3D12Device5, not on the base interface the device is
			// created as. A device without that interface still takes the marked-loss path
			// below; only the API-side removal is skipped.
			Microsoft::WRL::ComPtr<ID3D12Device5> Device5;
			if (SUCCEEDED(Device.As(&Device5)) && (Device5))
			{
				Device5->RemoveDevice();
			}
		}
		MarkDeviceLost(PE_TEXT("SimulateDeviceLost"), DXGI_ERROR_DEVICE_REMOVED);
	}
#endif	// ENGINE_EDITOR_ONLY

	void RDeviceD3D12::WaitForFrameFence(UINT32 InFrameIndex)
	{
		// A removed device never signals its fences, so the wait below polls the loss state
		// instead of blocking forever: the RHI thread is the one that waits here now.
		CheckDeviceLost(PE_TEXT("WaitForFrameFence"));
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}
		const UINT64 TargetValue = FrameFenceValues[InFrameIndex];
		while (FrameFence->GetCompletedValue() < TargetValue)
		{
			FrameFence->SetEventOnCompletion(TargetValue, FrameFenceEvent);
			WaitForSingleObject(FrameFenceEvent, 100u);
			CheckDeviceLost(PE_TEXT("WaitForFrameFence"));
			if (bDeviceLost.Load() != FALSE)
			{
				return;
			}
		}
	}

	// =========================================================================
	// IRRHIDevice - Lifecycle
	// =========================================================================

	BOOL8 RDeviceD3D12::Initialize(const RRHIDeviceInitDesc& InDesc) noexcept
	{
		if (bInitialized)
		{
			return TRUE;
		}

		BackBufferWidth      = InDesc.BackBufferWidth;
		BackBufferHeight     = InDesc.BackBufferHeight;
		BackBufferCount      = InDesc.BackBufferCount;
		BackBufferFormat     = InDesc.BackBufferFormat;
		DepthStencilFormat   = InDesc.DepthStencilFormat;
		bIsWindowed          = InDesc.bIsWindowed;
		bEnableDebugLayer    = InDesc.bEnableDebugLayer;
		bEnableGPUValidation = InDesc.bEnableGPUValidation;
		// A controlled re-initialization starts a new device generation; a previous loss
		// belongs to the device that is gone.
		bDeviceLost.Store(FALSE);
		// No packet of this generation has retired yet. Shutdown emptied the deferred queues,
		// so the count starts over with them.
		ExecutedPacketCount.Store(0ull);

		if (BackBufferCount < 2u)
		{
			BackBufferCount = 2u;
		}
		// The back-buffer views occupy RTV heap slots [0, BackBufferCount) and DXGI caps
		// a swap chain at DXGI_MAX_SWAP_CHAIN_BUFFERS, so the count has to stay bounded.
		if (BackBufferCount > DXGI_MAX_SWAP_CHAIN_BUFFERS)
		{
			BackBufferCount = DXGI_MAX_SWAP_CHAIN_BUFFERS;
		}

		if (!CreateDeviceAndQueue())
		{
			return FALSE;
		}

		// Straight after the device exists and before anything is built on top of it: whether it
		// can consume what this build compiles every one of its shaders for. The question is
		// about the device, so this is the only place it can be asked, and nothing has to be
		// unwound when the answer is no.
		if (!CheckShaderModelSupport())
		{
			return FALSE;
		}

		// A device that comes up after a shutdown gets fresh heaps, so every pool starts empty
		// and the bindless tables hold no index from the previous session. The chunk sizes are
		// render-layer budgets carried in the init desc; a zero there is a configuration error
		// and falls back to one descriptor per chunk.
		DescriptorPoolConfig = InDesc.DescriptorPools;
		DescriptorPoolConfig.RTVChunkSize = EMath::Max(DescriptorPoolConfig.RTVChunkSize, 1u);
		DescriptorPoolConfig.DSVChunkSize = EMath::Max(DescriptorPoolConfig.DSVChunkSize, 1u);
		DescriptorPoolConfig.PersistentSrvUavChunkSize = EMath::Max(DescriptorPoolConfig.PersistentSrvUavChunkSize, 1u);
		DescriptorPoolConfig.PersistentSamplerChunkSize = EMath::Max(DescriptorPoolConfig.PersistentSamplerChunkSize, 1u);
		BuildDescriptorLayout();
		if (!RTVPool.Initialize(Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV
			, DescriptorPoolConfig.RTVChunkSize, DescriptorPoolConfig.InitialRTVChunkNum))
		{
			return FALSE;
		}
		if (!DSVPool.Initialize(Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV
			, DescriptorPoolConfig.DSVChunkSize, DescriptorPoolConfig.InitialDSVChunkNum))
		{
			return FALSE;
		}
		if (!PersistentSRVUAVStagingPool.Initialize(Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV
			, DescriptorPoolConfig.PersistentSrvUavChunkSize, DescriptorPoolConfig.InitialPersistentSrvUavChunkNum))
		{
			return FALSE;
		}
		if (!PersistentSamplerStagingPool.Initialize(Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER
			, DescriptorPoolConfig.PersistentSamplerChunkSize, DescriptorPoolConfig.InitialPersistentSamplerChunkNum))
		{
			return FALSE;
		}
		DescriptorRetireQueue.Empty();
		BindlessSRVTable.Empty();
		BindlessUAVTable.Empty();
		BindlessSRVFreeIndices.Empty();
		BindlessUAVFreeIndices.Empty();
		SlotSetArenaHighWater = 0u;
		bWarnedBindlessSRV = FALSE;
		bWarnedBindlessUAV = FALSE;
		bWarnedSlotSetArena = FALSE;

		// The budgets a session runs under, once per device generation. A resize or a soft
		// restart has no earlier line to compare against otherwise, and the shutdown report
		// alone cannot say what the heaps were sized for.
		PE_LOG_LOG(EString(PE_TEXT("[DeviceD3D12] Descriptor layout: CBV_SRV_UAV heap "))
			+ ToString(CBVSRVUAVHeapSize)
			+ EString(PE_TEXT(" (bindless SRV ")) + ToString(BindlessSRVCapacity)
			+ EString(PE_TEXT(", bindless UAV ")) + ToString(BindlessUAVCapacity)
			+ EString(PE_TEXT(", arena ")) + ToString(SlotTableStridePerFrame * FRAME_IN_FLIGHT * MAX_RECORDERS)
			+ EString(PE_TEXT("), sampler heap ")) + ToString(SamplerHeapSize)
			+ EString(PE_TEXT(".")));

		if (!CreateDescriptorHeaps())
		{
			return FALSE;
		}

		if (!CreateSwapChain(InDesc.WindowHandle))
		{
			return FALSE;
		}

		CreateBackBufferViews();

		if (!CreateFrameFence())
		{
			return FALSE;
		}

		for (UINT32 FrameIndex = 0u; FrameIndex < FRAME_IN_FLIGHT; FrameIndex++)
		{
			for (UINT32 RecorderIndex = 0u; RecorderIndex < MAX_RECORDERS; RecorderIndex++)
			{
				if (FAILED(Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
					IID_PPV_ARGS(CommandAllocators[FrameIndex][RecorderIndex].ReleaseAndGetAddressOf()))))
				{
					return FALSE;
				}
			}
		}

		if (!CreateUploadHeap())
		{
			return FALSE;
		}

		bInitialized = TRUE;
		// The thread is started last: it replays and presents, so everything it touches has
		// to exist first.
		RHIThread.Start(this, FRAME_IN_FLIGHT);

		// Lane 0 is the RHI thread; the rest replay one stage's recorder streams in parallel.
		UINT32 LaneNum = EEngineSettings::ENGINE_RHI_RECORD_THREAD_NUM;
		if (LaneNum == 0u)
		{
			const UINT32 HardwareNum = EThread::GetHardwareThreadNum();
			LaneNum = ((HardwareNum > 1u) ? (HardwareNum - 1u) : 1u);
		}
		StartReplayLanes(LaneNum);
		return TRUE;
	}

	void RDeviceD3D12::Shutdown() noexcept
	{
		if (!bInitialized)
		{
			// A device that failed halfway through initialization still owns whatever was
			// created before the failure. Releasing it here keeps the debug layer from
			// reporting those objects when the process terminates; every step below
			// tolerates null members.
			PE_LOG_LOG(PE_TEXT("[DeviceD3D12] Shutdown: releasing a device that did not finish initialization."));
		}

		// The RHI thread drains the frames still queued and waits for the GPU before it
		// stops, so nothing below runs while a replay or a present is in flight.
		RHIThread.Stop();
		// Lanes only work inside a packet, and the thread above finished the last one.
		StopReplayLanes();

		// An aborted frame may still hold buffered uploads; their destinations are about to
		// be released with the device.
		bDeferUploads = FALSE;
		DeferredBufferUploads.Empty();
		DeferredTextureUploads.Empty();
		DeferredTextureRegionUploads.Empty();

		// A removed device never signals a fence: nothing waits on it during this teardown,
		// and the release paths below are CPU-side (COM refs, descriptor tables).
		if (bDeviceLost.Load() == FALSE)
		{
			WaitForGPUIdle();
		}

		// One line, once per device, so a later budget decision reads what the session actually
		// used instead of a guess. The pools report their ever allocated slot count, which is
		// what their capacity has to cover; the arena reports the largest single frame's use.
		// A log macro is a no-op in a shipping build, which is where these numbers are not read
		// either.
		PE_LOG_LOG(EString(PE_TEXT("[DeviceD3D12] Descriptor high water: bindless SRV "))
			+ ToString(static_cast<UINT32>(BindlessSRVTable.Num())) + EString(PE_TEXT("/")) + ToString(BindlessSRVCapacity)
			+ EString(PE_TEXT(", bindless UAV ")) + ToString(static_cast<UINT32>(BindlessUAVTable.Num())) + EString(PE_TEXT("/")) + ToString(BindlessUAVCapacity)
			+ EString(PE_TEXT(", persistent ")) + ToString(PersistentSRVUAVStagingPool.GetAllocatedNum())
			+ EString(PE_TEXT(" live, ")) + ToString(PersistentSRVUAVStagingPool.GetPeakAllocatedNum())
			+ EString(PE_TEXT(" peak/")) + ToString(PersistentSRVUAVStagingPool.GetChunkNum() * PersistentSRVUAVStagingPool.GetChunkSize())
			+ EString(PE_TEXT(", frame set arena ")) + ToString(SlotSetArenaHighWater) + EString(PE_TEXT("/")) + ToString(GetSlotSetArenaCapacity())
			+ EString(PE_TEXT(", RTV ")) + ToString(RTVPool.GetAllocatedNum())
			+ EString(PE_TEXT(" live, ")) + ToString(RTVPool.GetPeakAllocatedNum()) + EString(PE_TEXT(" peak/")) + ToString(RTVPool.GetChunkNum() * RTVPool.GetChunkSize())
			+ EString(PE_TEXT(", DSV ")) + ToString(DSVPool.GetAllocatedNum())
			+ EString(PE_TEXT(" live, ")) + ToString(DSVPool.GetPeakAllocatedNum()) + EString(PE_TEXT(" peak/")) + ToString(DSVPool.GetChunkNum() * DSVPool.GetChunkSize())
			+ EString(PE_TEXT(", persistent sampler ")) + ToString(PersistentSamplerStagingPool.GetAllocatedNum())
			+ EString(PE_TEXT(" live, ")) + ToString(PersistentSamplerStagingPool.GetPeakAllocatedNum())
			+ EString(PE_TEXT(" peak/")) + ToString(PersistentSamplerStagingPool.GetChunkNum() * PersistentSamplerStagingPool.GetChunkSize())
			+ EString(PE_TEXT(".")));

		{
			EString UploadLine(PE_TEXT("[DeviceD3D12] Upload ring high water:"));
			for (UINT32 SlotIndex = 0u; SlotIndex < FRAME_IN_FLIGHT; SlotIndex++)
			{
				UploadLine += EString(PE_TEXT(" slot")) + ToString(SlotIndex)
					+ EString(PE_TEXT("=")) + ToString(UploadHeapHighWater[SlotIndex])
					+ EString(PE_TEXT("/")) + ToString(UploadHeapSlotSize);
			}
			PE_LOG_LOG(UploadLine);
		}

#if !(ENGINE_SHIPPING_MODE)
		if constexpr (EEngineSettings::ENGINE_RHI_EXECUTOR_STATS)
		{
			FRHIExecutorStats Stats;
			GetRHIExecutorStats(Stats);
			const FLOAT WalkPercent = ((Stats.ExecuteTicks > 0ull)
				? (100.f * static_cast<FLOAT>(Stats.WalkTicks) / static_cast<FLOAT>(Stats.ExecuteTicks))
				: 0.f);
			PE_LOG_LOG(EString(PE_TEXT("[DeviceD3D12] Executor stats: commands "))
				+ ToString(Stats.CommandNum) + EString(PE_TEXT(", draws ")) + ToString(Stats.DrawNum)
				+ EString(PE_TEXT(", walk ")) + ToString(WalkPercent) + EString(PE_TEXT("% of replay time.")));
			ResetRHIExecutorStats();
		}
#endif

		// The engine defaults are owned by the base class rather than by the render tier, so they
		// enter the deferred queue here and are freed by the drain just below with everything else.
		ReleaseDefaultResources();

		// Process deferred deletions. A PSO that reached this queue was already dropped from
		// PipelineStateCache by DestroyResource, so the two containers never hold the same
		// object and the drain below cannot double-free.
		for (FDeferredDeleteEntry& Entry : DeferredDeleteQueue)
		{
			delete (Entry.Resource);
		}
		DeferredDeleteQueue.Empty();

		// Clear any PSOs that are still in the cache (never destroyed by the
		// engine - happens when a Phase 1 stub PSO is created but the owner
		// shuts down without calling DestroyResource on it).
		for (TMap<UINT64, RD3D12PipelineState*>::TValueType& Pair : PipelineStateCache)
		{
			delete Pair.second;
		}
		PipelineStateCache.Empty();

		// Clear the recorded stream pool. Every entry holds the native list and allocator of the
		// device being torn down, and a soft restart would otherwise carry them into the next
		// generation.
		for (UINT32 SlotIndex = 0u; SlotIndex < FRAME_IN_FLIGHT; SlotIndex++)
		{
			for (UINT32 RecorderIndex = 0u; RecorderIndex < MAX_RECORDERS; RecorderIndex++)
			{
				CommandStreamPool[SlotIndex][RecorderIndex].Empty();
				CommandStreamUsed[SlotIndex][RecorderIndex] = 0u;
			}
		}

		// Release back buffers
		ReleaseBackBufferViews();

		// Every remaining retire entry belongs to a resource that is already gone and a device
		// that is about to be; the pools own their heaps, so resetting them is the teardown.
		DescriptorRetireQueue.Empty();
		RTVPool.Reset();
		DSVPool.Reset();
		PersistentSRVUAVStagingPool.Reset();
		PersistentSamplerStagingPool.Reset();
		// The bindless tables name resources the heaps above are gone with. Clearing them here
		// keeps a soft restart from inheriting a pointer into the previous session.
		BindlessSRVTable.Empty();
		BindlessUAVTable.Empty();
		BindlessSRVFreeIndices.Empty();
		BindlessUAVFreeIndices.Empty();

		// Release descriptor heaps (COM)
		RTVHeap.Reset();
		CBVSRVUAVHeap.Reset();
		SamplerHeap.Reset();

		// Release root signatures. Every PSO that was still alive had already been
		// released above and held its own reference to the native object, so the
		// signatures are unreferenced by the time the pool is cleared here.
		for (RD3D12RootSignature* Signature : RootSignaturePool)
		{
			delete Signature;
		}
		RootSignaturePool.Empty();
		RootSignatureCache.Empty();

		// Release frame resources
		for (UINT32 FrameIndex = 0u; FrameIndex < FRAME_IN_FLIGHT; FrameIndex++)
		{
			for (UINT32 RecorderIndex = 0u; RecorderIndex < MAX_RECORDERS; RecorderIndex++)
			{
				CommandAllocators[FrameIndex][RecorderIndex].Reset();
			}
		}
		FrameFence.Reset();
		if (FrameFenceEvent)
		{
			CloseHandle(FrameFenceEvent);
			FrameFenceEvent = nullptr;
		}

		// Release upload heap
		if (UploadHeap)
		{
			UploadHeap->Unmap(0u, nullptr);
			UploadHeap.Reset();
		}
		UploadHeapBase = nullptr;
		for (UINT32 SlotIndex = 0u; SlotIndex < FRAME_IN_FLIGHT; SlotIndex++)
		{
			UploadCommandLists[SlotIndex].Reset();
			UploadCommandAllocators[SlotIndex].Reset();
			UploadStreams[SlotIndex].Reset();
			UploadHeapOffset[SlotIndex] = 0ull;
		}
		UploadHeapSlotSize = 0ull;

		SwapChain.Reset();
		CommandQueue.Reset();

		// The info queue is a device interface and holds a reference to the device. It has to
		// go before Device does, or the device outlives Shutdown and the debug layer reports
		// it as a live producer when the process terminates.
		DebugInfoQueue.Reset();
		Device.Reset();

		bInitialized = FALSE;
	}

	// =========================================================================
	// IRRHIDevice - Frame fencing
	// =========================================================================

	void RDeviceD3D12::AcquireFrameSlot() noexcept
	{
		if ((bDeviceLost.Load() != FALSE) || (bFrameSlotAcquired != FALSE))
		{
			return;
		}

		// Leases this slot from the RHI thread. It returns once the packet that last used the
		// slot retired, which is what makes the allocators, the descriptor arena and the
		// upload region safe to reset here. The fence wait itself happens on the RHI thread.
		// Engine init uploads run before the first frame: their slot has no GPU work behind it
		// yet, so they take the per-slot resets without consuming a slot signal. Consuming one
		// there would leave the first frame waiting for a release no packet can produce.
		if (bFrameActive != FALSE)
		{
			RHIThread.AcquireFrameSlot(CurrentFrameIndex);
		}
		bFrameSlotAcquired = TRUE;

		// The lease means the packet that last used this slot retired, so the descriptor slots
		// and deferred deletions whose packet count has passed can go. Both queues own
		// render-thread state - the descriptor pools and the bindless free lists are only
		// touched here - which is why the drain runs on this thread and not on the RHI
		// thread. The packet count, not the slot, is what decides eligibility: engine init
		// uploads are recorded before the first frame, so their destroy entries have to
		// outlive the packet that replays them.
		ReleaseRetiredDescriptors();
		DrainDeferredDeleteQueue();

		// The slot's upload region belongs to the render thread again. The stream is left
		// alone: engine init uploads are recorded before the first frame and must survive
		// until the RHI thread replays them. In the steady state the previous occupancy's
		// replay already reset it, so only the offset needs to start over.
		if (UploadStreams[CurrentFrameIndex].IsEmpty() != FALSE)
		{
			UploadHeapOffset[CurrentFrameIndex] = 0ull;
		}

		// Reset every recorder's command allocator now that the GPU is done with the slot.
		// The stream counter starts over, so the frame's first stream of each recorder reuses
		// the pool's first entry.
		for (UINT32 RecorderIndex = 0u; RecorderIndex < MAX_RECORDERS; RecorderIndex++)
		{
			SlotSetArenaUsed[CurrentFrameIndex][RecorderIndex] = 0u;
			CommandStreamUsed[CurrentFrameIndex][RecorderIndex] = 0u;
			CommandAllocators[CurrentFrameIndex][RecorderIndex]->Reset();

			// The per-stream allocators belong to this slot as well: their lists were closed
			// by the RHI replay and the slot lease retired that work, so they can be reset.
			TArray<TUniquePtr<FCommandStreamSlot>>& Pool = CommandStreamPool[CurrentFrameIndex][RecorderIndex];
			for (UINT32 StreamIndex = 0u; StreamIndex < Pool.Num<UINT32>(); StreamIndex++)
			{
				FCommandStreamSlot& CommandSlot = *Pool[StreamIndex];
				if (CommandSlot.CommandAllocator)
				{
					CommandSlot.CommandAllocator->Reset();
				}
			}
		}
	}

	void RDeviceD3D12::BeginFramePacket() noexcept
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}

		// The slot is leased later, by the first upload/list of the frame or by the explicit
		// call after the render thread resolved it. Taking the wait out of the frame boundary
		// is what lets it overlap the CPU-only preparation.
		bFrameActive = TRUE;
		bFrameSlotAcquired = FALSE;
		PendingFramePacket = FRHIFramePacket();
		PendingFramePacket.SlotIndex = CurrentFrameIndex;
		PendingFramePacket.BackBufferIndex = RecordingBackBufferIndex;
	}

	void RDeviceD3D12::EndFramePacket() noexcept
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}

		// A frame that never reached its explicit flush still owns the buffered uploads; write
		// them before the packet is handed over so no upload silently disappears.
		if (bDeferUploads != FALSE)
		{
			FlushDeferredUploads();
		}

		// Hand the frame over. Submission, the fence wait and presentation happen on the RHI
		// thread; it signals the slot free only after the packet retired, so the next
		// BeginFramePacket for this slot cannot race the GPU.
		if (RHIThread.IsRunning() != FALSE)
		{
			RHIThread.SubmitFrame(EMemory::Move(PendingFramePacket));
		}
		else
		{
			// No thread (teardown): run the frame here so it is still presented. The slot
			// event stays consumed, which is fine because no later frame will lease it.
			ExecuteFramePacket(PendingFramePacket);
			WaitFrameSlot(PendingFramePacket.SlotIndex);
			ReleaseFrameSlot(PendingFramePacket.SlotIndex);
			PresentFrame(PendingFramePacket.BackBufferIndex);
		}
		PendingFramePacket = FRHIFramePacket();
		bFrameActive = FALSE;
		// One Present per packet in packet order is what makes the next frame's prediction
		// hold; the executor checks it before presenting.
		RecordingBackBufferIndex = (RecordingBackBufferIndex + 1u) % ((BackBufferCount > 0u) ? BackBufferCount : 1u);
		CurrentFrameIndex = (CurrentFrameIndex + 1u) % FRAME_IN_FLIGHT;
	}

	void RDeviceD3D12::Present(UINT32 InSyncInterval) noexcept
	{
		if ((!SwapChain) || (bDeviceLost.Load() != FALSE))
		{
			return;
		}
		const HRESULT Result = SwapChain->Present(InSyncInterval, 0u);
		if (FAILED(Result))
		{
			MarkDeviceLost(PE_TEXT("Present"), Result);
		}
	}

	BOOL8 RDeviceD3D12::ResizeSwapChain(UINT32 InWidth, UINT32 InHeight) noexcept
	{
		if (RHIThread.IsRunning() == FALSE)
		{
			return ResizeSwapChainInternal(InWidth, InHeight);
		}

		// The swap chain and the queue belong to the RHI thread while it runs, so the resize
		// is executed there and this call waits for it. CreateBackBufferViews re-seats the
		// recording index on the buffer the chain reports after ResizeBuffers.
		BOOL8 bResult = FALSE;
		RHIThread.RunSyncCommand([this, InWidth, InHeight, &bResult]() -> void
		{
			bResult = ResizeSwapChainInternal(InWidth, InHeight);
		});
		return bResult;
	}

	BOOL8 RDeviceD3D12::ResizeSwapChainInternal(UINT32 InWidth, UINT32 InHeight) noexcept
	{
		if (InWidth == 0u || InHeight == 0u)
		{
			return FALSE;
		}
		if (InWidth == BackBufferWidth && InHeight == BackBufferHeight)
		{
			return TRUE;
		}

		CheckDeviceLost(PE_TEXT("ResizeSwapChain"));
		if (bDeviceLost.Load() != FALSE)
		{
			return FALSE;
		}

		WaitForGPUIdleInternal();

		ReleaseBackBufferViews();

		BackBufferWidth  = InWidth;
		BackBufferHeight = InHeight;

		if (FAILED(SwapChain->ResizeBuffers(BackBufferCount, BackBufferWidth, BackBufferHeight, DXGI_FORMAT_UNKNOWN, 0u)))
		{
			CheckDeviceLost(PE_TEXT("ResizeBuffers"));
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: ResizeBuffers failed.")));
			return FALSE;
		}

		CreateBackBufferViews();

		return TRUE;
	}

	void RDeviceD3D12::WaitForGPUIdle() noexcept
	{
		if (RHIThread.IsRunning() == FALSE)
		{
			WaitForGPUIdleInternal();
			return;
		}

		// The RHI thread is the only submitter, so the signal has to be issued there; the
		// caller waits for it through the sync command.
		RHIThread.RunSyncCommand([this]() -> void
		{
			WaitForGPUIdleInternal();
		});
	}

	void RDeviceD3D12::WaitForGPUIdleInternal() noexcept
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}
		if (!CommandQueue || !FrameFence)
		{
			return;
		}
		CheckDeviceLost(PE_TEXT("WaitForGPUIdle"));
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}
		// Issue a fresh signal and wait on it so we know everything submitted
		// up to this point has retired, regardless of per-slot bookkeeping.
		++GlobalFenceCounter;
		CommandQueue->Signal(FrameFence.Get(), GlobalFenceCounter);
		if (FrameFence->GetCompletedValue() < GlobalFenceCounter)
		{
			FrameFence->SetEventOnCompletion(GlobalFenceCounter, FrameFenceEvent);
			WaitForSingleObject(FrameFenceEvent, INFINITE);
		}
		for (UINT32 i = 0u; i < FRAME_IN_FLIGHT; i++)
		{
			FrameFenceValues[i] = GlobalFenceCounter;
		}
	}

	/*
	* A second swap chain for an ImGui platform window.
	*
	* The device's main chain (SwapChain + BackBuffers) is untouched: this one creates its own
	* fleet of back buffers, its own RTV descriptor heap and its own Present, so a viewport
	* window can never resize or present the main window by accident. The back buffers are
	* RD3D12Texture wrappers like the main ones, which is what lets the command list record
	* the ImGui pass into them through the same BeginRenderPass path.
	*/
	class RD3D12WindowSwapChain final : public IRRHISwapChain
	{
	public:
		RD3D12WindowSwapChain(ID3D12Device* InDevice, IDXGIFactory4* InFactory, ID3D12CommandQueue* InQueue
			, HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, DXGI_FORMAT InFormat, RFormatType InFormatType)
			: Device(InDevice), Width(InWidth), Height(InHeight), Format(InFormat), FormatType(InFormatType)
		{
			Create(InFactory, InQueue, InWindowHandle);
		}
		RD3D12WindowSwapChain(const RD3D12WindowSwapChain&) = delete;
		RD3D12WindowSwapChain& operator=(const RD3D12WindowSwapChain&) = delete;
		virtual ~RD3D12WindowSwapChain() override
		{
			ReleaseBuffers();
			RTVHeap.Reset();
			SwapChain.Reset();
			Device = nullptr;
		}

	public:
		virtual IRRHITexture* GetBackBuffer() override
		{
			if ((!SwapChain) || (Buffers.Num() <= 0))
			{
				return nullptr;
			}
			const UINT32 BufferIndex = SwapChain->GetCurrentBackBufferIndex();
			if (BufferIndex >= static_cast<UINT32>(Buffers.Num()))
			{
				return nullptr;
			}
			return Buffers[static_cast<INT32>(BufferIndex)];
		}
		virtual BOOL8 Resize(UINT32 InWidth, UINT32 InHeight) override
		{
			if ((!SwapChain) || (InWidth == 0u) || (InHeight == 0u))
			{
				return FALSE;
			}
			ReleaseBuffers();
			if (FAILED(SwapChain->ResizeBuffers(BufferCount, InWidth, InHeight, DXGI_FORMAT_UNKNOWN, 0u)))
			{
				return FALSE;
			}
			Width = InWidth;
			Height = InHeight;
			return CreateBuffers();
		}
		virtual void Present(UINT32 InSyncInterval) override
		{
			if (SwapChain)
			{
				SwapChain->Present(InSyncInterval, 0u);
			}
		}
		BOOL8 IsValid() const
		{
			return (SwapChain != nullptr) && (Buffers.Num() > 0);
		}

	private:
		BOOL8 Create(IDXGIFactory4* InFactory, ID3D12CommandQueue* InQueue, HWND InWindowHandle)
		{
			if ((!Device) || (!InFactory) || (!InQueue) || (!InWindowHandle))
			{
				return FALSE;
			}

			DXGI_SWAP_CHAIN_DESC1 SwapChainDesc = {};
			SwapChainDesc.Width					= Width;
			SwapChainDesc.Height				= Height;
			SwapChainDesc.Format				= Format;
			SwapChainDesc.Stereo				= FALSE;
			SwapChainDesc.SampleDesc.Count		= 1u;
			SwapChainDesc.SampleDesc.Quality	= 0u;
			SwapChainDesc.BufferUsage			= DXGI_USAGE_RENDER_TARGET_OUTPUT;
			SwapChainDesc.BufferCount			= BufferCount;
			// STRETCH, not NONE: these windows are resized by dragging their frame, and the
			// presentation has to follow the window while the resize is in flight.
			SwapChainDesc.Scaling				= DXGI_SCALING_STRETCH;
			SwapChainDesc.SwapEffect			= DXGI_SWAP_EFFECT_FLIP_DISCARD;
			SwapChainDesc.AlphaMode				= DXGI_ALPHA_MODE_UNSPECIFIED;
			SwapChainDesc.Flags					= 0u;

			Microsoft::WRL::ComPtr<IDXGISwapChain1> SwapChain1;
			if (FAILED(InFactory->CreateSwapChainForHwnd(InQueue, InWindowHandle, &SwapChainDesc, nullptr, nullptr, SwapChain1.GetAddressOf())))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("D3D12: CreateSwapChainForHwnd (viewport) failed."));
				return FALSE;
			}
			if (FAILED(SwapChain1.As(&SwapChain)))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("D3D12: viewport swap chain is not an IDXGISwapChain3."));
				return FALSE;
			}
			InFactory->MakeWindowAssociation(InWindowHandle, DXGI_MWA_NO_ALT_ENTER);

			// A heap of its own, so the viewport's descriptors cannot collide with the main
			// window's reserved RTV slots or with anything else the device allocates.
			D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = {};
			HeapDesc.Type			= D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
			HeapDesc.NumDescriptors	= BufferCount;
			HeapDesc.Flags			= D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
			if (FAILED(Device->CreateDescriptorHeap(&HeapDesc, IID_PPV_ARGS(RTVHeap.GetAddressOf()))))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("D3D12: viewport RTV heap creation failed."));
				return FALSE;
			}
			RTVDescriptorSize = Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

			return CreateBuffers();
		}
		BOOL8 CreateBuffers()
		{
			if ((!SwapChain) || (!RTVHeap) || (!Device))
			{
				return FALSE;
			}
			const D3D12_CPU_DESCRIPTOR_HANDLE RTVStart = RTVHeap->GetCPUDescriptorHandleForHeapStart();
			for (UINT32 BufferIndex = 0u; BufferIndex < BufferCount; BufferIndex++)
			{
				RD3D12Texture* Buffer = new RD3D12Texture();
				Buffer->Width		= Width;
				Buffer->Height		= Height;
				Buffer->Depth		= 1u;
				Buffer->MipLevels	= 1u;
				Buffer->ArraySize	= 1u;
				Buffer->Format		= FormatType;
				Buffer->BindFlags	= static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET);
				Buffer->ViewFormats.Resource	= FormatType;
				Buffer->ViewFormats.RTV			= FormatType;
				Buffer->DefaultState = D3D12_RESOURCE_STATE_PRESENT;
				Buffer->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_PRESENT);
				Buffer->RTVHandle = OffsetCPUHandle(RTVStart, BufferIndex, RTVDescriptorSize);

				if (FAILED(SwapChain->GetBuffer(BufferIndex, IID_PPV_ARGS(Buffer->Resource.ReleaseAndGetAddressOf()))))
				{
					delete Buffer;
					ReleaseBuffers();
					return FALSE;
				}
				Device->CreateRenderTargetView(Buffer->Resource.Get(), nullptr, Buffer->RTVHandle);
				Buffers.Add(Buffer);
			}
			return TRUE;
		}
		void ReleaseBuffers()
		{
			for (INT32 BufferIndex = 0; BufferIndex < Buffers.Num(); BufferIndex++)
			{
				delete Buffers[BufferIndex];
			}
			Buffers.Empty();
		}

	private:
		ID3D12Device*						Device;
		Microsoft::WRL::ComPtr<IDXGISwapChain3>			SwapChain;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>	RTVHeap;
		UINT32								RTVDescriptorSize = 0u;
		TArray<RD3D12Texture*>				Buffers;
		UINT32								BufferCount = 2u;
		UINT32								Width;
		UINT32								Height;
		DXGI_FORMAT							Format;
		RFormatType							FormatType;
	};

	IRRHISwapChain* RDeviceD3D12::CreateSwapChainForWindow(HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, RFormatType InFormat) noexcept
	{
		if (RHIThread.IsRunning() == FALSE)
		{
			return CreateSwapChainForWindowInternal(InWindowHandle, InWidth, InHeight, InFormat);
		}

		// The queue and the swap-chain objects belong to the RHI thread while it runs, so the
		// creation is executed there and this call waits for it.
		IRRHISwapChain* Result = nullptr;
		RHIThread.RunSyncCommand([this, InWindowHandle, InWidth, InHeight, InFormat, &Result]() -> void
		{
			Result = CreateSwapChainForWindowInternal(InWindowHandle, InWidth, InHeight, InFormat);
		});
		return Result;
	}

	IRRHISwapChain* RDeviceD3D12::CreateSwapChainForWindowInternal(HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, RFormatType InFormat) noexcept
	{
		if ((!Device) || (!CommandQueue) || (!InWindowHandle) || (InWidth == 0u) || (InHeight == 0u))
		{
			return nullptr;
		}

		Microsoft::WRL::ComPtr<IDXGIFactory4> Factory;
		if (FAILED(CreateDXGIFactory2(0u, IID_PPV_ARGS(Factory.GetAddressOf()))) || (!Factory))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("D3D12: CreateDXGIFactory2 (viewport) failed."));
			return nullptr;
		}

		DXGI_FORMAT DXGIFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
		TranslateResourceFormat(DXGIFormat, InFormat);
		if (DXGIFormat == DXGI_FORMAT_UNKNOWN)
		{
			DXGIFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
		}

		RD3D12WindowSwapChain* Chain = new RD3D12WindowSwapChain(Device.Get(), Factory.Get(), CommandQueue.Get()
			, InWindowHandle, InWidth, InHeight, DXGIFormat, InFormat);
		if (Chain->IsValid() == FALSE)
		{
			delete Chain;
			return nullptr;
		}
		return Chain;
	}

	// =========================================================================
	// IRRHIDevice - Resource creation
	// =========================================================================
	BOOL8 RDeviceD3D12::CreateBuffer(const RBufferDesc& InDesc, const RRHISubresourceData& InInitialData, IRRHIBuffer** OutBuffer) noexcept
	{
		if (!OutBuffer)
		{
			return FALSE;
		}

		RD3D12Buffer* Buffer = new RD3D12Buffer{};
		Buffer->ByteSize            = InDesc.ByteWidth;
		Buffer->StructureByteStride = InDesc.StructureByteStride;
		Buffer->BindFlags           = InDesc.BindFlags;

		DXGI_FORMAT Format = DXGI_FORMAT_UNKNOWN;
		D3D12_BUFFER_SRV_FLAGS SRVFlags = D3D12_BUFFER_SRV_FLAG_NONE;
		D3D12_BUFFER_UAV_FLAGS UAVFlags = D3D12_BUFFER_UAV_FLAG_NONE;
		// For structured buffers the SRV/UAV descriptor uses UNKNOWN + structure stride. A buffer
		// without a stride has no element type to declare, which makes its views raw: the API
		// requires R32_TYPELESS plus the RAW flag for those, and an UNKNOWN descriptor without the
		// flag is not a valid raw view.
		if (InDesc.StructureByteStride == 0u)
		{
			Format = DXGI_FORMAT_R32_TYPELESS;
			SRVFlags = D3D12_BUFFER_SRV_FLAG_RAW;
			UAVFlags = D3D12_BUFFER_UAV_FLAG_RAW;
		}

		D3D12_RESOURCE_DESC ResourceDesc = {};
		ResourceDesc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
		ResourceDesc.Alignment        = 0u;
		ResourceDesc.Width            = InDesc.ByteWidth;
		ResourceDesc.Height           = 1u;
		ResourceDesc.DepthOrArraySize = 1u;
		ResourceDesc.MipLevels        = 1u;
		ResourceDesc.Format           = DXGI_FORMAT_UNKNOWN;
		ResourceDesc.SampleDesc.Count = 1u;
		ResourceDesc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		ResourceDesc.Flags            = D3D12_RESOURCE_FLAG_NONE;
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
		{
			ResourceDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		}

		// D3D12 mandates that buffers be created in COMMON state regardless of
		// intended usage; the runtime promotes them implicitly on first use.
		// Passing a "real" state here triggers warning #1328
		// (CREATERESOURCE_STATE_IGNORED). We track the engine-side state via
		// SetCurrentState below so subsequent ResourceBarrier transitions still
		// see the right "before" state.
		const D3D12_RESOURCE_STATES InitialState = D3D12_RESOURCE_STATE_COMMON;

		D3D12_HEAP_PROPERTIES HeapProps = {};
		HeapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

		if (FAILED(Device->CreateCommittedResource(
			&HeapProps,
			D3D12_HEAP_FLAG_NONE,
			&ResourceDesc,
			InitialState,
			nullptr,
			IID_PPV_ARGS(Buffer->Resource.ReleaseAndGetAddressOf()))))
		{
			delete (Buffer);
			return FALSE;
		}

		Buffer->GPUVirtualAddress = Buffer->Resource->GetGPUVirtualAddress();

		// Buffers always start in COMMON (D3D12 rule). The runtime implicitly
		// promotes to VERTEX_AND_CONSTANT_BUFFER / INDEX_BUFFER / etc. on first
		// use, so explicit barriers from COMMON are valid when actual state
		// tracking is needed (UploadBuffer transitions COMMON -> COPY_DEST).
		Buffer->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_COMMON);

		// Create SRV if needed
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)))
		{
			FDescriptorSlot Slot;
			if (AllocatePersistentSRVUAVSlot(Slot) == FALSE)
			{
				RetireDescriptorOwner(Buffer->DescriptorOwner);
				delete (Buffer);
				return FALSE;
			}
			Buffer->DescriptorOwner.SRV = Slot;
			// The descriptor is a CPU-only staging entry. The command list copies it into the
			// bindless pool or the frame's set table when a draw binds the buffer, so it never
			// occupies the shader-visible heap for the resource's lifetime.
			Buffer->SRVHandle = PersistentSRVUAVStagingPool.Resolve(Slot);

			D3D12_SHADER_RESOURCE_VIEW_DESC SRVDesc = {};
			SRVDesc.Format                  = Format;
			SRVDesc.ViewDimension           = D3D12_SRV_DIMENSION_BUFFER;
			SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			SRVDesc.Buffer.FirstElement     = 0u;
			SRVDesc.Buffer.NumElements      = static_cast<UINT>((InDesc.StructureByteStride > 0u) ? (InDesc.ByteWidth / InDesc.StructureByteStride) : (InDesc.ByteWidth / 4u));
			SRVDesc.Buffer.StructureByteStride = InDesc.StructureByteStride;
			SRVDesc.Buffer.Flags            = SRVFlags;
			Device->CreateShaderResourceView(Buffer->Resource.Get(), &SRVDesc, Buffer->SRVHandle);
		}

		// Create UAV if needed
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
		{
			FDescriptorSlot Slot;
			if (AllocatePersistentSRVUAVSlot(Slot) == FALSE)
			{
				RetireDescriptorOwner(Buffer->DescriptorOwner);
				delete (Buffer);
				return FALSE;
			}
			Buffer->DescriptorOwner.UAV = Slot;
			Buffer->UAVHandle = PersistentSRVUAVStagingPool.Resolve(Slot);

			D3D12_UNORDERED_ACCESS_VIEW_DESC UAVDesc = {};
			UAVDesc.Format              = Format;
			UAVDesc.ViewDimension       = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_BUFFER;
			UAVDesc.Buffer.FirstElement = 0u;
			UAVDesc.Buffer.NumElements  = static_cast<UINT>((InDesc.StructureByteStride > 0u) ? (InDesc.ByteWidth / InDesc.StructureByteStride) : (InDesc.ByteWidth / 4u));
			UAVDesc.Buffer.StructureByteStride = InDesc.StructureByteStride;
			UAVDesc.Buffer.Flags        = UAVFlags;
			Device->CreateUnorderedAccessView(Buffer->Resource.Get(), nullptr, &UAVDesc, Buffer->UAVHandle);
		}

		// Upload initial data if provided
		if ((!!(InInitialData.Data)) && (InInitialData.DataSize >= InDesc.ByteWidth))
		{
			UploadBuffer(Buffer, InInitialData.Data, InDesc.ByteWidth, 0u);
		}

		*OutBuffer = Buffer;
		return TRUE;
	}

	BOOL8 RDeviceD3D12::CreateTexture(const RTextureDesc& InDesc, const Color4& InClearColor, const RRHISubresourceData& InInitialSubresources, IRRHITexture** OutTexture) noexcept
	{
		if (!OutTexture)
		{
			return FALSE;
		}

		RD3D12Texture* Texture = new RD3D12Texture();
		Texture->Width      = InDesc.Width;
		Texture->Height     = InDesc.Height;
		Texture->Depth      = InDesc.Depth;
		Texture->MipLevels  = InDesc.MipLevels;
		Texture->ArraySize  = InDesc.ArraySize;
		// GetFormat answers the content format the desc asked for, an sRGB one included. The
		// formats the API objects actually carry are the resolved set below, and they are what
		// GetViewFormat hands to the render target comparison.
		Texture->Format     = InDesc.BufferFormat;
		Texture->BindFlags  = InDesc.BindFlags;

		// One resolution for both back-ends: which format the resource is created with, and
		// which format each of its views gets. The rules that would otherwise be repeated here
		// live in it - a resource is never created with an sRGB format, a view that differs
		// from the storage format needs a typeless resource, and a depth bit count turns into
		// the typed DSV / SRV formats that go with it. See RFormatTraits.
		RTextureFormatSet FormatSet;
		if (RFormatTraits::ResolveTextureFormats(InDesc, FormatSet) == FALSE)
		{
			delete Texture;
			return FALSE;
		}
		Texture->ViewFormats = FormatSet;

		DXGI_FORMAT ResourceFormat = DXGI_FORMAT_UNKNOWN;
		DXGI_FORMAT SRVFormat      = DXGI_FORMAT_UNKNOWN;
		DXGI_FORMAT RTVFormat      = DXGI_FORMAT_UNKNOWN;
		DXGI_FORMAT DSVFormat      = DXGI_FORMAT_UNKNOWN;
		DXGI_FORMAT UAVFormat      = DXGI_FORMAT_UNKNOWN;
		// Every one of these came out of the resolver, so each is a format the engine knows;
		// a failure here means the format tables disagree with each other, which the
		// translation reports by name.
		if ((RDXGIFormatTranslate::TranslateToDXGI(ResourceFormat, FormatSet.Resource) == FALSE) ||
			((FormatSet.SRV != RFormatType::FORMAT_UNKNOWN) && (RDXGIFormatTranslate::TranslateToDXGI(SRVFormat, FormatSet.SRV) == FALSE)) ||
			((FormatSet.RTV != RFormatType::FORMAT_UNKNOWN) && (RDXGIFormatTranslate::TranslateToDXGI(RTVFormat, FormatSet.RTV) == FALSE)) ||
			((FormatSet.DSV != RFormatType::FORMAT_UNKNOWN) && (RDXGIFormatTranslate::TranslateToDXGI(DSVFormat, FormatSet.DSV) == FALSE)) ||
			((FormatSet.UAV != RFormatType::FORMAT_UNKNOWN) && (RDXGIFormatTranslate::TranslateToDXGI(UAVFormat, FormatSet.UAV) == FALSE)))
		{
			delete Texture;
			return FALSE;
		}

		// RTextureDesc.Depth is overloaded in this codebase: for 3D textures it is the volume
		// depth, but for 2D depth textures with BIND_DEPTH_STENCIL it carries the depth bit
		// count (16/24/32). The resolver already recognised the second reading to derive the
		// depth views; here it only decides whether Depth describes a third dimension.
		const BOOL8 bDepthFieldIsBitCount = RFormatTraits::IsDepthBitCountDesc(InDesc);
		const BOOL8 bIsDepthStencil = (FormatSet.DSV != RFormatType::FORMAT_UNKNOWN) ? TRUE : FALSE;

		const UINT32 EffectiveDepth = (bDepthFieldIsBitCount != FALSE) ? 1u : InDesc.Depth;

		D3D12_RESOURCE_DESC ResourceDesc = {};
		ResourceDesc.Dimension        = (EffectiveDepth > 1u) ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		ResourceDesc.Alignment        = 0u;
		ResourceDesc.Width            = InDesc.Width;
		ResourceDesc.Height           = InDesc.Height;
		ResourceDesc.DepthOrArraySize = static_cast<UINT16>(EffectiveDepth > 1u ? EffectiveDepth : InDesc.ArraySize);
		ResourceDesc.MipLevels        = static_cast<UINT16>(InDesc.MipLevels);
		ResourceDesc.Format           = ResourceFormat;
		ResourceDesc.SampleDesc.Count = InDesc.SampleDesc.Count;
		ResourceDesc.SampleDesc.Quality = InDesc.SampleDesc.Quality;
		ResourceDesc.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		ResourceDesc.Flags            = D3D12_RESOURCE_FLAG_NONE;
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET)))
		{
			ResourceDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		}
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL)))
		{
			ResourceDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
		}
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
		{
			ResourceDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		}

		D3D12_RESOURCE_STATES InitialState = D3D12_RESOURCE_STATE_COMMON;
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET)))
		{
			InitialState = D3D12_RESOURCE_STATE_RENDER_TARGET;
		}
		else if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL)))
		{
			InitialState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
		}
		Texture->DefaultState = InitialState;
		// Track GPU initial state in the engine-level resource state field.
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET)))
		{
			Texture->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET);
		}
		else if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL)))
		{
			Texture->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_WRITE);
		}
		else
		{
			Texture->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_COMMON);
		}

		// The optimised clear value a resource is created with is what a later clear is measured
		// against: D3D12 compares the two and reports EXECUTION WARNING #820 when they differ,
		// then clears correctly but by the slow path. So the value registered here has to be the
		// one the pass that clears the resource actually uses, and a colour target and a depth
		// target need different halves of the struct - see TranslateRenderTargetClearValue.
		//
		// The renderer clears the seven scene colour targets to (0,0,0,0) and the depth buffer to
		// RENDER_DEPTH_FAR, which is what the two branches below register. A target cleared to
		// anything else states its colour at creation instead: the directional shadow mask is
		// created with (1,1,1,1), the identity of the shadow term its pass clears it to.
		//
		// The format is the VIEW's, never the content format: a depth resource is created
		// typeless, and D3D12 refuses a typeless clear value; a colour target clears through the
		// format its RTV was created with. Depth is tested first, and that order is the safe one
		// rather than an arbitrary pick: a resource carrying both flags is not a resource D3D12
		// has a meaning for, so the order only decides which reading of it wins.
		D3D12_CLEAR_VALUE ClearValue = {};
		BOOL8 bHasClearValue = FALSE;
		if (bIsDepthStencil != FALSE)
		{
			TranslateDepthStencilClearValue(ClearValue, FormatSet.DSV, RCommonSettings::RENDER_DEPTH_FAR, 0x0u);
			bHasClearValue = TRUE;
		}
		else if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET)))
		{
			// (0,0,0,0) is the clear the renderer uses, and the one value an sRGB target and a
			// linear one read identically, so an sRGB RTV needs no special clear value.
			TranslateRenderTargetClearValue(ClearValue, FormatSet.RTV, InClearColor);
			bHasClearValue = TRUE;
		}

		D3D12_HEAP_PROPERTIES HeapProps = {};
		HeapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

		if (FAILED(Device->CreateCommittedResource(
			&HeapProps,
			D3D12_HEAP_FLAG_NONE,
			&ResourceDesc,
			InitialState,
			bHasClearValue ? &ClearValue : nullptr,
			IID_PPV_ARGS(Texture->Resource.ReleaseAndGetAddressOf()))))
		{
			delete Texture;
			return FALSE;
		}

		// Create SRV
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)))
		{
			FDescriptorSlot Slot;
			if (AllocatePersistentSRVUAVSlot(Slot) == FALSE)
			{
				RetireDescriptorOwner(Texture->DescriptorOwner);
				delete Texture;
				return FALSE;
			}
			Texture->DescriptorOwner.SRV = Slot;
			// Same CPU-only staging rule as the buffer path: the descriptor is copied into a
			// shader-visible slot when a draw binds it.
			Texture->SRVHandle = PersistentSRVUAVStagingPool.Resolve(Slot);

			D3D12_SHADER_RESOURCE_VIEW_DESC SRVDesc = {};
			// The SRV's own format: for an sRGB texture this is the sRGB member while the
			// resource is the typeless one, and that is what makes the sampler decode.
			SRVDesc.Format                  = SRVFormat;
			SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			const BOOL8 bIsCube = (static_cast<UINT8>(InDesc.MiscFlags) & static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE)) != 0u;
			if (bIsCube)
			{
				SRVDesc.ViewDimension             = D3D12_SRV_DIMENSION_TEXTURECUBE;
				SRVDesc.TextureCube.MostDetailedMip = 0u;
				SRVDesc.TextureCube.MipLevels       = InDesc.MipLevels;
			}
			else if (EffectiveDepth > 1u)
			{
				SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
				SRVDesc.Texture3D.MostDetailedMip = 0u;
				SRVDesc.Texture3D.MipLevels = InDesc.MipLevels;
			}
			else if (InDesc.ArraySize > 1u)
			{
				// A 2D array has to be viewed as one, otherwise a shader declaring
				// Texture2DArray gets a descriptor for a single 2D texture.
				SRVDesc.ViewDimension = D3D12_SRV_DIMENSION::D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
				SRVDesc.Texture2DArray.MostDetailedMip = 0u;
				SRVDesc.Texture2DArray.MipLevels = InDesc.MipLevels;
				SRVDesc.Texture2DArray.FirstArraySlice = 0u;
				SRVDesc.Texture2DArray.ArraySize = InDesc.ArraySize;
				SRVDesc.Texture2DArray.PlaneSlice = 0u;
			}
			else
			{
				SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
				SRVDesc.Texture2D.MostDetailedMip = 0u;
				SRVDesc.Texture2D.MipLevels = InDesc.MipLevels;
			}
			// D3D12's view creation returns void - nothing here reports a failure - so the desc has
			// to be right rather than checked: the format and the view dimension came out of
			// RFormatTraits, and a desc D3D12 still refuses is reported by the debug layer.
			// (D3D11's CreateXxxView do return HRESULTs, which is why that back-end checks them.)
			Device->CreateShaderResourceView(Texture->Resource.Get(), &SRVDesc, Texture->SRVHandle);
		}

		// Create RTV - must come from the RTV chunk pool (CPU-only, separate from CBV_SRV_UAV)
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET)))
		{
			FDescriptorSlot Slot;
			if (AllocateRTVSlot(Slot) == FALSE)
			{
				RetireDescriptorOwner(Texture->DescriptorOwner);
				delete Texture;
				return FALSE;
			}
			Texture->DescriptorOwner.RTV = Slot;
			Texture->RTVHandle = RTVPool.Resolve(Slot);

			D3D12_RENDER_TARGET_VIEW_DESC RTVDesc = {};
			// The RTV's own format. An sRGB target is legal and is how the hardware encodes
			// on write, while the resource underneath stays typeless so the same bytes can
			// still be read as data through another view.
			RTVDesc.Format = RTVFormat;
			RTVDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
			// Void like the other view creations; see the SRV above.
			Device->CreateRenderTargetView(Texture->Resource.Get(), &RTVDesc, Texture->RTVHandle);
		}

		// Create DSV - must come from the DSV chunk pool
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL)))
		{
			FDescriptorSlot Slot;
			if (AllocateDSVSlot(Slot) == FALSE)
			{
				RetireDescriptorOwner(Texture->DescriptorOwner);
				delete Texture;
				return FALSE;
			}
			Texture->DescriptorOwner.DSV = Slot;
			Texture->DSVHandle = DSVPool.Resolve(Slot);

			D3D12_DEPTH_STENCIL_VIEW_DESC DSVDesc = {};
			// The typed depth format of the resource's family: a depth view cannot be created
			// with the typeless format the resource was created with, and the family table is
			// what turns one into the other.
			DSVDesc.Format = DSVFormat;
			DSVDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
			// Void like the other view creations; see the SRV above.
			Device->CreateDepthStencilView(Texture->Resource.Get(), &DSVDesc, Texture->DSVHandle);
		}

		// Create UAV
		if (!!(InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
		{
			FDescriptorSlot Slot;
			if (AllocatePersistentSRVUAVSlot(Slot) == FALSE)
			{
				RetireDescriptorOwner(Texture->DescriptorOwner);
				delete Texture;
				return FALSE;
			}
			Texture->DescriptorOwner.UAV = Slot;
			// Same CPU-only staging rule as the SRV path above.
			Texture->UAVHandle = PersistentSRVUAVStagingPool.Resolve(Slot);

			D3D12_UNORDERED_ACCESS_VIEW_DESC UAVDesc = {};
			// Never an sRGB format - that view does not exist - which the resolver has already
			// settled, reporting it when the desc asked for one.
			UAVDesc.Format = UAVFormat;
			const BOOL8 bIsCube = ((static_cast<UINT8>(InDesc.MiscFlags) & static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE)) != 0u) ? TRUE : FALSE;
			if (EffectiveDepth > 1u)
			{
				UAVDesc.ViewDimension = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_TEXTURE3D;
				UAVDesc.Texture3D.MipSlice = 0u;
				UAVDesc.Texture3D.FirstWSlice = 0u;
				UAVDesc.Texture3D.WSize = EffectiveDepth;
			}
			else if ((bIsCube != FALSE) || (InDesc.ArraySize > 1u))
			{
				// The default view is mip zero, every slice; the per-mip views a mip chain
				// pass needs are created through CreateTextureUAVView.
				UAVDesc.ViewDimension = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
				UAVDesc.Texture2DArray.MipSlice = 0u;
				UAVDesc.Texture2DArray.FirstArraySlice = 0u;
				UAVDesc.Texture2DArray.ArraySize = ((bIsCube != FALSE) ? 6u : InDesc.ArraySize);
				UAVDesc.Texture2DArray.PlaneSlice = 0u;
			}
			else
			{
				UAVDesc.ViewDimension = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_TEXTURE2D;
				UAVDesc.Texture2D.MipSlice = 0u;
				UAVDesc.Texture2D.PlaneSlice = 0u;
			}
			// Void like the other view creations; see the SRV above.
			Device->CreateUnorderedAccessView(Texture->Resource.Get(), nullptr, &UAVDesc, Texture->UAVHandle);
		}

		// Creation carries the payload: the RHI hands over one subresource and the
		// back-end fills it through the same upload path UploadBuffer uses. A caller that
		// states pitches but leaves DataSize at zero still has one slice of payload; the
		// deferred path copies by that size, so it is derived here.
		if (InInitialSubresources.Data)
		{
			RRHISubresourceData InitialData = InInitialSubresources;
			if ((InitialData.DataSize == 0ull) && (InitialData.SlicePitch > 0u))
			{
				InitialData.DataSize = InitialData.SlicePitch;
			}
			UploadTexture(Texture, &InitialData, 1u, 0u);
		}

		*OutTexture = Texture;
		return TRUE;
	}

	BOOL8 RDeviceD3D12::CreateTextureUAVView(IRRHITexture* InTexture, const RRHITextureUAVDesc& InDesc, IRRHITextureUAVView** OutView) noexcept
	{
		if ((!InTexture) || (!OutView))
		{
			return FALSE;
		}
		*OutView = nullptr;
		if ((InDesc.MipSlice >= InTexture->GetMipLevels()) || (InDesc.ArraySize == 0u))
		{
			return FALSE;
		}

		// A UAV view cannot carry an sRGB format - the API has no such view - so the linear
		// counterpart is what the descriptor names even when the sampled view is sRGB.
		RFormatType ViewFormat = RFormatTraits::GetFormatForColorSpace(InTexture->GetFormat(), FALSE);
		if (ViewFormat == RFormatType::FORMAT_UNKNOWN)
		{
			ViewFormat = RFormatTraits::GetLinearCounterpart(InTexture->GetFormat());
		}
		DXGI_FORMAT DXGIViewFormat = DXGI_FORMAT_UNKNOWN;
		if (RDXGIFormatTranslate::TranslateToDXGI(DXGIViewFormat, ViewFormat) == FALSE)
		{
			return FALSE;
		}

		IRD3D12Texture* Texture = static_cast<IRD3D12Texture*>(InTexture);
		ID3D12Resource* TextureResource = Texture->GetD3D12Resource();
		if (!TextureResource)
		{
			return FALSE;
		}

		// The dimension follows the resource, not the caller: a cube is an array of six faces,
		// and a volume is a 3D view. The desc's fields for the other dimensions stay unused.
		D3D12_UNORDERED_ACCESS_VIEW_DESC UAVDesc = {};
		UAVDesc.Format = DXGIViewFormat;
		if (InTexture->GetDepth() > 1u)
		{
			UAVDesc.ViewDimension = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_TEXTURE3D;
			UAVDesc.Texture3D.MipSlice = InDesc.MipSlice;
			UAVDesc.Texture3D.FirstWSlice = InDesc.FirstWSlice;
			UAVDesc.Texture3D.WSize = InDesc.WSize;
		}
		else if (InTexture->GetArraySize() > 1u)
		{
			UAVDesc.ViewDimension = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
			UAVDesc.Texture2DArray.MipSlice = InDesc.MipSlice;
			UAVDesc.Texture2DArray.FirstArraySlice = InDesc.FirstArraySlice;
			UAVDesc.Texture2DArray.ArraySize = InDesc.ArraySize;
			UAVDesc.Texture2DArray.PlaneSlice = 0u;
		}
		else
		{
			UAVDesc.ViewDimension = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_TEXTURE2D;
			UAVDesc.Texture2D.MipSlice = InDesc.MipSlice;
			UAVDesc.Texture2D.PlaneSlice = 0u;
		}

		// A persistent staging descriptor: the command list copies it into the per-set table at
		// bind time, so it never occupies a shader-visible heap slot of its own.
		FDescriptorSlot Slot;
		if (AllocatePersistentSRVUAVSlot(Slot) == FALSE)
		{
			return FALSE;
		}
		RD3D12TextureUAVView* View = new RD3D12TextureUAVView();
		View->Texture = InTexture;
		View->DescriptorOwner.UAV = Slot;
		View->Handle = PersistentSRVUAVStagingPool.Resolve(Slot);
		Device->CreateUnorderedAccessView(TextureResource, nullptr, &UAVDesc, View->Handle);

		*OutView = View;
		return TRUE;
	}

	void RDeviceD3D12::DestroyTextureUAVView(IRRHITextureUAVView* InView) noexcept
	{
		if (!InView)
		{
			return;
		}
		RD3D12TextureUAVView* View = static_cast<RD3D12TextureUAVView*>(InView);
		RetireDescriptorOwner(View->DescriptorOwner);
		delete View;
	}

	BOOL8 RDeviceD3D12::CreateShader(const RRHIShaderDesc& InDesc, IRRHIShader** OutShader) noexcept
	{
		if (!OutShader || !InDesc.ByteCode || InDesc.ByteCodeSize == 0u)
		{
			return FALSE;
		}

		RD3D12Shader* Shader = new RD3D12Shader{};
		Shader->ByteCode.SetNum(InDesc.ByteCodeSize);
		EMemory::Memcpy(Shader->ByteCode.GetData(), EMemory::GetPtr(InDesc.ByteCode), InDesc.ByteCodeSize);
		Shader->Stage = InDesc.Stage;
		*(OutShader) = Shader;
		return TRUE;
	}

	BOOL8 RDeviceD3D12::CreateGraphicsPipelineState(const RRHIGraphicsPipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept
	{
		if (!OutPipelineState)
		{
			return FALSE;
		}

		// The signature decides the parameter layout the PSO binds against, so a PSO without one
		// has no defined roots: every caller takes its signature from the pipeline state cache,
		// which derives it from the program's reflection. A desc that names none is refused here
		// rather than silently built against a signature its shaders were not compiled for.
		RD3D12RootSignature* RootSignature = static_cast<RD3D12RootSignature*>(InDesc.RootSignature);
		if (RootSignature == nullptr)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12 PSO: the desc names no root signature; build it through RPipelineStateCache so it carries its program's layout.")));
			return FALSE;
		}

		// Check PSO cache
		UINT64 Hash = HashPipelineStateDesc(InDesc, RootSignature->LayoutHash);
		RD3D12PipelineState* Cached = nullptr;
		PipelineStateCache.FindValue(Hash, Cached);
		if (Cached)
		{
			*OutPipelineState = Cached;
			return TRUE;
		}

		// Graphics PSO requires at least VS+PS. Without bytecode there is no way
		// to construct a valid D3D12_GRAPHICS_PIPELINE_STATE_DESC, so we stop the
		// caller here (env passes that legitimately have no shaders still hit the
		// stub path below, returning an empty PSO that CommandListD3D12 skips).
		// Engine code always reaches a shader through its RShaderStageResource, so the
		// interface handed in here is the one this back-end produced. The container magic
		// check below stays as a cheap guard: it costs two loads and turns a mis-wired
		// binding into an empty PSO instead of a crash.
		const IRD3D12Shader* VS = static_cast<const IRD3D12Shader*>(InDesc.VertexShader);
		const IRD3D12Shader* PS = static_cast<const IRD3D12Shader*>(InDesc.PixelShader);
		// Validate the DXBC/DXIL container magic before trusting the pointer, and fall
		// back to a stub PSO if the byte layout is implausible.
		auto LooksLikeDxContainer = [](const void* InBytes, SIZE_T InSize) -> BOOL8
		{
			if (!InBytes || InSize < 32u) return FALSE;
			const BYTE* B = static_cast<const BYTE*>(InBytes);
			return (B[0] == 'D' && B[1] == 'X' && B[2] == 'B' && B[3] == 'C') ? TRUE : FALSE;
		};
		const BOOL8 bVSValid = VS && VS->GetByteCode() && VS->GetByteCodeSize() > 0u
			&& LooksLikeDxContainer(VS->GetByteCode(), VS->GetByteCodeSize());
		const BOOL8 bPSValid = PS && PS->GetByteCode() && PS->GetByteCodeSize() > 0u
			&& LooksLikeDxContainer(PS->GetByteCode(), PS->GetByteCodeSize());
		// A pipeline may legitimately carry no pixel shader: a depth only pass says so in its stage
		// mask, and D3D12 reads a null PS as "no pixel stage" rather than as an error. A pixel
		// shader that is present but has no valid container is still refused.
		const BOOL8 bHasShaders = ((bVSValid != FALSE) && ((bPSValid != FALSE) || (PS == nullptr))) ? TRUE : FALSE;
	#if ENGINE_EDITOR_ONLY
		if ((VS || PS) && !bHasShaders)
		{
			auto FormatFirstBytes = [](const IRD3D12Shader* InShader) -> EString
			{
				if (!InShader) { return EString(PE_TEXT("<null shader>")); }
				const void* Bytes = InShader->GetByteCode();
				const SIZE_T Size = InShader->GetByteCodeSize();
				if (!Bytes) { return EString(PE_TEXT("<null bytes>")); }
				const BYTE* B = static_cast<const BYTE*>(Bytes);
				static const CHAR kHexDigits[] = "0123456789ABCDEF";
				EString Hex;
				const SIZE_T DumpCount = (Size < 16u) ? Size : 16u;
				for (SIZE_T i = 0u; i < DumpCount; i++)
				{
					CHAR Two[3] = { kHexDigits[B[i] >> 4], kHexDigits[B[i] & 0x0F], 0 };
					Hex += EString(Two);
					Hex += EString(PE_TEXT(" "));
				}
				Hex += EString(PE_TEXT("size=")) + EString::FromInt(static_cast<INT32>(Size));
				return Hex;
			};
			PE_LOG_WARN(EString(PE_TEXT("[D3D12 PSO] Rejected shader bytecode without DXBC/DXIL container magic. VS first16=")) + FormatFirstBytes(VS));
			PE_LOG_WARN(EString(PE_TEXT("[D3D12 PSO] Rejected shader bytecode without DXBC/DXIL container magic. PS first16=")) + FormatFirstBytes(PS));
		}
	#endif

		RD3D12PipelineState* PSO = new RD3D12PipelineState();
		PSO->bIsCompute = FALSE;
		PSO->PipelineStateHash = Hash;
		// The PSO references the signature (keeping the native object alive) and copies
		// the layout, so binding never depends on the device's cache still being intact.
		PSO->RootSignature    = RootSignature->Signature;
		PSO->RHIRootSignature = RootSignature;
		PSO->LayoutInfo       = RootSignature->LayoutInfo;
		TranslatePrimitiveTopology(PSO->PrimitiveTopology, InDesc.PrimitiveTopology);

		if (!bHasShaders)
		{
			// Env / placeholder PSO with no shaders - kept as a null-native stub
			// so CommandListD3D12::SetPipelineState silently no-ops downstream
			// draws (HasBoundPipeline stays FALSE). Phase 4.4 multi-material
			// renderer will require non-null shaders for every drawn primitive.
			PipelineStateCache.Add(Hash, PSO);
			*OutPipelineState = PSO;
			return TRUE;
		}

		// DXBC blobs may be padded by the asset pipeline; D3D12 validation
		// rejects trailing bytes whereas D3D11 tolerates them. DXIL is
		// self-describing too and benefits from the same trim. Read the
		// container header's reported size and clamp.
		auto TrimBytecodeSize = [](const void* InBytes, SIZE_T InSize) -> SIZE_T
		{
			if (!InBytes || InSize < 32u) { return InSize; }
			const BYTE* B = static_cast<const BYTE*>(InBytes);
			// Both DXBC (SM5) and DXIL container ("DXBC" + DXIL part) start
			// with the same 4-byte magic; container size is at offset 24.
			if (B[0] == 'D' && B[1] == 'X' && B[2] == 'B' && B[3] == 'C')
			{
				UINT32 ContainerSize = 0u;
				memcpy(&ContainerSize, B + 24, sizeof(UINT32));
				if (ContainerSize > 0u && ContainerSize <= InSize)
				{
					return static_cast<SIZE_T>(ContainerSize);
				}
			}
			return InSize;
		};

		const SIZE_T VSContainerSize = TrimBytecodeSize(VS->GetByteCode(), VS->GetByteCodeSize());
		const SIZE_T PSContainerSize = ((PS != nullptr) ? TrimBytecodeSize(PS->GetByteCode(), PS->GetByteCodeSize()) : 0u);
	#if ENGINE_EDITOR_ONLY
		{
			auto FormatHeader = [](const void* InBytes, SIZE_T InSize, SIZE_T InTrimmed) -> EString
			{
				const BYTE* B = static_cast<const BYTE*>(InBytes);
				EString Out;
				Out += EString(PE_TEXT("magic="));
				if (InSize >= 4u)
				{
					CHAR Magic[5] = { (CHAR)B[0], (CHAR)B[1], (CHAR)B[2], (CHAR)B[3], 0 };
					Out += EString(Magic);
				}
				Out += EString(PE_TEXT(" raw=")) + ToString(static_cast<UINT32>(InSize));
				Out += EString(PE_TEXT(" trimmed=")) + ToString(static_cast<UINT32>(InTrimmed));
				if (InSize >= 28u)
				{
					UINT32 ReportedContainerSize = 0u;
					memcpy(&ReportedContainerSize, B + 24, sizeof(UINT32));
					Out += EString(PE_TEXT(" container=")) + ToString(ReportedContainerSize);
				}
				return Out;
			};
			PE_LOG_LOG(EString(PE_TEXT("[D3D12 PSO] VS ")) + FormatHeader(VS->GetByteCode(), VS->GetByteCodeSize(), VSContainerSize));
			if (PS != nullptr)
			{
				PE_LOG_LOG(EString(PE_TEXT("[D3D12 PSO] PS ")) + FormatHeader(PS->GetByteCode(), PS->GetByteCodeSize(), PSContainerSize));
			}
		}
#endif

		D3D12_GRAPHICS_PIPELINE_STATE_DESC Desc = {};
		Desc.pRootSignature = RootSignature->GetD3D12RootSignature();

		Desc.VS.pShaderBytecode = VS->GetByteCode();
		Desc.VS.BytecodeLength  = VSContainerSize;
		if (PS != nullptr)
		{
			Desc.PS.pShaderBytecode = PS->GetByteCode();
			Desc.PS.BytecodeLength  = PSContainerSize;
		}

		// Input layout - translate each RInputLayoutDesc to D3D12_INPUT_ELEMENT_DESC.
		// SemanticName pointers must remain live until CreatePipelineState returns;
		// the existing TranslateInputElementDesc fills them from a static table.
		TArray<D3D12_INPUT_ELEMENT_DESC> InputElems;
		InputElems.SetNum(InDesc.InputLayoutCount);
		for (UINT32 i = 0u; i < InDesc.InputLayoutCount; i++)
		{
			TranslateInputElementDesc(InputElems[i], InDesc.InputLayouts[i]);
			// A descriptor whose format / component combination the API cannot express (8 bit float,
			// 3 channel 8 or 16 bit, 32 bit normalized) reaches the driver as an unknown format and
			// comes back as an opaque pipeline creation failure. Refusing it here names the element.
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D12 PSO: input element has no API format for its format / width / component count.")),
				(InputElems[i].Format != DXGI_FORMAT_UNKNOWN));
			if (InputElems[i].Format == DXGI_FORMAT_UNKNOWN)
			{
				return FALSE;
			}
		}
		Desc.InputLayout.pInputElementDescs = InputElems.GetData();
		Desc.InputLayout.NumElements        = InDesc.InputLayoutCount;

		// Rasterizer / blend / depth-stencil
		{
			D3D12_RASTERIZER_DESC& Rast = Desc.RasterizerState;
			// No d3dx12.h in this SDK; reconstruct D3D12_DEFAULT rasterizer
			// defaults explicitly, then override fill/cull from InDesc. Other
			// fields aren't exposed on RRasterizerState (project keeps the RHI
			// rasterizer minimal), so they stay at D3D12 defaults here.
			Rast = {};
			Rast.FrontCounterClockwise = FALSE;
			Rast.DepthBias             = 0;
			Rast.DepthBiasClamp        = 0.0f;
			Rast.SlopeScaledDepthBias  = 0.0f;
			Rast.DepthClipEnable       = TRUE;
			Rast.MultisampleEnable     = FALSE;
			Rast.AntialiasedLineEnable = FALSE;
			Rast.ForcedSampleCount     = 0u;
			Rast.ConservativeRaster    = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
			TranslateFillMode(Rast.FillMode, InDesc.Rasterizer.FillMode);
			TranslateCullMode(Rast.CullMode, InDesc.Rasterizer.CullMode);
		}

		TranslateRenderTargetBlendDesc(Desc.BlendState, InDesc.Blend);
		TranslateDepthStencilDesc(Desc.DepthStencilState, InDesc.Depth, InDesc.Stencil);

		Desc.SampleMask        = UINT_MAX;
		Desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; // matches PSO->PrimitiveTopology
		switch (InDesc.PrimitiveTopology)
		{
		case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_LINELIST:
		case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_LINESTRIP:
			Desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
			break;
		case RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_POINTLIST:
			Desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
			break;
		default:
			break;
		}

		// The RHI desc carries RHI_MAX_RENDER_TARGETS (16) format slots, the native desc
		// only D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT (8): clamp so the loop cannot write
		// past D3D12_GRAPHICS_PIPELINE_STATE_DESC::RTVFormats.
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("D3D12 PSO: RenderTargetCount exceeds the simultaneous render-target limit.")),
			(InDesc.RenderTargetCount <= D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT));
		const UINT32 NumRenderTargets = (InDesc.RenderTargetCount > D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT)
			? D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT : InDesc.RenderTargetCount;
		Desc.NumRenderTargets = NumRenderTargets;
		// The declared formats are kept on the PSO as well as translated into it: the command
		// list compares them against the formats of the targets a pass actually bound, which is
		// the check that turns a device-removed draw into a named engine error.
		PSO->RenderTargetFormatNum = NumRenderTargets;
		for (UINT32 i = 0u; i < NumRenderTargets; i++)
		{
			PSO->RenderTargetFormats[i] = InDesc.RenderTargetFormats[i];
			if (RDXGIFormatTranslate::TranslateToDXGI(Desc.RTVFormats[i], InDesc.RenderTargetFormats[i]) == FALSE)
			{
				delete PSO;
				return FALSE;
			}
		}
		// Map (DepthBits, HasStencil) -> typed DSV format, through the same table the resource
		// side uses (CreateTexture): the pipeline state and the depth resource have to agree on
		// the depth format, so deriving both from one source is what keeps them agreeing.
		// DepthBits=0 means no DSV bound - left DXGI_FORMAT_UNKNOWN so the PSO has no DSV.
		//
		// The bit count is checked first so an unsupported value is named as such instead of
		// being rejected deeper down as "no depth format for this bit count".
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("D3D12 PSO: unsupported DepthBits, must be 0 / 16 / 24 / 32.")),
			(InDesc.DepthBits == 0u  || InDesc.DepthBits == 16u ||
			InDesc.DepthBits == 24u || InDesc.DepthBits == 32u));
		Desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
		PSO->DepthStencilFormat = RFormatType::FORMAT_UNKNOWN;
		if (InDesc.DepthBits != 0u)
		{
			RFormatType DepthResourceFormat = RFormatType::FORMAT_UNKNOWN;
			RFormatType DepthDSVFormat = RFormatType::FORMAT_UNKNOWN;
			RFormatType DepthSRVFormat = RFormatType::FORMAT_UNKNOWN;
			if (RFormatTraits::ResolveDepthStencilFormats(InDesc.DepthBits, InDesc.HasStencil,
				DepthResourceFormat, DepthDSVFormat, DepthSRVFormat) == FALSE)
			{
				delete PSO;
				return FALSE;
			}
			PSO->DepthStencilFormat = DepthDSVFormat;
			if (RDXGIFormatTranslate::TranslateToDXGI(Desc.DSVFormat, DepthDSVFormat) == FALSE)
			{
				delete PSO;
				return FALSE;
			}
		}

		Desc.SampleDesc.Count   = InDesc.SampleCount > 0u ? InDesc.SampleCount : 1u;
		Desc.SampleDesc.Quality = InDesc.SampleQuality;

		const HRESULT CreatePipelineResult = Device->CreateGraphicsPipelineState(&Desc, IID_PPV_ARGS(PSO->PipelineState.ReleaseAndGetAddressOf()));
		if (FAILED(CreatePipelineResult))
		{
			// The layer's own account first when it is on - it names the parameter the HRESULT
			// cannot - then the number, which is all a build without the layer has.
			ReportDebugLayerMessages(EString(PE_TEXT("CreateGraphicsPipelineState")));
			PE_LOG_ERROR(EString(PE_TEXT("[D3D12 PSO] CreateGraphicsPipelineState failed, HRESULT "))
				+ ToString(static_cast<UINT32>(CreatePipelineResult)) + EString(PE_TEXT(".")));
			delete PSO;
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: CreateGraphicsPipelineState failed.")));
			return FALSE;
		}

		PipelineStateCache.Add(Hash, PSO);
		*OutPipelineState = PSO;
		return TRUE;
	}

	BOOL8 RDeviceD3D12::CreateComputePipelineState(const RRHIComputePipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept
	{
		if (!OutPipelineState || !InDesc.ComputeShader)
		{
			return FALSE;
		}

		const IRD3D12Shader* CS = static_cast<const IRD3D12Shader*>(InDesc.ComputeShader);

		// Same signature rule as the graphics factory: the desc has to name the signature its
		// program's reflection generated, which is what RPipelineStateCache hands it.
		RD3D12RootSignature* RootSignature = static_cast<RD3D12RootSignature*>(InDesc.RootSignature);
		if (RootSignature == nullptr)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12 PSO: the desc names no root signature; build it through RPipelineStateCache so it carries its program's layout.")));
			return FALSE;
		}

		RD3D12PipelineState* PSO = new RD3D12PipelineState();
		// Compute PSOs are handed straight to the caller: no cache key (0), so
		// Shutdown's cache eviction must not treat it as an entry key.
		PSO->bIsCompute = TRUE;
		PSO->PipelineStateHash = 0ull;
		PSO->RootSignature    = RootSignature->Signature;
		PSO->RHIRootSignature = RootSignature;
		PSO->LayoutInfo       = RootSignature->LayoutInfo;

		D3D12_COMPUTE_PIPELINE_STATE_DESC Desc = {};
		Desc.pRootSignature = RootSignature->GetD3D12RootSignature();
		Desc.CS.pShaderBytecode = CS->GetByteCode();
		// Same DXBC-self-reported-size trim as the graphics PSO factory (see
		// the comment there). Asset files may have trailing padding; D3D11
		// tolerates it, D3D12 doesn't.
		{
			const BYTE* Bytes = static_cast<const BYTE*>(CS->GetByteCode());
			SIZE_T InSize = CS->GetByteCodeSize();
			SIZE_T Resolved = InSize;
			if (Bytes && InSize >= 32u && Bytes[0] == 'D' && Bytes[1] == 'X' && Bytes[2] == 'B' && Bytes[3] == 'C')
			{
				UINT32 DXBCSize = 0u;
				memcpy(&DXBCSize, Bytes + 24, sizeof(UINT32));
				if (DXBCSize > 0u && DXBCSize <= InSize)
				{
					Resolved = static_cast<SIZE_T>(DXBCSize);
				}
			}
			Desc.CS.BytecodeLength = Resolved;
		}

		if (FAILED(Device->CreateComputePipelineState(&Desc, IID_PPV_ARGS(PSO->PipelineState.ReleaseAndGetAddressOf()))))
		{
			ReportDebugLayerMessages(EString(PE_TEXT("CreateComputePipelineState")));
			delete PSO;
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: CreateComputePipelineState failed.")));
			return FALSE;
		}

		*OutPipelineState = PSO;
		return TRUE;
	}

	BOOL8 RDeviceD3D12::CreateSampler(const RSamplerState& InDesc, IRRHISampler** OutSampler) noexcept
	{
		if (!OutSampler)
		{
			return FALSE;
		}

		RD3D12Sampler* Sampler = new RD3D12Sampler();

		FDescriptorSlot Slot;
		if (AllocatePersistentSamplerSlot(Slot) == FALSE)
		{
			delete Sampler;
			return FALSE;
		}
		Sampler->DescriptorOwner.Sampler = Slot;
		// CPU-only staging descriptor. The command list copies it into the frame's sampler table
		// when a draw binds it, so the shader-visible sampler heap only holds those tables.
		Sampler->SamplerHandle = PersistentSamplerStagingPool.Resolve(Slot);

		D3D12_SAMPLER_DESC SamplerDesc = {};
		TranslateSamplerDesc(SamplerDesc, InDesc);
		Device->CreateSampler(&SamplerDesc, Sampler->SamplerHandle);

		*OutSampler = Sampler;
		return TRUE;
	}

	void RDeviceD3D12::DestroyResource(IRRHIResource* InResource) noexcept
	{
		if (!InResource)
		{
			return;
		}

		// Every descriptor the resource took goes back through the retire queue: a recorded
		// command may still name one until every packet that references it has executed.
		switch (InResource->GetResourceType())
		{
		case ERHIResourceTypeTag::RHI_RESOURCE_TYPE_BUFFER:
		{
			RetireDescriptorOwner(static_cast<RD3D12Buffer*>(InResource)->DescriptorOwner);
			break;
		}
		case ERHIResourceTypeTag::RHI_RESOURCE_TYPE_TEXTURE:
		{
			RetireDescriptorOwner(static_cast<RD3D12Texture*>(InResource)->DescriptorOwner);
			break;
		}
		case ERHIResourceTypeTag::RHI_RESOURCE_TYPE_SAMPLER:
		{
			RetireDescriptorOwner(static_cast<RD3D12Sampler*>(InResource)->DescriptorOwner);
			break;
		}
		default:
		{
			break;
		}
		}

		// The registry gives the descriptor heap indices back before anything else happens to the
		// object: a recorded command that still names one of them has to resolve to nothing once
		// the resource is queued for deletion, and the identity stops resolving with it.
		RRHIBindlessManager::GetManagerSingleton()->ReleaseResource(InResource);

		if (InResource->GetResourceType() == ERHIResourceTypeTag::RHI_RESOURCE_TYPE_PIPELINE_STATE)
		{
			// PSOs are cache owned: dropping the cache entry here is what keeps a later
			// create for the same desc from handing out a pointer that is already queued for
			// deletion. The object itself goes through the same deferred queue as everything
			// else, because the GPU may still be executing draws that used it.
			RD3D12PipelineState* PipelineState = static_cast<RD3D12PipelineState*>(InResource);
			if (PipelineState->bPendingDelete)
			{
				return;
			}
			PipelineState->bPendingDelete = TRUE;
			// Compute PSOs are never cached (hash 0), only graphics ones are.
			if (PipelineState->PipelineStateHash != 0ull)
			{
				PipelineStateCache.Remove(PipelineState->PipelineStateHash);
			}
		}

		// Defer deletion until every packet that could still name the object has executed.
		// Up to FrameInFlightCount packets can be queued or on the GPU when a destroy
		// arrives, including the init uploads recorded before the first frame. Counting
		// packets is what keeps those uploads alive through their own replay; a slot index
		// cannot, because the first frame leases a slot before its packet has run.
		FDeferredDeleteEntry Entry;
		Entry.Resource				= InResource;
		Entry.RetirePacketCount		= GetDeferredRetirePacketCount();
		{
			EScopedLock Lock(RetireMutex);
			DeferredDeleteQueue.Add(Entry);
		}
	}

	void RDeviceD3D12::DrainDeferredDeleteQueue() noexcept
	{
		const UINT64 ExecutedCount = ExecutedPacketCount.Load();
		EScopedLock Lock(RetireMutex);
		// Backwards so removing the visited entry cannot skip the next one.
		for (INT32 Index = static_cast<INT32>(DeferredDeleteQueue.Num()) - 1; Index >= 0; Index--)
		{
			const FDeferredDeleteEntry& Entry = DeferredDeleteQueue[static_cast<UINT32>(Index)];
			if (Entry.RetirePacketCount > ExecutedCount)
			{
				continue;
			}
			delete (Entry.Resource);
			DeferredDeleteQueue.RemoveAt(static_cast<UINT32>(Index));
		}
	}

	UINT64 RDeviceD3D12::GetDeferredRetirePacketCount() const noexcept
	{
		// At most FrameInFlightCount packets can be queued or on the GPU, because a slot is
		// leased only after its previous packet retired. A device that has not reached
		// Initialize has no packets, so one is the safe minimum.
		const UINT32 InFlightPacketNum = ((FrameInFlightCount > 0u) ? FrameInFlightCount : 1u);
		return (ExecutedPacketCount.Load() + static_cast<UINT64>(InFlightPacketNum));
	}

	// =========================================================================
	// IRRHIDevice - Bindless
	// =========================================================================

	UINT32 RDeviceD3D12::RegisterBindlessSRV(IRRHITexture* InTexture) noexcept
	{
		if (!InTexture)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}
		// The source descriptor is checked before a slot is claimed: a resource that cannot fill
		// one must not consume a pool entry.
		const D3D12_CPU_DESCRIPTOR_HANDLE SrcHandle = static_cast<IRD3D12Texture*>(InTexture)->GetD3D12SRVHandle();
		if (SrcHandle.ptr == 0u)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}

		// Indices returned to callers are absolute CBV_SRV_UAV heap offsets so
		// HLSL `ResourceDescriptorHeap[idx]` indexes directly. Free list tracks
		// region-relative slot numbers.
		UINT32 RelativeSlot;
		if (BindlessSRVFreeIndices.Num() > 0)
		{
			RelativeSlot = BindlessSRVFreeIndices[BindlessSRVFreeIndices.Num() - 1];
			BindlessSRVFreeIndices.RemoveAt(BindlessSRVFreeIndices.Num() - 1);
		}
		else
		{
			if (static_cast<UINT32>(BindlessSRVTable.Num()) >= BindlessSRVCapacity)
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Bindless SRV pool exhausted.")));
				return RHI_INVALID_BINDLESS_INDEX;
			}
			RelativeSlot = static_cast<UINT32>(BindlessSRVTable.Num());
			BindlessSRVTable.Add(InTexture);
		}
		BindlessSRVTable[RelativeSlot] = InTexture;
		WarnDescriptorBudget(PE_TEXT("bindless SRV"), BindlessSRVTable.Num<UINT32>(), BindlessSRVCapacity, bWarnedBindlessSRV);

		const UINT32 HeapIndex = BindlessSRVBaseIndex + RelativeSlot;
		const D3D12_CPU_DESCRIPTOR_HANDLE DstHandle = OffsetCPUHandle(
			CBVSRVUAVHeap->GetCPUDescriptorHandleForHeapStart(),
			HeapIndex,
			CBVSRVUAVDescriptorSize);
		Device->CopyDescriptorsSimple(1u, DstHandle, SrcHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

		return HeapIndex;
	}

	UINT32 RDeviceD3D12::RegisterBindlessSRV(IRRHIBuffer* InBuffer) noexcept
	{
		if (!InBuffer)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}
		const D3D12_CPU_DESCRIPTOR_HANDLE SrcHandle = static_cast<IRD3D12Buffer*>(InBuffer)->GetD3D12SRVHandle();
		if (SrcHandle.ptr == 0u)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}

		UINT32 RelativeSlot;
		if (BindlessSRVFreeIndices.Num() > 0)
		{
			RelativeSlot = BindlessSRVFreeIndices[BindlessSRVFreeIndices.Num() - 1];
			BindlessSRVFreeIndices.RemoveAt(BindlessSRVFreeIndices.Num() - 1);
		}
		else
		{
			if (static_cast<UINT32>(BindlessSRVTable.Num()) >= BindlessSRVCapacity)
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Bindless SRV pool exhausted.")));
				return RHI_INVALID_BINDLESS_INDEX;
			}
			RelativeSlot = static_cast<UINT32>(BindlessSRVTable.Num());
			BindlessSRVTable.Add(InBuffer);
		}
		BindlessSRVTable[RelativeSlot] = InBuffer;
		WarnDescriptorBudget(PE_TEXT("bindless SRV"), BindlessSRVTable.Num<UINT32>(), BindlessSRVCapacity, bWarnedBindlessSRV);

		const UINT32 HeapIndex = BindlessSRVBaseIndex + RelativeSlot;
		const D3D12_CPU_DESCRIPTOR_HANDLE DstHandle = OffsetCPUHandle(
			CBVSRVUAVHeap->GetCPUDescriptorHandleForHeapStart(),
			HeapIndex,
			CBVSRVUAVDescriptorSize);
		Device->CopyDescriptorsSimple(1u, DstHandle, SrcHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

		return HeapIndex;
	}

	UINT32 RDeviceD3D12::RegisterBindlessUAV(IRRHITexture* InTexture) noexcept
	{
		if (!InTexture)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}
		const D3D12_CPU_DESCRIPTOR_HANDLE SrcHandle = static_cast<IRD3D12Texture*>(InTexture)->GetD3D12UAVHandle();
		if (SrcHandle.ptr == 0u)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}

		UINT32 RelativeSlot;
		if (BindlessUAVFreeIndices.Num() > 0)
		{
			RelativeSlot = BindlessUAVFreeIndices[BindlessUAVFreeIndices.Num() - 1];
			BindlessUAVFreeIndices.RemoveAt(BindlessUAVFreeIndices.Num() - 1);
		}
		else
		{
			if (static_cast<UINT32>(BindlessUAVTable.Num()) >= BindlessUAVCapacity)
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Bindless UAV pool exhausted.")));
				return RHI_INVALID_BINDLESS_INDEX;
			}
			RelativeSlot = static_cast<UINT32>(BindlessUAVTable.Num());
			BindlessUAVTable.Add(InTexture);
		}
		BindlessUAVTable[RelativeSlot] = InTexture;
		WarnDescriptorBudget(PE_TEXT("bindless UAV"), BindlessUAVTable.Num<UINT32>(), BindlessUAVCapacity, bWarnedBindlessUAV);

		const UINT32 HeapIndex = BindlessUAVBaseIndex + RelativeSlot;
		const D3D12_CPU_DESCRIPTOR_HANDLE DstHandle = OffsetCPUHandle(
			CBVSRVUAVHeap->GetCPUDescriptorHandleForHeapStart(),
			HeapIndex,
			CBVSRVUAVDescriptorSize);
		Device->CopyDescriptorsSimple(1u, DstHandle, SrcHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

		return HeapIndex;
	}

	UINT32 RDeviceD3D12::RegisterBindlessUAV(IRRHIBuffer* InBuffer) noexcept
	{
		if (!InBuffer)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}
		const D3D12_CPU_DESCRIPTOR_HANDLE SrcHandle = static_cast<IRD3D12Buffer*>(InBuffer)->GetD3D12UAVHandle();
		if (SrcHandle.ptr == 0u)
		{
			return RHI_INVALID_BINDLESS_INDEX;
		}

		UINT32 RelativeSlot;
		if (BindlessUAVFreeIndices.Num() > 0)
		{
			RelativeSlot = BindlessUAVFreeIndices[BindlessUAVFreeIndices.Num() - 1];
			BindlessUAVFreeIndices.RemoveAt(BindlessUAVFreeIndices.Num() - 1);
		}
		else
		{
			if (static_cast<UINT32>(BindlessUAVTable.Num()) >= BindlessUAVCapacity)
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Bindless UAV pool exhausted.")));
				return RHI_INVALID_BINDLESS_INDEX;
			}
			RelativeSlot = static_cast<UINT32>(BindlessUAVTable.Num());
			BindlessUAVTable.Add(InBuffer);
		}
		BindlessUAVTable[RelativeSlot] = InBuffer;
		WarnDescriptorBudget(PE_TEXT("bindless UAV"), BindlessUAVTable.Num<UINT32>(), BindlessUAVCapacity, bWarnedBindlessUAV);

		const UINT32 HeapIndex = BindlessUAVBaseIndex + RelativeSlot;
		const D3D12_CPU_DESCRIPTOR_HANDLE DstHandle = OffsetCPUHandle(
			CBVSRVUAVHeap->GetCPUDescriptorHandleForHeapStart(),
			HeapIndex,
			CBVSRVUAVDescriptorSize);
		Device->CopyDescriptorsSimple(1u, DstHandle, SrcHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

		return HeapIndex;
	}

	void RDeviceD3D12::ReleaseBindlessIndex(UINT32 InIndex) noexcept
	{
		if (InIndex == RHI_INVALID_BINDLESS_INDEX)
		{
			return;
		}
		// Indices are absolute heap offsets; classify by region. The CPU table entry is emptied
		// now, so a caller that still holds the index resolves it to nothing as soon as the
		// resource it named is destroyed. The physical slot itself is returned by the retire
		// queue: a packet that is still in flight may name it until it has executed, and
		// handing it to a new resource before that would make the shader read the wrong one.
		// Emptying exactly once is also what keeps a double release from putting one slot on the
		// free list twice and giving two live resources the same index.
		if (InIndex >= BindlessSRVBaseIndex && InIndex < (BindlessSRVBaseIndex + BindlessSRVCapacity))
		{
			const UINT32 RelativeSlot = InIndex - BindlessSRVBaseIndex;
			if ((RelativeSlot < static_cast<UINT32>(BindlessSRVTable.Num())) && (BindlessSRVTable[RelativeSlot] != nullptr))
			{
				BindlessSRVTable[RelativeSlot] = nullptr;
				RetireDescriptor(EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_BINDLESS_SRV
					, FDescriptorSlot(), InIndex);
			}
		}
		else if (InIndex >= BindlessUAVBaseIndex && InIndex < (BindlessUAVBaseIndex + BindlessUAVCapacity))
		{
			const UINT32 RelativeSlot = InIndex - BindlessUAVBaseIndex;
			if ((RelativeSlot < static_cast<UINT32>(BindlessUAVTable.Num())) && (BindlessUAVTable[RelativeSlot] != nullptr))
			{
				BindlessUAVTable[RelativeSlot] = nullptr;
				RetireDescriptor(EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_BINDLESS_UAV
					, FDescriptorSlot(), InIndex);
			}
		}
	}

	IRRHIResource* RDeviceD3D12::GetBindlessResource(UINT32 InIndex) const noexcept
	{
		// Indices are absolute heap offsets; classify by region then dereference
		// the per-region table at the relative slot.
		if (InIndex >= BindlessSRVBaseIndex && InIndex < (BindlessSRVBaseIndex + BindlessSRVCapacity))
		{
			const UINT32 Rel = InIndex - BindlessSRVBaseIndex;
			if (Rel < static_cast<UINT32>(BindlessSRVTable.Num()))
			{
				return BindlessSRVTable[Rel];
			}
		}
		else if (InIndex >= BindlessUAVBaseIndex && InIndex < (BindlessUAVBaseIndex + BindlessUAVCapacity))
		{
			const UINT32 Rel = InIndex - BindlessUAVBaseIndex;
			if (Rel < static_cast<UINT32>(BindlessUAVTable.Num()))
			{
				return BindlessUAVTable[Rel];
			}
		}
		return nullptr;
	}

	// =========================================================================
	// IRRHIDevice - Upload
	// =========================================================================

	void RDeviceD3D12::BeginDeferredUploads() noexcept
	{
		if (bDeviceLost.Load() == FALSE)
		{
			bDeferUploads = TRUE;
		}
	}

	void RDeviceD3D12::FlushDeferredUploads() noexcept
	{
		bDeferUploads = FALSE;
		if (bDeviceLost.Load() != FALSE)
		{
			DeferredBufferUploads.Empty();
			DeferredTextureUploads.Empty();
			DeferredTextureRegionUploads.Empty();
			return;
		}
		if ((DeferredBufferUploads.IsEmpty() != FALSE) && (DeferredTextureUploads.IsEmpty() != FALSE)
			&& (DeferredTextureRegionUploads.IsEmpty() != FALSE))
		{
			return;
		}

		// The slot lease is what makes the per-slot upload region safe to write again; the
		// deferred payloads are already copied, so nothing here depends on the caller.
		AcquireFrameSlot();

		for (UINT32 UploadIndex = 0u, UploadNum = DeferredBufferUploads.Num<UINT32>(); UploadIndex < UploadNum; UploadIndex++)
		{
			const FDeferredBufferUpload& Pending = DeferredBufferUploads[UploadIndex];
			UploadBuffer(Pending.Dest, Pending.Data.GetData(), Pending.Data.Num<UINT64>(), Pending.DestOffset);
		}
		DeferredBufferUploads.Empty();

		TArray<RRHISubresourceData> Subresources;
		for (UINT32 UploadIndex = 0u, UploadNum = DeferredTextureUploads.Num<UINT32>(); UploadIndex < UploadNum; UploadIndex++)
		{
			const FDeferredTextureUpload& Pending = DeferredTextureUploads[UploadIndex];
			const UINT32 SubresourceNum = Pending.Subresources.Num<UINT32>();
			Subresources.SetNum(SubresourceNum);
			for (UINT32 SubresourceIndex = 0u; SubresourceIndex < SubresourceNum; SubresourceIndex++)
			{
				const FDeferredTextureSubresource& Stored = Pending.Subresources[SubresourceIndex];
				const UINT8* Data = ((Stored.DataSize > 0u) ? (Pending.Data.GetData() + Stored.DataOffset) : nullptr);
				Subresources[SubresourceIndex] = RRHISubresourceData(Data, static_cast<UINT64>(Stored.DataSize), Stored.RowPitch, Stored.SlicePitch);
			}
			UploadTexture(Pending.Dest, Subresources.GetData(), SubresourceNum, Pending.FirstSubresource);
		}
		DeferredTextureUploads.Empty();

		for (UINT32 UploadIndex = 0u, UploadNum = DeferredTextureRegionUploads.Num<UINT32>(); UploadIndex < UploadNum; UploadIndex++)
		{
			const FDeferredTextureRegionUpload& Pending = DeferredTextureRegionUploads[UploadIndex];
			RRHITextureRegionUpdate Region = Pending.Region;
			Region.Data = Pending.Data.GetData();
			Region.DataSize = Pending.Data.Num<UINT64>();
			UpdateTextureRegion(Pending.Dest, Region);
		}
		DeferredTextureRegionUploads.Empty();
	}

	void RDeviceD3D12::UploadBuffer(IRRHIBuffer* InDest, const UINT8* InData, UINT64 InSize, UINT64 InDestOffset) noexcept
	{
		if (!InDest || !InData || InSize == 0u)
		{
			return;
		}
		if (bDeferUploads != FALSE)
		{
			// TArray sizes are 32 bit; a deferred copy larger than that is not a frame upload.
			if (InSize > static_cast<UINT64>(0xffffffffu))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: deferred buffer upload exceeds the staging limit.")));
				return;
			}
			FDeferredBufferUpload& Pending = DeferredBufferUploads.AddDefaultGetRef();
			Pending.Dest = InDest;
			Pending.DestOffset = InDestOffset;
			Pending.Data.SetNum(static_cast<UINT32>(InSize));
			memcpy(Pending.Data.GetData(), InData, static_cast<SIZE_T>(InSize));
			return;
		}
		AcquireFrameSlot();

		void* CPUAddress = nullptr;
		D3D12_GPU_VIRTUAL_ADDRESS GPUAddress = 0;
		UINT32 UploadOffset = AllocateUploadMemory(InSize, 256u, &CPUAddress, &GPUAddress);
		if (!CPUAddress)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Upload heap exhausted.")));
			return;
		}

		memcpy(CPUAddress, InData, InSize);

		IRD3D12Buffer* DstBuffer = static_cast<IRD3D12Buffer*>(InDest);
		ID3D12Resource* DstResource = DstBuffer->GetD3D12Resource();
		if (!DstResource)
		{
			return;
		}

		D3D12_RESOURCE_STATES InitialState = D3D12_RESOURCE_STATE_COMMON;
		RDeviceD3D12::TranslateResourceStates(InitialState, InDest->GetCurrentState());

		// Transition: current -> COPY_DEST
		if (InitialState != D3D12_RESOURCE_STATE_COPY_DEST)
		{
			AppendUploadBarrier(DstResource, InitialState, D3D12_RESOURCE_STATE_COPY_DEST);
		}

		FRHID3D12CopyBufferRegionCommand& Copy = UploadStreams[CurrentFrameIndex].Push<FRHID3D12CopyBufferRegionCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_BUFFER_REGION));
		Copy.Dest         = DstResource;
		Copy.Source       = UploadHeap.Get();
		Copy.DestOffset   = InDestOffset;
		Copy.SourceOffset = UploadOffset;
		Copy.Size         = InSize;

		// Pick a usable post-copy state for the destination based on its bind flags.
		D3D12_RESOURCE_STATES PostState = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
		UINT8 BindFlags = DstBuffer->GetBindFlags();
		if (!!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_INDEX_BUFFER)))
		{
			PostState = D3D12_RESOURCE_STATE_INDEX_BUFFER;
		}
		else if (!!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE)))
		{
			PostState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
		}
		else if (!!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
		{
			PostState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
		}

		AppendUploadBarrier(DstResource, D3D12_RESOURCE_STATE_COPY_DEST, PostState);

		// Update tracked state; the actual GPU transition runs when the upload stream is
		// replayed at submit time.
		if (PostState == D3D12_RESOURCE_STATE_INDEX_BUFFER)
		{
			InDest->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_INDEX_BUFFER);
		}
		else if (PostState == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
		{
			InDest->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS);
		}
		else if (PostState == (D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE))
		{
			InDest->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE);
		}
		else if (!!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_CONSTANT_BUFFER)))
		{
			InDest->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_CONSTANT_BUFFER);
		}
		else
		{
			InDest->SetCurrentState(ERHIResourceState::RHI_RESOURCE_STATE_VERTEX_BUFFER);
		}
	}

	void RDeviceD3D12::AppendUploadBarrier(ID3D12Resource* InResource, const D3D12_RESOURCE_STATES InBefore, const D3D12_RESOURCE_STATES InAfter)
	{
		FRHID3D12ResourceBarrierCommand& Command = UploadStreams[CurrentFrameIndex].Push<FRHID3D12ResourceBarrierCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_RESOURCE_BARRIER));
		D3D12_RESOURCE_BARRIER& Barrier = Command.Barrier;
		Barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		Barrier.Transition.pResource   = InResource;
		Barrier.Transition.StateBefore = InBefore;
		Barrier.Transition.StateAfter  = InAfter;
		Barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		Barrier.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;
	}

	BOOL8 RDeviceD3D12::PrepareUploadList(const UINT32 InSlotIndex)
	{
		if (!UploadCommandAllocators[InSlotIndex])
		{
			if (FAILED(Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
				IID_PPV_ARGS(UploadCommandAllocators[InSlotIndex].ReleaseAndGetAddressOf()))))
			{
				return FALSE;
			}
			if (FAILED(Device->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT,
				UploadCommandAllocators[InSlotIndex].Get(), nullptr,
				IID_PPV_ARGS(UploadCommandLists[InSlotIndex].ReleaseAndGetAddressOf()))))
			{
				return FALSE;
			}
			// A list is born open, so the replay records into it directly.
			return TRUE;
		}

		// The slot lease retired the list's previous work, so both can be reset.
		if (FAILED(UploadCommandAllocators[InSlotIndex]->Reset()))
		{
			return FALSE;
		}
		return (SUCCEEDED(UploadCommandLists[InSlotIndex]->Reset(UploadCommandAllocators[InSlotIndex].Get(), nullptr)) ? TRUE : FALSE);
	}

	void RDeviceD3D12::UploadTexture(IRRHITexture* InDest, const RRHISubresourceData* InSubresources, UINT32 InSubresourceCount, UINT32 InFirstSubresource) noexcept
	{
		if (!InDest || !InSubresources || InSubresourceCount == 0u)
		{
			return;
		}
		if (bDeferUploads != FALSE)
		{
			FDeferredTextureUpload& Pending = DeferredTextureUploads.AddDefaultGetRef();
			Pending.Dest = InDest;
			Pending.FirstSubresource = InFirstSubresource;
			Pending.Subresources.SetNum(InSubresourceCount);
			for (UINT32 SubresourceIndex = 0u; SubresourceIndex < InSubresourceCount; SubresourceIndex++)
			{
				const RRHISubresourceData& Sub = InSubresources[SubresourceIndex];
				FDeferredTextureSubresource& Stored = Pending.Subresources[SubresourceIndex];
				Stored.RowPitch = Sub.RowPitch;
				Stored.SlicePitch = Sub.SlicePitch;
				if ((!Sub.Data) || (Sub.DataSize == 0u))
				{
					continue;
				}
				if ((Sub.DataSize > static_cast<UINT64>(0xffffffffu))
					|| ((Pending.Data.Num<UINT64>() + Sub.DataSize) > static_cast<UINT64>(0xffffffffu)))
				{
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: deferred texture upload exceeds the staging limit.")));
					continue;
				}
				Stored.DataOffset = Pending.Data.Num<UINT32>();
				Stored.DataSize = static_cast<UINT32>(Sub.DataSize);
				const UINT32 OldNum = Pending.Data.Num<UINT32>();
				Pending.Data.SetNum(OldNum + Stored.DataSize);
				memcpy(Pending.Data.GetData() + OldNum, Sub.Data, Stored.DataSize);
			}
			return;
		}
		AcquireFrameSlot();

		IRD3D12Texture* DstTex     = static_cast<IRD3D12Texture*>(InDest);
		ID3D12Resource* DstResource = DstTex->GetD3D12Resource();
		if (!DstResource)
		{
			return;
		}

		// Cubemap-with-full-mips is at most ~78 subresources; cap on the safe side.
		constexpr UINT32 MAX_SUBRESOURCES = 128u;
		if (InSubresourceCount > MAX_SUBRESOURCES)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: UploadTexture subresource count exceeds MAX_SUBRESOURCES.")));
			return;
		}

		D3D12_RESOURCE_DESC ResourceDesc = DstResource->GetDesc();

		D3D12_PLACED_SUBRESOURCE_FOOTPRINT Layouts[MAX_SUBRESOURCES] = {};
		UINT   NumRows[MAX_SUBRESOURCES] = {};
		UINT64 RowSizeInBytes[MAX_SUBRESOURCES] = {};
		UINT64 TotalBytes = 0ull;
		Device->GetCopyableFootprints(&ResourceDesc, InFirstSubresource, InSubresourceCount, 0ull,
			Layouts, NumRows, RowSizeInBytes, &TotalBytes);

		if (TotalBytes == 0ull)
		{
			return;
		}

		void* CPUBase = nullptr;
		D3D12_GPU_VIRTUAL_ADDRESS GPUBase = 0;
		UINT32 UploadStartOffset = AllocateUploadMemory(TotalBytes,
			D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, &CPUBase, &GPUBase);
		if (!CPUBase)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Upload heap exhausted for texture upload.")));
			return;
		}

		// CPU-side: copy each subresource into upload heap with D3D12's expected
		// row pitch (which may differ from source RowPitch).
		for (UINT32 i = 0u; i < InSubresourceCount; i++)
		{
			const RRHISubresourceData& Sub = InSubresources[i];
			if (!Sub.Data)
			{
				continue;
			}
			// Every row is copied RowSizeInBytes long out of the caller's buffer, so a
			// smaller source pitch would read past its end.
			if (static_cast<UINT64>(Sub.RowPitch) < RowSizeInBytes[i])
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: UploadTexture source RowPitch is smaller than one row of the subresource.")));
				continue;
			}
			const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& Layout = Layouts[i];
			BYTE*       DstSub  = static_cast<BYTE*>(CPUBase) + Layout.Offset;
			const BYTE* SrcSub  = static_cast<const BYTE*>(Sub.Data);
			const UINT32 NumSlices = Layout.Footprint.Depth;
			const SIZE_T DstSlicePitch = static_cast<SIZE_T>(Layout.Footprint.RowPitch) * static_cast<SIZE_T>(NumRows[i]);
			for (UINT32 z = 0u; z < NumSlices; z++)
			{
				BYTE*       DstSlice = DstSub + DstSlicePitch * z;
				const BYTE* SrcSlice = SrcSub + static_cast<SIZE_T>(Sub.SlicePitch) * z;
				for (UINT32 y = 0u; y < NumRows[i]; y++)
				{
					memcpy(DstSlice + static_cast<SIZE_T>(Layout.Footprint.RowPitch) * y,
						SrcSlice + static_cast<SIZE_T>(Sub.RowPitch) * y,
						static_cast<SIZE_T>(RowSizeInBytes[i]));
				}
			}
		}

		// Transition: current -> COPY_DEST
		D3D12_RESOURCE_STATES BeforeState = D3D12_RESOURCE_STATE_COMMON;
		RDeviceD3D12::TranslateResourceStates(BeforeState, InDest->GetCurrentState());
		if (BeforeState != D3D12_RESOURCE_STATE_COPY_DEST)
		{
			AppendUploadBarrier(DstResource, BeforeState, D3D12_RESOURCE_STATE_COPY_DEST);
		}

		// GPU-side: record CopyTextureRegion per subresource. Each footprint's
		// Offset was returned relative to BaseOffset=0; shift by UploadStartOffset
		// to address the actual upload heap location.
		for (UINT32 i = 0u; i < InSubresourceCount; i++)
		{
			// Subresources the caller left empty were skipped by the CPU fill above;
			// copying their footprint would publish upload-heap garbage.
			if (!InSubresources[i].Data)
			{
				continue;
			}
			D3D12_TEXTURE_COPY_LOCATION Src = {};
			Src.pResource                = UploadHeap.Get();
			Src.Type                     = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			Src.PlacedFootprint          = Layouts[i];
			Src.PlacedFootprint.Offset  += UploadStartOffset;

			D3D12_TEXTURE_COPY_LOCATION Dst = {};
			Dst.pResource        = DstResource;
			Dst.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
			Dst.SubresourceIndex = InFirstSubresource + i;

			FRHID3D12CopyTextureRegionCommand& Copy = UploadStreams[CurrentFrameIndex].Push<FRHID3D12CopyTextureRegionCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_TEXTURE_REGION));
			Copy.Dest    = Dst;
			Copy.Source  = Src;
			Copy.DestX   = 0u;
			Copy.DestY   = 0u;
			Copy.DestZ   = 0u;
			Copy.bHasBox = FALSE;
		}

		// Transition COPY_DEST -> a usable read state based on texture bind flags.
		UINT8 BindFlags = DstTex->GetBindFlags();
		D3D12_RESOURCE_STATES PostState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
		ERHIResourceState     PostStateRHI = ERHIResourceState::RHI_RESOURCE_STATE_SHADER_RESOURCE;
		if (!!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET)))
		{
			PostState     = D3D12_RESOURCE_STATE_RENDER_TARGET;
			PostStateRHI  = ERHIResourceState::RHI_RESOURCE_STATE_RENDER_TARGET;
		}
		else if (!!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL)))
		{
			PostState     = D3D12_RESOURCE_STATE_DEPTH_WRITE;
			PostStateRHI  = ERHIResourceState::RHI_RESOURCE_STATE_DEPTH_WRITE;
		}
		else if (!!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
		{
			PostState     = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			PostStateRHI  = ERHIResourceState::RHI_RESOURCE_STATE_UNORDERED_ACCESS;
		}

		AppendUploadBarrier(DstResource, D3D12_RESOURCE_STATE_COPY_DEST, PostState);

		InDest->SetCurrentState(PostStateRHI);
	}

	// A mip level's own dimension: the base size shifted down, with a chain that has run
	// past the size clamping to 1 rather than to 0.
	static UINT32 MipDimension(const UINT32 InBaseSize, const UINT32 InMipLevel) noexcept
	{
		const UINT32 ShiftedSize = InBaseSize >> InMipLevel;
		return ((ShiftedSize != 0u) ? ShiftedSize : 1u);
	}

	BOOL8 RDeviceD3D12::UpdateTextureRegion(IRRHITexture* InDest, const RRHITextureRegionUpdate& InRegion) noexcept
	{
		if ((!InDest) || (!InRegion.Data) || (InRegion.Width == 0u) || (InRegion.Height == 0u) || (InRegion.Depth == 0u))
		{
			return FALSE;
		}
		if (bDeferUploads != FALSE)
		{
			UINT64 CopyBytes = InRegion.DataSize;
			if (CopyBytes == 0ull)
			{
				CopyBytes = static_cast<UINT64>(InRegion.RowPitch) * static_cast<UINT64>(InRegion.Height) * static_cast<UINT64>(InRegion.Depth);
			}
			if (CopyBytes > static_cast<UINT64>(0xffffffffu))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: deferred texture region upload exceeds the staging limit.")));
				return FALSE;
			}
			FDeferredTextureRegionUpload& Pending = DeferredTextureRegionUploads.AddDefaultGetRef();
			Pending.Dest = InDest;
			Pending.Region = InRegion;
			Pending.Region.Data = nullptr;
			Pending.Region.DataSize = 0ull;
			Pending.Data.SetNum(static_cast<UINT32>(CopyBytes));
			if (CopyBytes > 0ull)
			{
				memcpy(Pending.Data.GetData(), InRegion.Data, static_cast<SIZE_T>(CopyBytes));
			}
			return TRUE;
		}
		AcquireFrameSlot();

		IRD3D12Texture* DestinationTexture = static_cast<IRD3D12Texture*>(InDest);
		ID3D12Resource* DestinationResource = DestinationTexture->GetD3D12Resource();
		if (!DestinationResource)
		{
			return FALSE;
		}

		// A region is stated in the texels of the level it writes, so the bounds belong to
		// that level's own size and not to the resource's. Refusing an oversized region is
		// what keeps a mistake visible: the copy would otherwise be dropped or land where
		// the caller did not put it.
		const UINT32 MipLevels = InDest->GetMipLevels();
		if ((InRegion.MipLevel >= MipLevels) || (InRegion.ArraySlice >= InDest->GetArraySize()))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: UpdateTextureRegion names a mip level or array slice the texture does not have.")));
			return FALSE;
		}
		const UINT32 MipWidth = MipDimension(InDest->GetWidth(), InRegion.MipLevel);
		const UINT32 MipHeight = MipDimension(InDest->GetHeight(), InRegion.MipLevel);
		const UINT32 MipDepth = MipDimension(InDest->GetDepth(), InRegion.MipLevel);
		if ((static_cast<UINT64>(InRegion.DestinationX) + InRegion.Width > MipWidth)
			|| (static_cast<UINT64>(InRegion.DestinationY) + InRegion.Height > MipHeight)
			|| (static_cast<UINT64>(InRegion.DestinationZ) + InRegion.Depth > MipDepth))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: UpdateTextureRegion region does not fit the mip level it names.")));
			return FALSE;
		}

		const UINT32 Subresource = InRegion.MipLevel + (InRegion.ArraySlice * MipLevels);

		// The staging layout is the subresource's own: the row pitch has to be the one the
		// API would have chosen (256 byte aligned) even though only the region's rows are
		// filled in. Bytes per texel follows from the same footprint, which is exact for an
		// uncompressed format - the row size is the width times the texel size. A block
		// compressed format has no texel sized row, and a partial block has no meaning as
		// a row aligned patch, so those are refused instead of approximated.
		D3D12_RESOURCE_DESC ResourceDesc = DestinationResource->GetDesc();
		const BOOL8 bIsBlockCompressed = ((ResourceDesc.Format >= DXGI_FORMAT_BC1_TYPELESS)
			&& (ResourceDesc.Format <= DXGI_FORMAT_BC7_UNORM_SRGB));
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT SubresourceLayout = {};
		UINT32 SubresourceRowNum = 0u;
		UINT64 SubresourceRowSizeInBytes = 0ull;
		UINT64 SubresourceTotalBytes = 0ull;
		Device->GetCopyableFootprints(&ResourceDesc, Subresource, 1u, 0ull, &SubresourceLayout,
			&SubresourceRowNum, &SubresourceRowSizeInBytes, &SubresourceTotalBytes);
		if ((SubresourceLayout.Footprint.Width == 0u) || (bIsBlockCompressed != FALSE))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: UpdateTextureRegion does not support block compressed textures.")));
			return FALSE;
		}
		const UINT32 BytesPerTexel = static_cast<UINT32>(SubresourceRowSizeInBytes / SubresourceLayout.Footprint.Width);
		const UINT32 RegionRowSizeInBytes = BytesPerTexel * InRegion.Width;
		if (InRegion.RowPitch < RegionRowSizeInBytes)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: UpdateTextureRegion source RowPitch is smaller than one row of the region.")));
			return FALSE;
		}

		const UINT32 StagingRowPitch = SubresourceLayout.Footprint.RowPitch;
		const UINT64 StagingSlicePitch = static_cast<UINT64>(StagingRowPitch) * static_cast<UINT64>(InRegion.Height);
		const UINT64 StagingSize = StagingSlicePitch * static_cast<UINT64>(InRegion.Depth);

		void* CPUBase = nullptr;
		D3D12_GPU_VIRTUAL_ADDRESS GPUBase = 0;
		const UINT32 UploadStartOffset = AllocateUploadMemory(StagingSize,
			D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, &CPUBase, &GPUBase);
		if (!CPUBase)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Upload heap exhausted for texture region update.")));
			return FALSE;
		}

		// CPU side: copy the region's rows into the staging footprint. The caller's pitch is
		// honored per row, so a region taken out of a full texture buffer keeps working.
		for (UINT32 SliceIndex = 0u, SliceNum = InRegion.Depth; SliceIndex < SliceNum; SliceIndex++)
		{
			BYTE* DestinationSlice = static_cast<BYTE*>(CPUBase) + (StagingSlicePitch * SliceIndex);
			const BYTE* SourceSlice = InRegion.Data + (static_cast<UINT64>(InRegion.SlicePitch) * SliceIndex);
			for (UINT32 RowIndex = 0u, RowNum = InRegion.Height; RowIndex < RowNum; RowIndex++)
			{
				memcpy(DestinationSlice + (static_cast<UINT64>(StagingRowPitch) * RowIndex),
					SourceSlice + (static_cast<UINT64>(InRegion.RowPitch) * RowIndex),
					static_cast<SIZE_T>(RegionRowSizeInBytes));
			}
		}

		// Transition: current -> COPY_DEST. The state is captured rather than assumed so the
		// barrier back below restores exactly what the rest of the frame recorded against.
		D3D12_RESOURCE_STATES BeforeState = D3D12_RESOURCE_STATE_COMMON;
		RDeviceD3D12::TranslateResourceStates(BeforeState, InDest->GetCurrentState());
		if (BeforeState != D3D12_RESOURCE_STATE_COPY_DEST)
		{
			AppendUploadBarrier(DestinationResource, BeforeState, D3D12_RESOURCE_STATE_COPY_DEST);
		}

		D3D12_TEXTURE_COPY_LOCATION SourceLocation = {};
		SourceLocation.pResource                          = UploadHeap.Get();
		SourceLocation.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		SourceLocation.PlacedFootprint.Offset             = UploadStartOffset;
		SourceLocation.PlacedFootprint.Footprint.Format   = SubresourceLayout.Footprint.Format;
		SourceLocation.PlacedFootprint.Footprint.Width    = InRegion.Width;
		SourceLocation.PlacedFootprint.Footprint.Height   = InRegion.Height;
		SourceLocation.PlacedFootprint.Footprint.Depth    = InRegion.Depth;
		SourceLocation.PlacedFootprint.Footprint.RowPitch = StagingRowPitch;

		D3D12_TEXTURE_COPY_LOCATION DestinationLocation = {};
		DestinationLocation.pResource        = DestinationResource;
		DestinationLocation.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		DestinationLocation.SubresourceIndex = Subresource;

		FRHID3D12CopyTextureRegionCommand& Copy = UploadStreams[CurrentFrameIndex].Push<FRHID3D12CopyTextureRegionCommand>(static_cast<UINT16>(ERHID3D12CommandType::RHI_D3D12_COMMAND_COPY_TEXTURE_REGION));
		Copy.Dest    = DestinationLocation;
		Copy.Source  = SourceLocation;
		Copy.DestX   = InRegion.DestinationX;
		Copy.DestY   = InRegion.DestinationY;
		Copy.DestZ   = InRegion.DestinationZ;
		Copy.bHasBox = FALSE;

		if (BeforeState != D3D12_RESOURCE_STATE_COPY_DEST)
		{
			AppendUploadBarrier(DestinationResource, D3D12_RESOURCE_STATE_COPY_DEST, BeforeState);
		}

		return TRUE;
	}

	// =========================================================================
	// IRRHIDevice - Command lists
	// =========================================================================

	/*
	* The physical list a scope names. The layout is this back-end's: workers take the first
	* RHI_MAX_RECORD_THREAD_NUM indices, the stage sync lists follow, the presentation list
	* takes the one before the last, and the engine tail keeps the last index for itself.
	*/
	static UINT32 ResolveRecordListIndex(const ERHIRecordScopeType InScope, const UINT32 InScopeIndex)
	{
		// The two fixed scopes sit at the end; the sync lists fill what is left between the
		// workers and them.
		const UINT32 SyncListNum = RHI_MAX_RECORD_LIST_NUM - RHI_MAX_RECORD_THREAD_NUM - 2u;
		switch (InScope)
		{
		case ERHIRecordScopeType::RHI_RECORD_SCOPE_STAGE_SYNC:
			return RHI_MAX_RECORD_THREAD_NUM + ((InScopeIndex < SyncListNum) ? InScopeIndex : (SyncListNum - 1u));
		case ERHIRecordScopeType::RHI_RECORD_SCOPE_PRESENTATION:
			return RHI_MAX_RECORD_LIST_NUM - 2u;
		case ERHIRecordScopeType::RHI_RECORD_SCOPE_FRAME_TAIL:
			return RHI_MAX_RECORD_LIST_NUM - 1u;
		case ERHIRecordScopeType::RHI_RECORD_SCOPE_WORKER:
		default:
			return ((InScopeIndex < RHI_MAX_RECORD_THREAD_NUM) ? InScopeIndex : 0u);
		}
	}

	IRCommandList* RDeviceD3D12::AcquireCommandList(const ERHIRecordScopeType InScope, const UINT32 InScopeIndex) noexcept
	{
		// The slot has to be leased before the pool agent below reads its per-slot state.
		AcquireFrameSlot();

		const UINT32 RecorderIndex = ResolveRecordListIndex(InScope, InScopeIndex);
		const UINT32 SlotIndex = CurrentFrameIndex;
		const UINT32 StreamIndex = CommandStreamUsed[SlotIndex][RecorderIndex];
		CommandStreamUsed[SlotIndex][RecorderIndex] = StreamIndex + 1u;

		TArray<TUniquePtr<FCommandStreamSlot>>& Pool = CommandStreamPool[SlotIndex][RecorderIndex];
		while (Pool.Num<UINT32>() <= StreamIndex)
		{
			TUniquePtr<FCommandStreamSlot> NewSlot = EMemory::MakeUnique<FCommandStreamSlot>();
			NewSlot->Stream   = EMemory::MakeUnique<RRHICommandStream>();
			NewSlot->Recorder = EMemory::MakeUnique<RCommandListD3D12>(this);
			Pool.Add(EMemory::Move(NewSlot));
		}

		FCommandStreamSlot& CommandSlot = *Pool[StreamIndex];
		CommandSlot.Stream->Reset();

		// Every stream records against its own allocator. D3D12 allows one open list per
		// allocator, and these lists stay open until the batch is replayed, so sharing the
		// recorder's allocator across two stages would fail at the second CreateCommandList.
		if (!CommandSlot.CommandAllocator)
		{
			const HRESULT Result = Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
				IID_PPV_ARGS(CommandSlot.CommandAllocator.ReleaseAndGetAddressOf()));
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D12: a command allocator could not be created.")),
				(SUCCEEDED(Result)));
		}

		ID3D12CommandAllocator* Allocator = CommandSlot.CommandAllocator.Get();
		if (!CommandSlot.NativeCommandList)
		{
			const HRESULT Result = Device->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT, Allocator,
				nullptr, IID_PPV_ARGS(CommandSlot.NativeCommandList.ReleaseAndGetAddressOf()));
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D12: a command list could not be created.")),
				(SUCCEEDED(Result)));
		}
		else
		{
			const HRESULT Result = CommandSlot.NativeCommandList->Reset(Allocator, nullptr);
			PE_CHECK((ENGINE_RENDER_CORE_ERROR),
				(PE_TEXT("D3D12: a command list could not be reset.")),
				(SUCCEEDED(Result)));
		}

		CommandSlot.Recorder->SetNativeCommandList(CommandSlot.NativeCommandList.Get());
		CommandSlot.Recorder->SetCommandStream(EMemory::GetPtr(CommandSlot.Stream), RecorderIndex);
		CommandSlot.Recorder->SetRecordMode((InScope == ERHIRecordScopeType::RHI_RECORD_SCOPE_WORKER)
			? ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL : ERHIRecordModeType::RHI_RECORD_MODE_IMMEDIATE);

		return EMemory::GetPtr(CommandSlot.Recorder);
	}

	void RDeviceD3D12::AppendFrameCommandList(IRCommandList* InCommandList) noexcept
	{
		if ((!InCommandList) || (bDeviceLost.Load() != FALSE))
		{
			return;
		}
		IRCommandList* Lists[1] = { InCommandList };
		AppendFrameCommandLists(Lists, 1u);
	}

	void RDeviceD3D12::AppendFrameCommandLists(IRCommandList* const* InCommandLists, UINT32 InCount) noexcept
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}
		if ((!InCommandLists) && (InCount > 0u))
		{
			return;
		}

		// The frame is not executed here: recorders are closed and appended to the packet
		// EndFramePacket hands to the RHI thread. The packet keeps submit order, so the stage
		// ordering the scheduler built is preserved.
		for (UINT32 ListIndex = 0u; ListIndex < InCount; ListIndex++)
		{
			RCommandListD3D12* Recorder = static_cast<RCommandListD3D12*>(InCommandLists[ListIndex]);
			Recorder->Close();
			PendingFramePacket.Recorders.Add(static_cast<IRCommandList*>(Recorder));
		}
	}

	// =========================================================================
	// IRRHIFrameExecutor
	// =========================================================================

	void RDeviceD3D12::AddNativeList(TArray<ID3D12CommandList*>& InOutLists, ID3D12CommandList* InList)
	{
		if (InList)
		{
			InOutLists.Add(InList);
		}
	}

	ID3D12CommandList* RDeviceD3D12::ReplayOneRecorder(IRCommandList* InRecorder)
	{
		RCommandListD3D12* Recorder = static_cast<RCommandListD3D12*>(InRecorder);
		ID3D12GraphicsCommandList* NativeList = Recorder->GetNativeCommandList();
		RRHICommandStream* Stream = Recorder->GetCommandStream();
		if ((!NativeList) || (!Stream))
		{
			return nullptr;
		}

		// The executor is a thin replay loop with no state of its own, so every lane keeps
		// its own instance.
		RCommandExecutorD3D12 Executor;
		Executor.Begin(NativeList, GetCBVSRVUAVHeap(), GetSamplerHeap());
		Executor.Execute(*Stream);
		Executor.End();
		return static_cast<ID3D12CommandList*>(NativeList);
	}

	void RDeviceD3D12::ReplayParallelBatch(const TArray<IRCommandList*>& InRecorders, const UINT32 InBegin
		, const UINT32 InCount, TArray<ID3D12CommandList*>& OutNativeLists)
	{
		// Lane 0 is this thread; the rest are the persistent lane workers.
		const UINT32 WorkerLaneNum = ((ReplayLaneNum > 1u) ? (ReplayLaneNum - 1u) : 0u);
		const UINT32 RemainingNum = ((InCount > 1u) ? (InCount - 1u) : 0u);
		const UINT32 ThreadedNum = EMath::Min(RemainingNum, WorkerLaneNum);

		ReplayPendingNum.Store(ThreadedNum);
		ReplayDoneEvent.Reset();
		for (UINT32 LaneIndex = 0u; LaneIndex < ThreadedNum; LaneIndex++)
		{
			FReplayLane& Lane = *ReplayLanes[LaneIndex];
			Lane.Recorder = InRecorders[InBegin + 1u + LaneIndex];
			Lane.NativeCommandList = nullptr;
			Lane.WakeEvent.Signal();
		}

		// This thread takes the batch's first stream while the lanes work on the rest.
		AddNativeList(OutNativeLists, ReplayOneRecorder(InRecorders[InBegin]));
		if (ThreadedNum > 0u)
		{
			ReplayDoneEvent.Wait();
		}
		for (UINT32 LaneIndex = 0u; LaneIndex < ThreadedNum; LaneIndex++)
		{
			AddNativeList(OutNativeLists, ReplayLanes[LaneIndex]->NativeCommandList);
		}

		// More streams than lanes: the rest run here, still in submit order.
		for (UINT32 StreamIndex = 1u + ThreadedNum; StreamIndex < InCount; StreamIndex++)
		{
			AddNativeList(OutNativeLists, ReplayOneRecorder(InRecorders[InBegin + StreamIndex]));
		}
	}

	void RDeviceD3D12::ReplayLaneEntry(const UINT32 InLaneIndex)
	{
		FReplayLane& Lane = *ReplayLanes[InLaneIndex - 1u];
		for (;;)
		{
			Lane.WakeEvent.WaitAndReset();
			if (bStopReplayLanes.Load() != FALSE)
			{
				break;
			}

			Lane.NativeCommandList = ReplayOneRecorder(Lane.Recorder);
			Lane.Recorder = nullptr;
			if (ReplayPendingNum.FetchSub(1u) == 1u)
			{
				ReplayDoneEvent.Signal();
			}
		}
	}

	void RDeviceD3D12::StartReplayLanes(const UINT32 InLaneNum)
	{
		StopReplayLanes();

		ReplayLaneNum = ((InLaneNum < 1u) ? 1u : InLaneNum);
		if (ReplayLaneNum > RHI_MAX_RECORD_THREAD_NUM)
		{
			ReplayLaneNum = RHI_MAX_RECORD_THREAD_NUM;
		}

		bStopReplayLanes.Store(FALSE);
		ReplayLanes.SetNum(ReplayLaneNum - 1u);
		for (UINT32 LaneIndex = 0u; LaneIndex < ReplayLanes.Num<UINT32>(); LaneIndex++)
		{
			ReplayLanes[LaneIndex] = EMemory::MakeUnique<FReplayLane>();
			const UINT32 LaneWorkerIndex = LaneIndex + 1u;
			ReplayLanes[LaneIndex]->Thread.Start([this, LaneWorkerIndex]() -> void
			{
				ReplayLaneEntry(LaneWorkerIndex);
			});
		}
	}

	void RDeviceD3D12::StopReplayLanes()
	{
		bStopReplayLanes.Store(TRUE);
		for (UINT32 LaneIndex = 0u; LaneIndex < ReplayLanes.Num<UINT32>(); LaneIndex++)
		{
			ReplayLanes[LaneIndex]->WakeEvent.Signal();
		}
		for (UINT32 LaneIndex = 0u; LaneIndex < ReplayLanes.Num<UINT32>(); LaneIndex++)
		{
			ReplayLanes[LaneIndex]->Thread.Join();
		}
		ReplayLanes.SetNum(0);
		ReplayLaneNum = 1u;
	}

	void RDeviceD3D12::ExecuteFramePacket(const FRHIFramePacket& InPacket)
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}

		TArray<ID3D12CommandList*> NativeLists;

		// Uploads first: their copies have to land before the draws that read them.
		RRHICommandStream& UploadStream = UploadStreams[InPacket.SlotIndex];
		if ((!UploadStream.IsEmpty()) && (PrepareUploadList(InPacket.SlotIndex) != FALSE))
		{
			RCommandExecutorD3D12 Executor;
			Executor.Begin(UploadCommandLists[InPacket.SlotIndex].Get(), GetCBVSRVUAVHeap(), GetSamplerHeap());
			Executor.Execute(UploadStream);
			Executor.End();
			NativeLists.Add(static_cast<ID3D12CommandList*>(UploadCommandLists[InPacket.SlotIndex].Get()));
		}
		UploadStream.Reset();

		// Recover the stage groups from the recorder indices the scheduler handed out. A sync
		// stream (indices above the worker range) is followed by its stage's worker streams,
		// which replay together; everything else is a single ordered stream (engine tail,
		// presentation list).
		const UINT32 RecorderCount = InPacket.Recorders.Num<UINT32>();
		UINT32 RecorderCursor = 0u;
		while (RecorderCursor < RecorderCount)
		{
			RCommandListD3D12* Recorder = static_cast<RCommandListD3D12*>(InPacket.Recorders[RecorderCursor]);
			const UINT32 RecorderIndex = Recorder->GetRecorderIndex();
			const BOOL8 bIsSyncStream = ((RecorderIndex >= RHI_MAX_RECORD_THREAD_NUM)
				&& (RecorderIndex < (RHI_MAX_RECORD_LIST_NUM - 2u))) ? TRUE : FALSE;
			if (bIsSyncStream == FALSE)
			{
				AddNativeList(NativeLists, ReplayOneRecorder(InPacket.Recorders[RecorderCursor]));
				RecorderCursor++;
				continue;
			}

			// The sync stream is a barrier for the stage: it replays alone first.
			AddNativeList(NativeLists, ReplayOneRecorder(InPacket.Recorders[RecorderCursor]));
			RecorderCursor++;

			UINT32 BatchNum = 0u;
			while ((RecorderCursor + BatchNum) < RecorderCount)
			{
				RCommandListD3D12* ParallelRecorder = static_cast<RCommandListD3D12*>(InPacket.Recorders[RecorderCursor + BatchNum]);
				if (ParallelRecorder->GetRecorderIndex() >= RHI_MAX_RECORD_THREAD_NUM)
				{
					break;
				}
				BatchNum++;
			}
			if (BatchNum > 0u)
			{
				ReplayParallelBatch(InPacket.Recorders, RecorderCursor, BatchNum, NativeLists);
				RecorderCursor += BatchNum;
			}
		}

		if (NativeLists.IsEmpty())
		{
			return;
		}

		// One ExecuteCommandLists call freezes the stage order: the sync stream of each stage
		// comes before that stage's recorder streams, and stage N before stage N + 1.
		{
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RHI_SUBMIT);
			CommandQueue->ExecuteCommandLists(NativeLists.Num<UINT32>(), NativeLists.GetData());

			++GlobalFenceCounter;
			CommandQueue->Signal(FrameFence.Get(), GlobalFenceCounter);
			FrameFenceValues[InPacket.SlotIndex] = GlobalFenceCounter;
		}
	}

	void RDeviceD3D12::WaitFrameSlot(const UINT32 InSlotIndex)
	{
		if (bDeviceLost.Load() != FALSE)
		{
			return;
		}
		WaitForFrameFence(InSlotIndex);
	}

	void RDeviceD3D12::ReleaseFrameSlot(const UINT32 InSlotIndex)
	{
		(void)InSlotIndex;
		// WaitFrameSlot has passed, so no queued or running command can name what this
		// packet referenced. The queues that act on that are render-thread state, so they
		// are drained there at the next slot lease; this count is what tells them an entry
		// became eligible.
		ExecutedPacketCount.FetchAdd(1ull);
	}

	void RDeviceD3D12::PresentFrame(const UINT32 InBackBufferIndex)
	{
		if ((!SwapChain) || (bDeviceLost.Load() != FALSE))
		{
			return;
		}

		// The render thread recorded into the buffer it predicted by advancing once per
		// frame. A mismatch means a Present was skipped or a frame was not recorded, and the
		// frame would present a buffer it did not draw into.
		const UINT32 ActualIndex = SwapChain->GetCurrentBackBufferIndex();
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("D3D12: the swap chain did not advance to the back buffer the frame recorded into.")),
			(ActualIndex == InBackBufferIndex));

		Present(0u);
	}

	void RDeviceD3D12::WaitForIdle()
	{
		// Already on the RHI thread: the public entry point would queue another sync command
		// and wait on itself.
		WaitForGPUIdleInternal();
	}

	UINT64 RDeviceD3D12::GetCompletedFenceValue() const noexcept
	{
		return (FrameFence ? FrameFence->GetCompletedValue() : 0ull);
	}

	// =========================================================================
	// IRRHIDevice - Frame output
	// =========================================================================

	IRRHITexture* RD3D12DeviceOutput::GetColorTexture() const noexcept
	{
		return ((Device != nullptr) ? Device->GetCurrentBackBuffer() : nullptr);
	}

	void RD3D12DeviceOutput::Present()
	{
		if (Device != nullptr)
		{
			Device->Present(0u);
		}
	}

	UINT64 RDeviceD3D12::GetEditorTextureId(IRRHITexture* InTexture) noexcept
	{
		if (!InTexture)
		{
			return 0ull;
		}
		UINT32 Index = InTexture->GetBindlessSRVIndex();
		if (Index == RHI_INVALID_BINDLESS_INDEX)
		{
			Index = RRHIBindlessManager::GetManagerSingleton()->AcquireIndex(
				InTexture, ERHIBindlessIndexKind::RHI_BINDLESS_INDEX_SRV);
		}
		// Zero means invalid, so the handle is the index plus one. The editor layer is the
		// only consumer; it subtracts the one before reading the bindless slot.
		return ((Index == RHI_INVALID_BINDLESS_INDEX) ? 0ull : (static_cast<UINT64>(Index) + 1ull));
	}

	IRRHITexture* RDeviceD3D12::GetCurrentBackBuffer() const noexcept
	{
		// The recording target, not the live DXGI index: the render thread records ahead of
		// the RHI thread, so the swap chain has not advanced to this frame's buffer yet.
		const UINT32 Index = RecordingBackBufferIndex;
		if (Index < static_cast<UINT32>(BackBuffers.Num()))
		{
			return BackBuffers[Index];
		}
		return nullptr;
	}

	// =========================================================================
	// IRRHIDevice - GPU timestamp queries (Phase P.d)
	// =========================================================================

	BOOL8 RDeviceD3D12::CreateTimestampHeap(UINT32 InCapacity, UINT32 /*InFrameInFlight*/, RRHITimestampHeap** OutHeap) noexcept
	{
		if ((!OutHeap) || (InCapacity == 0u))
		{
			return FALSE;
		}
		*OutHeap = nullptr;
		if ((!Device) || (!CommandQueue))
		{
			return FALSE;
		}

		RRHITimestampHeapD3D12* Heap = new RRHITimestampHeapD3D12();
		Heap->Capacity = InCapacity;

		D3D12_QUERY_HEAP_DESC HeapDescription = {};
		HeapDescription.Type		= D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		HeapDescription.Count		= InCapacity;
		HeapDescription.NodeMask	= 0u;
		if (FAILED(Device->CreateQueryHeap(&HeapDescription, IID_PPV_ARGS(Heap->QueryHeap.ReleaseAndGetAddressOf()))))
		{
			delete Heap;
			return FALSE;
		}

		// Readback sized exactly Capacity * 8B. ResolveQueryData writes the
		// timestamps here from the query heap and the CPU then memcpys from
		// the mapped pointer in ResolveTimestamps.
		const UINT64 ReadbackBytes = static_cast<UINT64>(InCapacity) * sizeof(UINT64);

		D3D12_HEAP_PROPERTIES HeapProperties = {};
		HeapProperties.Type					= D3D12_HEAP_TYPE_READBACK;
		HeapProperties.CPUPageProperty		= D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
		HeapProperties.MemoryPoolPreference	= D3D12_MEMORY_POOL_UNKNOWN;
		HeapProperties.CreationNodeMask		= 0u;
		HeapProperties.VisibleNodeMask		= 0u;

		D3D12_RESOURCE_DESC ReadbackDescription = {};
		ReadbackDescription.Dimension			= D3D12_RESOURCE_DIMENSION_BUFFER;
		ReadbackDescription.Alignment			= 0u;
		ReadbackDescription.Width				= ReadbackBytes;
		ReadbackDescription.Height				= 1u;
		ReadbackDescription.DepthOrArraySize	= 1u;
		ReadbackDescription.MipLevels			= 1u;
		ReadbackDescription.Format				= DXGI_FORMAT_UNKNOWN;
		ReadbackDescription.SampleDesc.Count	= 1u;
		ReadbackDescription.SampleDesc.Quality	= 0u;
		ReadbackDescription.Layout				= D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		ReadbackDescription.Flags				= D3D12_RESOURCE_FLAG_NONE;

		if (FAILED(Device->CreateCommittedResource(
			&HeapProperties,
			D3D12_HEAP_FLAG_NONE,
			&ReadbackDescription,
			D3D12_RESOURCE_STATE_COPY_DEST,
			nullptr,
			IID_PPV_ARGS(Heap->ReadbackBuffer.ReleaseAndGetAddressOf()))))
		{
			delete Heap;
			return FALSE;
		}

		// Timestamp frequency is fixed per device for the queue type; latch it
		// here so GetGPUTicksPerSecond doesn't have to touch the queue later.
		UINT64 Frequency = 0u;
		if (FAILED(CommandQueue->GetTimestampFrequency(&Frequency)))
		{
			Frequency = 0u;
		}
		Heap->TicksPerSecond = Frequency;

		*OutHeap = Heap;
		return TRUE;
	}

	void RDeviceD3D12::DestroyTimestampHeap(RRHITimestampHeap* InHeap) noexcept
	{
		if (!InHeap)
		{
			return;
		}
		// ComPtr members release on dtor.
		delete InHeap;
	}

	void RDeviceD3D12::BeginTimestampFrame(RRHITimestampHeap* /*InHeap*/, UINT32 /*InFrameSlot*/) noexcept
	{
		// D3D12 has no disjoint-style framing; slot tracking lives in the
		// renderer ring above this layer.
	}

	void RDeviceD3D12::EndTimestampFrame(RRHITimestampHeap* /*InHeap*/, UINT32 /*InFrameSlot*/) noexcept
	{
		// No-op for the same reason as BeginTimestampFrame. The GPU-side copy
		// from query heap -> readback is emitted via IRCommandList::ResolveTimestampHeap
		// at the renderer's discretion (typically right before close-and-submit).
	}

	BOOL8 RDeviceD3D12::ResolveTimestamps(RRHITimestampHeap* InHeap, const UINT32 InFrameSlot, UINT32 InBeginSlot, UINT32 InCount, UINT64* OutTicks) noexcept
	{
		RRHITimestampHeapD3D12* Heap = static_cast<RRHITimestampHeapD3D12*>(InHeap);
		if ((!Heap) || (!OutTicks) || (InCount == 0u))
		{
			return FALSE;
		}
		if (!Heap->ReadbackBuffer)
		{
			return FALSE;
		}
		if ((InBeginSlot + InCount) > Heap->Capacity)
		{
			return FALSE;
		}

		// The readback for this slot was filled by that slot's packet. Mapping before it
		// retired reads whatever the previous occupancy left there, so the call is refused and
		// the caller retries; the profiler treats FALSE as "not ready".
		if ((!FrameFence) || (InFrameSlot >= FRAME_IN_FLIGHT) || (FrameFence->GetCompletedValue() < FrameFenceValues[InFrameSlot]))
		{
			return FALSE;
		}

		// Tight read range so the runtime can skip flushing the whole readback.
		// Caller contract: the GPU has retired the frame whose ResolveQueryData
		// populated this slot range before we Map.
		D3D12_RANGE ReadRange = {};
		ReadRange.Begin	= static_cast<SIZE_T>(InBeginSlot) * sizeof(UINT64);
		ReadRange.End	= ReadRange.Begin + static_cast<SIZE_T>(InCount) * sizeof(UINT64);

		void* MappedData = nullptr;
		if (FAILED(Heap->ReadbackBuffer->Map(0u, &ReadRange, &MappedData)))
		{
			return FALSE;
		}
		if (!MappedData)
		{
			Heap->ReadbackBuffer->Unmap(0u, nullptr);
			return FALSE;
		}

		const UINT64* SourceTicks = reinterpret_cast<const UINT64*>(static_cast<const BYTE*>(MappedData) + ReadRange.Begin);
		for (UINT32 Index = 0u; Index < InCount; Index++)
		{
			OutTicks[Index] = SourceTicks[Index];
		}

		// Pass an empty write range so the runtime knows we wrote nothing back.
		D3D12_RANGE EmptyWrite = { 0u, 0u };
		Heap->ReadbackBuffer->Unmap(0u, &EmptyWrite);
		return TRUE;
	}

	UINT64 RDeviceD3D12::GetGPUTicksPerSecond(const RRHITimestampHeap* InHeap) const noexcept
	{
		const RRHITimestampHeapD3D12* Heap = static_cast<const RRHITimestampHeapD3D12*>(InHeap);
		if (!Heap) { return 0u; }
		return Heap->TicksPerSecond;
	}

	// =========================================================================
	// Descriptor / upload allocators
	// =========================================================================

	BOOL32 FDescriptorChunkPool::Initialize(ID3D12Device* InDevice, const D3D12_DESCRIPTOR_HEAP_TYPE InHeapType
		, const UINT32 InChunkSize, const UINT32 InInitialChunkNum)
	{
		Reset();
		if ((!InDevice) || (InChunkSize == 0u))
		{
			return FALSE;
		}
		Device = InDevice;
		HeapType = InHeapType;
		ChunkSize = InChunkSize;
		DescriptorSize = Device->GetDescriptorHandleIncrementSize(HeapType);
		for (UINT32 ChunkIndex = 0u; ChunkIndex < InInitialChunkNum; ChunkIndex++)
		{
			if (AddChunk() == FALSE)
			{
				Reset();
				return FALSE;
			}
		}
		return TRUE;
	}

	BOOL32 FDescriptorChunkPool::AddChunk()
	{
		if ((!Device) || (ChunkSize == 0u))
		{
			return FALSE;
		}
		D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = {};
		HeapDesc.Type           = HeapType;
		HeapDesc.NumDescriptors = ChunkSize;
		HeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> NewHeap;
		if (FAILED(Device->CreateDescriptorHeap(&HeapDesc, IID_PPV_ARGS(NewHeap.ReleaseAndGetAddressOf()))))
		{
			return FALSE;
		}
		Chunks.Add(EMemory::Move(NewHeap));
		ChunkCursors.Add(0u);
		return TRUE;
	}

	BOOL32 FDescriptorChunkPool::Allocate(FDescriptorSlot& OutSlot)
	{
		OutSlot = FDescriptorSlot();
		if (FreeSlots.Num<UINT32>() > 0u)
		{
			const UINT32 FreeIndex = FreeSlots.Num<UINT32>() - 1u;
		OutSlot = FreeSlots[FreeIndex];
		FreeSlots.RemoveAt(FreeIndex);
		AllocatedNum++;
		PeakAllocatedNum = EMath::Max(PeakAllocatedNum, AllocatedNum);
		return TRUE;
		}
		UINT32 ChunkIndex = Chunks.Num<UINT32>();
		for (UINT32 Index = 0u, Num = Chunks.Num<UINT32>(); Index < Num; Index++)
		{
			if (ChunkCursors[Index] < ChunkSize)
			{
				ChunkIndex = Index;
				break;
			}
		}
		if (ChunkIndex >= Chunks.Num<UINT32>())
		{
			if (AddChunk() == FALSE)
			{
				return FALSE;
			}
			ChunkIndex = Chunks.Num<UINT32>() - 1u;
		}
		OutSlot.ChunkIndex = ChunkIndex;
		OutSlot.Offset = ChunkCursors[ChunkIndex];
		ChunkCursors[ChunkIndex]++;
		AllocatedNum++;
		PeakAllocatedNum = EMath::Max(PeakAllocatedNum, AllocatedNum);
		return TRUE;
	}

	void FDescriptorChunkPool::Free(const FDescriptorSlot& InSlot)
	{
		if ((InSlot.ChunkIndex >= Chunks.Num<UINT32>()) || (InSlot.Offset >= ChunkSize))
		{
			return;
		}
		FreeSlots.Add(InSlot);
		if (AllocatedNum > 0u)
		{
			AllocatedNum--;
		}
	}

	D3D12_CPU_DESCRIPTOR_HANDLE FDescriptorChunkPool::Resolve(const FDescriptorSlot& InSlot) const
	{
		if ((InSlot.ChunkIndex >= Chunks.Num<UINT32>()) || (InSlot.Offset >= ChunkSize))
		{
			return D3D12_CPU_DESCRIPTOR_HANDLE{};
		}
		const D3D12_CPU_DESCRIPTOR_HANDLE HeapStart = Chunks[InSlot.ChunkIndex]->GetCPUDescriptorHandleForHeapStart();
		return OffsetCPUHandle(HeapStart, InSlot.Offset, DescriptorSize);
	}

	void FDescriptorChunkPool::Reset()
	{
		Chunks.Empty();
		ChunkCursors.Empty();
		FreeSlots.Empty();
		AllocatedNum = 0u;
		PeakAllocatedNum = 0u;
		Device = nullptr;
		ChunkSize = 0u;
		DescriptorSize = 0u;
	}

	BOOL32 RDeviceD3D12::AllocateRTVSlot(FDescriptorSlot& OutSlot)
	{
		if (RTVPool.Allocate(OutSlot) == FALSE)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: RTV descriptor pool exhausted.")));
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 RDeviceD3D12::AllocateDSVSlot(FDescriptorSlot& OutSlot)
	{
		if (DSVPool.Allocate(OutSlot) == FALSE)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: DSV descriptor pool exhausted.")));
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 RDeviceD3D12::AllocatePersistentSRVUAVSlot(FDescriptorSlot& OutSlot)
	{
		if (PersistentSRVUAVStagingPool.Allocate(OutSlot) == FALSE)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Persistent CBV_SRV_UAV staging pool exhausted.")));
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 RDeviceD3D12::AllocatePersistentSamplerSlot(FDescriptorSlot& OutSlot)
	{
		if (PersistentSamplerStagingPool.Allocate(OutSlot) == FALSE)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D12: Persistent sampler staging pool exhausted.")));
			return FALSE;
		}
		return TRUE;
	}

	void RDeviceD3D12::RetireDescriptor(const EDescriptorRetirePoolType InPool, const FDescriptorSlot& InSlot, const UINT32 InIndex)
	{
		FDescriptorRetireEntry Entry;
		Entry.Pool = InPool;
		Entry.Slot = InSlot;
		Entry.Index = InIndex;
		Entry.RetirePacketCount = GetDeferredRetirePacketCount();
		EScopedLock Lock(RetireMutex);
		DescriptorRetireQueue.Add(Entry);
	}

	void RDeviceD3D12::RetireDescriptorOwner(FDescriptorOwner& InOutOwner)
	{
		if (InOutOwner.RTV.ChunkIndex != RHI_INVALID_DESCRIPTOR_INDEX)
		{
			RetireDescriptor(EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_RTV, InOutOwner.RTV, RHI_INVALID_DESCRIPTOR_INDEX);
			InOutOwner.RTV = FDescriptorSlot();
		}
		if (InOutOwner.DSV.ChunkIndex != RHI_INVALID_DESCRIPTOR_INDEX)
		{
			RetireDescriptor(EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_DSV, InOutOwner.DSV, RHI_INVALID_DESCRIPTOR_INDEX);
			InOutOwner.DSV = FDescriptorSlot();
		}
		if (InOutOwner.SRV.ChunkIndex != RHI_INVALID_DESCRIPTOR_INDEX)
		{
			RetireDescriptor(EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_PERSISTENT_SRV_UAV, InOutOwner.SRV, RHI_INVALID_DESCRIPTOR_INDEX);
			InOutOwner.SRV = FDescriptorSlot();
		}
		if (InOutOwner.UAV.ChunkIndex != RHI_INVALID_DESCRIPTOR_INDEX)
		{
			RetireDescriptor(EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_PERSISTENT_SRV_UAV, InOutOwner.UAV, RHI_INVALID_DESCRIPTOR_INDEX);
			InOutOwner.UAV = FDescriptorSlot();
		}
		if (InOutOwner.Sampler.ChunkIndex != RHI_INVALID_DESCRIPTOR_INDEX)
		{
			RetireDescriptor(EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_PERSISTENT_SAMPLER, InOutOwner.Sampler, RHI_INVALID_DESCRIPTOR_INDEX);
			InOutOwner.Sampler = FDescriptorSlot();
		}
	}

	void RDeviceD3D12::ReleaseRetiredDescriptors()
	{
		// Called on the render thread at the slot lease; the render thread may be pushing a
		// new entry at the same time, so the queue stays under the mutex.
		const UINT64 ExecutedCount = ExecutedPacketCount.Load();
		EScopedLock Lock(RetireMutex);
		// Backwards so removing the visited entry cannot skip the next one.
		for (INT32 Index = static_cast<INT32>(DescriptorRetireQueue.Num<UINT32>()) - 1; Index >= 0; Index--)
		{
			const FDescriptorRetireEntry& Entry = DescriptorRetireQueue[static_cast<UINT32>(Index)];
			if (Entry.RetirePacketCount > ExecutedCount)
			{
				continue;
			}
			ReleaseRetiredDescriptor(Entry);
			DescriptorRetireQueue.RemoveAt(static_cast<UINT32>(Index));
		}
	}

	void RDeviceD3D12::ReleaseRetiredDescriptor(const FDescriptorRetireEntry& InEntry)
	{
		switch (InEntry.Pool)
		{
		case EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_RTV:
		{
			RTVPool.Free(InEntry.Slot);
			break;
		}
		case EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_DSV:
		{
			DSVPool.Free(InEntry.Slot);
			break;
		}
		case EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_PERSISTENT_SRV_UAV:
		{
			PersistentSRVUAVStagingPool.Free(InEntry.Slot);
			break;
		}
		case EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_PERSISTENT_SAMPLER:
		{
			PersistentSamplerStagingPool.Free(InEntry.Slot);
			break;
		}
		case EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_BINDLESS_SRV:
		{
			if ((InEntry.Index >= BindlessSRVBaseIndex) && (InEntry.Index < (BindlessSRVBaseIndex + BindlessSRVCapacity)))
			{
				const UINT32 RelativeSlot = InEntry.Index - BindlessSRVBaseIndex;
				if (RelativeSlot < static_cast<UINT32>(BindlessSRVTable.Num()))
				{
					BindlessSRVTable[RelativeSlot] = nullptr;
					BindlessSRVFreeIndices.Add(RelativeSlot);
				}
			}
			break;
		}
		case EDescriptorRetirePoolType::DESCRIPTOR_RETIRE_POOL_BINDLESS_UAV:
		{
			if ((InEntry.Index >= BindlessUAVBaseIndex) && (InEntry.Index < (BindlessUAVBaseIndex + BindlessUAVCapacity)))
			{
				const UINT32 RelativeSlot = InEntry.Index - BindlessUAVBaseIndex;
				if (RelativeSlot < static_cast<UINT32>(BindlessUAVTable.Num()))
				{
					BindlessUAVTable[RelativeSlot] = nullptr;
					BindlessUAVFreeIndices.Add(RelativeSlot);
				}
			}
			break;
		}
		default:
		{
			break;
		}
		}
	}

	// The panel's view of a chunk pool: capacity is what the chunks it holds can hand out, not a
	// limit, which is why ChunkNum and ChunkSize travel with it.
	static void FillDescriptorPoolStats(RRHIDescriptorPoolStats& OutStats, const FDescriptorChunkPool& InPool)
	{
		OutStats.ChunkNum	= InPool.GetChunkNum();
		OutStats.ChunkSize	= InPool.GetChunkSize();
		OutStats.Capacity	= OutStats.ChunkNum * OutStats.ChunkSize;
		OutStats.FreeNum	= InPool.GetFreeNum();
		OutStats.LiveNum	= InPool.GetAllocatedNum();
		OutStats.PeakNum	= InPool.GetPeakAllocatedNum();
	}

	void RDeviceD3D12::GetDescriptorStats(RRHIDescriptorStats& OutStats) const noexcept
	{
		OutStats = RRHIDescriptorStats{};
		FillDescriptorPoolStats(OutStats.RTV, RTVPool);
		FillDescriptorPoolStats(OutStats.DSV, DSVPool);
		FillDescriptorPoolStats(OutStats.PersistentSRVUAV, PersistentSRVUAVStagingPool);
		FillDescriptorPoolStats(OutStats.PersistentSampler, PersistentSamplerStagingPool);

		// A bindless pool's table only grows: a released slot stays in it as a null entry and
		// waits on the free list, so the table size is the high water a fixed budget covers and
		// the free list is what can still be handed out without growing.
		const UINT32 BindlessSRVFreeNum = BindlessSRVFreeIndices.Num<UINT32>();
		OutStats.BindlessSRV.Capacity	= BindlessSRVCapacity;
		OutStats.BindlessSRV.FreeNum	= BindlessSRVFreeNum;
		OutStats.BindlessSRV.PeakNum	= BindlessSRVTable.Num<UINT32>();
		OutStats.BindlessSRV.LiveNum	= ((BindlessSRVFreeNum <= OutStats.BindlessSRV.PeakNum)
			? (OutStats.BindlessSRV.PeakNum - BindlessSRVFreeNum) : 0u);
		const UINT32 BindlessUAVFreeNum = BindlessUAVFreeIndices.Num<UINT32>();
		OutStats.BindlessUAV.Capacity	= BindlessUAVCapacity;
		OutStats.BindlessUAV.FreeNum	= BindlessUAVFreeNum;
		OutStats.BindlessUAV.PeakNum	= BindlessUAVTable.Num<UINT32>();
		OutStats.BindlessUAV.LiveNum	= ((BindlessUAVFreeNum <= OutStats.BindlessUAV.PeakNum)
			? (OutStats.BindlessUAV.PeakNum - BindlessUAVFreeNum) : 0u);

		// The arena is per recorder, so the row reports the session's per recorder high water.
		// The live cursors are written by the render thread and this query can run on the game
		// thread, so it reports the settled number rather than racing a frame in flight.
		const UINT32 ArenaCapacity = GetSlotSetArenaCapacity();
		const UINT32 ArenaUsedNum = SlotSetArenaHighWater;
		OutStats.SlotSetArena.Capacity	= ArenaCapacity;
		OutStats.SlotSetArena.LiveNum	= ArenaUsedNum;
		OutStats.SlotSetArena.PeakNum	= ArenaUsedNum;
		OutStats.SlotSetArena.FreeNum	= ((ArenaUsedNum < ArenaCapacity) ? (ArenaCapacity - ArenaUsedNum) : 0u);

		OutStats.RetiredOwnerNum = DescriptorRetireQueue.Num<UINT32>();
	}

	UINT32 RDeviceD3D12::GetSlotSetArenaBase(const UINT32 InRecorderIndex) const
	{
		// One arena slice per (frame, recorder). Two frames in flight never write the same
		// descriptors, and two recorders in one frame never hand out the same descriptor.
		const UINT32 RecorderIndex = ((InRecorderIndex < MAX_RECORDERS) ? InRecorderIndex : 0u);
		const UINT32 SliceIndex = (CurrentFrameIndex % FRAME_IN_FLIGHT) * MAX_RECORDERS + RecorderIndex;
		return (SlotSetArenaRegionBase + (SliceIndex * SlotTableStridePerFrame) + SLOT_SET_ARENA_OFFSET);
	}

	UINT32 RDeviceD3D12::GetSlotSetArenaCapacity() const
	{
		return (SlotTableStridePerFrame - SLOT_SET_ARENA_OFFSET);
	}

	UINT32 RDeviceD3D12::GetSlotSetArenaUsed(const UINT32 InRecorderIndex) const
	{
		const UINT32 RecorderIndex = ((InRecorderIndex < MAX_RECORDERS) ? InRecorderIndex : 0u);
		return SlotSetArenaUsed[CurrentFrameIndex % FRAME_IN_FLIGHT][RecorderIndex];
	}

	void RDeviceD3D12::CommitSlotSetArenaUsed(const UINT32 InRecorderIndex, const UINT32 InUsedDescriptorNum)
	{
		const UINT32 RecorderIndex = ((InRecorderIndex < MAX_RECORDERS) ? InRecorderIndex : 0u);
		UINT32& UsedDescriptorNum = SlotSetArenaUsed[CurrentFrameIndex % FRAME_IN_FLIGHT][RecorderIndex];
		// A list commits when it closes, and the lists of one recorder close in record order.
		// The max keeps a late commit of an earlier list from moving the cursor backwards.
		if (InUsedDescriptorNum > UsedDescriptorNum)
		{
			UsedDescriptorNum = InUsedDescriptorNum;
		}
	}

	void RDeviceD3D12::NoteSlotSetArenaUsage(const UINT32 InUsedDescriptorNum) noexcept
	{
		// The arena wraps within a frame, so the number a budget decision needs is the largest
		// slice any single frame asked for, not the position the current frame happens to be at.
		// Called from the render thread, which is the only thread that records into the arena.
		if (InUsedDescriptorNum > SlotSetArenaHighWater)
		{
			SlotSetArenaHighWater = InUsedDescriptorNum;
		}
		WarnDescriptorBudget(PE_TEXT("frame set arena"), InUsedDescriptorNum, GetSlotSetArenaCapacity(), bWarnedSlotSetArena);
	}

	UINT32 RDeviceD3D12::GetSlotSamplerTableBase() const
	{
		return ((CurrentFrameIndex % FRAME_IN_FLIGHT) * SLOT_SAMPLER_STRIDE_PER_FRAME);
	}

	void RDeviceD3D12::WriteNullShaderResourceView(UINT32 InHeapIndex)
	{
		if (!Device || !CBVSRVUAVHeap)
		{
			return;
		}
		// A null view still has to state a viewable format and a dimension; the read result of a
		// null descriptor is zero whatever it says, so the format only has to be a valid one.
		D3D12_SHADER_RESOURCE_VIEW_DESC NullSRVDesc = {};
		NullSRVDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
		NullSRVDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
		NullSRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		NullSRVDesc.Texture2D.MipLevels     = 1u;

		const D3D12_CPU_DESCRIPTOR_HANDLE Slot = OffsetCPUHandle(
			CBVSRVUAVHeap->GetCPUDescriptorHandleForHeapStart(),
			static_cast<INT32>(InHeapIndex),
			static_cast<INT32>(CBVSRVUAVDescriptorSize));
		Device->CreateShaderResourceView(nullptr, &NullSRVDesc, Slot);
	}

	void RDeviceD3D12::WriteNullUnorderedAccessView(UINT32 InHeapIndex)
	{
		if (!Device || !CBVSRVUAVHeap)
		{
			return;
		}
		D3D12_UNORDERED_ACCESS_VIEW_DESC NullUAVDesc = {};
		NullUAVDesc.Format             = DXGI_FORMAT_R8G8B8A8_UNORM;
		NullUAVDesc.ViewDimension      = D3D12_UAV_DIMENSION::D3D12_UAV_DIMENSION_TEXTURE2D;
		NullUAVDesc.Texture2D.MipSlice = 0u;

		const D3D12_CPU_DESCRIPTOR_HANDLE Slot = OffsetCPUHandle(
			CBVSRVUAVHeap->GetCPUDescriptorHandleForHeapStart(),
			static_cast<INT32>(InHeapIndex),
			static_cast<INT32>(CBVSRVUAVDescriptorSize));
		Device->CreateUnorderedAccessView(nullptr, nullptr, &NullUAVDesc, Slot);
	}

	UINT32 RDeviceD3D12::AllocateUploadMemory(UINT64 InSize, UINT64 InAlignment, void** OutCPUAddress, D3D12_GPU_VIRTUAL_ADDRESS* OutGPUAddress)
	{
		const UINT32 SlotIndex = CurrentFrameIndex;
		UINT64& SlotOffset = UploadHeapOffset[SlotIndex];
		const UINT64 AlignedOffset = (SlotOffset + InAlignment - 1u) & ~(InAlignment - 1u);
		if ((AlignedOffset + InSize) > UploadHeapSlotSize)
		{
			return 0u;
		}

		SlotOffset = AlignedOffset + InSize;
		if (UploadHeapHighWater[SlotIndex] < SlotOffset)
		{
			UploadHeapHighWater[SlotIndex] = SlotOffset;
		}
		// The returned offset is absolute in the heap, which is what the copy packets name.
		const UINT64 AbsoluteOffset = (static_cast<UINT64>(SlotIndex) * UploadHeapSlotSize) + AlignedOffset;
		*OutCPUAddress  = static_cast<BYTE*>(UploadHeapBase) + AbsoluteOffset;
		*OutGPUAddress  = UploadHeap->GetGPUVirtualAddress() + AbsoluteOffset;
		return static_cast<UINT32>(AbsoluteOffset);
	}

	// =========================================================================
	// EManagerBase overrides
	// =========================================================================

	void RDeviceD3D12::Initialize()
	{
		// IRRHIDevice::Initialize handles actual init.
		// EManagerBase::Initialize is called by the engine singleton system.
	}

	void RDeviceD3D12::ShutDown()
	{
		Shutdown();
	}

	// =========================================================================
	// Constructor / Destructor
	// =========================================================================

	RDeviceD3D12::RDeviceD3D12()
		: BackBufferCount(2u)
		, BackBufferWidth(0u)
		, BackBufferHeight(0u)
		, BackBufferFormat(RFormatType::FORMAT_R8G8B8A8_UNORM)
		, DepthStencilFormat(RFormatType::FORMAT_R24G8_TYPELESS)
		, bIsWindowed(TRUE)
		, RTVDescriptorSize(0u)
		, CBVSRVUAVDescriptorSize(0u)
		, SamplerDescriptorSize(0u)
		, SlotSetArenaHighWater(0u)
		, bWarnedBindlessSRV(FALSE)
		, bWarnedBindlessUAV(FALSE)
		, bWarnedSlotSetArena(FALSE)
		, SlotSetArenaUsed{}
		, FrameFenceEvent(nullptr)
		, CurrentFrameIndex(0u)
		, FrameInFlightCount(FRAME_IN_FLIGHT)
		, bFrameSlotAcquired(FALSE)
		, bFrameActive(FALSE)
		, RecordingBackBufferIndex(0u)
		, GlobalFenceCounter(0ull)
		, UploadHeapBase(nullptr)
		, UploadHeapSize(0u)
		, UploadHeapSlotSize(0u)
		, bEnableDebugLayer(FALSE)
		, bEnableGPUValidation(FALSE)
		, bInitialized(FALSE)
		, bDeviceLost(FALSE)
	{
		for (UINT32 i = 0u; i < FRAME_IN_FLIGHT; i++)
		{
			FrameFenceValues[i] = 0ull;
			UploadHeapOffset[i] = 0ull;
			UploadHeapHighWater[i] = 0ull;
		}
	}

	RDeviceD3D12::~RDeviceD3D12()
	{
		if (bInitialized)
		{
			Shutdown();
		}
	}

};	// PigeonEngine
