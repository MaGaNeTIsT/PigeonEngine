#pragma once

#include <CoreMinimal.h>
#include "PrimitiveSceneProxy.h"
#include <Renderer/Water/WaterBody.h>
#include <Renderer/Water/WaterSurfaceGeometry.h>
#include <Shader/ShaderEngineParameters.h>

namespace PigeonEngine
{

	/*
	* One water body: a collectable work item whose surface pass reads the simulation state
	* from the same RWaterBody that owns it.
	*/
	class RWaterBodySceneProxy final : public RPrimitiveSceneProxy
	{
	public:
		virtual BOOL32	IsRenderValid() const override;
		virtual BOOL32	GetWorldBound(Vector3& OutMin, Vector3& OutMax) const override;
		virtual void	ApplyAssets(const FPrimitiveRenderAssetReport& InAssets) override;
		virtual void	ApplyRuntimePayload(const FPrimitiveRenderSnapshot& InSnapshot) override;
		virtual void	OnAddedToRenderScene(RScene& InScene) override;
		virtual void	OnRemovedFromRenderScene(RScene& InScene) override;
		virtual void	PreparePassItems(const FPassViewContext& InContext, const EShaderInstance* InViewShaderInstanceOverride
			, TArray<FPassItem>& OutItems) override;
		virtual void	RecordPassItem(FPassViewContext& InContext, const FPassItem& InItem) const override;

	protected:
		virtual UINT32	GetDrawGroupNum() const override;
		virtual BOOL32	GetDrawGroup(const UINT32 InGroupIndex, UINT32& OutSlotIndex, UINT32& OutIndexCount, UINT32& OutStartIndex) const override;
		virtual BOOL32	ResolveGeometryBinding(FPrimitivePassData& InOutData) const override;
		virtual BOOL32	BindGeometry(IRCommandList* InCommandList, const FPrimitivePassData& InData) const override;
		virtual BOOL32	BindPassResources(IRCommandList* InCommandList, const FPassViewContext& InContext
			, const FPrimitivePassData& InData) const override;
		virtual BOOL32	DrawGeometry(IRCommandList* InCommandList, const FPrimitivePassData& InData
			, const UINT32 InIndexCount, const UINT32 InStartIndex) const override;

	public:
		PE_NODISCARD BOOL32	IsEnabled() const;
		PE_NODISCARD const FWaterBodyBound&	GetBound() const { return Bound; }
		PE_NODISCARD RWaterBody&			GetBody() { return Body; }
		PE_NODISCARD const RWaterBody&		GetBody() const { return Body; }

	private:
		void	UpdateBound();
		void	EnsureSurfaceGeometry() const;

	private:
		RWaterBody				Body;
		mutable RWaterSurfaceGeometry	Geometry;
		FWaterBodyBound			Bound;
		// The runtime values the body owns and the optics the material instance owns are two
		// blocks: only the second one inherits from the instance's parameter set.
		mutable RShaderParameterBlock	WaterRuntimeParameters{ EName(GWaterRuntimeParamBlock) };
		mutable RShaderParameterBlock	WaterShaderParameters{ EName(GWaterShaderParamBlock) };
		mutable BOOL32			bWaterResourcesBound = FALSE;

		RENDER_PROXY_CLASS_BODY(RWaterBodySceneProxy)

	};

}	// namespace PigeonEngine
