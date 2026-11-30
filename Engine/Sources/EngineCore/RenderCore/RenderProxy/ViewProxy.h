#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <RenderConfig/RenderConfig.h>
#include "BaseSceneProxy.h"
#include <RHI/RHIResources.h>
#include <Renderer/ViewWorkList.h>
#include <Renderer/RenderFilter.h>
#include <Renderer/ViewData/ViewDataTable.h>
#include <PigeonBase/Object/Component/ViewDescription.h>
#include <Shader/ShaderEngineParameters.h>

namespace PigeonEngine
{

	class RScene;
	class EShaderProgram;
	class IRRHIDevice;
	class IRRHITexture;
	class IRCommandList;
	class PCameraComponent;
	class PCaptureComponent;

	/*
	* The view parameters are published into the ViewParams block the shader source declares,
	* by name, and bound at the root the reading program's binding plan reports. The block is
	* shared by every program that declares it, so one instance of this proxy publishes it for
	* the whole frame rather than per material.
	*
	* The proxy owns one complete description and the data table derived from it. A camera, a
	* shadow view and a capture view differ only in the value they publish.
	*/
	class RViewProxy : public RBaseSceneProxy
	{
	public:
		RViewProxy(const PCameraComponent* InComponent);
		// The only entry point of a view's value. Everything the proxy publishes and everything
		// the cull, the pass set and the data table read comes from here.
		void	SetViewDescription(const FRenderViewDescription& InDescription);
	public:
		PE_NODISCARD const FRenderViewDescription&	GetViewDescription() const { return ViewDescription; }
		BOOL32						IsMainRenderView() const;
		// The primitives this view decided to collect. The collection fills it and every pass
		// that consumes the view reads it; a view without a list draws nothing.
		RViewWorkList&			GetVisibleWorkList();
		const RViewWorkList&	GetVisibleWorkList() const;
		// The images, buffers and work lists this view owns. The renderer rebuilds it from the
		// data the view's enabled passes read or write.
		PE_NODISCARD FRenderDataTable&	GetViewDataTable() { return ViewDataTable; }
		// Filter inputs. The kind decides the default collection rules; the masks are read by
		// the central registry and by the passes.
		PE_NODISCARD EViewKindType	GetViewKind() const { return ViewDescription.Kind; }
		PE_NODISCARD UINT64			GetPrimitiveCategoryMask() const { return ViewDescription.PrimitiveCategoryMask; }
		PE_NODISCARD UINT64			GetFilterFlags() const { return ViewDescription.FilterFlags; }
		PE_NODISCARD UINT64			GetEnabledPassMask() const { return ViewDescription.EnabledPassMask; }
		void						SetEnabledPassMask(const UINT64 InMask) { ViewDescription.EnabledPassMask = InMask; }
		// The set this frame actually runs. The description is the author's request; the
		// renderer derives this from it and applies the frame's rules (a capture view never
		// owns the device output, the capture budget), so the requested value stays intact.
		PE_NODISCARD UINT64			GetEffectivePassMask() const { return EffectivePassMask; }
		void						SetEffectivePassMask(const UINT64 InMask) { EffectivePassMask = InMask; }
		void						SetPrimitiveCategoryMask(const UINT64 InMask) { ViewDescription.PrimitiveCategoryMask = InMask; }
		void						SetFilterFlags(const UINT64 InFlags) { ViewDescription.FilterFlags = InFlags; }
		// The faces this view renders. The pass's own state is the default; a view that states
		// a mode overrides it for every pass it runs, which is how a shadow view renders back
		// faces while the pass row itself states front faces for a camera.
		PE_NODISCARD EViewCullModeType	GetCullMode() const { return ViewDescription.CullMode; }
		void							SetCullMode(const EViewCullModeType InMode) { ViewDescription.CullMode = InMode; }
		// Which passes this view participates in. Bit N is ERenderPassType value N. A mask of
		// zero runs no pass: a view states what it renders instead of inheriting everything.
		// The renderer gives a main camera its default mask.
		PE_NODISCARD BOOL32			IsPassEnabled(const FRenderPassDesc& InPassDesc) const;
		// The view data this view hands to its consumer, bit per EViewOutputRoleType.
		PE_NODISCARD UINT32			GetCaptureOutputMask() const { return ViewDescription.CaptureOutputMask; }
		void						SetCaptureOutputMask(const UINT32 InMask) { ViewDescription.CaptureOutputMask = InMask; }
		/*
		* Whether this view records a frame. A camera and a shadow view always do. A capture
		* view renders on request, so its consumer states when it needs an image; the request
		* is consumed once per frame so an idle view costs nothing.
		*/
		void						RequestRender() { bRenderRequested = TRUE; }
		// Consumes the frame's render request and derives the effective pass set. A view that
		// states no set takes the renderer's default (the main camera); every other view keeps
		// what it stated.
		void						BeginFrameRenderRequest(UINT64 InDefaultPassMask = 0ull);
		PE_NODISCARD BOOL32			ShouldRenderThisFrame() const { return bRenderThisFrame; }
		// The component that publishes the capture output to the editor. Render thread only.
		PE_NODISCARD PCaptureComponent*	GetCaptureComponent() const { return CaptureComponent; }
		void						SetCaptureComponent(PCaptureComponent* InComponent) { CaptureComponent = InComponent; }
		// A view data item this view does not own: a shadow view's depth is its parent's atlas
		// tile. FALSE means the table builds the entry itself.
		virtual BOOL32	ResolveExternalViewData(UINT32 InDataKey, IRRHITexture*& OutTexture) const;
		ECameraViewInfo&			GetViewInfo();
		const ECameraViewInfo&		GetViewInfo() const;
		EViewport&					GetRenderViewport();
		const EViewport&			GetRenderViewport() const;
		EViewMatrix&				GetViewMatrix();
		const EViewMatrix&			GetViewMatrix() const;
		EFrustum&					GetViewFrustum();
		const EFrustum&				GetViewFrustum() const;
	public:
		// Drops every primitive the previous frame collected. The collection appends, so a
		// reset before it is what keeps a primitive that stopped being visible from being
		// collected again.
		void	ResetVisibleWorkList();
		// Builds the ViewParams mirrors and buffers from the first program that declares the
		// block. FALSE while no such program was seen: the view is simply not published in
		// that frame, and the next program gets to supply the layout.
		BOOL32	EnsureParameterBlock(IRRHIDevice* InRenderDevice, const EShaderProgram& InProgram);
		// Writes the values and pushes them into the gpu buffers. Early outs while nothing
		// moved, so a still camera costs one flag test per frame.
		void	UpdateRenderResource();
		// Binds the view block at the root the program's plan reports. Must run after the
		// pipeline state is set: switching a root signature voids every root binding.
		void	BindParameters(IRCommandList* InCommandList, const EShaderProgram& InProgram) const;
	protected:
		// Named at construction: the name is the block's identity, so there is no unnamed state
		// for a later edit to leave it in (an unnamed block never initializes, uploads or binds).
		RShaderParameterBlock		ViewParameterBlock{ EName(SHADER_BLOCK_VIEW_PARAMS) };
		FRenderViewDescription		ViewDescription;
		// Recomputed at frame start from the description and the frame's rules.
		UINT64						EffectivePassMask = 0ull;
		// TRUE while a value the block carries has moved since the last publish.
		BOOL32						bParameterValuesDirty;
		BOOL32						bRenderRequested = FALSE;
		BOOL32						bRenderThisFrame = FALSE;
		PCaptureComponent*			CaptureComponent = nullptr;
		RViewWorkList			VisibleWorkList;
		FRenderDataTable				ViewDataTable;
	protected:
		// A subclass that installs its own domain (a shadow view) sets the kind before the
		// first collection.
		void	SetViewKind(const EViewKindType InKind) { ViewDescription.Kind = InKind; }

		RENDER_PROXY_CLASS_BODY(RViewProxy)

	};

};
