#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class IRRHITexture;

	/*
	* The colour image a frame presents to.
	*
	* It is device owned and there is one per presentation surface: the window's back buffer,
	* or a surface a headless renderer hands to its owner. The renderer and the present path
	* read it through this interface, so neither names a back buffer nor a swap chain.
	*/
	class IRRHIDeviceOutput
	{
	public:
		virtual ~IRRHIDeviceOutput() = default;

		// The colour texture the final copy renders into. Never null for a usable output.
		PE_NODISCARD virtual IRRHITexture*	GetColorTexture() const noexcept = 0;
		// FALSE for an output that is read by its owner instead of presented.
		PE_NODISCARD virtual BOOL32			IsWindowOutput() const noexcept = 0;
		virtual void						Present() = 0;
	};

}	// namespace PigeonEngine
