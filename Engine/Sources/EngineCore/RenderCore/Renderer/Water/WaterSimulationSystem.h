#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <Renderer/World/WorldRenderManager.h>

namespace PigeonEngine
{

	class RWaterBodySceneProxy;
	class RWaterModifierSceneProxy;

	// The key the water feature publishes its frame output under.
	PE_NODISCARD inline EName GetWaterSimulationOutputKey()
	{
		return EName(PE_TEXT("Water/Simulation"));
	}

	/*
	* The world level water registries. Bodies and modifier sources are associated by 3D
	* AABB in Prepare, so moving a source changes the effective list without touching a body.
	* RenderThread only.
	*/
	class RWaterSimulationSystem final : public IWorldRenderFeature
	{
	public:
		virtual void	Init(RWorldRenderManager& InManager) override;
		virtual void	Uninit(RWorldRenderManager& InManager) override;
		virtual void	BeginWorldFrame(const FWorldFrameContext& InContext, TArray<FWorldRenderRequest>& OutRequests) override;

		// The world level water switch: off stops the simulation, the ground capture and the
		// surface draw. A body's own bEnable stays the pause switch.
		void	SetWaterEnabled(BOOL32 InIsEnabled) { bWaterEnabled = InIsEnabled; }
		PE_NODISCARD BOOL32	IsWaterEnabled() const { return bWaterEnabled; }
		// TRUE keeps a paused body's frozen image drawable; FALSE closes the output instead.
		void	SetDrawPausedOutput(BOOL32 InIsEnabled) { bDrawPausedOutput = InIsEnabled; }
		PE_NODISCARD BOOL32	IsDrawPausedOutput() const { return bDrawPausedOutput; }

		// Called by the simulation pass after it prepares the frame's bodies.
		void	PublishOutputStatus(RWorldRenderManager& InManager, const FWorldOutputStatus& InStatus);
	public:
		void	RegisterBody(RWaterBodySceneProxy* InBody);
		void	UnregisterBody(RWaterBodySceneProxy* InBody);
		void	RegisterModifier(RWaterModifierSceneProxy* InModifier);
		void	UnregisterModifier(RWaterModifierSceneProxy* InModifier);
		// Drops every registration. The scene calls it when it clears without a per proxy
		// remove command; the proxies are gone at that point.
		void	Clear();

		// Rebuilds every body's effective modifier list from its bound and the modifier bounds.
		// Cheap enough to run every Prepare.
		void	RecomputeAssociations();

		// Simulation prepare start: every enabled body's image lapses until this frame's body
		// prepare re-establishes it. A paused body keeps its frozen image, so it is skipped.
		void	BeginFrameBodies();

	public:
		PE_NODISCARD UINT32	GetBodyNum() const;
		PE_NODISCARD const TArray<RWaterBodySceneProxy*>&	GetBodies() const;
		PE_NODISCARD const TArray<RWaterModifierSceneProxy*>&	GetModifiers() const;
		PE_NODISCARD const TArray<RWaterModifierSceneProxy*>&	GetEffectiveModifiers(const RWaterBodySceneProxy& InBody) const;
		PE_NODISCARD UINT32	GetEffectiveModifierRevision(const RWaterBodySceneProxy& InBody) const;

	private:
		PE_NODISCARD static BOOL32	AABBOverlap(const Vector3& InMinA, const Vector3& InMaxA, const Vector3& InMinB, const Vector3& InMaxB);

	private:
		TArray<RWaterBodySceneProxy*>		Bodies;
		TArray<RWaterModifierSceneProxy*>	Modifiers;
		TMap<ObjectIdentityType, TArray<RWaterModifierSceneProxy*>>	EffectiveModifiers;
		TMap<ObjectIdentityType, UINT32>	EffectiveRevisions;
		// The passes are registered once and stay alive across a soft restart, so a second
		// Init must not add them again.
		BOOL32								bPassesRegistered = FALSE;
		// The world level water switch, separate from each body's pause bEnable.
		BOOL32								bWaterEnabled = TRUE;
		// TRUE draws a paused body's frozen image (the A semantics); FALSE hides it.
		BOOL32								bDrawPausedOutput = TRUE;
#if !(ENGINE_SHIPPING_MODE)
		// Output status diagnostics: a pending run warns once after enough frames.
		UINT32								PendingFrameCount = 0u;
		BOOL32								bPendingWarned = FALSE;
#endif	// !(ENGINE_SHIPPING_MODE)
	};

}	// namespace PigeonEngine
