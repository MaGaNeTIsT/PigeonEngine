#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

namespace PigeonEngine
{

	class RWaterBodySceneProxy;
	class RWaterModifierSceneProxy;

	/*
	* The world level water registries. Bodies and modifier sources are associated by 3D
	* AABB in Prepare, so moving a source changes the effective list without touching a body.
	* RenderThread only.
	*/
	class RWaterSimulationSystem final
	{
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

		// Frame start of the owning renderer: every enabled body's simulation image lapses
		// until this frame's simulation pass re-establishes it. A paused body keeps its
		// frozen image, so it is skipped rather than cleared.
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
	};

}	// namespace PigeonEngine
