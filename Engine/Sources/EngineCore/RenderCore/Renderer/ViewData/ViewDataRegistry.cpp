#include "ViewDataRegistry.h"
#include "ViewDataProviders.h"

namespace PigeonEngine
{

	struct FRenderDataProviderEntry
	{
		EName						Name;
		const IRenderDataProvider*	Provider = nullptr;
	};

	struct FRenderDataRegistryEntry
	{
		UINT32			Key = 0u;
		FRenderDataDesc	Desc;
	};

	struct FRenderDataRegistryStorage
	{
		TArray<FRenderDataRegistryEntry>	DataDescs;
		TArray<FRenderDataProviderEntry>	Providers;
	};

	static FRenderDataRegistryStorage GRenderDataRegistryStorage;
	static BOOL32 GbRenderDataRegistryInitialized = FALSE;

	void FRenderDataRegistry::Initialize()
	{
		if (GbRenderDataRegistryInitialized != FALSE)
		{
			return;
		}
		// Set before anything registers: the registration path reads this flag, and a caller
		// that looks a description up while registering must not re-enter this function.
		GbRenderDataRegistryInitialized = TRUE;

		// A view data entry keeps a pointer to its description, so the description storage must
		// not move. Every description is registered here, before anything can hold a pointer to
		// one, and the reserve is what keeps the array from growing later.
		GRenderDataRegistryStorage.DataDescs.Reserve(64);
		GRenderDataRegistryStorage.Providers.Reserve(8);

		static const FTexture2DRenderDataProvider			Texture2DProvider;
		static const FWorkListRenderDataProvider			WorkListProvider;
		static const FStructuredBufferRenderDataProvider	StructuredBufferProvider;
		static const FDeviceOutputRenderDataProvider		DeviceOutputProvider;
		static const FMarkerRenderDataProvider				MarkerProvider;

		RegisterProvider(EName(GRenderDataProviderTexture2D), &Texture2DProvider);
		// The visible list and the filtered list differ in what the provider builds, not in how
		// it builds it, so both names answer with the same provider.
		RegisterProvider(EName(GRenderDataProviderVisibleWorkList), &WorkListProvider);
		RegisterProvider(EName(GRenderDataProviderFilteredWorkList), &WorkListProvider);
		RegisterProvider(EName(GRenderDataProviderStructuredBuffer), &StructuredBufferProvider);
		RegisterProvider(EName(GRenderDataProviderDeviceOutput), &DeviceOutputProvider);
		RegisterProvider(EName(GRenderDataProviderMarker), &MarkerProvider);

		RegisterStandardData();
	}
	UINT32 FRenderDataRegistry::FindIndexByKey(const UINT32 InKey)
	{
		Initialize();
		for (UINT32 Index = 0u, Num = GRenderDataRegistryStorage.DataDescs.Num<UINT32>(); Index < Num; Index++)
		{
			if (GRenderDataRegistryStorage.DataDescs[Index].Key == InKey)
			{
				return Index;
			}
		}
		return GRenderDataInvalidIndex;
	}
	const FRenderDataDesc& FRenderDataRegistry::GetDesc(const UINT32 InIndex)
	{
		Initialize();
		if (InIndex >= GRenderDataRegistryStorage.DataDescs.Num<UINT32>())
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("View data index is out of range.")));
			static const FRenderDataDesc EmptyDesc;
			return EmptyDesc;
		}
		return GRenderDataRegistryStorage.DataDescs[InIndex].Desc;
	}
	const IRenderDataProvider* FRenderDataRegistry::FindProvider(const EName& InName)
	{
		Initialize();
		for (UINT32 Index = 0u, Num = GRenderDataRegistryStorage.Providers.Num<UINT32>(); Index < Num; Index++)
		{
			if (GRenderDataRegistryStorage.Providers[Index].Name == InName)
			{
				return GRenderDataRegistryStorage.Providers[Index].Provider;
			}
		}
		return nullptr;
	}
	UINT32 FRenderDataRegistry::GetDataNum()
	{
		Initialize();
		return GRenderDataRegistryStorage.DataDescs.Num<UINT32>();
	}
	void FRenderDataRegistry::RegisterProvider(const EName& InName, const IRenderDataProvider* InProvider)
	{
		if ((InProvider == nullptr) || (FindProvider(InName) != nullptr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("A view data provider is registered twice or missing.")));
			return;
		}
		FRenderDataProviderEntry Entry;
		Entry.Name		= InName;
		Entry.Provider	= InProvider;
		GRenderDataRegistryStorage.Providers.Add(Entry);
	}
	UINT32 FRenderDataRegistry::RegisterData(const FRenderDataDesc& InDesc)
	{
		if (InDesc.Path == nullptr)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("A view data description has no path.")));
			return GRenderDataInvalidIndex;
		}

		// A duplicate is a compile time bug that surfaces here: the identity is the path hash,
		// so two tags with one name would otherwise share a slot without saying so.
		const UINT32 Key = MakeRenderDataKey(InDesc.Path);
		for (UINT32 Index = 0u, Num = GRenderDataRegistryStorage.DataDescs.Num<UINT32>(); Index < Num; Index++)
		{
			const FRenderDataRegistryEntry& Existing = GRenderDataRegistryStorage.DataDescs[Index];
			if ((Existing.Key == Key) || (EString(Existing.Desc.Path) == EString(InDesc.Path)))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("A view data path is registered twice.")));
				return Index;
			}
		}

		FRenderDataRegistryEntry Entry;
		Entry.Key	= Key;
		Entry.Desc	= InDesc;
		GRenderDataRegistryStorage.DataDescs.Add(Entry);
		return (GRenderDataRegistryStorage.DataDescs.Num<UINT32>() - 1u);
	}

}	// namespace PigeonEngine
