#include <Renderer/ViewData/StandardViewData.h>
#include <Renderer/ViewData/ViewDataRegistry.h>
#include <RenderConfig/RenderConfig.h>
#include <RenderProxy/LightSceneProxy.h>

namespace PigeonEngine
{

	static void RegisterTexture2DData(const CHAR* InPath, const RFormatType InFormat
		, const UINT8 InBindFlags, const UINT32 InDepthBits, const Color4& InClearColor)
	{
		FRenderDataDesc Desc;
		Desc.Path				= InPath;
		Desc.Provider			= EName(GRenderDataProviderTexture2D);
		Desc.Params.Format		= InFormat;
		Desc.Params.BindFlags	= InBindFlags;
		Desc.Params.DepthBits	= InDepthBits;
		Desc.Params.ClearColor	= InClearColor;
		FRenderDataRegistry::RegisterData(Desc);
	}

	static void RegisterStructuredBufferData(const CHAR* InPath, const UINT32 InElementStride, const UINT32 InElementCapacity)
	{
		FRenderDataDesc Desc;
		Desc.Path							= InPath;
		Desc.Provider						= EName(GRenderDataProviderStructuredBuffer);
		Desc.Params.ElementStride			= InElementStride;
		Desc.Params.ElementCapacity			= InElementCapacity;
		Desc.Params.BindFlags				= static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE);
		FRenderDataRegistry::RegisterData(Desc);
	}

	void FRenderDataRegistry::RegisterStandardData()
	{
		const UINT8 ColorBindFlags = static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET | RBindFlagType::BIND_SHADER_RESOURCE);
		const UINT8 DepthBindFlags = static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL | RBindFlagType::BIND_SHADER_RESOURCE);
		const Color4 NoClear(0.f, 0.f, 0.f, 0.f);

		// The depth target states a bit count and no content format, and it takes its stencil
		// flag from the view, so the description fixes neither.
		RegisterTexture2DData(FSceneDepthStencilTag::Name, FSceneDepthStencilTag::Format
			, DepthBindFlags, GSceneViewDataDepthBits, NoClear);

		// Linear scene luminance in cd/m2. The lighting pass adds to it and the final output
		// applies the display transform on the way out, so it stays in the physical range.
		RegisterTexture2DData(FSceneColorTag::Name, FSceneColorTag::Format, ColorBindFlags, 0u, NoClear);
		// The same content as the scene colour, sampled by a translucent pass that writes it.
		RegisterTexture2DData(FSceneColorCopyTag::Name, FSceneColorCopyTag::Format, ColorBindFlags, 0u, NoClear);
		RegisterTexture2DData(FSceneColorDisplayTag::Name, FSceneColorDisplayTag::Format, ColorBindFlags, 0u, NoClear);
		RegisterTexture2DData(FDepthLinearTag::Name, FDepthLinearTag::Format, ColorBindFlags, 0u, NoClear);

		// The device output is the sink the renderer supplies; the view that owns the final
		// output is the only one whose entry resolves to a texture.
		FRenderDataDesc DeviceOutputDesc;
		DeviceOutputDesc.Path				= FDeviceOutputTag::Name;
		DeviceOutputDesc.Provider			= EName(GRenderDataProviderDeviceOutput);
		DeviceOutputDesc.Params.Format		= FDeviceOutputTag::Format;
		DeviceOutputDesc.Params.BindFlags	= ColorBindFlags;
		FRenderDataRegistry::RegisterData(DeviceOutputDesc);

		RegisterTexture2DData(FGBufferATag::Name, FGBufferATag::Format, ColorBindFlags, 0u, NoClear);
		RegisterTexture2DData(FGBufferBTag::Name, FGBufferBTag::Format, ColorBindFlags, 0u, NoClear);
		RegisterTexture2DData(FGBufferCTag::Name, FGBufferCTag::Format, ColorBindFlags, 0u, NoClear);
		RegisterTexture2DData(FGBufferDTag::Name, FGBufferDTag::Format, ColorBindFlags, 0u, NoClear);
		RegisterTexture2DData(FGBufferETag::Name, FGBufferETag::Format, ColorBindFlags, 0u, NoClear);
		RegisterTexture2DData(FGBufferFTag::Name, FGBufferFTag::Format, ColorBindFlags, 0u, NoClear);

		// One is the identity of the shadow term, and D3D12 measures every clear against the
		// value the resource was created with, so the target states it here.
		const Color4 ShadowClear(1.f, 1.f, 1.f, 1.f);
		RegisterTexture2DData(FDirectionalShadowMaskTag::Name, FDirectionalShadowMaskTag::Format
			, ColorBindFlags, 0u, ShadowClear);

		FRenderDataDesc WorkListDesc;
		WorkListDesc.Path		= FVisibleWorkListTag::Name;
		WorkListDesc.Provider	= EName(GRenderDataProviderVisibleWorkList);
		FRenderDataRegistry::RegisterData(WorkListDesc);

		// The light lists the shading passes read. The renderer fills them, the pass only says
		// it reads them, which is what makes the base stage's read a data dependency.
		RegisterStructuredBufferData(FDirectionalLightListTag::Name
			, static_cast<UINT32>(sizeof(EDirectionalLightsGPU)), RCommonSettings::RENDER_DIRECTIONAL_LIGHT_NUM_MAX);
		RegisterStructuredBufferData(FLocalLightListTag::Name
			, static_cast<UINT32>(sizeof(ELocalLightsGPU)), RCommonSettings::RENDER_LOCAL_LIGHT_NUM_MAX);
	}

	UINT32 GetViewOutputRoleDataKey(const EViewOutputRoleType InRole)
	{
		switch (InRole)
		{
		case EViewOutputRoleType::VIEW_OUTPUT_ROLE_DEPTH:
			return FSceneDepthStencilId::GetKey();
		case EViewOutputRoleType::VIEW_OUTPUT_ROLE_DEPTH_LINEAR:
			return FDepthLinearId::GetKey();
		case EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR:
			return FSceneColorId::GetKey();
		case EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR_COPY:
			return FSceneColorCopyId::GetKey();
		case EViewOutputRoleType::VIEW_OUTPUT_ROLE_SCENE_COLOR_DISPLAY:
			return FSceneColorDisplayId::GetKey();
		default:
			return 0u;
		}
	}

	UINT32 GetViewOutputRoleMask(const EViewOutputRoleType InRole)
	{
		return (1u << static_cast<UINT32>(InRole));
	}

}	// namespace PigeonEngine
