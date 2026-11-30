#pragma once

#include <Renderer/ViewData/ViewDataTypes.h>

namespace PigeonEngine
{

	/*
	* The water system's frame level markers. The data lives on the body; the frame table
	* only records that the producing stage ran.
	*/

	struct FWaterGroundReadyTag
	{
		static constexpr const CHAR* Name = PE_TEXT("Water/GroundReady");
	};
	using FWaterGroundReadyId = TRenderDataId<FWaterGroundReadyTag>;

	struct FWaterSimulationReadyTag
	{
		static constexpr const CHAR* Name = PE_TEXT("Water/SimulationReady");
	};
	using FWaterSimulationReadyId = TRenderDataId<FWaterSimulationReadyTag>;

	// Registers both markers. Called by the renderer before the first frame; idempotent.
	void	RegisterWaterRenderData();

}	// namespace PigeonEngine
