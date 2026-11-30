#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class PWorld;

	// The water sample's world position. The demo level places its visible ground plane under
	// this location, so the surface sits on a floor instead of floating over the void.
	extern const Vector3 GWaterSceneLocation;

	/*
	* Builds the water sample. Asset assembly is asynchronous, so repeated calls retry until
	* the body, modifiers and probe are complete.
	*/
	extern void	BuildDemoWaterScene(PWorld& InWorld);

	/*
	* Drops the builder session state so a new level rebuilds the sample from the start.
	* Game thread: called from teardown.
	*/
	extern void	ResetDemoWaterSceneBuild();

}	// namespace PigeonEngine
