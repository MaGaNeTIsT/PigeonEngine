#include "ScenePass.h"
#include "RenderFilter.h"

#include <Renderer/ViewData/StandardViewData.h>
#include <Renderer/ViewData/ViewDataRegistry.h>
#include <Renderer/Water/WaterRenderData.h>
#include <ShaderAsset/ShaderProgram.h>

namespace PigeonEngine
{

	/*
	* The view data every pass of a kind reads and writes, as typed keys.
	*
	* A read says what the pass consumes; the dependency resolver finds the writer. A write
	* says what the pass produces. The depth target a depth pass draws into is not listed: it
	* is supplied by the view that runs the pass (a shadow tile of an atlas, or a capture's own
	* depth target), so the pass does not own the allocation decision.
	*/
	static const FRenderDataAccess GBasePassDataAccesses[] =
	{
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FVisibleWorkListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferAId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferBId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferCId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferDId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferEId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferFId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
	};

	static const FRenderDataAccess GDepthPassDataAccesses[] =
	{
		FRenderDataAccess(FVisibleWorkListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		// The depth this pass draws into is a view data item. A scene view allocates it; a
		// shadow view supplies its parent's atlas tile through the view's external data hook.
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
	};

	static const FRenderDataAccess GForwardPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FDirectionalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FLocalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ)
	};

	static const FRenderDataAccess GSkyPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FVisibleWorkListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferAId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferBId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferCId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferDId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferEId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FGBufferFId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
	};

	static const FRenderDataAccess GLightingPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FGBufferAId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FGBufferBId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FGBufferCId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FGBufferDId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FGBufferEId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FDirectionalShadowMaskId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FDirectionalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FLocalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ)
	};

	static const FRenderDataAccess GFinalOutputPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FDeviceOutputId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
	};

	static const FRenderDataAccess GDirectionalShadowMaskPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FGBufferBId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FDirectionalShadowMaskId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FDirectionalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FLocalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ)
	};

	static const FRenderDataAccess GWaterSurfacePassDataAccesses[] =
	{
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FVisibleWorkListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorCopyId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		// The linear view depth is a separate image from the depth attachment the pass tests
		// against, so the shader can sample it while the depth test runs.
		FRenderDataAccess(FDepthLinearId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE),
		FRenderDataAccess(FDirectionalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FLocalLightListId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		// The water program shades direct light, so it reads the same screen space mask the
		// deferred lighting pass does; the read also makes the mask pass join this view.
		FRenderDataAccess(FDirectionalShadowMaskId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ)
	};

	static const FRenderDataAccess GWaterGroundCaptureDataAccesses[] =
	{
		FRenderDataAccess(FWaterGroundReadyId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE
			, ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
	};

	static const FRenderDataAccess GWaterSimulationDataAccesses[] =
	{
		FRenderDataAccess(FWaterGroundReadyId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ
			, ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
	};

	static const FRenderDataAccess GWaterSDFDataAccesses[] =
	{
		FRenderDataAccess(FWaterGroundReadyId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ
			, ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME)
	};

	static const FRenderDataAccess GSceneColorCopyPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorCopyId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
	};

	static const FRenderDataAccess GDisplayCopyPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneColorId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FSceneColorDisplayId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
	};

	static const FRenderDataAccess GDepthLinearPassDataAccesses[] =
	{
		FRenderDataAccess(FSceneDepthStencilId(), ERenderDataAccessType::RENDER_DATA_ACCESS_READ),
		FRenderDataAccess(FDepthLinearId(), ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE)
	};


	// The filtered work list key of each item pass, filled by RegisterViewData.
	static UINT32 GFilteredWorkListKeys[ERenderPassType::RENDER_PASS_TYPE_COUNT] = {};


	/*
	* The pass table. Every entry states what its pass runs with; the renderer builds its
	* fixed function pipeline states from it and a material pass is assembled per entry that
	* carries bMaterialPass.
	*
	* A pass that states no program name owns no shaders and runs with the state its row
	* describes alone. A pass that names one resolves its pipeline state from that program and
	* the row, so a new full screen pass is one enum value and one row.
	*/
	static const FRenderPassDesc* MakePassTable()
	{
		static const FRenderPassDesc PassTable[ERenderPassType::RENDER_PASS_TYPE_COUNT] =
		{
			// RENDER_PASS_TYPE_BASE - the deferred GBuffer pass of every mesh material.
			{
				ERenderPassType::RENDER_PASS_TYPE_BASE, "BasePass", "BasePass", FALSE, TRUE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_BACK, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_LESS_EQUAL, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, TRUE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				32u, FALSE,
				0u, 0u, 1u,
				RENDER_PRIMITIVE_CATEGORY_SURFACE_MASK, GBasePassDataAccesses, PE_ARRAYSIZE(GBasePassDataAccesses), FALSE
			},
			// RENDER_PASS_TYPE_BASE_GRASS - the grass blade pass: same targets, no culling.
			{
				ERenderPassType::RENDER_PASS_TYPE_BASE_GRASS, "BasePassGrass", "BezierGrass", FALSE, TRUE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_LESS_EQUAL, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, TRUE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				32u, FALSE,
				0u, 0u, 1u,
				ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_GRASS, GBasePassDataAccesses, PE_ARRAYSIZE(GBasePassDataAccesses), FALSE
			},
			// RENDER_PASS_TYPE_BASE_GRASS_WIRE - the grass debugging raster.
			{
				ERenderPassType::RENDER_PASS_TYPE_BASE_GRASS_WIRE, "BasePassGrassWireframe", "BezierGrass", FALSE, TRUE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_WIREFRAME),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_LESS_EQUAL, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, TRUE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				32u, FALSE,
				0u, 0u, 1u,
				ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_GRASS, GBasePassDataAccesses, PE_ARRAYSIZE(GBasePassDataAccesses), FALSE
			},
			// RENDER_PASS_TYPE_DEPTH - depth only. No colour target, and the pipeline state is
			// built from the program, so the row states no vertex stream either.
			{
				ERenderPassType::RENDER_PASS_TYPE_DEPTH, "DepthOnly", "DepthOnly", FALSE, TRUE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_BACK, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_LESS_EQUAL, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, TRUE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				32u, FALSE,
				0u, 0u, 1u,
				RENDER_PRIMITIVE_CATEGORY_SURFACE_MASK, GDepthPassDataAccesses, PE_ARRAYSIZE(GDepthPassDataAccesses), FALSE
			},
			// RENDER_PASS_TYPE_FORWARD - reserved for forward rendered geometry. Only its fixed
			// function state is used today, by the editor and debug primitive paths.
			{
				ERenderPassType::RENDER_PASS_TYPE_FORWARD, "Forward", nullptr, FALSE, FALSE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_BACK, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_LESS_EQUAL, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, TRUE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				32u, FALSE,
				0u, 0u, 1u,
				0ull, GForwardPassDataAccesses, PE_ARRAYSIZE(GForwardPassDataAccesses), FALSE,
				RENDER_PASS_STAGE_FORWARD, 0u
			},
			// RENDER_PASS_TYPE_SKY - the sky, drawn as a full screen quad. No culling: the quad
			// covers the viewport, so there is no winding for it to be right or wrong about, and
			// the vertex stage places it on the far plane so the depth test keeps it behind the
			// geometry. It draws into the base pass's MRT, which is still bound when the sky
			// runs, so it declares the same six targets: the pipeline state a per primitive pass
			// builds has to match the render targets the command list has bound.
			{
				ERenderPassType::RENDER_PASS_TYPE_SKY, "Sky", "Sky", FALSE, FALSE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_LESS_EQUAL, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, TRUE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				32u, FALSE,
				0u, 0u, 1u,
				ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_SKY,
				GSkyPassDataAccesses, PE_ARRAYSIZE(GSkyPassDataAccesses), FALSE,
				RENDER_PASS_STAGE_SKY, 0u
			},
			// RENDER_PASS_TYPE_LIGHTING - full screen additive lighting over the GBuffer.
			// Additive on the colour channel (ONE / ONE), because the pass writes the lighting
			// term on top of the base pass colour the target already holds; the alpha channel
			// keeps its destination value, which is where the scene colour reserves its flags.
			// No culling: the pass is one full screen quad, which has no outside to cull, and
			// its winding follows the vertex factory's clip space mapping rather than anything
			// the pass states - a cull mode here would silently drop the whole pass the day that
			// mapping changes.
			{
				ERenderPassType::RENDER_PASS_TYPE_LIGHTING, "SceneLighting", "SceneLighting", FALSE, FALSE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ONE, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, TRUE),
				RDepthState(RComparisonFunctionType::COMPARISON_ALWAYS, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, FALSE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				0u, FALSE,
				0u, 0u, 1u,
				0ull, GLightingPassDataAccesses, PE_ARRAYSIZE(GLightingPassDataAccesses), FALSE,
				RENDER_PASS_STAGE_LIGHTING, 0u
			},
			// RENDER_PASS_TYPE_FINAL_OUTPUT - full screen blit of the scene colour to the back buffer.
			// No culling for the same reason the lighting pass states none: the blit is one full
			// screen quad, whose winding belongs to the vertex factory rather than to the pass.
			{
				ERenderPassType::RENDER_PASS_TYPE_FINAL_OUTPUT, "FinalOutput", "Copy", FALSE, FALSE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_ALWAYS, RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL, FALSE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				0u, FALSE,
				0u, 0u, 1u,
				0ull, GFinalOutputPassDataAccesses, PE_ARRAYSIZE(GFinalOutputPassDataAccesses), FALSE,
				RENDER_PASS_STAGE_FINAL, 0u
			},
			// RENDER_PASS_TYPE_IMGUI - the editor overlay. Its pipeline state carries the
			// program, so the fixed function slot stays invalid; the renderer describes the
			// depth behaviour and the editor renderer builds the state.
			{
				ERenderPassType::RENDER_PASS_TYPE_IMGUI, "ImGui", "ImGui", FALSE, FALSE,
				RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_BACK, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_SRC_ALPHA, RBlendOptionType::BLEND_INV_SRC_ALPHA, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ONE, RBlendOptionType::BLEND_INV_SRC_ALPHA, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, TRUE),
				RDepthState(RComparisonFunctionType::COMPARISON_ALWAYS, RDepthWriteMaskType::DEPTH_WRITE_MASK_ZERO, FALSE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				0u, FALSE,
				0u, 0u, 1u,
				0ull, nullptr, 0u, FALSE,
				RENDER_PASS_STAGE_OVERLAY, 0u
			},
			// RENDER_PASS_TYPE_GRASS_CONSTRUCT - the grass instance construction compute pass.
			{
				ERenderPassType::RENDER_PASS_TYPE_GRASS_CONSTRUCT, "GrassConstruct", "BezierGrassConstruct",
				TRUE, FALSE, RENDER_PASS_STAGE_MASK_COMPUTE,
				RRasterizerState(), RBlendState(), RDepthState(), RStencilState(),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_UNDEFINED,
				0u, FALSE,
				8u, 8u, 1u,
				0ull, nullptr, 0u, FALSE,
				RENDER_PASS_STAGE_BASE, 0u
			},
			// RENDER_PASS_TYPE_WATER_GROUND_CAPTURE - the world level ground conversion. It reads
			// the capture view's depth and writes each body's ground texture; the pass owns its
			// program, so the row names none.
			{
				ERenderPassType::RENDER_PASS_TYPE_WATER_GROUND_CAPTURE, "WaterGroundCapture", nullptr,
				TRUE, FALSE, RENDER_PASS_STAGE_MASK_COMPUTE,
				RRasterizerState(), RBlendState(), RDepthState(), RStencilState(),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_UNDEFINED,
				0u, FALSE,
				8u, 8u, 1u,
				0ull, GWaterGroundCaptureDataAccesses, PE_ARRAYSIZE(GWaterGroundCaptureDataAccesses), TRUE,
				ERenderPassStageType::RENDER_PASS_STAGE_SIMULATION, 0u
			},
			// RENDER_PASS_TYPE_WATER_SIMULATE - the world level simulation. It reads the ground
			// marker and writes the simulation marker; the per body programs live on the body.
			// It runs after the SDF pass, which reads the previous frame's surface.
			{
				ERenderPassType::RENDER_PASS_TYPE_WATER_SIMULATE, "WaterSimulate", nullptr,
				TRUE, FALSE, RENDER_PASS_STAGE_MASK_COMPUTE,
				RRasterizerState(), RBlendState(), RDepthState(), RStencilState(),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_UNDEFINED,
				0u, FALSE,
				8u, 8u, 1u,
				0ull, GWaterSimulationDataAccesses, PE_ARRAYSIZE(GWaterSimulationDataAccesses), FALSE,
				ERenderPassStageType::RENDER_PASS_STAGE_SIMULATION, 2u
			},
			// RENDER_PASS_TYPE_COLOR_GRADE - the full screen colour grading compute pass.
			{
				ERenderPassType::RENDER_PASS_TYPE_COLOR_GRADE, "ColorGrade", "ColorGrade",
				TRUE, FALSE, RENDER_PASS_STAGE_MASK_COMPUTE,
				RRasterizerState(), RBlendState(), RDepthState(), RStencilState(),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_UNDEFINED,
				0u, FALSE,
				8u, 8u, 1u,
				0ull, nullptr, 0u, FALSE,
				RENDER_PASS_STAGE_BASE, 0u
			},
			// RENDER_PASS_TYPE_DIRECTIONAL_SHADOW_MASK - the directional shadow resolver. One
			// full screen triangle reads the view's depth and normal, walks the cascade slots of
			// every directional light and writes one shadow term per light channel. No depth
			// target, because the pass compares against the atlas in the shader rather than
			// against the view's depth, and no blending: every channel is written.
			{
				ERenderPassType::RENDER_PASS_TYPE_DIRECTIONAL_SHADOW_MASK, PE_TEXT("DirectionalShadowMask"), PE_TEXT("ShadowMask"),
				FALSE, FALSE, RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_ALWAYS, RDepthWriteMaskType::DEPTH_WRITE_MASK_ZERO, FALSE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				0u, FALSE,
				0u, 0u, 1u,
				0ull, GDirectionalShadowMaskPassDataAccesses, PE_ARRAYSIZE(GDirectionalShadowMaskPassDataAccesses), TRUE,
				RENDER_PASS_STAGE_SHADOW_MASK, 0u
			},
			// RENDER_PASS_TYPE_WATER_SURFACE - the transparent water surface. It runs after
			// the scene colour has been lit and writes straight into it: source alpha over
			// inverse source alpha, depth tested against the opaque scene but never written,
			// so overlapping water sorts back to front. The program is a material program, so
			// the fixed function slot stays invalid and the surface proxy supplies the state.
			{
				ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE, PE_TEXT("WaterSurface"), PE_TEXT("WaterSurface"),
				FALSE, TRUE, RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_SRC_ALPHA, RBlendOptionType::BLEND_INV_SRC_ALPHA, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ONE, RBlendOptionType::BLEND_INV_SRC_ALPHA, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, TRUE),
				RDepthState(RComparisonFunctionType::COMPARISON_LESS_EQUAL, RDepthWriteMaskType::DEPTH_WRITE_MASK_ZERO, TRUE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				32u, FALSE,
				0u, 0u, 1u,
				ERenderPrimitiveCategoryType::RENDER_PRIMITIVE_CATEGORY_WATER,
				GWaterSurfacePassDataAccesses, PE_ARRAYSIZE(GWaterSurfacePassDataAccesses), FALSE,
				RENDER_PASS_STAGE_TRANSLUCENT, 0u
			},
			// RENDER_PASS_TYPE_SCENE_COLOR_COPY - the linear scene colour copy a translucent
			// material samples for refraction. One full screen triangle, no depth, no blending:
			// every channel of the copy target is written exactly as the scene colour target
			// holds it, before the display transform.
			{
				ERenderPassType::RENDER_PASS_TYPE_SCENE_COLOR_COPY, PE_TEXT("SceneColorCopy"), PE_TEXT("SceneColorCopy"),
				FALSE, FALSE, RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_ALWAYS, RDepthWriteMaskType::DEPTH_WRITE_MASK_ZERO, FALSE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				0u, FALSE,
				0u, 0u, 1u,
				0ull, GSceneColorCopyPassDataAccesses, PE_ARRAYSIZE(GSceneColorCopyPassDataAccesses), TRUE,
				RENDER_PASS_STAGE_SCENE_COLOR_COPY, 0u
			},
			// RENDER_PASS_TYPE_DISPLAY_COPY - the display referred copy a capture view hands to
			// its consumer. It reads the view's scene colour and applies that view's exposure,
			// tone map and transfer function, which is the final output's transform written into
			// a view target instead of the device's.
			{
				ERenderPassType::RENDER_PASS_TYPE_DISPLAY_COPY, PE_TEXT("DisplayCopy"), PE_TEXT("Copy"),
				FALSE, FALSE, RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_ALWAYS, RDepthWriteMaskType::DEPTH_WRITE_MASK_ZERO, FALSE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				0u, FALSE,
				0u, 0u, 1u,
				0ull, GDisplayCopyPassDataAccesses, PE_ARRAYSIZE(GDisplayCopyPassDataAccesses), TRUE,
				RENDER_PASS_STAGE_FINAL, 0u
			},
			// RENDER_PASS_TYPE_DEPTH_LINEAR - the linear view depth a capture hands out. One full
			// screen triangle reads the view's depth and writes the distance along the view axis.
			// No blending: every pixel is overwritten with the reconstructed value.
			{
				ERenderPassType::RENDER_PASS_TYPE_DEPTH_LINEAR, PE_TEXT("DepthLinear"), PE_TEXT("DepthLinear"),
				FALSE, FALSE, RENDER_PASS_STAGE_MASK_GRAPHICS,
				RRasterizerState(RCullModeType::CULL_NONE, RFillModeType::FILL_SOLID),
				RBlendState(RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RBlendOptionType::BLEND_ZERO, RBlendOptionType::BLEND_ONE, RBlendOperationType::BLEND_OP_ADD,
					RColorWriteMaskType::COLOR_WRITE_MASK_ALL, FALSE),
				RDepthState(RComparisonFunctionType::COMPARISON_ALWAYS, RDepthWriteMaskType::DEPTH_WRITE_MASK_ZERO, FALSE),
				RStencilState(0xffu, 0xffu,
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP),
					RStencilStateType(RComparisonFunctionType::COMPARISON_ALWAYS, RStencilOperationType::STENCIL_OP_KEEP), FALSE),
				RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST,
				0u, FALSE,
				0u, 0u, 1u,
			0ull, GDepthLinearPassDataAccesses, PE_ARRAYSIZE(GDepthLinearPassDataAccesses), TRUE,
			RENDER_PASS_STAGE_DEPTH_LINEAR, 0u
		},
		// RENDER_PASS_TYPE_WATER_SDF - the water body's own signed distance field. It runs
		// between the ground conversion (which wrote the ground image) and the simulation, and
		// reads the previous frame's height image; the per body programs live on the body.
		{
			ERenderPassType::RENDER_PASS_TYPE_WATER_SDF, PE_TEXT("WaterSDF"), nullptr,
			TRUE, FALSE, RENDER_PASS_STAGE_MASK_COMPUTE,
			RRasterizerState(), RBlendState(), RDepthState(), RStencilState(),
			RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_UNDEFINED,
			0u, FALSE,
			8u, 8u, 1u,
			0ull, GWaterSDFDataAccesses, PE_ARRAYSIZE(GWaterSDFDataAccesses), FALSE,
			ERenderPassStageType::RENDER_PASS_STAGE_SIMULATION, 1u
		},
	};

		return PassTable;
	}

	UINT32 FRenderPassRegistry::GetPassNum()
	{
		return static_cast<UINT32>(ERenderPassType::RENDER_PASS_TYPE_COUNT);
	}

	const CHAR* GetRenderPassStageName(const ERenderPassStageType InStage)
	{
		switch (InStage)
		{
		case ERenderPassStageType::RENDER_PASS_STAGE_SHADOW:
			return PE_TEXT("Shadow");
		case ERenderPassStageType::RENDER_PASS_STAGE_BASE:
			return PE_TEXT("Base");
		case ERenderPassStageType::RENDER_PASS_STAGE_DEPTH_LINEAR:
			return PE_TEXT("DepthLinear");
		case ERenderPassStageType::RENDER_PASS_STAGE_SKY:
			return PE_TEXT("Sky");
		case ERenderPassStageType::RENDER_PASS_STAGE_SHADOW_MASK:
			return PE_TEXT("ShadowMask");
		case ERenderPassStageType::RENDER_PASS_STAGE_LIGHTING:
			return PE_TEXT("Lighting");
		case ERenderPassStageType::RENDER_PASS_STAGE_FORWARD:
			return PE_TEXT("Forward");
		case ERenderPassStageType::RENDER_PASS_STAGE_SCENE_COLOR_COPY:
			return PE_TEXT("SceneColorCopy");
		case ERenderPassStageType::RENDER_PASS_STAGE_SIMULATION:
			return PE_TEXT("Simulation");
		case ERenderPassStageType::RENDER_PASS_STAGE_TRANSLUCENT:
			return PE_TEXT("Translucent");
		case ERenderPassStageType::RENDER_PASS_STAGE_FINAL:
			return PE_TEXT("Final");
		case ERenderPassStageType::RENDER_PASS_STAGE_OVERLAY:
			return PE_TEXT("Overlay");
		default:
			return PE_TEXT("Stage");
		}
	}

	const FRenderPassDesc& FRenderPassRegistry::GetDesc(const ERenderPassType InType)
	{
		const FRenderPassDesc* Table = GetTable();
		const UINT32 Index = static_cast<UINT32>(InType);
		if (Index >= GetPassNum())
		{
			// Only reachable with a value cast in from outside the enum. Answering with the
			// first entry keeps a caller's bind from reading past the table.
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("Render pass type is out of range."));
			return Table[0u];
		}
		return Table[Index];
	}

	const EName& FRenderPassRegistry::GetPassNameId(const FRenderPassDesc& InPassDesc)
	{
		// One interned name per pass row, built on first use. The table is process wide and
		// immutable after construction, so the array is stable for the session; the function
		// local static is what makes the one-time fill safe against a caller on another thread.
		static EName PassNameIds[ERenderPassType::RENDER_PASS_TYPE_COUNT];
		static const BOOL32 bNamesBuilt = []() -> BOOL32
		{
			const FRenderPassDesc* Table = GetTable();
			for (UINT32 Index = 0u, Num = GetPassNum(); Index < Num; Index++)
			{
				if (Table[Index].PassName != nullptr)
				{
					PassNameIds[Index] = EName(Table[Index].PassName);
				}
			}
			return TRUE;
		}();
		(void)bNamesBuilt;

		const UINT32 Index = static_cast<UINT32>(InPassDesc.Type);
		return ((Index < GetPassNum()) ? PassNameIds[Index] : PassNameIds[0u]);
	}

	UINT32 FRenderPassRegistry::GetFilteredWorkListKey(const ERenderPassType InType)
	{
		const UINT32 Index = static_cast<UINT32>(InType);
		return ((Index < GetPassNum()) ? GFilteredWorkListKeys[Index] : 0u);
	}

	void FRenderPassRegistry::RegisterViewData()
	{
		static BOOL32 bRegistered = FALSE;
		if (bRegistered != FALSE)
		{
			return;
		}
		bRegistered = TRUE;

		// Registered before anything can hold a pointer to a description: the registry stores
		// the path pointer, so the storage lives here for the session.
		static EString FilteredWorkListPaths[ERenderPassType::RENDER_PASS_TYPE_COUNT];
		const FRenderPassDesc* Table = GetTable();
		const UINT32 VisibleWorkListKey = FVisibleWorkListId::GetKey();
		for (UINT32 Index = 0u, Num = GetPassNum(); Index < Num; Index++)
		{
			const FRenderPassDesc& PassDescription = Table[Index];
			if (PassDescription.PassName == nullptr)
			{
				continue;
			}
			BOOL32 bReadsVisibleWorkList = FALSE;
			for (UINT32 AccessIndex = 0u; AccessIndex < PassDescription.DataAccessNum; AccessIndex++)
			{
				const FRenderDataAccess& Access = PassDescription.DataAccesses[AccessIndex];
				if ((Access.Scope == ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
					&& (Access.Access == ERenderDataAccessType::RENDER_DATA_ACCESS_READ)
					&& (Access.DataKey == VisibleWorkListKey))
				{
					bReadsVisibleWorkList = TRUE;
					break;
				}
			}
			if (bReadsVisibleWorkList == FALSE)
			{
				continue;
			}

			FilteredWorkListPaths[Index] = EString(PassDescription.PassName) + EString(PE_TEXT("/FilteredWorkList"));
			FRenderDataDesc FilteredDescription;
			FilteredDescription.Path						= *FilteredWorkListPaths[Index];
			FilteredDescription.Provider					= EName(GRenderDataProviderFilteredWorkList);
			FilteredDescription.Params.OwnerPassType		= Index;
			FilteredDescription.Params.PrimitiveCategoryMask = PassDescription.PrimitiveCategoryMask;
			FRenderDataRegistry::RegisterData(FilteredDescription);
			GFilteredWorkListKeys[Index] = MakeRenderDataKey(FilteredDescription.Path);
		}
	}

	const FRenderPassDesc* FRenderPassRegistry::FindDescByPassName(const EName& InPassName)
	{
		const FRenderPassDesc* Table = GetTable();
		for (UINT32 Index = 0u, Num = GetPassNum(); Index < Num; Index++)
		{
			if ((Table[Index].PassName != nullptr) && (EName(Table[Index].PassName) == InPassName))
			{
				return &(Table[Index]);
			}
		}
		return nullptr;
	}

	void FRenderPassRegistry::FillPipelineStateDesc(const FRenderPassDesc& InPassDesc, const EShaderProgram* InProgram, RGraphicsPipelineStateDesc& OutDesc)
	{
		OutDesc.Program				= InProgram;
		// A pass that states a vertex only stage mask draws without a pixel shader, which is how
		// the shadow pass skips that stage. A material trait can clear the pixel bit further down
		// (see the pass slot build), so the mask travels with the desc rather than being assumed.
		OutDesc.StageMask			= ((InPassDesc.StageMask != 0u) ? InPassDesc.StageMask : RGraphicsPipelineStateDesc::STAGE_MASK_GRAPHICS);
		OutDesc.Rasterizer			= InPassDesc.Rasterizer;
		OutDesc.Blend				= InPassDesc.Blend;
		OutDesc.Depth				= InPassDesc.Depth;
		OutDesc.Stencil				= InPassDesc.Stencil;
		OutDesc.Topology			= InPassDesc.Topology;
		OutDesc.DepthBits			= InPassDesc.DepthBits;
		OutDesc.HasStencil			= InPassDesc.HasStencil;

		// The render target formats are the declared writes, in declaration order: the format
		// lives on the view data tag, so the pipeline state and the targets the pass draws into
		// cannot disagree about it. The depth write is an attachment and states no MRT slot.
		const UINT32 DepthKey = FSceneDepthStencilId::GetKey();
		OutDesc.RenderTargetCount = 0u;
		for (UINT32 AccessIndex = 0u; AccessIndex < InPassDesc.DataAccessNum; AccessIndex++)
		{
			const FRenderDataAccess& Access = InPassDesc.DataAccesses[AccessIndex];
			if ((Access.Scope != ERenderDataScopeType::RENDER_DATA_SCOPE_VIEW)
				|| (Access.Access != ERenderDataAccessType::RENDER_DATA_ACCESS_WRITE) || (Access.DataKey == DepthKey))
			{
				continue;
			}
			const UINT32 DescIndex = FRenderDataRegistry::FindIndexByKey(Access.DataKey);
			if ((DescIndex == GRenderDataInvalidIndex) || (OutDesc.RenderTargetCount >= RHI_MAX_RENDER_TARGETS))
			{
				continue;
			}
			OutDesc.RenderTargetFormats[OutDesc.RenderTargetCount] = FRenderDataRegistry::GetDesc(DescIndex).Params.Format;
			OutDesc.RenderTargetCount++;
		}
	}

	const FRenderPassDesc* FRenderPassRegistry::GetTable()
	{
		return MakePassTable();
	}

} // namespace PigeonEngine
