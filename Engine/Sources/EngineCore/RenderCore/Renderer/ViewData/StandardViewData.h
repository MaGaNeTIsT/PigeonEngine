#pragma once

#include <RenderCommon.h>
#include <Renderer/ViewData/ViewDataTypes.h>

namespace PigeonEngine
{

	/*
	* The view data every view kind shares. A pass names the ones it reads or writes, and the
	* format lives on the tag: the resource a view allocates and the pipeline state that draws
	* into it then read one value instead of two tables that have to be kept in step.
	*/

	PE_CONSTEXPR_STATIC UINT32 GSceneViewDataDepthBits = 32u;

	struct FSceneDepthStencilTag
	{
		static constexpr const CHAR*	Name	= "SceneDepthStencil";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_UNKNOWN;
	};
	using FSceneDepthStencilId = TRenderDataId<FSceneDepthStencilTag>;

	struct FSceneColorTag
	{
		static constexpr const CHAR*	Name	= "SceneColor";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R16G16B16A16_FLOAT;
	};
	using FSceneColorId = TRenderDataId<FSceneColorTag>;

	// The linear scene colour snapshot a translucent pass samples, because a draw cannot read
	// the colour target it writes.
	struct FSceneColorCopyTag
	{
		static constexpr const CHAR*	Name	= "SceneColorCopy";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R16G16B16A16_FLOAT;
	};
	using FSceneColorCopyId = TRenderDataId<FSceneColorCopyTag>;

	// The display referred colour a capture hands to its consumer.
	struct FSceneColorDisplayTag
	{
		static constexpr const CHAR*	Name	= "SceneColorDisplay";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R8G8B8A8_UNORM;
	};
	using FSceneColorDisplayId = TRenderDataId<FSceneColorDisplayTag>;

	// The device output a view writes: the window's back buffer, or the offscreen target an
	// offscreen renderer owns. Exactly one view owns it, and its resource comes from the
	// renderer rather than from the view.
	struct FDeviceOutputTag
	{
		static constexpr const CHAR*	Name	= "DeviceOutput";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R8G8B8A8_UNORM;
	};
	using FDeviceOutputId = TRenderDataId<FDeviceOutputTag>;

	// Linear view depth, produced from the depth target when something reads it.
	struct FDepthLinearTag
	{
		static constexpr const CHAR*	Name	= "DepthLinear";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R32_FLOAT;
	};
	using FDepthLinearId = TRenderDataId<FDepthLinearTag>;

	struct FGBufferATag
	{
		static constexpr const CHAR*	Name	= "GBufferA";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R16G16B16A16_FLOAT;
	};
	using FGBufferAId = TRenderDataId<FGBufferATag>;

	struct FGBufferBTag
	{
		static constexpr const CHAR*	Name	= "GBufferB";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R16G16B16A16_UNORM;
	};
	using FGBufferBId = TRenderDataId<FGBufferBTag>;

	struct FGBufferCTag
	{
		static constexpr const CHAR*	Name	= "GBufferC";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R8G8B8A8_UNORM;
	};
	using FGBufferCId = TRenderDataId<FGBufferCTag>;

	struct FGBufferDTag
	{
		static constexpr const CHAR*	Name	= "GBufferD";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R16G16B16A16_UINT;
	};
	using FGBufferDId = TRenderDataId<FGBufferDTag>;

	struct FGBufferETag
	{
		static constexpr const CHAR*	Name	= "GBufferE";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R11G11B10_FLOAT;
	};
	using FGBufferEId = TRenderDataId<FGBufferETag>;

	struct FGBufferFTag
	{
		static constexpr const CHAR*	Name	= "GBufferF";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R8_UNORM;
	};
	using FGBufferFId = TRenderDataId<FGBufferFTag>;

	// The directional shadow term: one channel per light, one means fully lit. Cleared to one,
	// which is the identity of the shadow factor.
	struct FDirectionalShadowMaskTag
	{
		static constexpr const CHAR*	Name	= "DirectionalShadowMask";
		static constexpr RFormatType	Format	= RFormatType::FORMAT_R8G8B8A8_UNORM;
	};
	using FDirectionalShadowMaskId = TRenderDataId<FDirectionalShadowMaskTag>;

	// The work items this view decided to collect, after the view's own visibility tests.
	struct FVisibleWorkListTag
	{
		static constexpr const CHAR*	Name	= "VisibleWorkList";
	};
	using FVisibleWorkListId = TRenderDataId<FVisibleWorkListTag>;

	/*
	* The per view light lists. They are view data because a light element carries an address
	* into that view's shadow slot table: the same light sits at different slots in two views,
	* so the bytes cannot be shared. The renderer fills them once per frame; every pass that
	* reads them pulls them through its access list.
	*/
	struct FDirectionalLightListTag
	{
		static constexpr const CHAR*	Name	= "DirectionalLightList";
	};
	using FDirectionalLightListId = TRenderDataId<FDirectionalLightListTag>;

	struct FLocalLightListTag
	{
		static constexpr const CHAR*	Name	= "LocalLightList";
	};
	using FLocalLightListId = TRenderDataId<FLocalLightListTag>;

	/*
	* The images a view hands to its consumer.
	*
	* A capture view states which of these it produces; the renderer allocates the ones the
	* view's passes do not already write (the depth target is an attachment no pass declares)
	* and the dependency closure adds the producer a role needs. A camera states none of them.
	*/
	enum EViewOutputRoleType : UINT8
	{
		VIEW_OUTPUT_ROLE_DEPTH = 0,
		VIEW_OUTPUT_ROLE_DEPTH_LINEAR,
		VIEW_OUTPUT_ROLE_SCENE_COLOR,
		VIEW_OUTPUT_ROLE_SCENE_COLOR_COPY,
		VIEW_OUTPUT_ROLE_SCENE_COLOR_DISPLAY,
		VIEW_OUTPUT_ROLE_COUNT
	};

	// The view data one role names, and the bit the view's output mask uses for it.
	PE_NODISCARD UINT32	GetViewOutputRoleDataKey(EViewOutputRoleType InRole);
	PE_NODISCARD UINT32	GetViewOutputRoleMask(EViewOutputRoleType InRole);

}	// namespace PigeonEngine
