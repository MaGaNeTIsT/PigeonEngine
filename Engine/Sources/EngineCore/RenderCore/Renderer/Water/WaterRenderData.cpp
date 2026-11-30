#include "WaterRenderData.h"

#include <Renderer/ViewData/ViewDataRegistry.h>

namespace PigeonEngine
{

	void RegisterWaterRenderData()
	{
		static BOOL32 bRegistered = FALSE;
		if (bRegistered != FALSE)
		{
			return;
		}
		bRegistered = TRUE;

		FRenderDataDesc GroundReadyDesc;
		GroundReadyDesc.Path		= FWaterGroundReadyTag::Name;
		GroundReadyDesc.Provider	= EName(GRenderDataProviderMarker);
		GroundReadyDesc.Scope		= ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME;
		FRenderDataRegistry::RegisterData(GroundReadyDesc);

		FRenderDataDesc SimulationReadyDesc;
		SimulationReadyDesc.Path		= FWaterSimulationReadyTag::Name;
		SimulationReadyDesc.Provider	= EName(GRenderDataProviderMarker);
		SimulationReadyDesc.Scope		= ERenderDataScopeType::RENDER_DATA_SCOPE_FRAME;
		FRenderDataRegistry::RegisterData(SimulationReadyDesc);
	}

}	// namespace PigeonEngine
