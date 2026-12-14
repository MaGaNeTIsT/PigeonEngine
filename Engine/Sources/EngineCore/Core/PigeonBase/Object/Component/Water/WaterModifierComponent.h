#pragma once

#include <CoreMinimal.h>
#include <PigeonBase/Object/Component/Primitive/PrimitiveComponent.h>
#include <PigeonBase/Object/Component/Water/WaterBodyTypes.h>

namespace PigeonEngine
{

	/*
	* One modifier source. It is a non-collectable primitive so the generic snapshot carries
	* its transform and parameters; the water manager associates it by bound.
	*/
	class PWaterModifierComponent final : public PPrimitiveComponent
	{
		CLASS_VIRTUAL_NOCOPY_BODY(PWaterModifierComponent)

	public:
		void	SetModifierType(EWaterModifierType InType);
		void	SetMode(EWaterModifierModeType InMode);
		void	SetSize(FLOAT InSizeX, FLOAT InSizeZ);
		void	SetBoundHeight(FLOAT InHeight);
		void	SetVelocity(FLOAT InVelocityX, FLOAT InVelocityZ);
		void	SetVolume(FLOAT InVolume);
		void	SetVolumeRate(FLOAT InRate);
		// The target surface in world Y. A modifier never authors a depth: a raised ground
		// then takes volume away instead of lifting the water with it.
		void	SetTargetSurfaceY(FLOAT InSurfaceY);
		void	SetRadius(FLOAT InRadius);
		void	SetHardness(FLOAT InHardness);
		void	SetIntensity(FLOAT InIntensity);
		void	SetForwardAngle(FLOAT InAngle);
		void	SetRadial(FLOAT InRadial);
		void	SetSuction(FLOAT InSuction);
		void	SetDuration(FLOAT InDuration);
		void	SetEnabled(BOOL32 InIsEnabled);
		// Seeds the footprint and the two speeds a whirlpool needs to read as a small drain
		// surrounded by a visible swirl. A type switch and the detail panel both call it.
		void	ApplyWhirlpoolPreset();

		PE_NODISCARD const FWaterModifierDescription&	GetDescription() const noexcept { return Description; }
		void											SetDescription(const FWaterModifierDescription& InDescription);

	public:
		virtual const EName&	GetRenderProxyTypeName() const override;
		virtual BOOL32			BuildRenderSnapshot(FPrimitiveRenderSnapshot& OutSnapshot) const override;
		virtual void			CreateRenderState() override;
		virtual void			DestroyRenderState() override;
		virtual void			SendUpdateRenderState() override;

#if ENGINE_EDITOR_ONLY
	public:
		virtual void	GenerateComponentDetail() override;
#endif

	private:
		FWaterModifierDescription	Description;

	};

}	// namespace PigeonEngine
