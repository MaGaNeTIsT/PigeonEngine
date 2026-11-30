#pragma once

#include <CoreMinimal.h>
#include "PrimitiveSceneProxy.h"
#include <PigeonBase/Object/Component/Water/WaterBodyTypes.h>

namespace PigeonEngine
{

	/*
	* One modifier source: a non-collectable primitive that owns its world bound and
	* remaining lifetime. The water manager reads both when it rebuilds associations.
	*/
	class RWaterModifierSceneProxy final : public RPrimitiveSceneProxy
	{
	public:
		virtual BOOL32	IsRenderValid() const override;
		virtual BOOL32	GetWorldBound(Vector3& OutMin, Vector3& OutMax) const override;
		virtual void	ApplyRuntimePayload(const FPrimitiveRenderSnapshot& InSnapshot) override;
		virtual void	OnAddedToRenderScene(RScene& InScene) override;
		virtual void	OnRemovedFromRenderScene(RScene& InScene) override;

	public:
		// Prepare: advances a finite lifetime. A permanent source (Duration < 0) never changes.
		void	Prepare(FLOAT InDeltaTime);

		PE_NODISCARD BOOL32	IsExpired() const;
		PE_NODISCARD BOOL32	IsActive() const;
		PE_NODISCARD const FWaterModifierDescription&	GetDescription() const { return Description; }
		PE_NODISCARD const FWaterModifierBound&			GetBound() const { return Bound; }
		PE_NODISCARD UINT32	GetRevision() const { return Revision; }
		PE_NODISCARD FLOAT	GetRemainingDuration() const { return RemainingDuration; }

	private:
		void	UpdateBound();

	private:
		FWaterModifierDescription	Description;
		FWaterModifierBound			Bound;
		FLOAT						RemainingDuration = -1.f;
		UINT32						Revision = 0u;

		RENDER_PROXY_CLASS_BODY(RWaterModifierSceneProxy)

	};

}	// namespace PigeonEngine
