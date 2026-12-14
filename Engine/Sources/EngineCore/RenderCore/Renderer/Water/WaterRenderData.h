#pragma once

#include <Renderer/ViewData/ViewDataTypes.h>

namespace PigeonEngine
{

	/*
	* The water system's frame level marker. The data lives on the body; the frame table
	* only records that the producing stage ran.
	*/

	struct FWaterGroundReadyTag
	{
		static constexpr const CHAR* Name = PE_TEXT("Water/GroundReady");
	};
	using FWaterGroundReadyId = TRenderDataId<FWaterGroundReadyTag>;

	// Registers the ground marker. Called by the renderer before the first frame; idempotent.
	void	RegisterWaterRenderData();

}	// namespace PigeonEngine
