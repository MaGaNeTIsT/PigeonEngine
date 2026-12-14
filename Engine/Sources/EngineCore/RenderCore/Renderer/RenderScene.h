#pragma once

#include <CoreMinimal.h>
#include <Base/RegisterBase.h>
#include "RenderInterface.h"
#include <RenderOctree.h>
#include <Renderer/World/WorldRenderManager.h>
#include <Renderer/Water/WaterSimulationSystem.h>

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
	class RViewProxy;
	class RSkyLightSceneProxy;
	class RDirectionalLightSceneProxy;
	class RLocalLightSceneProxy;
	class RStaticMeshSceneProxy;
	class RSkeletalMeshSceneProxy;
	class RBezierGrassSceneProxy;

	class RCommand final
	{
	public:
		template<typename _TFunctionType>
		void EnqueueCommand(_TFunctionType InFunction)
		{
			RawCommands.AddRegisterFunction<_TFunctionType>(InFunction);
		}
		void DoCommands()
		{
			RawCommands.DoRegister();
		}
		void EmptyQueue()
		{
			RawCommands.ClearRegister();
		}
	private:
		ERegisterBase<EVoidFunctionType>	RawCommands;
	public:
		RCommand() {}
		RCommand(const RCommand&) = delete;
		~RCommand() {}
		RCommand& operator=(const RCommand&) = delete;
	};

	template<typename _TProxyType>
	struct RSceneProxyMapping
	{
		RSceneProxyMapping() = default;
		RSceneProxyMapping(const RSceneProxyMapping&) = delete;
		RSceneProxyMapping& operator=(const RSceneProxyMapping&) = delete;

		/// <summary>
		/// Add scene proxy into mappings
		/// </summary>
		/// <param name="InSceneProxy">The scene proxy that needs to adding into mappings</param>
		/// <returns>If mappings already contains this scene proxy</returns>
		BOOL32 AddSceneProxy(_TProxyType* InSceneProxy)
		{
			if (!InSceneProxy)
			{
				return FALSE;
			}
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Check scene proxy mapping and array length failed."), (SceneProxyMapping.Num() == SceneProxies.Num()));
			const ObjectIdentityType& PrimitiveID = InSceneProxy->GetUniqueID();
			if (SceneProxyMapping.ContainsKey(PrimitiveID))
			{
				return FALSE;
			}
			SceneProxyMapping.Add(PrimitiveID, SceneProxies.Num<UINT32>());
			SceneProxies.Add(InSceneProxy);
			return TRUE;
		}

		/// <summary>
		/// Remove scene proxy from mappings(This operation will NOT delete the memory that scene proxy pointer pointed to)
		/// </summary>
		/// <param name="InSceneProxy">The scene proxy that needs to removing from mappings</param>
		/// <returns>If mappings removes scene proxy success</returns>
		BOOL32 RemoveSceneProxy(_TProxyType* InSceneProxy)
		{
			if ((!InSceneProxy) || (SceneProxies.Num() == 0))
			{
				return FALSE;
			}
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Check primitive mapping and array length failed."), (SceneProxyMapping.Num() == SceneProxies.Num()));
			const ObjectIdentityType& PrimitiveID = InSceneProxy->GetUniqueID();
			UINT32 PrimitiveIndex = (UINT32)(-1);
			if (!(SceneProxyMapping.FindValue(PrimitiveID, PrimitiveIndex)))
			{
				return FALSE;
			}
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Check primitive index failed."), (PrimitiveIndex < SceneProxies.Num<UINT32>()));
			if (const UINT32 LastIndex = SceneProxies.Num<UINT32>() - 1u; PrimitiveIndex != LastIndex)
			{
				_TProxyType* TempPrimitiveProxy = SceneProxies[LastIndex];
				SceneProxies[LastIndex] = SceneProxies[PrimitiveIndex];
				SceneProxies[PrimitiveIndex] = TempPrimitiveProxy;
				SceneProxyMapping[TempPrimitiveProxy->GetUniqueID()] = PrimitiveIndex;
			}
			SceneProxyMapping.Remove(PrimitiveID);
			SceneProxies.Pop();
			return TRUE;
		}
		UINT32 GetSceneProxyCount() const
		{
			PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Check primitive mapping and array length failed."), (SceneProxyMapping.Num() == SceneProxies.Num()));
			return (SceneProxies.Num<UINT32>());
		}

		TMap<ObjectIdentityType, UINT32>	SceneProxyMapping;
		TArray<_TProxyType*>				SceneProxies;
	};

	class RScene : public EObjectBase, public RSceneInterface
	{
	public:
		void			Init();
		void			Uninit();
		virtual void	ClearAll() override;
		virtual void	UnbindErrorCheck() override;
	public:
		virtual void	AddCamera(PCameraComponent* InComponent) override;
		virtual void	RemoveCamera(PCameraComponent* InComponent) override;
		virtual void	UpdateCamera(PCameraComponent* InComponent) override;

		virtual void	AddCaptureView(PCaptureComponent* InComponent) override;
		virtual void	RemoveCaptureView(PCaptureComponent* InComponent) override;
		virtual void	UpdateCaptureView(PCaptureComponent* InComponent) override;

		virtual void	AddSkyLight(PSkyLightComponent* InComponent) override;
		virtual void	RemoveSkyLight(PSkyLightComponent* InComponent) override;
		virtual void	UpdateSkyLight(PSkyLightComponent* InComponent) override;

		virtual void	AddDirectionalLight(PDirectionalLightComponent* InComponent) override;
		virtual void	RemoveDirectionalLight(PDirectionalLightComponent* InComponent) override;
		virtual void	UpdateDirectionalLight(PDirectionalLightComponent* InComponent) override;

		virtual void	AddLocalLight(PLocalLightComponent* InComponent) override;
		virtual void	RemoveLocalLight(PLocalLightComponent* InComponent) override;
		virtual void	UpdateLocalLight(PLocalLightComponent* InComponent) override;

		virtual void	AddStaticMesh(PStaticMeshComponent* InComponent) override;
		virtual void	RemoveStaticMesh(PStaticMeshComponent* InComponent) override;
		virtual void	UpdateStaticMesh(PStaticMeshComponent* InComponent) override;

		virtual void	AddSkeletalMesh(PSkeletalMeshComponent* InComponent) override;
		virtual void	RemoveSkeletalMesh(PSkeletalMeshComponent* InComponent) override;
		virtual void	UpdateSkeletalMesh(PSkeletalMeshComponent* InComponent) override;

		virtual void	AddBezierGrass(PBezierGrassComponent* InComponent) override;
		virtual void	RemoveBezierGrass(PBezierGrassComponent* InComponent) override;
		virtual void	UpdateBezierGrass(PBezierGrassComponent* InComponent) override;

		virtual void	AddPrimitive(PPrimitiveComponent* InComponent) override;
		virtual void	UpdatePrimitive(PPrimitiveComponent* InComponent) override;
		virtual void	RemovePrimitive(PPrimitiveComponent* InComponent) override;
		virtual void	SetWaterEnabled(BOOL32 InIsEnabled) override;
		virtual void	SetWaterDrawPausedOutput(BOOL32 InIsEnabled) override;
	public:
		// The generic primitive path. A primitive is registered by the identity its snapshot
		// carries, built on the render thread from that snapshot, and found by the same
		// identity for its later updates and its removal. The typed entry points above still
		// exist and forward onto these three; new primitive kinds use them directly.
		PE_NODISCARD RPrimitiveSceneProxy*	FindPrimitiveProxy(const ObjectIdentityType& InIdentity) const;
		PE_NODISCARD const TArray<RPrimitiveSceneProxy*>&	GetPrimitives() const;
	protected:
		void	AddPrimitive_RenderThread(RPrimitiveSceneProxy* InSceneProxy);
		void	RemovePrimitive_RenderThread(RPrimitiveSceneProxy* InSceneProxy);
	public:
		// GameThread-side enqueue helpers - write into the back slot.
		// Templated so callers do not need to know about the slot index.
		template<typename _TFunctionType>
		void EnqueueAddCommand(_TFunctionType InFunction)
		{
			RenderAddCommands[BackSlotIndex].EnqueueCommand(InFunction);
		}
		template<typename _TFunctionType>
		void EnqueueRemoveCommand(_TFunctionType InFunction)
		{
			RenderRemoveCommands[BackSlotIndex].EnqueueCommand(InFunction);
		}
		template<typename _TFunctionType>
		void EnqueueUpdateCommand(_TFunctionType InFunction)
		{
			RenderUpdateCommands[BackSlotIndex].EnqueueCommand(InFunction);
		}

		// RenderThread-side accessors - drain the front slot.
		RCommand&		GetAddCommandsForRender();
		const RCommand&	GetAddCommandsForRender() const;
		RCommand&		GetRemoveCommandsForRender();
		const RCommand&	GetRemoveCommandsForRender() const;
		RCommand&		GetUpdateCommandsForRender();
		const RCommand&	GetUpdateCommandsForRender() const;

		// Main-thread frame boundary: must be called between RenderThread
		// finishing the previous frame and GameThread emitting the next.
		void			SwapCommandSlots();

		ROctree&		GetSceneOctree();
		const ROctree&	GetSceneOctree() const;

		RSceneProxyMapping<RViewProxy>&							GetViewProxies();
		const RSceneProxyMapping<RViewProxy>&					GetViewProxies() const;
		// The world level pass registry and feature set. RenderThread only.
		PE_NODISCARD RWorldRenderManager&						GetWorldRenderManager() { return WorldRenderManager; }
		PE_NODISCARD const RWorldRenderManager&					GetWorldRenderManager() const { return WorldRenderManager; }
		// The world level water manager: body and modifier registries plus the bound
		// association. RenderThread only.
		PE_NODISCARD RWaterSimulationSystem&					GetWaterSimulationSystem() { return WaterSimulationSystem; }
		PE_NODISCARD const RWaterSimulationSystem&				GetWaterSimulationSystem() const { return WaterSimulationSystem; }
		RSceneProxyMapping<RSkyLightSceneProxy>&				GetSkyLightProxies();
		const RSceneProxyMapping<RSkyLightSceneProxy>&			GetSkyLightProxies() const;
		RSceneProxyMapping<RDirectionalLightSceneProxy>&		GetDirectionalLightSceneProxies();
		const RSceneProxyMapping<RDirectionalLightSceneProxy>&	GetDirectionalLightSceneProxies() const;
		RSceneProxyMapping<RLocalLightSceneProxy>&				GetLocalLightSceneProxies();
		const RSceneProxyMapping<RLocalLightSceneProxy>&		GetLocalLightSceneProxies() const;
		RSceneProxyMapping<RBezierGrassSceneProxy>&				GetBezierGrassSceneProxies();
		const RSceneProxyMapping<RBezierGrassSceneProxy>&		GetBezierGrassSceneProxies() const;
	protected:
		void	AddOrRemoveCamera_RenderThread(RViewProxy* InSceneProxy, BOOL32 InIsAdd);
		void	AddOrRemoveSkyLight_RenderThread(RSkyLightSceneProxy* InSceneProxy, BOOL32 InIsAdd);
		void	AddOrRemoveDirectionalLight_RenderThread(RDirectionalLightSceneProxy* InSceneProxy, BOOL32 InIsAdd);
		void	AddOrRemoveLocalLight_RenderThread(RLocalLightSceneProxy* InSceneProxy, BOOL32 InIsAdd);
		void	AddOrRemoveBezierGrass_RenderThread(RBezierGrassSceneProxy* InSceneProxy, BOOL32 InIsAdd);
	protected:
		ROctree		RenderSceneOctree;
	protected:
		// Every registered primitive, by the identity its snapshot carried, plus the list the
		// renderer walks. A proxy is built and deleted on the render thread, so neither of these
		// is ever touched from the game thread.
		TMap<ObjectIdentityType, RPrimitiveSceneProxy*>	PrimitiveProxyMapping;
		TArray<RPrimitiveSceneProxy*>					Primitives;
	protected:
		RSceneProxyMapping<RViewProxy>					ViewProxies;
		RWorldRenderManager								WorldRenderManager;
		RWaterSimulationSystem							WaterSimulationSystem;
		RSceneProxyMapping<RSkyLightSceneProxy>			SkyLightProxies;
		RSceneProxyMapping<RDirectionalLightSceneProxy>	DirectionalLightSceneProxies;
		RSceneProxyMapping<RLocalLightSceneProxy>		LocalLightSceneProxies;
		RSceneProxyMapping<RBezierGrassSceneProxy>		BezierGrassSceneProxies;
	protected:
		// Double-buffered render-command queues. GameThread writes into
		// RenderXxxCommands[BackSlotIndex]; RenderThread drains
		// RenderXxxCommands[FrontSlotIndex]. SwapCommandSlots flips the
		// indices at the frame boundary, while no thread is touching either
		// queue.
		RCommand	RenderAddCommands[2];
		RCommand	RenderRemoveCommands[2];
		RCommand	RenderUpdateCommands[2];
		UINT32		BackSlotIndex;
		UINT32		FrontSlotIndex;
	public:
		RScene();
		virtual ~RScene();
		RScene(const RScene&) = delete;
		RScene& operator=(const RScene&) = delete;
	};

	class RSceneNull : public EObjectBase, public RSceneInterface
	{
	public:
		virtual void	ClearAll() override {}
		virtual void	UnbindErrorCheck() override {}
	public:
		virtual void	AddCamera(PCameraComponent* InComponent) override {}
		virtual void	RemoveCamera(PCameraComponent* InComponent) override {}
		virtual void	UpdateCamera(PCameraComponent* InComponent) override {}

		virtual void	AddCaptureView(PCaptureComponent* InComponent) override {}
		virtual void	RemoveCaptureView(PCaptureComponent* InComponent) override {}
		virtual void	UpdateCaptureView(PCaptureComponent* InComponent) override {}

		virtual void	AddSkyLight(PSkyLightComponent* InComponent) override {}
		virtual void	RemoveSkyLight(PSkyLightComponent* InComponent) override {}
		virtual void	UpdateSkyLight(PSkyLightComponent* InComponent) override {}

		virtual void	AddDirectionalLight(PDirectionalLightComponent* InComponent) override {}
		virtual void	RemoveDirectionalLight(PDirectionalLightComponent* InComponent) override {}
		virtual void	UpdateDirectionalLight(PDirectionalLightComponent* InComponent) override {}

		virtual void	AddLocalLight(PLocalLightComponent* InComponent) override {}
		virtual void	RemoveLocalLight(PLocalLightComponent* InComponent) override {}
		virtual void	UpdateLocalLight(PLocalLightComponent* InComponent) override {}

		virtual void	AddStaticMesh(PStaticMeshComponent* InComponent) override {}
		virtual void	RemoveStaticMesh(PStaticMeshComponent* InComponent) override {}
		virtual void	UpdateStaticMesh(PStaticMeshComponent* InComponent) override {}

		virtual void	AddSkeletalMesh(PSkeletalMeshComponent* InComponent) override {}
		virtual void	RemoveSkeletalMesh(PSkeletalMeshComponent* InComponent) override {}
		virtual void	UpdateSkeletalMesh(PSkeletalMeshComponent* InComponent) override {}

		virtual void	AddBezierGrass(PBezierGrassComponent* InComponent) override {}
		virtual void	RemoveBezierGrass(PBezierGrassComponent* InComponent) override {}
		virtual void	UpdateBezierGrass(PBezierGrassComponent* InComponent) override {}

		virtual void	AddPrimitive(PPrimitiveComponent* InComponent) override {}
		virtual void	RemovePrimitive(PPrimitiveComponent* InComponent) override {}
		virtual void	UpdatePrimitive(PPrimitiveComponent* InComponent) override {}
		virtual void	SetWaterEnabled(BOOL32 InIsEnabled) override {}
		virtual void	SetWaterDrawPausedOutput(BOOL32 InIsEnabled) override {}
	public:
		RSceneNull() {}
		RSceneNull(const RSceneNull& Other) {}
		virtual ~RSceneNull() {}
		RSceneNull& operator=(const RSceneNull& Other) { return (*this); }
	};

};
