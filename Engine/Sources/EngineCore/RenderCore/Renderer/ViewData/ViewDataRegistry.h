#pragma once

#include <Renderer/ViewData/ViewDataProvider.h>

namespace PigeonEngine
{

	PE_CONSTEXPR_STATIC UINT32 GRenderDataInvalidIndex = 0xffffffffu;

	/*
	* The name to description map for view data, and the provider table behind it.
	*
	* Registration happens once, on the first lookup, so no caller depends on a start up order
	* between static objects. A path registers once: the second call with the same key or the
	* same text is a programming error and asserts.
	*/
	class FRenderDataRegistry final
	{
	public:
		// Registers the built-in providers and the standard view data. Idempotent.
		static void	Initialize();

		static PE_NODISCARD UINT32					FindIndexByKey(const UINT32 InKey);
		static PE_NODISCARD const FRenderDataDesc&	GetDesc(const UINT32 InIndex);
		static PE_NODISCARD const IRenderDataProvider*	FindProvider(const EName& InName);
		static PE_NODISCARD UINT32					GetDataNum();

	public:
		// Registration is public because the standard data set lives in its own translation
		// unit; nothing outside registration calls these.
		static void		RegisterProvider(const EName& InName, const IRenderDataProvider* InProvider);
		static UINT32	RegisterData(const FRenderDataDesc& InDesc);

	private:
		static void	RegisterStandardData();
	};

}	// namespace PigeonEngine
