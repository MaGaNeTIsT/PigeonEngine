#include "DeviceD3D11.h"
#include "PipelineStateD3D11.h"
#include "CommandPacketsD3D11.h"
#include "DXGIFormatTranslate.h"
#include <RHI/RRHIBindlessManager.h>

namespace PigeonEngine
{
	// Clears a resource before it is filled again. A create call may target an object that is
	// being rebuilt in place, and the old native objects must go before the new ones replace
	// them.
	static void ResetBufferResource(RRHIBufferD3D11& InOutResource)
	{
		InOutResource.Buffer.Reset();
		InOutResource.ShaderResourceView.Reset();
		InOutResource.UnorderedAccessView.Reset();
		InOutResource.ByteSize				= 0ull;
		InOutResource.StructureByteStride	= 0u;
		InOutResource.BindFlags				= 0u;
	}

	static void ResetTextureResource(RRHITextureD3D11& InOutResource)
	{
		InOutResource.Resource.Reset();
		InOutResource.ShaderResourceView.Reset();
		InOutResource.RenderTargetView.Reset();
		InOutResource.DepthStencilView.Reset();
		InOutResource.UnorderedAccessView.Reset();
		InOutResource.Width		= 0u;
		InOutResource.Height	= 0u;
		InOutResource.MipLevels	= 1u;
		InOutResource.ArraySize	= 1u;
		InOutResource.Format	= RFormatType::FORMAT_UNKNOWN;
		InOutResource.ViewFormats = RTextureFormatSet();
		InOutResource.BindFlags	= 0u;
	}

	void RDeviceD3D11::SetInitializeData(HWND hWnd, const Vector2Int& bufferSize, UINT32 bufferDepth, UINT32 frameNum, BOOL32 windowed)
	{
		if (bufferSize.x < 1 || bufferSize.y < 1 || !(bufferDepth == 24u || bufferDepth == 32u) || frameNum < 2u)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Render device init failed. Invalid arguments")));
			return;
		}
		UINT32 bufferWidth = static_cast<UINT32>(bufferSize.x);
		UINT32 bufferHeight = static_cast<UINT32>(bufferSize.y);
		HRESULT hr = S_FALSE;
		DXGI_SWAP_CHAIN_DESC sd;
		{
			::ZeroMemory(&sd, sizeof(sd));
			sd.BufferCount = 1u;
			sd.BufferDesc.Width = bufferWidth;
			sd.BufferDesc.Height = bufferHeight;
			sd.BufferDesc.Format = DXGI_FORMAT::DXGI_FORMAT_R10G10B10A2_UNORM;
			sd.BufferDesc.RefreshRate.Numerator = frameNum;
			sd.BufferDesc.RefreshRate.Denominator = 1u;
			sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			sd.OutputWindow = hWnd;
			sd.SampleDesc.Count = 1u;
			sd.SampleDesc.Quality = 0u;
			sd.Windowed = windowed;
		}
		D3D_FEATURE_LEVEL featureLevels[] = {
			D3D_FEATURE_LEVEL_11_1,
			D3D_FEATURE_LEVEL_11_0,
			D3D_FEATURE_LEVEL_10_1,
			D3D_FEATURE_LEVEL_10_0,
			D3D_FEATURE_LEVEL_9_3,
			D3D_FEATURE_LEVEL_9_2,
			D3D_FEATURE_LEVEL_9_1, };
		hr = D3D11CreateDeviceAndSwapChain(
			nullptr,
			D3D_DRIVER_TYPE_HARDWARE,
			nullptr,
			0u,
			featureLevels,
			7u,
			D3D11_SDK_VERSION,
			&sd,
			SwapChain.ReleaseAndGetAddressOf(),
			Device.ReleaseAndGetAddressOf(),
			&(FeatureLevel),
			ImmediateContext.ReleaseAndGetAddressOf());	//D3D11_CREATE_DEVICE_FLAG
		if (FAILED(hr) || !(FeatureLevel == D3D_FEATURE_LEVEL_11_1 || FeatureLevel == D3D_FEATURE_LEVEL_11_0))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create D3D11 device failed.")));
			return;
		}
		Viewport.Width = static_cast<FLOAT>(bufferWidth);
		Viewport.Height = static_cast<FLOAT>(bufferHeight);
		Viewport.MinDepth = 0.f;
		Viewport.MaxDepth = 1.f;
		Viewport.TopLeftX = 0.f;
		Viewport.TopLeftY = 0.f;
		ID3D11Texture2D* pBackBuffer = nullptr;
		hr = SwapChain->GetBuffer(0u, __uuidof(ID3D11Texture2D), (LPVOID*)(&pBackBuffer));
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Failed to gather swap chain back buffer.")));
			return;
		}
		hr = Device->CreateRenderTargetView(pBackBuffer, nullptr, RenderTargetView.ReleaseAndGetAddressOf());
		pBackBuffer->Release();
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create swap chain back buffer RTV failed.")));
			return;
		}
		{
			D3D11_TEXTURE2D_DESC td;
			{
				::ZeroMemory(&td, sizeof(td));
				td.Width = sd.BufferDesc.Width;
				td.Height = sd.BufferDesc.Height;
				td.MipLevels = 1u;
				td.ArraySize = 1u;
				if (bufferDepth == 24u) { td.Format = DXGI_FORMAT::DXGI_FORMAT_R24G8_TYPELESS; }
				else if (bufferDepth == 32u) { td.Format = DXGI_FORMAT::DXGI_FORMAT_R32G8X24_TYPELESS; }
				td.SampleDesc = sd.SampleDesc;
				td.Usage = D3D11_USAGE::D3D11_USAGE_DEFAULT;
				td.BindFlags = D3D11_BIND_FLAG::D3D11_BIND_DEPTH_STENCIL;
				td.CPUAccessFlags = 0u;
				td.MiscFlags = 0u;
			}
			hr = Device->CreateTexture2D(&td, nullptr, DepthTexture.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create main depth buffer failed.")));
				return;
			}
			D3D11_DEPTH_STENCIL_VIEW_DESC dsvd;
			{
				::ZeroMemory(&dsvd, sizeof(dsvd));
				if (bufferDepth == 24u) { dsvd.Format = DXGI_FORMAT::DXGI_FORMAT_D24_UNORM_S8_UINT; }
				else if (bufferDepth == 32u) { dsvd.Format = DXGI_FORMAT::DXGI_FORMAT_D32_FLOAT_S8X24_UINT; }
				dsvd.ViewDimension = D3D11_DSV_DIMENSION::D3D11_DSV_DIMENSION_TEXTURE2D;
				dsvd.Flags = 0u;	//D3D11_DSV_FLAG
			}
			hr = Device->CreateDepthStencilView(DepthTexture.Get(), &dsvd, DepthStencilView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create main depth buffer DSV failed.")));
				return;
			}
		}

		// Prevent DXGI from intercepting Alt+Enter and monitoring window size/style changes.
		// Without this, DXGI may react to programmatic SetWindowPos/SetWindowLongPtr calls
		// (e.g., our borderless fullscreen toggle) by sending unexpected window messages.
		{
			Microsoft::WRL::ComPtr<IDXGIFactory> DxgiFactory;
			if (SUCCEEDED(SwapChain->GetParent(IID_PPV_ARGS(DxgiFactory.GetAddressOf()))) && DxgiFactory)
			{
				DxgiFactory->MakeWindowAssociation(hWnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
			}
		}
	}
	void RDeviceD3D11::Initialize()
	{
	}
	void RDeviceD3D11::ShutDown()
	{
		//if (RenderTargetView)
		//{
		//	RenderTargetView->Release();
		//	RenderTargetView = nullptr;
		//}
		//if (DepthStencilView)
		//{
		//	DepthStencilView->Release();
		//	DepthStencilView = nullptr;
		//}
		//if (DepthTexture)
		//{
		//	DepthTexture->Release();
		//	DepthTexture = nullptr;
		//}
		//if (SwapChain)
		//{
		//	SwapChain->Release();
		//	SwapChain = nullptr;
		//}
		//if (ImmediateContext)
		//{
		//	ImmediateContext->Release();
		//	ImmediateContext = nullptr;
		//}
		//if (Device)
		//{
		//	Device->Release();
		//	Device = nullptr;
		//}
	}
	BOOL32 RDeviceD3D11::CreateShaderObject(const RRHIShaderDesc& InDesc, RD3D11Shader& OutShader)
	{
		if ((!InDesc.ByteCode) || (InDesc.ByteCodeSize == 0u))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create shader object failed (empty byte code).")));
			return FALSE;
		}
		const void* ByteCode = InDesc.ByteCode.get();
		const ULONG ByteCodeSize = static_cast<ULONG>(InDesc.ByteCodeSize);
		// Keep a copy: a pipeline state that declares its own vertex data layout needs the vertex
		// shader's signature to bake one against (see CreateGraphicsPipelineState).
		OutShader.ByteCode.Empty();
		OutShader.ByteCode.SetNum(static_cast<UINT32>(InDesc.ByteCodeSize));
		{
			const UINT8* SourceBytes = static_cast<const UINT8*>(ByteCode);
			UINT8* DestBytes = OutShader.ByteCode.GetData();
			for (UINT32 ByteIndex = 0u; (DestBytes != nullptr) && (ByteIndex < static_cast<UINT32>(InDesc.ByteCodeSize)); ByteIndex++)
			{
				DestBytes[ByteIndex] = SourceBytes[ByteIndex];
			}
		}
		switch (InDesc.Stage)
		{
		case ERHIShaderStage::RHI_SHADER_STAGE_VERTEX:
		{
			HRESULT hr = Device->CreateVertexShader(ByteCode, ByteCodeSize, nullptr, OutShader.VertexShader.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create vertex shader resource failed.")));
				return FALSE;
			}
			if ((InDesc.InputLayouts.Num<UINT32>() == 0u) || (!InDesc.InputLayouts.GetData()))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create vertex shader which needs fitted input layouts.")));
				return FALSE;
			}
			const UINT32 LayoutNum = InDesc.InputLayouts.Num<UINT32>();
			TArray<D3D11_INPUT_ELEMENT_DESC> TempLayouts;
			TempLayouts.SetNum(LayoutNum);
			for (UINT32 i = 0u; i < LayoutNum; i++)
			{
				RDeviceD3D11::TranslateInputLayoutDesc(TempLayouts[i], InDesc.InputLayouts[i]);
			}
			hr = Device->CreateInputLayout(TempLayouts.GetData(), LayoutNum, ByteCode, ByteCodeSize, OutShader.InputLayout.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create vertex shader input layout failed.")));
				return FALSE;
			}
			break;
		}
		case ERHIShaderStage::RHI_SHADER_STAGE_PIXEL:
		{
			const HRESULT hr = Device->CreatePixelShader(ByteCode, ByteCodeSize, nullptr, OutShader.PixelShader.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create pixel shader resource failed.")));
				return FALSE;
			}
			break;
		}
		case ERHIShaderStage::RHI_SHADER_STAGE_COMPUTE:
		{
			const HRESULT hr = Device->CreateComputeShader(ByteCode, ByteCodeSize, nullptr, OutShader.ComputeShader.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create compute shader resource failed.")));
				return FALSE;
			}
			break;
		}
		default:
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create shader object failed (unsupported stage).")));
			return FALSE;
		}
		}
		OutShader.Stage = InDesc.Stage;
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateBuffer(RRHIBufferD3D11& buffer, const RBufferDesc& bufferDesc, const RSubresourceDataDesc* subData)
	{
		const BOOL32 Result = CreateBuffer(buffer.Buffer, bufferDesc, subData);
		if (Result)
		{
			buffer.ByteSize				= bufferDesc.ByteWidth;
			buffer.StructureByteStride	= bufferDesc.StructureByteStride;
			buffer.BindFlags			= bufferDesc.BindFlags;
		}
		return Result;
	}
	BOOL32 RDeviceD3D11::CreateStructuredBuffer(RRHIBufferD3D11& OutResource, const RStructuredBufferDesc& structuredBufferDesc, const RSubresourceDataDesc* subData)
	{
		if (structuredBufferDesc.NumElements < 1u || structuredBufferDesc.FirstElement >= structuredBufferDesc.NumElements || structuredBufferDesc.StructureSize < 4u)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create structured buffer resource check failed (error description).")));
			return FALSE;
		}
		ResetBufferResource(OutResource);
		{
			const BOOL8 bAccessMapWrite = ((structuredBufferDesc.AccessFlags & RCPUAccessFlagType::CPU_ACCESS_WRITE) != 0) ? TRUE : FALSE;
			if (structuredBufferDesc.GPUWritable && bAccessMapWrite)
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create structured buffer resource check failed (error access ability).")));
				return FALSE;
			}
			D3D11_BUFFER_DESC bd;
			::ZeroMemory(&bd, sizeof(bd));
			bd.ByteWidth = structuredBufferDesc.StructureSize * structuredBufferDesc.NumElements;
			bd.BindFlags = D3D11_BIND_FLAG::D3D11_BIND_SHADER_RESOURCE;
			if (!(structuredBufferDesc.GPUWritable) && !(bAccessMapWrite))
			{
				if (structuredBufferDesc.AccessFlags == RCPUAccessFlagType::CPU_ACCESS_DEFAULT)
				{
					bd.Usage = D3D11_USAGE::D3D11_USAGE_DEFAULT;
				}
				else
				{
					bd.Usage = D3D11_USAGE::D3D11_USAGE_IMMUTABLE;
				}
			}
			else if (!(structuredBufferDesc.GPUWritable) && bAccessMapWrite)
			{
				bd.Usage = D3D11_USAGE::D3D11_USAGE_DYNAMIC;
			}
			else if (structuredBufferDesc.GPUWritable && !(bAccessMapWrite))
			{
				bd.Usage = D3D11_USAGE::D3D11_USAGE_DEFAULT;
				bd.BindFlags = bd.BindFlags | D3D11_BIND_FLAG::D3D11_BIND_UNORDERED_ACCESS;
			}
			TranslateCPUAccessFlag(bd.CPUAccessFlags, structuredBufferDesc.AccessFlags);
			bd.MiscFlags = D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			bd.StructureByteStride = structuredBufferDesc.StructureSize;
			HRESULT hr = S_FALSE;
			if (subData)
			{
				D3D11_SUBRESOURCE_DATA sd;
				::ZeroMemory(&sd, sizeof(sd));
				sd.pSysMem = subData->pSysMem;
				sd.SysMemPitch = subData->SysMemPitch;
				sd.SysMemSlicePitch = subData->SysMemSlicePitch;
				hr = Device->CreateBuffer(&bd, &sd, OutResource.Buffer.ReleaseAndGetAddressOf());
			}
			else
			{
				hr = Device->CreateBuffer(&bd, nullptr, OutResource.Buffer.ReleaseAndGetAddressOf());
			}
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create structured buffer resource failed.")));
				return FALSE;
			}
		}
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC srvd;
			::ZeroMemory(&srvd, sizeof(srvd));
			srvd.Format = DXGI_FORMAT::DXGI_FORMAT_UNKNOWN;
			srvd.ViewDimension = D3D_SRV_DIMENSION::D3D11_SRV_DIMENSION_BUFFER;
			srvd.Buffer.FirstElement = structuredBufferDesc.FirstElement;
			srvd.Buffer.NumElements = structuredBufferDesc.NumElements;
			HRESULT hr = Device->CreateShaderResourceView(OutResource.Buffer.Get(), &srvd, OutResource.ShaderResourceView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create structured buffer resource SRV failed.")));
				return FALSE;
			}
		}
		{
			if (structuredBufferDesc.GPUWritable)
			{
				D3D11_UNORDERED_ACCESS_VIEW_DESC uavd;
				::ZeroMemory(&uavd, sizeof(uavd));
				uavd.Format = DXGI_FORMAT::DXGI_FORMAT_UNKNOWN;
				uavd.ViewDimension = D3D11_UAV_DIMENSION::D3D11_UAV_DIMENSION_BUFFER;
				uavd.Buffer.FirstElement = structuredBufferDesc.FirstElement;
				uavd.Buffer.NumElements = structuredBufferDesc.NumElements;
				RDeviceD3D11::TranslateUAVFlag(uavd.Buffer.Flags, structuredBufferDesc.UAVFlags);
				HRESULT hr = Device->CreateUnorderedAccessView(OutResource.Buffer.Get(), &uavd, OutResource.UnorderedAccessView.ReleaseAndGetAddressOf());
				if (FAILED(hr))
				{
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create structured buffer resource UAV failed.")));
					return FALSE;
				}
			}
		}
		OutResource.ByteSize				= static_cast<UINT64>(structuredBufferDesc.StructureSize) * structuredBufferDesc.NumElements;
		OutResource.StructureByteStride	= structuredBufferDesc.StructureSize;
		OutResource.BindFlags			= static_cast<UINT8>(RBindFlagType::BIND_SHADER_RESOURCE) |
			(structuredBufferDesc.GPUWritable ? static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS) : 0u);
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateRenderTexture2D(RRHITextureD3D11& output, const RTextureDesc& textureDesc, const RSubresourceDataDesc* subData)
	{
		// This factory builds a 2D texture. A depth texture states its bit count in Depth - a
		// reading the resolver below recognises - while any other non-zero Depth would be a
		// volume, which a 2D texture has no meaning for.
		if ((RFormatTraits::IsDepthBitCountDesc(textureDesc) == FALSE) && (textureDesc.Depth != 0u))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create render texture2D depth check failed (wrong depth format used).")));
			return FALSE;
		}
		ResetTextureResource(output);

		// The same resolution the D3D12 back-end uses: the resource format and one format per
		// view, so an sRGB texture means the same thing on either API. In particular the
		// resource itself is created linear or typeless - D3D11 only accepts a differently
		// formatted view over a typeless resource, and no API has an sRGB unordered access
		// view - while the sRGB reading lives on the SRV.
		RTextureFormatSet FormatSet;
		if (RFormatTraits::ResolveTextureFormats(textureDesc, FormatSet) == FALSE)
		{
			return FALSE;
		}
		output.ViewFormats = FormatSet;
		const BOOL32 isDepthFormat = (FormatSet.DSV != RFormatType::FORMAT_UNKNOWN) ? TRUE : FALSE;

		D3D11_TEXTURE2D_DESC td;
		{
			UINT32 tBindFlags = 0u;
			DXGI_FORMAT tFormat = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.Resource);
			RDeviceD3D11::TranslateBindFlag(tBindFlags, textureDesc.BindFlags);
			::ZeroMemory(&td, sizeof(td));
			td.Width = textureDesc.Width;
			td.Height = textureDesc.Height;
			td.MipLevels = textureDesc.MipLevels;
			td.ArraySize = textureDesc.ArraySize;
			td.Format = tFormat;
			td.SampleDesc.Count = textureDesc.SampleDesc.Count;
			td.SampleDesc.Quality = textureDesc.SampleDesc.Quality;
			td.BindFlags = tBindFlags;
			RDeviceD3D11::TranslateUsageFlag(td.Usage, textureDesc.UsageFlag);
			RDeviceD3D11::TranslateCPUAccessFlag(td.CPUAccessFlags, static_cast<RCPUAccessFlagType>(textureDesc.CPUAccessFlags));
			RDeviceD3D11::TranslateResourceMiscFlag(td.MiscFlags, static_cast<RResourceMiscFlagType>(textureDesc.MiscFlags));
		}
		HRESULT hr = S_FALSE;
		// Same single-subresource contract as CreateTexture2D: only a single-mip texture
		// can be seeded here.
		if ((subData != nullptr) && (textureDesc.MipLevels == 1u))
		{
			D3D11_SUBRESOURCE_DATA subresourceData;
			subresourceData.pSysMem = subData->pSysMem;
			subresourceData.SysMemPitch = subData->SysMemPitch;
			subresourceData.SysMemSlicePitch = subData->SysMemSlicePitch;
			hr = Device->CreateTexture2D(&td, &subresourceData, output.Resource.ReleaseAndGetAddressOf());
		}
		else
		{
			hr = Device->CreateTexture2D(&td, nullptr, output.Resource.ReleaseAndGetAddressOf());
		}
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create render texture2D resource failed.")));
			return FALSE;
		}
		if (FormatSet.SRV != RFormatType::FORMAT_UNKNOWN)
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC srvd;
			{
				::ZeroMemory(&srvd, sizeof(srvd));
				srvd.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.SRV);
				const BOOL8 bIsCube = (static_cast<UINT8>(textureDesc.MiscFlags) & static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE)) != 0u;
				if (bIsCube != FALSE)
				{
					// Six array slices are not automatically a cube: a shader declaring
					// TextureCube can only read a cube view, and the hardware direction
					// lookup and seamless filtering across face borders exist only there.
					// D3D12 derives the SRV dimension from the desc alone, so a cube that
					// came through this factory has to be viewed as one here as well.
					srvd.ViewDimension = D3D_SRV_DIMENSION::D3D11_SRV_DIMENSION_TEXTURECUBE;
					srvd.TextureCube.MostDetailedMip = 0u;
					srvd.TextureCube.MipLevels = td.MipLevels;
				}
				else if (textureDesc.ArraySize > 1u)
				{
					// A 2D array has to be viewed as one, otherwise a shader declaring
					// Texture2DArray gets a view for a single 2D texture.
					srvd.ViewDimension = D3D_SRV_DIMENSION::D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
					srvd.Texture2DArray.MostDetailedMip = 0u;
					srvd.Texture2DArray.MipLevels = td.MipLevels;
					srvd.Texture2DArray.FirstArraySlice = 0u;
					srvd.Texture2DArray.ArraySize = textureDesc.ArraySize;
				}
				else
				{
					srvd.ViewDimension = D3D_SRV_DIMENSION::D3D11_SRV_DIMENSION_TEXTURE2D;
					srvd.Texture2D.MostDetailedMip = 0u;
					srvd.Texture2D.MipLevels = td.MipLevels;
				}
			}
			hr = Device->CreateShaderResourceView(output.Resource.Get(), &srvd, output.ShaderResourceView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create render texture2D resource SRV failed.")));
				return FALSE;
			}
		}
		if ((FormatSet.UAV != RFormatType::FORMAT_UNKNOWN) && (!isDepthFormat))
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC uavd;
			::ZeroMemory(&uavd, sizeof(uavd));
			uavd.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.UAV);
			if (textureDesc.ArraySize > 1u)
			{
				// The default view covers mip zero of every slice; the per mip views a mip chain
				// pass needs are created through IRRHIDevice::CreateTextureUAVView.
				uavd.ViewDimension = D3D11_UAV_DIMENSION::D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
				uavd.Texture2DArray.MipSlice = 0u;
				uavd.Texture2DArray.FirstArraySlice = 0u;
				uavd.Texture2DArray.ArraySize = textureDesc.ArraySize;
			}
			else
			{
				uavd.ViewDimension = D3D11_UAV_DIMENSION::D3D11_UAV_DIMENSION_TEXTURE2D;
				uavd.Texture2D.MipSlice = 0u;
			}
			hr = Device->CreateUnorderedAccessView(output.Resource.Get(), &uavd, output.UnorderedAccessView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create render texture2D resource UAV failed.")));
				return FALSE;
			}
		}
		if ((FormatSet.RTV != RFormatType::FORMAT_UNKNOWN) && (!isDepthFormat))
		{
			D3D11_RENDER_TARGET_VIEW_DESC rtvd;
			{
				::ZeroMemory(&rtvd, sizeof(rtvd));
				rtvd.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.RTV);
				rtvd.ViewDimension = D3D11_RTV_DIMENSION::D3D11_RTV_DIMENSION_TEXTURE2D;
				rtvd.Texture2D.MipSlice = 0u;
			}
			hr = Device->CreateRenderTargetView(output.Resource.Get(), &rtvd, output.RenderTargetView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create render texture2D resource RTV failed.")));
				return FALSE;
			}
		}
		if (isDepthFormat)
		{
			D3D11_DEPTH_STENCIL_VIEW_DESC dsvd;
			{
				::ZeroMemory(&dsvd, sizeof(dsvd));
				dsvd.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.DSV);
				dsvd.ViewDimension = D3D11_DSV_DIMENSION::D3D11_DSV_DIMENSION_TEXTURE2D;
				dsvd.Flags = 0u;	//D3D11_DSV_FLAG
				dsvd.Texture2D.MipSlice = 0u;
			}
			hr = Device->CreateDepthStencilView(output.Resource.Get(), &dsvd, output.DepthStencilView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create render texture2D resource DSV failed.")));
				return FALSE;
			}
		}
		output.Width		= textureDesc.Width;
		output.Height		= textureDesc.Height;
		output.MipLevels	= textureDesc.MipLevels;
		output.ArraySize	= textureDesc.ArraySize;
		output.Format		= textureDesc.BufferFormat;
		output.BindFlags	= textureDesc.BindFlags;
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateTexture2D(RRHITextureD3D11& output, const RTextureDesc& textureDesc, const RSubresourceDataDesc* subData)
	{
		ResetTextureResource(output);
		// The resource format and the SRV format come from the same resolution the D3D12
		// back-end uses, so an sRGB texture is stored linear/typeless here too and read
		// through an sRGB view.
		RTextureFormatSet FormatSet;
		if (RFormatTraits::ResolveTextureFormats(textureDesc, FormatSet) == FALSE)
		{
			return FALSE;
		}
		if (FormatSet.SRV == RFormatType::FORMAT_UNKNOWN)
		{
			// This factory exists to produce a sampled texture: a desc that binds no SRV has
			// no view for it to create.
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create texture2D called for a desc that binds no shader resource view.")));
			return FALSE;
		}
		D3D11_TEXTURE2D_DESC td;
		{
			::ZeroMemory(&td, sizeof(td));
			td.Width = textureDesc.Width;
			td.Height = textureDesc.Height;
			td.MipLevels = textureDesc.MipLevels;
			td.ArraySize = textureDesc.ArraySize;
			td.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.Resource);
			td.SampleDesc.Count = textureDesc.SampleDesc.Count;
			td.SampleDesc.Quality = textureDesc.SampleDesc.Quality;
			td.BindFlags = D3D11_BIND_FLAG::D3D11_BIND_SHADER_RESOURCE;
			if (!!(textureDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
			{
				td.BindFlags |= D3D11_BIND_FLAG::D3D11_BIND_UNORDERED_ACCESS;
			}
			RDeviceD3D11::TranslateUsageFlag(td.Usage, textureDesc.UsageFlag);
			RDeviceD3D11::TranslateCPUAccessFlag(td.CPUAccessFlags, static_cast<RCPUAccessFlagType>(textureDesc.CPUAccessFlags));
			RDeviceD3D11::TranslateResourceMiscFlag(td.MiscFlags, static_cast<RResourceMiscFlagType>(textureDesc.MiscFlags));
		}
		HRESULT hr = S_FALSE;
		// D3D11 reads MipLevels * ArraySize entries out of pInitialData, while the RHI hands
		// over one subresource: the payload only covers a single-mip texture, deeper chains
		// have to come through IRRHIDevice::UploadTexture.
		if (subData && textureDesc.MipLevels == 1u)
		{
			D3D11_SUBRESOURCE_DATA subresourceData;
			subresourceData.pSysMem = subData->pSysMem;
			subresourceData.SysMemPitch = subData->SysMemPitch;
			subresourceData.SysMemSlicePitch = subData->SysMemSlicePitch;

			hr = Device->CreateTexture2D(&td, &subresourceData, output.Resource.ReleaseAndGetAddressOf());
		}
		else
		{
			hr = Device->CreateTexture2D(&td, nullptr, output.Resource.ReleaseAndGetAddressOf());
		}
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create texture2D resource failed.")));
			return FALSE;
		}
		D3D11_SHADER_RESOURCE_VIEW_DESC srvd;
		{
			::ZeroMemory(&srvd, sizeof(srvd));
			srvd.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.SRV);
			srvd.ViewDimension = D3D_SRV_DIMENSION::D3D11_SRV_DIMENSION_TEXTURE2D;
			srvd.Texture2D.MostDetailedMip = 0u;
			srvd.Texture2D.MipLevels = td.MipLevels;
		}
		hr = Device->CreateShaderResourceView(output.Resource.Get(), &srvd, output.ShaderResourceView.ReleaseAndGetAddressOf());
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create texture2D resource SRV failed.")));
			return FALSE;
		}
		output.Width		= textureDesc.Width;
		output.Height		= textureDesc.Height;
		output.MipLevels	= textureDesc.MipLevels;
		output.ArraySize	= textureDesc.ArraySize;
		output.Format		= textureDesc.BufferFormat;
		output.BindFlags	= textureDesc.BindFlags;
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateTextureCube(RRHITextureD3D11& output, const RTextureDesc& textureDesc, const RSubresourceDataDesc* subData)
	{
		if (textureDesc.Width != textureDesc.Height)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create texture cube check failed (size of texture cube must be a square).")));
			return FALSE;
		}
		ResetTextureResource(output);
		// Same resolution as every other creation path; a cube's sRGB reading is an SRV
		// property like any other texture's.
		RTextureFormatSet FormatSet;
		if (RFormatTraits::ResolveTextureFormats(textureDesc, FormatSet) == FALSE)
		{
			return FALSE;
		}
		if (FormatSet.SRV == RFormatType::FORMAT_UNKNOWN)
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create texture cube called for a desc that binds no shader resource view.")));
			return FALSE;
		}
		{
			D3D11_TEXTURE2D_DESC td;
			{
				::ZeroMemory(&td, sizeof(td));
				td.Width = textureDesc.Width;
				td.Height = textureDesc.Height;
				td.MipLevels = textureDesc.MipLevels;
				td.ArraySize = 6u;	//Texture cube has fixed number(6) of textures.
				td.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.Resource);
				td.SampleDesc.Count = textureDesc.SampleDesc.Count;
				td.SampleDesc.Quality = textureDesc.SampleDesc.Quality;
				RDeviceD3D11::TranslateUsageFlag(td.Usage, textureDesc.UsageFlag);
				td.BindFlags = D3D11_BIND_FLAG::D3D11_BIND_SHADER_RESOURCE;
				if (!!(textureDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)))
				{
					td.BindFlags |= D3D11_BIND_FLAG::D3D11_BIND_UNORDERED_ACCESS;
				}
				RDeviceD3D11::TranslateCPUAccessFlag(td.CPUAccessFlags, static_cast<RCPUAccessFlagType>(textureDesc.CPUAccessFlags));
				td.MiscFlags = D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_TEXTURECUBE;
				// GenerateMips is a request, not a consequence of having mips: a prefiltered
				// cube is written mip by mip through UAV views, and D3D11 rejects the misc flag
				// on a resource whose bind flags do not include render target.
				if (!!(textureDesc.MiscFlags & static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_GENERATE_MIPS)))
				{
					td.MiscFlags |= D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_GENERATE_MIPS;
				}
			}
			HRESULT hr = S_FALSE;
			// One entry per face covers a single-mip cube; a full chain would need
			// 6 * MipLevels entries, which the single-subresource RHI path cannot supply.
			//
			// Only a complete set is handed over, and that is a rule of the runtime rather than a
			// convenience: every entry of an initial data array has to carry a payload, so a partial
			// one (the RHI's single subresource reaching only face 0) makes CreateTexture2D fail
			// outright. A caller with faces to seed uploads them through UploadTexture instead.
			BOOL8 bAllFacesSeeded = ((subData != nullptr) && (textureDesc.MipLevels == 1u)) ? TRUE : FALSE;
			for (UINT32 i = 0u; (i < 6u) && (bAllFacesSeeded != FALSE); i++)
			{
				if (subData[i].pSysMem == nullptr)
				{
					bAllFacesSeeded = FALSE;
				}
			}
			if (bAllFacesSeeded != FALSE)
			{
				D3D11_SUBRESOURCE_DATA sd[6u];
				for (UINT32 i = 0u; i < 6u; i++)
				{
					::ZeroMemory(&(sd[i]), sizeof(sd[i]));
					sd[i].pSysMem = subData[i].pSysMem;
					sd[i].SysMemPitch = subData[i].SysMemPitch;
					sd[i].SysMemSlicePitch = subData[i].SysMemSlicePitch;
				}
				hr = Device->CreateTexture2D(&td, sd, output.Resource.ReleaseAndGetAddressOf());
			}
			else
			{
				hr = Device->CreateTexture2D(&td, nullptr, output.Resource.ReleaseAndGetAddressOf());
			}
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create texture cube resource failed.")));
				return FALSE;
			}
		}
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC srvd;
			{
				::ZeroMemory(&srvd, sizeof(srvd));
				srvd.Format = RDXGIFormatTranslate::ToDXGIOrUnknown(FormatSet.SRV);
				srvd.ViewDimension = D3D_SRV_DIMENSION::D3D11_SRV_DIMENSION_TEXTURECUBE;
				srvd.TextureCube.MostDetailedMip = 0u;
				srvd.TextureCube.MipLevels = textureDesc.MipLevels;
			}
			HRESULT hr = Device->CreateShaderResourceView(output.Resource.Get(), &srvd, output.ShaderResourceView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create texture cube resource SRV failed.")));
				return FALSE;
			}
		}
		output.Width		= textureDesc.Width;
		output.Height		= textureDesc.Height;
		output.MipLevels	= textureDesc.MipLevels;
		output.Format		= textureDesc.BufferFormat;
		output.BindFlags	= textureDesc.BindFlags;
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateBuffer(Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer, const RBufferDesc& bufferDesc, const RSubresourceDataDesc* subData)
	{
		D3D11_BUFFER_DESC bd;
		{
			::ZeroMemory(&bd, sizeof(bd));
			bd.ByteWidth = static_cast<UINT>(bufferDesc.ByteWidth);
			RDeviceD3D11::TranslateUsageFlag(bd.Usage, bufferDesc.Usage);
			RDeviceD3D11::TranslateBindFlag(bd.BindFlags, bufferDesc.BindFlags);
			RDeviceD3D11::TranslateCPUAccessFlag(bd.CPUAccessFlags, bufferDesc.CPUAccessFlags);
			RDeviceD3D11::TranslateResourceMiscFlag(bd.MiscFlags, bufferDesc.MiscFlags);
			bd.StructureByteStride = bufferDesc.StructureByteStride;
		}
		HRESULT hr = S_FALSE;
		if (subData)
		{
			D3D11_SUBRESOURCE_DATA sd;
			{
				::ZeroMemory(&sd, sizeof(sd));
				sd.pSysMem = subData->pSysMem;
				sd.SysMemPitch = subData->SysMemPitch;
				sd.SysMemSlicePitch = subData->SysMemSlicePitch;
			}
			hr = Device->CreateBuffer(&bd, &sd, buffer.ReleaseAndGetAddressOf());
		}
		else
		{
			hr = Device->CreateBuffer(&bd, nullptr, buffer.ReleaseAndGetAddressOf());
		}
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create buffer resource failed.")));
			return FALSE;
		}
		return TRUE;
	}
	void RDeviceD3D11::Present(UINT32 InSyncInterval) noexcept
	{
		SwapChain->Present(InSyncInterval, 0u);
	}
	void RDeviceD3D11::SetDefaultDepthStencilState()
	{
		ImmediateContext->OMSetDepthStencilState(nullptr, 0x0u);
	}
	void RDeviceD3D11::SetDepthStencilState(const Microsoft::WRL::ComPtr<ID3D11DepthStencilState>& dss, const UINT32& stencilRef)
	{
		ImmediateContext->OMSetDepthStencilState(dss.Get(), stencilRef);
	}
	void RDeviceD3D11::SetDefaultBlendState()
	{
		ImmediateContext->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
	}
	void RDeviceD3D11::SetBlendState(const Microsoft::WRL::ComPtr<ID3D11BlendState>& bs, const Color4& blendFactor, const UINT32& sampleMask)
	{
		ImmediateContext->OMSetBlendState(bs.Get(), blendFactor.rgba, sampleMask);
	}
	void RDeviceD3D11::SetNoRenderTarget()
	{
		ID3D11RenderTargetView* rtvs[] = { nullptr };
		ImmediateContext->OMSetRenderTargets(1u, rtvs, nullptr);
	}
	void RDeviceD3D11::SetRasterizerState(const Microsoft::WRL::ComPtr<ID3D11RasterizerState>& rs)
	{
		ImmediateContext->RSSetState(rs.Get());
	}
	void RDeviceD3D11::SetViewport(const EViewport& viewport)
	{
		D3D11_VIEWPORT vp = {
			viewport.TopLeftX, viewport.TopLeftY,
			viewport.Width, viewport.Height,
			viewport.MinDepth, viewport.MaxDepth };
		ImmediateContext->RSSetViewports(1u, &vp);
	}
	void RDeviceD3D11::SetViewports(const EViewport* viewports, const UINT32& viewportNum)
	{
		TArray<D3D11_VIEWPORT> vps;
		vps.SetNum(viewportNum);
		for (UINT32 i = 0u; i < viewportNum; i++)
		{
			vps[i].TopLeftX = viewports[i].TopLeftX;
			vps[i].TopLeftY = viewports[i].TopLeftY;
			vps[i].Width = viewports[i].Width;
			vps[i].Height = viewports[i].Height;
			vps[i].MinDepth = viewports[i].MinDepth;
			vps[i].MaxDepth = viewports[i].MaxDepth;
		}
		ImmediateContext->RSSetViewports(viewportNum, vps.GetData());
	}
	void RDeviceD3D11::SetNoVSShader()
	{
		ImmediateContext->VSSetShader(nullptr, nullptr, 0u);
	}
	void RDeviceD3D11::SetNoPSShader()
	{
		ImmediateContext->PSSetShader(nullptr, nullptr, 0u);
	}
	void RDeviceD3D11::SetNoCSShader()
	{
		ImmediateContext->CSSetShader(nullptr, nullptr, 0u);
	}
	void RDeviceD3D11::SetVSShader(const Microsoft::WRL::ComPtr<ID3D11VertexShader>& vs)
	{
		ImmediateContext->VSSetShader(vs.Get(), nullptr, 0u);
	}
	void RDeviceD3D11::SetPSShader(const Microsoft::WRL::ComPtr<ID3D11PixelShader>& ps)
	{
		ImmediateContext->PSSetShader(ps.Get(), nullptr, 0u);
	}
	void RDeviceD3D11::SetCSShader(const Microsoft::WRL::ComPtr<ID3D11ComputeShader>& cs)
	{
		ImmediateContext->CSSetShader(cs.Get(), nullptr, 0u);
	}
	void RDeviceD3D11::BindVSSamplerState(const Microsoft::WRL::ComPtr<ID3D11SamplerState>& ss, const UINT32& startSlot)
	{
		ImmediateContext->VSSetSamplers(startSlot, 1u, ss.GetAddressOf());
	}
	void RDeviceD3D11::BindVSSamplerStates(const Microsoft::WRL::ComPtr<ID3D11SamplerState>* ss, const UINT32& startSlot, const UINT32& ssNum)
	{
		TArray<ID3D11SamplerState*> sampler;
		sampler.SetNum(ssNum);
		for (UINT32 i = 0u; i < ssNum; i++)
		{
			sampler[i] = ss[i].Get();
		}
		ImmediateContext->VSSetSamplers(startSlot, ssNum, sampler.GetData());
	}
	void RDeviceD3D11::BindPSSamplerState(const Microsoft::WRL::ComPtr<ID3D11SamplerState>& ss, const UINT32& startSlot)
	{
		ImmediateContext->PSSetSamplers(startSlot, 1u, ss.GetAddressOf());
	}
	void RDeviceD3D11::BindPSSamplerStates(const Microsoft::WRL::ComPtr<ID3D11SamplerState>* ss, const UINT32& startSlot, const UINT32& ssNum)
	{
		TArray<ID3D11SamplerState*> sampler;
		sampler.SetNum(ssNum);
		for (UINT32 i = 0u; i < ssNum; i++)
		{
			sampler[i] = ss[i].Get();
		}
		ImmediateContext->PSSetSamplers(startSlot, ssNum, sampler.GetData());
	}
	void RDeviceD3D11::BindCSSamplerState(const Microsoft::WRL::ComPtr<ID3D11SamplerState>& ss, const UINT32& startSlot)
	{
		ImmediateContext->CSSetSamplers(startSlot, 1u, ss.GetAddressOf());
	}
	void RDeviceD3D11::BindCSSamplerStates(const Microsoft::WRL::ComPtr<ID3D11SamplerState>* ss, const UINT32& startSlot, const UINT32& ssNum)
	{
		TArray<ID3D11SamplerState*> sampler;
		sampler.SetNum(ssNum);
		for (UINT32 i = 0u; i < ssNum; i++)
		{
			sampler[i] = ss[i].Get();
		}
		ImmediateContext->CSSetSamplers(startSlot, ssNum, sampler.GetData());
	}
	void RDeviceD3D11::BindVSConstantBuffer(const Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer, const UINT32& startSlot)
	{
		ImmediateContext->VSSetConstantBuffers(startSlot, 1u, buffer.GetAddressOf());
	}
	void RDeviceD3D11::BindVSConstantBuffers(const Microsoft::WRL::ComPtr<ID3D11Buffer>* buffer, const UINT32& startSlot, const UINT32& bufferNum)
	{
		TArray<ID3D11Buffer*> buffers;
		buffers.SetNum(bufferNum);
		for (UINT32 i = 0u; i < bufferNum; i++)
		{
			buffers[i] = buffer[i].Get();
		}
		ImmediateContext->VSSetConstantBuffers(startSlot, bufferNum, buffers.GetData());
	}
	void RDeviceD3D11::BindPSConstantBuffer(const Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer, const UINT32& startSlot)
	{
		ImmediateContext->PSSetConstantBuffers(startSlot, 1u, buffer.GetAddressOf());
	}
	void RDeviceD3D11::BindPSConstantBuffers(const Microsoft::WRL::ComPtr<ID3D11Buffer>* buffer, const UINT32& startSlot, const UINT32& bufferNum)
	{
		TArray<ID3D11Buffer*> buffers;
		buffers.SetNum(bufferNum);
		for (UINT32 i = 0u; i < bufferNum; i++)
		{
			buffers[i] = buffer[i].Get();
		}
		ImmediateContext->PSSetConstantBuffers(startSlot, bufferNum, buffers.GetData());
	}
	void RDeviceD3D11::BindCSConstantBuffer(const Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer, const UINT32& startSlot)
	{
		ImmediateContext->CSSetConstantBuffers(startSlot, 1u, buffer.GetAddressOf());
	}
	void RDeviceD3D11::BindCSConstantBuffers(const Microsoft::WRL::ComPtr<ID3D11Buffer>* buffer, const UINT32& startSlot, const UINT32& bufferNum)
	{
		TArray<ID3D11Buffer*> buffers;
		buffers.SetNum(bufferNum);
		for (UINT32 i = 0u; i < bufferNum; i++)
		{
			buffers[i] = buffer[i].Get();
		}
		ImmediateContext->CSSetConstantBuffers(startSlot, bufferNum, buffers.GetData());
	}
	void RDeviceD3D11::BindVSShaderResourceView(const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv, const UINT32& startSlot)
	{
		ImmediateContext->VSSetShaderResources(startSlot, 1u, srv.GetAddressOf());
	}
	void RDeviceD3D11::BindVSShaderResourceViews(const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>* srv, const UINT32& startSlot, const UINT32& srvNum)
	{
		TArray<ID3D11ShaderResourceView*> srvs;
		srvs.SetNum(srvNum);
		for (UINT32 i = 0u; i < srvNum; i++)
		{
			srvs[i] = srv[i].Get();
		}
		ImmediateContext->VSSetShaderResources(startSlot, srvNum, srvs.GetData());
	}
	void RDeviceD3D11::BindPSShaderResourceView(const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv, const UINT32& startSlot)
	{
		ImmediateContext->PSSetShaderResources(startSlot, 1u, srv.GetAddressOf());
	}
	void RDeviceD3D11::BindPSShaderResourceViews(const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>* srv, const UINT32& startSlot, const UINT32& srvNum)
	{
		TArray<ID3D11ShaderResourceView*> srvs;
		srvs.SetNum(srvNum);
		for (UINT32 i = 0u; i < srvNum; i++)
		{
			srvs[i] = srv[i].Get();
		}
		ImmediateContext->PSSetShaderResources(startSlot, srvNum, srvs.GetData());
	}
	void RDeviceD3D11::BindCSShaderResourceView(const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv, const UINT32& startSlot)
	{
		ImmediateContext->CSSetShaderResources(startSlot, 1u, srv.GetAddressOf());
	}
	void RDeviceD3D11::BindCSShaderResourceViews(const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>* srv, const UINT32& startSlot, const UINT32& srvNum)
	{
		TArray<ID3D11ShaderResourceView*> srvs;
		srvs.SetNum(srvNum);
		for (UINT32 i = 0u; i < srvNum; i++)
		{
			srvs[i] = srv[i].Get();
		}
		ImmediateContext->CSSetShaderResources(startSlot, srvNum, srvs.GetData());
	}
	void RDeviceD3D11::BindNoCSUnorderedAccessView(const UINT32& startSlot)
	{
		ID3D11UnorderedAccessView* uavs[] = { nullptr };
		ImmediateContext->CSSetUnorderedAccessViews(startSlot, 1u, uavs, nullptr);
	}
	void RDeviceD3D11::BindCSUnorderedAccessView(const Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& uav, const UINT32& startSlot)
	{
		ImmediateContext->CSSetUnorderedAccessViews(startSlot, 1u, uav.GetAddressOf(), nullptr);
	}
	void RDeviceD3D11::BindCSUnorderedAccessViews(const Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>* uav, const UINT32& startSlot, const UINT32& uavNum)
	{
		TArray<ID3D11UnorderedAccessView*> uavs;
		uavs.SetNum(uavNum);
		for (UINT32 i = 0u; i < uavNum; i++)
		{
			uavs[i] = uav[i].Get();
		}
		ImmediateContext->CSSetUnorderedAccessViews(startSlot, uavNum, uavs.GetData(), nullptr);
	}
	void RDeviceD3D11::CopyTexture2DResource(const Microsoft::WRL::ComPtr<ID3D11Texture2D>& src, const Microsoft::WRL::ComPtr<ID3D11Texture2D>& dst)
	{
		ImmediateContext->CopyResource(dst.Get(), src.Get());
	}
	void RDeviceD3D11::ClearUnorderedAccessViewFloat(const Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& uav, const Color4& clearValue)
	{
		ImmediateContext->ClearUnorderedAccessViewFloat(uav.Get(), clearValue.rgba);
	}
	void RDeviceD3D11::ClearUnorderedAccessViewUint(const Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& uav, const Vector4Int& clearValue)
	{
		UINT32 values[4] = { static_cast<UINT32>(clearValue.x), static_cast<UINT32>(clearValue.y), static_cast<UINT32>(clearValue.z), static_cast<UINT32>(clearValue.w) };
		ImmediateContext->ClearUnorderedAccessViewUint(uav.Get(), values);
	}
	void RDeviceD3D11::SetInputLayoutAndVertexBuffer(const Microsoft::WRL::ComPtr<ID3D11InputLayout>& layout, const Microsoft::WRL::ComPtr<ID3D11Buffer>& vb, const UINT32& stride, const UINT32& offset)
	{
		ImmediateContext->IASetInputLayout(layout.Get());
		//D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT
		ImmediateContext->IASetVertexBuffers(0u, 1u, vb.GetAddressOf(), &stride, &offset);
	}
	void RDeviceD3D11::SetInputLayout(const Microsoft::WRL::ComPtr<ID3D11InputLayout>& layout)
	{
		ImmediateContext->IASetInputLayout(layout.Get());
	}
	void RDeviceD3D11::SetNoInputLayout()
	{
		ImmediateContext->IASetInputLayout(nullptr);
	}
	void RDeviceD3D11::SetVertexBuffer(const Microsoft::WRL::ComPtr<ID3D11Buffer>& InBuffer, UINT32 InStride, UINT32 InOffset, UINT32 InStartSlot, UINT32 InBufferNum)
	{
		//D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT
		ImmediateContext->IASetVertexBuffers(InStartSlot, InBufferNum, InBuffer.GetAddressOf(), &InStride, &InOffset);
	}
	void RDeviceD3D11::SetNoVertexBuffer()
	{
		ID3D11Buffer* Buffers[] = { nullptr };
		UINT32 Stride = 0u, Offset = 0u;
		//D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT
		ImmediateContext->IASetVertexBuffers(0u, 1u, Buffers, &Stride, &Offset);
	}
	void RDeviceD3D11::SetIndexBuffer(const Microsoft::WRL::ComPtr<ID3D11Buffer>& InBuffer, UINT32 InOffset, RFormatType InFormat)
	{
		DXGI_FORMAT IndexFormat = DXGI_FORMAT_UNKNOWN;
		RDeviceD3D11::TranslateResourceFormat(IndexFormat, InFormat);
		ImmediateContext->IASetIndexBuffer(InBuffer.Get(), IndexFormat, InOffset);
	}
	void RDeviceD3D11::SetNoIndexBuffer()
	{
		DXGI_FORMAT IndexFormat = DXGI_FORMAT_R32_UINT;
		ImmediateContext->IASetIndexBuffer(nullptr, IndexFormat, 0u);
	}
	void RDeviceD3D11::SetPrimitiveTopology(RPrimitiveTopologyType topology)
	{
		D3D_PRIMITIVE_TOPOLOGY output = D3D_PRIMITIVE_TOPOLOGY::D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
		TranslatePrimitiveTopology(output, topology);
		ImmediateContext->IASetPrimitiveTopology(output);
	}
	void RDeviceD3D11::Draw(const UINT32& vertexCount, const UINT32& startVertexLocation)
	{
		ImmediateContext->Draw(vertexCount, startVertexLocation);
	}
	void RDeviceD3D11::DrawIndexed(const UINT32& indexCount, const UINT32& startIndexLocation, const INT32& baseVertexLocation)
	{
		ImmediateContext->DrawIndexed(indexCount, startIndexLocation, baseVertexLocation);
	}
	void RDeviceD3D11::DrawIndexedInstance(const UINT32& instanceCount, const UINT32& indexCountPerInstance, const UINT32& startInstanceLocation, const UINT32& startIndexLocation, const INT32& BaseVertexLocation)
	{
		ImmediateContext->DrawIndexedInstanced(indexCountPerInstance, instanceCount, startIndexLocation, BaseVertexLocation, startInstanceLocation);
	}
	void RDeviceD3D11::Dispatch(const UINT32& x, const UINT32& y, const UINT32& z)
	{
		ImmediateContext->Dispatch(x, y, z);
	}
	void RDeviceD3D11::DispatchIndirect(const Microsoft::WRL::ComPtr<ID3D11Buffer>& arg, const UINT32& alignedByteOffsetForArgs)
	{
		ImmediateContext->DispatchIndirect(arg.Get(), alignedByteOffsetForArgs);
	}
	BOOL32 RDeviceD3D11::CreateDepthStencilState(Microsoft::WRL::ComPtr<ID3D11DepthStencilState>& dss, const RDepthState& depthState, const RStencilState* stencilState)
	{
		D3D11_DEPTH_STENCIL_DESC dsd;
		{
			::ZeroMemory(&dsd, sizeof(dsd));
			RDeviceD3D11::TranslateDepthStencilState(dsd, depthState, stencilState);
		}
		HRESULT hr = Device->CreateDepthStencilState(&dsd, dss.ReleaseAndGetAddressOf());
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create depth stencil state failed.")));
			return FALSE;
		}
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateBlendState(Microsoft::WRL::ComPtr<ID3D11BlendState>& OutBlendState, const RBlendDesc& InBlendDesc)
	{
		const INT32 BlendStateNum = InBlendDesc.BlendStates.Num<INT32>();
		if ((BlendStateNum <= 0) || (BlendStateNum > 8))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create blend state check failed.")));
			return FALSE;
		}
		D3D11_BLEND_DESC D3DBlendDesc;
		{
			::ZeroMemory(&D3DBlendDesc, sizeof(D3DBlendDesc));
			D3DBlendDesc.AlphaToCoverageEnable = InBlendDesc.AlphaToCoverageEnable;
			D3DBlendDesc.IndependentBlendEnable = InBlendDesc.IndependentBlendEnable;
			RDeviceD3D11::TranslateBlendState(D3DBlendDesc.RenderTarget[0], InBlendDesc.BlendStates[0]);
			if (D3DBlendDesc.IndependentBlendEnable)
			{
				for (INT32 i = 1; i < BlendStateNum; i++)
				{
					RDeviceD3D11::TranslateBlendState(D3DBlendDesc.RenderTarget[i], InBlendDesc.BlendStates[i]);
				}
			}
		}
		HRESULT hr = Device->CreateBlendState(&D3DBlendDesc, OutBlendState.ReleaseAndGetAddressOf());
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create blend state failed.")));
			return FALSE;
		}
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateRasterizerState(Microsoft::WRL::ComPtr<ID3D11RasterizerState>& rs, const RRasterizerState& rasterizerState)
	{
		D3D11_RASTERIZER_DESC rd;
		{
			::ZeroMemory(&rd, sizeof(rd));
			RDeviceD3D11::TranslateRasterizerState(rd.CullMode, rd.FillMode, rasterizerState);
			rd.FrontCounterClockwise = FALSE;
			rd.DepthBias = D3D11_DEFAULT_DEPTH_BIAS;
			rd.DepthBiasClamp = D3D11_DEFAULT_DEPTH_BIAS_CLAMP;
			rd.SlopeScaledDepthBias = D3D11_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
			rd.DepthClipEnable = TRUE;
			// D3D12 always applies the scissor rectangle; D3D11 makes it a rasterizer state
			// flag. The renderer establishes a scissor before every graphics draw (the view
			// rectangle for a camera pass, the tile for a shadow view, the clip rect for each
			// ImGui command), so the flag has to be on or those rectangles are silently
			// ignored. The ImGui clipping was the visible symptom: a table scrolled inside
			// its window drew past the window edge because no scissor reached the rasterizer.
			rd.ScissorEnable = TRUE;
			rd.MultisampleEnable = FALSE;
			rd.AntialiasedLineEnable = FALSE;
		}
		HRESULT hr = Device->CreateRasterizerState(&rd, rs.ReleaseAndGetAddressOf());
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create rasterizer state failed.")));
			return FALSE;
		}
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateSamplerState(Microsoft::WRL::ComPtr<ID3D11SamplerState>& ss, const RSamplerState& samplerState)
	{
		D3D11_SAMPLER_DESC sd;
		{
			::ZeroMemory(&sd, sizeof(sd));
			RDeviceD3D11::TranslateSamplerState(sd, samplerState);
		}
		HRESULT hr = Device->CreateSamplerState(&sd, ss.ReleaseAndGetAddressOf());
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create sampler state failed.")));
			return FALSE;
		}
		return TRUE;
	}
	BOOL32 RDeviceD3D11::CreateQuery(Microsoft::WRL::ComPtr<ID3D11Query>& q, const RQueryDesc& queryDesc)
	{
		D3D11_QUERY_DESC qd;
		{
			::ZeroMemory(&qd, sizeof(qd));
			RDeviceD3D11::TranslateQueryDesc(qd, queryDesc);
		}
		HRESULT hr = Device->CreateQuery(&qd, q.ReleaseAndGetAddressOf());
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create query failed.")));
			return FALSE;
		}
		return TRUE;
	}
	BOOL32 RDeviceD3D11::GetData(ID3D11Asynchronous* pAsync, void* output, const UINT32& size, RAsyncGetDataFlagType flag)
	{
		UINT32 getDataFlag = 0u;
		RDeviceD3D11::TranslateGetDataFlag(getDataFlag, flag);
		HRESULT hr = ImmediateContext->GetData(pAsync, output, size, getDataFlag);
		return (!(FAILED(hr)));
	}
	void RDeviceD3D11::Begin(ID3D11Asynchronous* pAsync)
	{
		ImmediateContext->Begin(pAsync);
	}
	void RDeviceD3D11::End(ID3D11Asynchronous* pAsync)
	{
		ImmediateContext->End(pAsync);
	}
	void RDeviceD3D11::TranslateBindFlag(UINT32& output, UINT8 input)
	{
		static RBindFlagType bindFlagTypes[] =
		{
			RBindFlagType::BIND_VERTEX_BUFFER,
			RBindFlagType::BIND_INDEX_BUFFER,
			RBindFlagType::BIND_CONSTANT_BUFFER,
			RBindFlagType::BIND_SHADER_RESOURCE,
			RBindFlagType::BIND_STREAM_OUTPUT,
			RBindFlagType::BIND_RENDER_TARGET,
			RBindFlagType::BIND_DEPTH_STENCIL,
			RBindFlagType::BIND_UNORDERED_ACCESS
		};
		static UINT32 d3dBindFlagTypes[] =
		{
			D3D11_BIND_FLAG::D3D11_BIND_VERTEX_BUFFER,
			D3D11_BIND_FLAG::D3D11_BIND_INDEX_BUFFER,
			D3D11_BIND_FLAG::D3D11_BIND_CONSTANT_BUFFER,
			D3D11_BIND_FLAG::D3D11_BIND_SHADER_RESOURCE,
			D3D11_BIND_FLAG::D3D11_BIND_STREAM_OUTPUT,
			D3D11_BIND_FLAG::D3D11_BIND_RENDER_TARGET,
			D3D11_BIND_FLAG::D3D11_BIND_DEPTH_STENCIL,
			D3D11_BIND_FLAG::D3D11_BIND_UNORDERED_ACCESS
		};
		output = 0u;
		if (input == RBindFlagType::BIND_NONE)
		{
			return;
		}
		for (UINT32 i = 0u; i < 8u; i++)
		{
			if ((input & bindFlagTypes[i]) != 0)
			{
				output |= d3dBindFlagTypes[i];
			}
		}
	}
	void RDeviceD3D11::TranslateUsageFlag(D3D11_USAGE& output, RUsageFlagType input)
	{
		static TMap<RUsageFlagType, D3D11_USAGE> usageFlagMap =
		{
			{ RUsageFlagType::USAGE_DEFAULT		, D3D11_USAGE::D3D11_USAGE_DEFAULT },
			{ RUsageFlagType::USAGE_IMMUTABLE	, D3D11_USAGE::D3D11_USAGE_IMMUTABLE },
			{ RUsageFlagType::USAGE_DYNAMIC		, D3D11_USAGE::D3D11_USAGE_DYNAMIC },
			{ RUsageFlagType::USAGE_STAGING		, D3D11_USAGE::D3D11_USAGE_STAGING }
		};
		output = usageFlagMap[input];
	}
	void RDeviceD3D11::TranslateCPUAccessFlag(UINT32& output, RCPUAccessFlagType input)
	{
		static RCPUAccessFlagType CPUAccessFlagTypes[] =
		{
			RCPUAccessFlagType::CPU_ACCESS_READ,
			RCPUAccessFlagType::CPU_ACCESS_WRITE
		};
		static UINT32 d3dCPUAccessFlagTypes[] =
		{
			D3D11_CPU_ACCESS_FLAG::D3D11_CPU_ACCESS_READ,
			D3D11_CPU_ACCESS_FLAG::D3D11_CPU_ACCESS_WRITE
		};
		output = 0u;
		if (input == RCPUAccessFlagType::CPU_ACCESS_DEFAULT)
		{
			return;
		}
		for (UINT32 i = 0u; i < 2u; i++)
		{
			if ((input & CPUAccessFlagTypes[i]) != 0)
			{
				output |= d3dCPUAccessFlagTypes[i];
			}
		}
	}
	void RDeviceD3D11::TranslateResourceMiscFlag(UINT32& output, RResourceMiscFlagType input)
	{
		static RResourceMiscFlagType miscFlagTypes[] =
		{
			RResourceMiscFlagType::RESOURCE_MISC_GENERATE_MIPS,
			RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE,
			RResourceMiscFlagType::RESOURCE_MISC_DRAWINDIRECT_ARGS,
			RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED,
			RResourceMiscFlagType::RESOURCE_MISC_RESOURCE_CLAMP
		};
		static UINT32 d3dMiscFlagTypes[] =
		{
			D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_GENERATE_MIPS,
			D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_TEXTURECUBE,
			D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS,
			D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
			D3D11_RESOURCE_MISC_FLAG::D3D11_RESOURCE_MISC_RESOURCE_CLAMP
		};
		output = 0u;
		if (input == RResourceMiscFlagType::RESOURCE_MISC_NONE)
		{
			return;
		}
		for (UINT32 i = 0u; i < 5u; i++)
		{
			if ((input & miscFlagTypes[i]) != 0)
			{
				output |= d3dMiscFlagTypes[i];
			}
		}
	}
	void RDeviceD3D11::TranslateResourceFormat(DXGI_FORMAT& output, RFormatType input)
	{
		// The table is not in this file: it is shared with the D3D12 back-end
		// (RenderDevice/DXGIFormatTranslate), so the two APIs cannot drift apart on which
		// format they think a format is. A format the table does not carry is reported
		// there instead of turning into DXGI_FORMAT_UNKNOWN in silence.
		RDXGIFormatTranslate::TranslateToDXGI(output, input);
	}
	void RDeviceD3D11::TranslateUAVFlag(UINT32& output, RUAVFlagType input)
	{
		static RUAVFlagType UAVFlagTypes[] =
		{
			RUAVFlagType::UAV_FLAG_RAW,
			RUAVFlagType::UAV_FLAG_APPEND,
			RUAVFlagType::UAV_FLAG_COUNTER
		};
		static UINT32 d3dUAVFlagTypes[] =
		{
			D3D11_BUFFER_UAV_FLAG::D3D11_BUFFER_UAV_FLAG_RAW,
			D3D11_BUFFER_UAV_FLAG::D3D11_BUFFER_UAV_FLAG_APPEND,
			D3D11_BUFFER_UAV_FLAG::D3D11_BUFFER_UAV_FLAG_COUNTER
		};
		output = 0u;
		if (input == RUAVFlagType::UAV_FLAG_NONE)
		{
			return;
		}
		for (UINT32 i = 0u; i < 2u; i++)
		{
			if ((input & UAVFlagTypes[i]) != 0)
			{
				output |= d3dUAVFlagTypes[i];
			}
		}
	}
	void RDeviceD3D11::TranslateComparisonFunction(D3D11_COMPARISON_FUNC& output, RComparisonFunctionType input)
	{
		static TMap<RComparisonFunctionType, D3D11_COMPARISON_FUNC> comparisonFuncMap =
		{
			{ RComparisonFunctionType::COMPARISON_NEVER			, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_NEVER },
			{ RComparisonFunctionType::COMPARISON_LESS			, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_LESS },
			{ RComparisonFunctionType::COMPARISON_EQUAL			, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_EQUAL },
			{ RComparisonFunctionType::COMPARISON_LESS_EQUAL	, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_LESS_EQUAL },
			{ RComparisonFunctionType::COMPARISON_GREATER		, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_GREATER },
			{ RComparisonFunctionType::COMPARISON_NOT_EQUAL		, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_NOT_EQUAL },
			{ RComparisonFunctionType::COMPARISON_GREATER_EQUAL	, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_GREATER_EQUAL },
			{ RComparisonFunctionType::COMPARISON_ALWAYS		, D3D11_COMPARISON_FUNC::D3D11_COMPARISON_ALWAYS }
		};
		output = comparisonFuncMap[input];
	}
	void RDeviceD3D11::TranslateStencilStateType(D3D11_DEPTH_STENCILOP_DESC& output, const RStencilStateType& input)
	{
		static TMap<RStencilOperationType, D3D11_STENCIL_OP> stencilOpMap =
		{
			{ RStencilOperationType::STENCIL_OP_KEEP		, D3D11_STENCIL_OP::D3D11_STENCIL_OP_KEEP },
			{ RStencilOperationType::STENCIL_OP_ZERO		, D3D11_STENCIL_OP::D3D11_STENCIL_OP_ZERO },
			{ RStencilOperationType::STENCIL_OP_REPLACE		, D3D11_STENCIL_OP::D3D11_STENCIL_OP_REPLACE },
			{ RStencilOperationType::STENCIL_OP_INCR_SAT	, D3D11_STENCIL_OP::D3D11_STENCIL_OP_INCR_SAT },
			{ RStencilOperationType::STENCIL_OP_DECR_SAT	, D3D11_STENCIL_OP::D3D11_STENCIL_OP_DECR_SAT },
			{ RStencilOperationType::STENCIL_OP_INVERT		, D3D11_STENCIL_OP::D3D11_STENCIL_OP_INVERT },
			{ RStencilOperationType::STENCIL_OP_INCR		, D3D11_STENCIL_OP::D3D11_STENCIL_OP_INCR },
			{ RStencilOperationType::STENCIL_OP_DECR		, D3D11_STENCIL_OP::D3D11_STENCIL_OP_DECR }
		};
		output.StencilFailOp = stencilOpMap[input.StencilFailOp];
		output.StencilDepthFailOp = stencilOpMap[input.StencilDepthFailOp];
		output.StencilPassOp = stencilOpMap[input.StencilPassOp];
		RDeviceD3D11::TranslateComparisonFunction(output.StencilFunc, input.StencilFunc);
	}
	void RDeviceD3D11::TranslateDepthStencilState(D3D11_DEPTH_STENCIL_DESC& output, const RDepthState& depthInput, const RStencilState* stencilInput)
	{
		static TMap<RDepthWriteMaskType, D3D11_DEPTH_WRITE_MASK> depthWriteMap =
		{
			{ RDepthWriteMaskType::DEPTH_WRITE_MASK_ZERO	, D3D11_DEPTH_WRITE_MASK::D3D11_DEPTH_WRITE_MASK_ZERO },
			{ RDepthWriteMaskType::DEPTH_WRITE_MASK_ALL		, D3D11_DEPTH_WRITE_MASK::D3D11_DEPTH_WRITE_MASK_ALL }
		};
		output.DepthEnable = depthInput.DepthEnable;
		output.DepthWriteMask = depthWriteMap[depthInput.DepthWriteMask];
		RDeviceD3D11::TranslateComparisonFunction(output.DepthFunc, depthInput.DepthFunc);
		output.StencilEnable = FALSE;
		if (stencilInput)
		{
			output.StencilEnable = TRUE;
			output.StencilReadMask = static_cast<UINT8>(stencilInput->StencilReadMask & 0xffu);
			output.StencilWriteMask = static_cast<UINT8>(stencilInput->StencilWriteMask & 0xffu);
			RDeviceD3D11::TranslateStencilStateType(output.FrontFace, stencilInput->FrontFace);
			RDeviceD3D11::TranslateStencilStateType(output.BackFace, stencilInput->BackFace);
		}
	}
	void RDeviceD3D11::TranslateBlendState(D3D11_RENDER_TARGET_BLEND_DESC& output, const RBlendState& input)
	{
		static TMap<RBlendOptionType, D3D11_BLEND> blendMap =
		{
			{ RBlendOptionType::BLEND_ZERO				, D3D11_BLEND::D3D11_BLEND_ZERO },
			{ RBlendOptionType::BLEND_ONE				, D3D11_BLEND::D3D11_BLEND_ONE },
			{ RBlendOptionType::BLEND_SRC_COLOR			, D3D11_BLEND::D3D11_BLEND_SRC_COLOR },
			{ RBlendOptionType::BLEND_INV_SRC_COLOR		, D3D11_BLEND::D3D11_BLEND_INV_SRC_COLOR },
			{ RBlendOptionType::BLEND_SRC_ALPHA			, D3D11_BLEND::D3D11_BLEND_SRC_ALPHA },
			{ RBlendOptionType::BLEND_INV_SRC_ALPHA		, D3D11_BLEND::D3D11_BLEND_INV_SRC_ALPHA },
			{ RBlendOptionType::BLEND_DEST_ALPHA		, D3D11_BLEND::D3D11_BLEND_DEST_ALPHA },
			{ RBlendOptionType::BLEND_INV_DEST_ALPHA	, D3D11_BLEND::D3D11_BLEND_INV_DEST_ALPHA },
			{ RBlendOptionType::BLEND_DEST_COLOR		, D3D11_BLEND::D3D11_BLEND_DEST_COLOR },
			{ RBlendOptionType::BLEND_INV_DEST_COLOR	, D3D11_BLEND::D3D11_BLEND_INV_DEST_COLOR },
			{ RBlendOptionType::BLEND_SRC_ALPHA_SAT		, D3D11_BLEND::D3D11_BLEND_SRC_ALPHA_SAT },
			{ RBlendOptionType::BLEND_BLEND_FACTOR		, D3D11_BLEND::D3D11_BLEND_BLEND_FACTOR },
			{ RBlendOptionType::BLEND_INV_BLEND_FACTOR	, D3D11_BLEND::D3D11_BLEND_INV_BLEND_FACTOR }
		};
		static TMap<RBlendOperationType, D3D11_BLEND_OP> blendOpMap =
		{
			{ RBlendOperationType::BLEND_OP_ADD				, D3D11_BLEND_OP::D3D11_BLEND_OP_ADD },
			{ RBlendOperationType::BLEND_OP_SUBTRACT		, D3D11_BLEND_OP::D3D11_BLEND_OP_SUBTRACT },
			{ RBlendOperationType::BLEND_OP_REV_SUBTRACT	, D3D11_BLEND_OP::D3D11_BLEND_OP_REV_SUBTRACT },
			{ RBlendOperationType::BLEND_OP_MIN				, D3D11_BLEND_OP::D3D11_BLEND_OP_MIN },
			{ RBlendOperationType::BLEND_OP_MAX				, D3D11_BLEND_OP::D3D11_BLEND_OP_MAX }
		};
		static RColorWriteMaskType colorWriteMaskTypes[] =
		{
			RColorWriteMaskType::COLOR_WRITE_MASK_RED,
			RColorWriteMaskType::COLOR_WRITE_MASK_GREEN,
			RColorWriteMaskType::COLOR_WRITE_MASK_BLUE,
			RColorWriteMaskType::COLOR_WRITE_MASK_ALPHA
		};
		static D3D11_COLOR_WRITE_ENABLE d3dColorWriteMaskTypes[] =
		{
			D3D11_COLOR_WRITE_ENABLE::D3D11_COLOR_WRITE_ENABLE_RED,
			D3D11_COLOR_WRITE_ENABLE::D3D11_COLOR_WRITE_ENABLE_GREEN,
			D3D11_COLOR_WRITE_ENABLE::D3D11_COLOR_WRITE_ENABLE_BLUE,
			D3D11_COLOR_WRITE_ENABLE::D3D11_COLOR_WRITE_ENABLE_ALPHA
		};
		output.BlendEnable = input.BlendEnable;
		output.SrcBlend = blendMap[input.SrcBlend];
		output.DestBlend = blendMap[input.DstBlend];
		output.BlendOp = blendOpMap[input.BlendOp];
		output.SrcBlendAlpha = blendMap[input.SrcBlendAlpha];
		output.DestBlendAlpha = blendMap[input.DstBlendAlpha];
		output.BlendOpAlpha = blendOpMap[input.BlendOpAlpha];
		if (input.RenderTargetWriteMask == (RColorWriteMaskType::COLOR_WRITE_MASK_ALL))
		{
			output.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE::D3D11_COLOR_WRITE_ENABLE_ALL;
		}
		else
		{
			output.RenderTargetWriteMask = 0u;
			for (UINT32 i = 0u; i < 4u; i++)
			{
				if ((input.RenderTargetWriteMask & colorWriteMaskTypes[i]) != 0)
				{
					output.RenderTargetWriteMask |= d3dColorWriteMaskTypes[i];
				}
			}
		}
	}
	void RDeviceD3D11::TranslateRasterizerState(D3D11_CULL_MODE& outputCull, D3D11_FILL_MODE& outputFill, const RRasterizerState& input)
	{
		static TMap<RCullModeType, D3D11_CULL_MODE> cullMap =
		{
			{ RCullModeType::CULL_NONE	, D3D11_CULL_MODE::D3D11_CULL_NONE },
			{ RCullModeType::CULL_FRONT	, D3D11_CULL_MODE::D3D11_CULL_FRONT },
			{ RCullModeType::CULL_BACK	, D3D11_CULL_MODE::D3D11_CULL_BACK }
		};
		static TMap<RFillModeType, D3D11_FILL_MODE> fillMap =
		{
			{ RFillModeType::FILL_WIREFRAME	, D3D11_FILL_MODE::D3D11_FILL_WIREFRAME },
			{ RFillModeType::FILL_SOLID		, D3D11_FILL_MODE::D3D11_FILL_SOLID }
		};
		outputCull = cullMap[input.CullMode];
		outputFill = fillMap[input.FillMode];
	}
	void RDeviceD3D11::TranslateSamplerState(D3D11_SAMPLER_DESC& output, const RSamplerState& input)
	{
		static TMap<RFilterType, D3D11_FILTER> filterMap =
		{
			{ RFilterType::FILTER_POINT			, D3D11_FILTER::D3D11_FILTER_MIN_MAG_MIP_POINT },
			{ RFilterType::FILTER_LINEAR		, D3D11_FILTER::D3D11_FILTER_MIN_MAG_MIP_LINEAR },
			{ RFilterType::FILTER_ANISOTROPIC	, D3D11_FILTER::D3D11_FILTER_ANISOTROPIC }
		};
		static TMap<RTextureAddressModeType, D3D11_TEXTURE_ADDRESS_MODE> textureAddressModeMap =
		{
			{ RTextureAddressModeType::TEXTURE_ADDRESS_WRAP			, D3D11_TEXTURE_ADDRESS_MODE::D3D11_TEXTURE_ADDRESS_WRAP },
			{ RTextureAddressModeType::TEXTURE_ADDRESS_MIRROR		, D3D11_TEXTURE_ADDRESS_MODE::D3D11_TEXTURE_ADDRESS_MIRROR },
			{ RTextureAddressModeType::TEXTURE_ADDRESS_CLAMP		, D3D11_TEXTURE_ADDRESS_MODE::D3D11_TEXTURE_ADDRESS_CLAMP },
			{ RTextureAddressModeType::TEXTURE_ADDRESS_BORDER		, D3D11_TEXTURE_ADDRESS_MODE::D3D11_TEXTURE_ADDRESS_BORDER },
			{ RTextureAddressModeType::TEXTURE_ADDRESS_MIRROR_ONCE	, D3D11_TEXTURE_ADDRESS_MODE::D3D11_TEXTURE_ADDRESS_MIRROR_ONCE }
		};
		output.Filter = filterMap[input.Filter];
		output.AddressU = textureAddressModeMap[input.AddressU];
		output.AddressV = textureAddressModeMap[input.AddressV];
		output.AddressW = textureAddressModeMap[input.AddressW];
		output.MipLODBias = input.MipLODBias;
		output.MaxAnisotropy = input.MaxAnisotropy;
		// D3D11 honors a comparison function only for the comparison filter variants, and the
		// engine filter enum has none, so a non-NEVER function would be dropped silently here
		// (the D3D11 debug layer reports the same ignored ComparisonFunc). The desc is the
		// caller's to get right.
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("Sampler comparison function is set on a filter without a comparison variant.")),
			(input.ComparisonFunc == RComparisonFunctionType::COMPARISON_NEVER));
		RDeviceD3D11::TranslateComparisonFunction(output.ComparisonFunc, input.ComparisonFunc);
		output.BorderColor[0] = input.BorderColor.r;
		output.BorderColor[1] = input.BorderColor.g;
		output.BorderColor[2] = input.BorderColor.b;
		output.BorderColor[3] = input.BorderColor.a;
		output.MinLOD = input.MinLOD;
		output.MaxLOD = input.MaxLOD;
	}
	void RDeviceD3D11::TranslateClearDepthStencilFlag(UINT32& output, const UINT32& input)
	{
		static RClearDepthStencilFlagType clearDepthStencilFlagTypes[] =
		{
			RClearDepthStencilFlagType::CLEAR_DEPTH,
			RClearDepthStencilFlagType::CLEAR_STENCIL
		};
		static UINT32 d3dClearDepthStencilFlagTypes[] =
		{
			D3D11_CLEAR_FLAG::D3D11_CLEAR_DEPTH,
			D3D11_CLEAR_FLAG::D3D11_CLEAR_STENCIL,
		};
		output = 0u;
		if (input == RClearDepthStencilFlagType::CLEAR_NONE)
		{
			return;
		}
		for (UINT32 i = 0u; i < 2u; i++)
		{
			if ((input & clearDepthStencilFlagTypes[i]) != 0)
			{
				output |= d3dClearDepthStencilFlagTypes[i];
			}
		}
	}
	void RDeviceD3D11::TranslatePrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY& output, RPrimitiveTopologyType input)
	{
		static TMap<RPrimitiveTopologyType, D3D_PRIMITIVE_TOPOLOGY> primitiveTopologyMap =
		{
			{ RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_UNDEFINED		, D3D_PRIMITIVE_TOPOLOGY::D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED },
			{ RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_POINTLIST		, D3D_PRIMITIVE_TOPOLOGY::D3D11_PRIMITIVE_TOPOLOGY_POINTLIST },
			{ RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_LINELIST		, D3D_PRIMITIVE_TOPOLOGY::D3D11_PRIMITIVE_TOPOLOGY_LINELIST },
			{ RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_LINESTRIP		, D3D_PRIMITIVE_TOPOLOGY::D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP },
			{ RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST	, D3D_PRIMITIVE_TOPOLOGY::D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST },
			{ RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLESTRIP	, D3D_PRIMITIVE_TOPOLOGY::D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP }
		};
		output = primitiveTopologyMap[input];
	}
	void RDeviceD3D11::TranslateQueryDesc(D3D11_QUERY_DESC& output, const RQueryDesc& input)
	{
		static TMap<RQueryType, D3D11_QUERY> queryTypeMap =
		{
			{ RQueryType::QUERY_EVENT							, D3D11_QUERY::D3D11_QUERY_EVENT },
			{ RQueryType::QUERY_OCCLUSION						, D3D11_QUERY::D3D11_QUERY_OCCLUSION },
			{ RQueryType::QUERY_TIMESTAMP						, D3D11_QUERY::D3D11_QUERY_TIMESTAMP },
			{ RQueryType::QUERY_TIMESTAMP_DISJOINT				, D3D11_QUERY::D3D11_QUERY_TIMESTAMP_DISJOINT },
			{ RQueryType::QUERY_PIPELINE_STATISTICS				, D3D11_QUERY::D3D11_QUERY_PIPELINE_STATISTICS },
			{ RQueryType::QUERY_OCCLUSION_PREDICATE				, D3D11_QUERY::D3D11_QUERY_OCCLUSION_PREDICATE },
			{ RQueryType::QUERY_SO_STATISTICS					, D3D11_QUERY::D3D11_QUERY_SO_STATISTICS },
			{ RQueryType::QUERY_SO_OVERFLOW_PREDICATE			, D3D11_QUERY::D3D11_QUERY_SO_OVERFLOW_PREDICATE },
			{ RQueryType::QUERY_SO_STATISTICS_STREAM0			, D3D11_QUERY::D3D11_QUERY_SO_STATISTICS_STREAM0 },
			{ RQueryType::QUERY_SO_OVERFLOW_PREDICATE_STREAM0	, D3D11_QUERY::D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM0 },
			{ RQueryType::QUERY_SO_STATISTICS_STREAM1			, D3D11_QUERY::D3D11_QUERY_SO_STATISTICS_STREAM1 },
			{ RQueryType::QUERY_SO_OVERFLOW_PREDICATE_STREAM1	, D3D11_QUERY::D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM1 },
			{ RQueryType::QUERY_SO_STATISTICS_STREAM2			, D3D11_QUERY::D3D11_QUERY_SO_STATISTICS_STREAM2 },
			{ RQueryType::QUERY_SO_OVERFLOW_PREDICATE_STREAM2	, D3D11_QUERY::D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM2 },
			{ RQueryType::QUERY_SO_STATISTICS_STREAM3			, D3D11_QUERY::D3D11_QUERY_SO_STATISTICS_STREAM3 },
			{ RQueryType::QUERY_SO_OVERFLOW_PREDICATE_STREAM3	, D3D11_QUERY::D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM3 }
		};
		static RQueryMiscFlagType queryMiscFlagTypes[] =
		{
			RQueryMiscFlagType::QUERY_MISC_PREDICATEHINT
		};
		static UINT32 d3dQueryMiscFlagTypes[] =
		{
			D3D11_QUERY_MISC_FLAG::D3D11_QUERY_MISC_PREDICATEHINT
		};
		output.Query = queryTypeMap[input.QueryType];
		output.MiscFlags = 0u;
		if (input.MiscFlags == RQueryMiscFlagType::QUERY_MISC_DEFAULT)
		{
			return;
		}
		for (UINT32 i = 0u; i < 1u; i++)
		{
			if ((input.MiscFlags & queryMiscFlagTypes[i]) != 0)
			{
				output.MiscFlags |= d3dQueryMiscFlagTypes[i];
			}
		}
	}
	void RDeviceD3D11::TranslateGetDataFlag(UINT32& output, RAsyncGetDataFlagType input)
	{
		static RAsyncGetDataFlagType asyncGetDataFlagTypes[] =
		{
			RAsyncGetDataFlagType::ASYNC_GETDATA_DONOTFLUSH
		};
		static UINT32 d3dAsyncGetDataFlagTypes[] =
		{
			D3D11_ASYNC_GETDATA_FLAG::D3D11_ASYNC_GETDATA_DONOTFLUSH
		};
		output = 0u;
		if (input == RAsyncGetDataFlagType::ASYNC_GETDATA_DEFAULT)
		{
			return;
		}
		for (UINT32 i = 0u; i < 1u; i++)
		{
			if ((input & asyncGetDataFlagTypes[i]) != 0)
			{
				output |= d3dAsyncGetDataFlagTypes[i];
			}
		}
	}
	void RDeviceD3D11::TranslateResourceMapType(D3D11_MAP& output, RResourceMapType input)
	{
		static TMap<RResourceMapType, D3D11_MAP> resourceMapTypes =
		{
			{ RResourceMapType::RESOURCE_MAP_READ				, D3D11_MAP::D3D11_MAP_READ },
			{ RResourceMapType::RESOURCE_MAP_WRITE				, D3D11_MAP::D3D11_MAP_WRITE },
			{ RResourceMapType::RESOURCE_MAP_READ_WRITE			, D3D11_MAP::D3D11_MAP_READ_WRITE },
			{ RResourceMapType::RESOURCE_MAP_WRITE_DISCARD		, D3D11_MAP::D3D11_MAP_WRITE_DISCARD },
			{ RResourceMapType::RESOURCE_MAP_WRITE_NO_OVERWRITE	, D3D11_MAP::D3D11_MAP_WRITE_NO_OVERWRITE }
		};
		output = resourceMapTypes[input];
	}
	void RDeviceD3D11::TranslateResourceMapFlag(UINT32& output, RResourceMapFlagType input)
	{
		static TMap<RResourceMapFlagType, UINT32> resourceMapFlagTypes =
		{
			{ RResourceMapFlagType::RESOURCE_MAP_FLAG_NONE			, 0u },
			{ RResourceMapFlagType::RESOURCE_MAP_FLAG_DO_NOT_WAIT	, D3D11_MAP_FLAG::D3D11_MAP_FLAG_DO_NOT_WAIT }
		};
		output = resourceMapFlagTypes[input];
	}
	void RDeviceD3D11::TranslateInputLayoutDesc(D3D11_INPUT_ELEMENT_DESC& output, const RInputLayoutDesc& input)
	{
		static TMap<RInputClassificationType, D3D11_INPUT_CLASSIFICATION> classificationMap =
		{
			{ RInputClassificationType::INPUT_PER_VERTEX_DATA	, D3D11_INPUT_CLASSIFICATION::D3D11_INPUT_PER_VERTEX_DATA },
			{ RInputClassificationType::INPUT_PER_INSTANCE_DATA	, D3D11_INPUT_CLASSIFICATION::D3D11_INPUT_PER_INSTANCE_DATA }
		};
		::ZeroMemory(&output, sizeof(output));

		enum ESemanticIndexType : UINT8
		{
			SEMANTIC_INDEX_PSIZE		= 0,
			SEMANTIC_INDEX_POSITIONT,
			SEMANTIC_INDEX_BINORMAL,
			SEMANTIC_INDEX_BLENDWEIGHT,
			SEMANTIC_INDEX_BLENDINDICES,
			SEMANTIC_INDEX_COLOR,
			SEMANTIC_INDEX_TANGENT,
			SEMANTIC_INDEX_NORMAL,
			SEMANTIC_INDEX_POSITION,
			SEMANTIC_INDEX_TEXCOORD,
			SEMANTIC_INDEX_COUNT
		};
		static const CHAR* StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_COUNT] =
		{
			"PSIZE",
			"POSITIONT",
			"BINORMAL",
			"BLENDWEIGHT",
			"BLENDINDICES",
			"COLOR",
			"TANGENT",
			"NORMAL",
			"POSITION",
			"TEXCOORD"
		};

		auto TranslateMemberToFormat = [](const RInputLayoutDesc& InDesc)->DXGI_FORMAT
		{
			CheckSlow(((InDesc.MemberFormat >= RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT) && (InDesc.MemberFormat < RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_COUNT)), (ENGINE_RENDER_CORE_ERROR));
			CheckSlow(((InDesc.MemberStride > 0u) && (InDesc.MemberStride <= 4u) && (InDesc.MemberStride != 3u)), (ENGINE_RENDER_CORE_ERROR));
			CheckSlow(((InDesc.MemberNum > 0u) && (InDesc.MemberNum <= 4u)), (ENGINE_RENDER_CORE_ERROR));
			if (InDesc.MemberNum == 1u)
			{
				if (InDesc.MemberStride == 1u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8_UNORM;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8_UINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UNORM:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8_UNORM;
						}
					}
				}
				else if (InDesc.MemberStride == 2u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16_FLOAT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16_UINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UNORM:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16_UNORM;
						}
					}
				}
				else if (InDesc.MemberStride == 4u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32_FLOAT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32_UINT;
						}
					}
				}
			}
			else if (InDesc.MemberNum == 2u)
			{
				if (InDesc.MemberStride == 1u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8_SNORM;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8_UINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UNORM:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8_UNORM;
						}
					}
				}
				else if (InDesc.MemberStride == 2u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16_FLOAT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16_UINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UNORM:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16_UNORM;
						}
					}
				}
				else if (InDesc.MemberStride == 4u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32_FLOAT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32_UINT;
						}
					}
				}
			}
			else if (InDesc.MemberNum == 3u)
			{
				if (InDesc.MemberStride == 1u)
				{
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Engine does not support [rgb8 type] this format.")));
				}
				else if (InDesc.MemberStride == 2u)
				{
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Engine does not support [rgb16 type] this format.")));
				}
				else if (InDesc.MemberStride == 4u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32B32_FLOAT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32B32_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32B32_UINT;
						}
					}
				}
			}
			else if (InDesc.MemberNum == 4u)
			{
				if (InDesc.MemberStride == 1u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8B8A8_UNORM;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8B8A8_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8B8A8_UINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UNORM:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R8G8B8A8_UNORM;
						}
					}
				}
				else if (InDesc.MemberStride == 2u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16B16A16_FLOAT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16B16A16_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16B16A16_UINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UNORM:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R16G16B16A16_UNORM;
						}
					}
				}
				else if (InDesc.MemberStride == 4u)
				{
					switch (InDesc.MemberFormat)
					{
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_FLOAT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_INT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_SINT;
						}
					case RInputLayoutFormatType::INPUT_LAYOUT_FORMAT_UINT:
						{
							return DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_UINT;
						}
					}
				}
			}
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Can not find this input layout member format.")));
			return DXGI_FORMAT::DXGI_FORMAT_UNKNOWN;
		};

		if (input.SemanticName == RShaderSemanticType::SHADER_SEMANTIC_NONE) { return; }
		{
			EString strSemanticName; UINT32 semanticName = input.SemanticName;
			output.SemanticIndex = semanticName & 0xfu;
			output.Format = TranslateMemberToFormat(input);
			if ((semanticName >> 15) & 0x1u)
			{
				//SHADER_SEMANTIC_TEXCOORD[n]
				//strSemanticName = "TEXCOORD";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_TEXCOORD];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32_FLOAT;
			}
			else if ((semanticName >> 14) & 0x1u)
			{
				//SHADER_SEMANTIC_POSITION[n]
				//strSemanticName = "POSITION";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_POSITION];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
			else if ((semanticName >> 13) & 0x1u)
			{
				//SHADER_SEMANTIC_NORMAL[n]
				//strSemanticName = "NORMAL";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_NORMAL];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
			else if ((semanticName >> 12) & 0x1u)
			{
				//SHADER_SEMANTIC_TANGENT[n]
				//strSemanticName = "TANGENT";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_TANGENT];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
			else if ((semanticName >> 11) & 0x1u)
			{
				//SHADER_SEMANTIC_COLOR[n]
				//strSemanticName = "COLOR";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_COLOR];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
			else if ((semanticName >> 10) & 0x1u)
			{
				//SHADER_SEMANTIC_BLENDINDICES[n]
				//strSemanticName = "BLENDINDICES";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_BLENDINDICES];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R16G16B16A16_UINT;
			}
			else if ((semanticName >> 9) & 0x1u)
			{
				//SHADER_SEMANTIC_BLENDWEIGHT[n]
				//strSemanticName = "BLENDWEIGHT";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_BLENDWEIGHT];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
			else if ((semanticName >> 8) & 0x1u)
			{
				//SHADER_SEMANTIC_BINORMAL[n]
				//strSemanticName = "BINORMAL";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_BINORMAL];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
			else if ((semanticName >> 7) & 0x1u)
			{
				//SHADER_SEMANTIC_POSITIONT[n]
				//strSemanticName = "POSITIONT";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_POSITIONT];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
			else if ((semanticName >> 6) & 0x1u)
			{
				//SHADER_SEMANTIC_PSIZE[n]
				//strSemanticName = "PSIZE";
				output.SemanticName = StaticSemanticIndexName[ESemanticIndexType::SEMANTIC_INDEX_PSIZE];
				//output.Format = DXGI_FORMAT::DXGI_FORMAT_R32G32B32A32_FLOAT;
			}
		}
		output.InputSlot = input.InputSlot;
		// The caller may declare where the element sits inside its vertex, which is what an
		// interleaved or padded stream needs; the sentinel means the API's own appending rule.
		output.AlignedByteOffset = ((input.UsesAppendOffset() != FALSE)
			? D3D11_APPEND_ALIGNED_ELEMENT : static_cast<UINT>(input.AlignedByteOffset));
		output.InputSlotClass = classificationMap[input.InputSlotClass];
		output.InstanceDataStepRate = input.InstanceDataStepRate;
	}
	void RDeviceD3D11::ClearFinalOutput()
	{
		ImmediateContext->ClearRenderTargetView(RenderTargetView.Get(), Color4(0.5f, 0.5f, 0.5f, 1.f).rgba);
		ImmediateContext->ClearDepthStencilView(DepthStencilView.Get(), D3D11_CLEAR_FLAG::D3D11_CLEAR_DEPTH | D3D11_CLEAR_FLAG::D3D11_CLEAR_STENCIL, 1.f, 0xffu);
	}
	void RDeviceD3D11::SetFinalOutput()
	{
		ImmediateContext->OMSetRenderTargets(1u, RenderTargetView.GetAddressOf(), DepthStencilView.Get());
		ImmediateContext->RSSetViewports(1u, &(Viewport));
	}

	// ============================================================
	// IRRHIDevice interface implementation
	//
	// Most methods delegate to the legacy direct-device APIs above.
	// Resource-creating methods heap-allocate the appropriate
	// concrete D3D11 resource class (which inherits IRD3D11xxx) and
	// return it through the abstract IRRHIxxx out parameter.
	// ============================================================

	BOOL8 RDeviceD3D11::Initialize(const RRHIDeviceInitDesc& InDesc) noexcept
	{
		SetInitializeData(InDesc.WindowHandle, Vector2Int(static_cast<INT32>(InDesc.BackBufferWidth), static_cast<INT32>(InDesc.BackBufferHeight)),
			24u, InDesc.RefreshRateHz, InDesc.bIsWindowed);
		// Call the legacy no-arg Initialize override (resolved via overload).
		this->RDeviceD3D11::Initialize();

		FrameInFlightCount	= (InDesc.BackBufferCount > 0u) ? InDesc.BackBufferCount : 2u;
		if (FrameInFlightCount < 2u)
		{
			// The render thread records the next frame while the RHI thread replays this one,
			// so a single slot would let both touch the same staging and streams.
			FrameInFlightCount = 2u;
		}
		if (FrameInFlightCount > D3D11_MAX_FRAME_IN_FLIGHT)
		{
			FrameInFlightCount = D3D11_MAX_FRAME_IN_FLIGHT;
		}
		CurrentFrameIndex	= 0u;

		// Populate the engine-side backbuffer wrapper from the swapchain.
		if (SwapChain)
		{
			Microsoft::WRL::ComPtr<ID3D11Texture2D> BackBufferTex;
			HRESULT hr = SwapChain->GetBuffer(0u, IID_PPV_ARGS(BackBufferTex.GetAddressOf()));
			if (SUCCEEDED(hr))
			{
				BackBufferWrapper.Resource			= BackBufferTex;
				BackBufferWrapper.RenderTargetView	= RenderTargetView;
				BackBufferWrapper.Width				= InDesc.BackBufferWidth;
				BackBufferWrapper.Height			= InDesc.BackBufferHeight;
				BackBufferWrapper.MipLevels			= 1u;
				BackBufferWrapper.ArraySize			= 1u;
				BackBufferWrapper.Format			= InDesc.BackBufferFormat;
				BackBufferWrapper.BindFlags			= static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET);
			}
		}

		// The executor owns the immediate context from here on; the render thread only
		// records commands, the RHI thread replays them.
		ReplayExecutor.Begin(Device.Get());
		RHIThread.Start(this, FrameInFlightCount);
		return TRUE;
	}

	void RDeviceD3D11::Shutdown() noexcept
	{
		// The RHI thread drains queued frames and flushes before it stops, so the context is
		// idle by the time the releases below run.
		RHIThread.Stop();
		WaitForGPUIdle();
		// An aborted frame may still hold buffered uploads; their destinations are about to
		// be released with the device.
		bDeferUploads = FALSE;
		DeferredBufferUploads.Empty();
		DeferredTextureUploads.Empty();
		DeferredTextureRegionUploads.Empty();
		// The engine defaults are owned by the base class; D3D11 releases resources synchronously,
		// so this simply deletes them while the GPU is idle.
		ReleaseDefaultResources();
		// The thread is gone and the context is flushed, so every queued packet has executed:
		// whatever is left can go now.
		DrainDeferredReleases(TRUE);
		for (UINT32 SlotIndex = 0u; SlotIndex < D3D11_MAX_FRAME_IN_FLIGHT; SlotIndex++)
		{
			CommandStreamPool[SlotIndex].Empty();
			CommandStreamUsed[SlotIndex] = 0u;
			UploadStreams[SlotIndex].Reset();
			UploadStaging[SlotIndex].Reset();
			UploadStagingUsed[SlotIndex] = 0u;
		}
		BindlessSRVTable.Empty();
		BindlessUAVTable.Empty();
		BindlessSRVFreeIndices.Empty();
		BindlessUAVFreeIndices.Empty();
		// Root signatures are back-end objects with no native counterpart here, so they are
		// simply released.
		for (RD3D11RootSignature* Signature : RootSignaturePool)
		{
			delete Signature;
		}
		RootSignaturePool.Empty();
		RootSignatureCache.Empty();
		BackBufferWrapper.Resource.Reset();
		BackBufferWrapper.RenderTargetView.Reset();
		this->ShutDown();
	}

	void RDeviceD3D11::AcquireFrameSlot() noexcept
	{
		if (bFrameSlotAcquired != FALSE)
		{
			return;
		}

		// Leases this slot from the RHI thread. D3D11 has no fence; the lease means the frame
		// the RHI thread replayed from this slot is done, so its staging is free to reuse.
		// Engine init uploads run outside a frame and must not consume a slot signal: no
		// packet exists yet to release it.
		if ((bFrameActive != FALSE) && (RHIThread.IsRunning() != FALSE))
		{
			RHIThread.AcquireFrameSlot(CurrentFrameIndex);
		}
		bFrameSlotAcquired = TRUE;

		// Engine init uploads are recorded before the first frame and stay in the stream until
		// the RHI thread replays them; only a drained slot starts its staging over.
		if (UploadStreams[CurrentFrameIndex].IsEmpty() != FALSE)
		{
			UploadStagingUsed[CurrentFrameIndex] = 0u;
		}
		CommandStreamUsed[CurrentFrameIndex] = 0u;

		// Objects destroyed before their in-flight packets ran can be released now.
		if (bFrameActive != FALSE)
		{
			DrainDeferredReleases(FALSE);
		}
	}

	void RDeviceD3D11::BeginFramePacket() noexcept
	{
		// The slot is leased later, by the first upload/list of the frame or by the explicit
		// call after the render thread resolved it.
		bFrameActive = TRUE;
		bFrameSlotAcquired = FALSE;
		PendingFramePacket = FRHIFramePacket();
		PendingFramePacket.SlotIndex = CurrentFrameIndex;
	}

	void RDeviceD3D11::EndFramePacket() noexcept
	{
		if (bDeferUploads != FALSE)
		{
			FlushDeferredUploads();
		}
		if (RHIThread.IsRunning() != FALSE)
		{
			RHIThread.SubmitFrame(EMemory::Move(PendingFramePacket));
		}
		else if (ImmediateContext)
		{
			// No thread (teardown): run the frame here.
			ExecuteFramePacket(PendingFramePacket);
			PresentFrame(PendingFramePacket.BackBufferIndex);
		}
		PendingFramePacket = FRHIFramePacket();
		bFrameActive = FALSE;
		CurrentFrameIndex = (CurrentFrameIndex + 1u) % ((FrameInFlightCount > 0u) ? FrameInFlightCount : 1u);
	}

	BOOL8 RDeviceD3D11::ResizeSwapChain(UINT32 InWidth, UINT32 InHeight) noexcept
	{
		if (RHIThread.IsRunning() == FALSE)
		{
			return ResizeSwapChainInternal(InWidth, InHeight);
		}

		// The swap chain and the immediate context belong to the RHI thread while it runs.
		BOOL8 bResult = FALSE;
		RHIThread.RunSyncCommand([this, InWidth, InHeight, &bResult]() -> void
		{
			bResult = ResizeSwapChainInternal(InWidth, InHeight);
		});
		return bResult;
	}

	BOOL8 RDeviceD3D11::ResizeSwapChainInternal(UINT32 InWidth, UINT32 InHeight) noexcept
	{
		if (!SwapChain || !Device || !ImmediateContext || InWidth == 0u || InHeight == 0u)
		{
			return FALSE;
		}

		// Flush any pending GPU work, then reset ALL context state to release
		// every internal COM AddRef (RTVs, DSV, SRVs, etc.) before ResizeBuffers.
		ImmediateContext->Flush();
		ImmediateContext->ClearState();

		// Release all references to back-buffer resources
		BackBufferWrapper.Resource.Reset();
		BackBufferWrapper.RenderTargetView.Reset();
		RenderTargetView.Reset();
		DepthStencilView.Reset();
		DepthTexture.Reset();

		// Resize swap-chain buffers (0 = keep existing count and format)
		HRESULT hr = SwapChain->ResizeBuffers(0, InWidth, InHeight, DXGI_FORMAT_UNKNOWN, 0u);
		if (FAILED(hr))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("RDeviceD3D11::ResizeSwapChain - ResizeBuffers failed.")));
			return FALSE;
		}

		// Re-acquire back buffer and recreate RTV
		{
			Microsoft::WRL::ComPtr<ID3D11Texture2D> BackBufferTex;
			hr = SwapChain->GetBuffer(0u, IID_PPV_ARGS(BackBufferTex.GetAddressOf()));
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("RDeviceD3D11::ResizeSwapChain - GetBuffer failed.")));
				return FALSE;
			}
			hr = Device->CreateRenderTargetView(BackBufferTex.Get(), nullptr, RenderTargetView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("RDeviceD3D11::ResizeSwapChain - CreateRenderTargetView failed.")));
				return FALSE;
			}
			BackBufferWrapper.Resource			= BackBufferTex;
			BackBufferWrapper.RenderTargetView	= RenderTargetView;
			BackBufferWrapper.Width				= InWidth;
			BackBufferWrapper.Height			= InHeight;
			BackBufferWrapper.MipLevels			= 1u;
			BackBufferWrapper.ArraySize			= 1u;
			BackBufferWrapper.BindFlags			= static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET);
		}

		// Recreate depth texture and DSV at new size
		{
			D3D11_TEXTURE2D_DESC DepthDesc = {};
			DepthDesc.Width          = InWidth;
			DepthDesc.Height         = InHeight;
			DepthDesc.MipLevels      = 1u;
			DepthDesc.ArraySize      = 1u;
			DepthDesc.Format         = DXGI_FORMAT_R24G8_TYPELESS;
			DepthDesc.SampleDesc     = { 1u, 0u };
			DepthDesc.Usage          = D3D11_USAGE_DEFAULT;
			DepthDesc.BindFlags      = D3D11_BIND_DEPTH_STENCIL;
			DepthDesc.CPUAccessFlags = 0u;
			DepthDesc.MiscFlags      = 0u;
			hr = Device->CreateTexture2D(&DepthDesc, nullptr, DepthTexture.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("RDeviceD3D11::ResizeSwapChain - CreateTexture2D (depth) failed.")));
				return FALSE;
			}

			D3D11_DEPTH_STENCIL_VIEW_DESC DsvDesc = {};
			DsvDesc.Format        = DXGI_FORMAT_D24_UNORM_S8_UINT;
			DsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
			DsvDesc.Flags         = 0u;
			hr = Device->CreateDepthStencilView(DepthTexture.Get(), &DsvDesc, DepthStencilView.ReleaseAndGetAddressOf());
			if (FAILED(hr))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("RDeviceD3D11::ResizeSwapChain - CreateDepthStencilView failed.")));
				return FALSE;
			}
		}

		// Update the viewport to match the new dimensions
		Viewport.TopLeftX = 0.f;
		Viewport.TopLeftY = 0.f;
		Viewport.Width    = static_cast<FLOAT>(InWidth);
		Viewport.Height   = static_cast<FLOAT>(InHeight);
		Viewport.MinDepth = 0.f;
		Viewport.MaxDepth = 1.f;

		return TRUE;
	}

	void RDeviceD3D11::WaitForGPUIdle() noexcept
	{
		if (RHIThread.IsRunning() == FALSE)
		{
			WaitForGPUIdleInternal();
			return;
		}

		// The immediate context belongs to the RHI thread while it runs.
		RHIThread.RunSyncCommand([this]() -> void
		{
			WaitForGPUIdleInternal();
		});
	}

	void RDeviceD3D11::WaitForGPUIdleInternal() noexcept
	{
		if (ImmediateContext)
		{
			ImmediateContext->Flush();
		}
	}

	/*
	* A second swap chain for an ImGui platform window.
	*
	* The device's main chain stays where it is (SwapChain + BackBufferWrapper): this one
	* only owns its own back buffer and RTV, so creating or resizing a viewport window can
	* never disturb the main window's frame. The wrapper is the same texture resource the
	* main back buffer uses, which is also what IRCommandList::BeginRenderPass expects on
	* this back-end - the RTV is reached through IRD3D11Texture.
	*/
	class RD3D11WindowSwapChain final : public IRRHISwapChain
	{
	public:
		RD3D11WindowSwapChain(ID3D11Device* InDevice, const Microsoft::WRL::ComPtr<IDXGISwapChain>& InSwapChain, UINT32 InWidth, UINT32 InHeight)
			: Device(InDevice), SwapChain(InSwapChain), Width(InWidth), Height(InHeight)
		{
			CreateBackBuffer();
		}
		RD3D11WindowSwapChain(const RD3D11WindowSwapChain&) = delete;
		RD3D11WindowSwapChain& operator=(const RD3D11WindowSwapChain&) = delete;
		virtual ~RD3D11WindowSwapChain() override
		{
			ResetTextureResource(BackBuffer);
			SwapChain = nullptr;
			Device = nullptr;
		}

	public:
		virtual IRRHITexture* GetBackBuffer() override
		{
			return ((BackBuffer.Resource != nullptr) ? static_cast<IRRHITexture*>(&BackBuffer) : nullptr);
		}
		virtual BOOL8 Resize(UINT32 InWidth, UINT32 InHeight) override
		{
			if ((!SwapChain) || (InWidth == 0u) || (InHeight == 0u))
			{
				return FALSE;
			}
			ResetTextureResource(BackBuffer);
			if (FAILED(SwapChain->ResizeBuffers(0u, InWidth, InHeight, DXGI_FORMAT_UNKNOWN, 0u)))
			{
				return FALSE;
			}
			Width = InWidth;
			Height = InHeight;
			CreateBackBuffer();
			return (BackBuffer.Resource != nullptr);
		}
		virtual void Present(UINT32 InSyncInterval) override
		{
			if (SwapChain)
			{
				SwapChain->Present(InSyncInterval, 0u);
			}
		}
		BOOL8 IsValid() const
		{
			return (BackBuffer.Resource != nullptr);
		}

	private:
		void CreateBackBuffer()
		{
			if ((!Device) || (!SwapChain))
			{
				return;
			}
			Microsoft::WRL::ComPtr<ID3D11Texture2D> BackBufferTexture;
			if (FAILED(SwapChain->GetBuffer(0u, IID_PPV_ARGS(BackBufferTexture.GetAddressOf()))))
			{
				return;
			}
			Microsoft::WRL::ComPtr<ID3D11RenderTargetView> RenderTargetView;
			if (FAILED(Device->CreateRenderTargetView(BackBufferTexture.Get(), nullptr, RenderTargetView.GetAddressOf())))
			{
				return;
			}
			BackBuffer.Resource				= BackBufferTexture;
			BackBuffer.RenderTargetView		= RenderTargetView;
			BackBuffer.Width				= Width;
			BackBuffer.Height				= Height;
			BackBuffer.MipLevels			= 1u;
			BackBuffer.ArraySize			= 1u;
			BackBuffer.Format				= RFormatType::FORMAT_R8G8B8A8_UNORM;
			BackBuffer.BindFlags			= static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET);
		}

	private:
		Microsoft::WRL::ComPtr<ID3D11Device>	Device;
		Microsoft::WRL::ComPtr<IDXGISwapChain>	SwapChain;
		RRHITextureD3D11						BackBuffer;
		UINT32									Width;
		UINT32									Height;
	};

	IRRHISwapChain* RDeviceD3D11::CreateSwapChainForWindow(HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, RFormatType InFormat) noexcept
	{
		if (RHIThread.IsRunning() == FALSE)
		{
			return CreateSwapChainForWindowInternal(InWindowHandle, InWidth, InHeight, InFormat);
		}

		IRRHISwapChain* Result = nullptr;
		RHIThread.RunSyncCommand([this, InWindowHandle, InWidth, InHeight, InFormat, &Result]() -> void
		{
			Result = CreateSwapChainForWindowInternal(InWindowHandle, InWidth, InHeight, InFormat);
		});
		return Result;
	}

	IRRHISwapChain* RDeviceD3D11::CreateSwapChainForWindowInternal(HWND InWindowHandle, UINT32 InWidth, UINT32 InHeight, RFormatType InFormat) noexcept
	{
		if ((!Device) || (!SwapChain) || (!InWindowHandle) || (InWidth == 0u) || (InHeight == 0u))
		{
			return nullptr;
		}

		// The factory that made the main chain already targets the adapter this device runs
		// on, so a viewport chain made from it is on the same adapter by construction.
		Microsoft::WRL::ComPtr<IDXGIFactory> Factory;
		if (FAILED(SwapChain->GetParent(IID_PPV_ARGS(Factory.GetAddressOf()))) || (!Factory))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("RDeviceD3D11::CreateSwapChainForWindow - IDXGIFactory not found."));
			return nullptr;
		}

		DXGI_FORMAT SwapChainFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
		TranslateResourceFormat(SwapChainFormat, InFormat);
		if (SwapChainFormat == DXGI_FORMAT_UNKNOWN)
		{
			SwapChainFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
		}

		DXGI_SWAP_CHAIN_DESC SwapChainDesc = {};
		SwapChainDesc.BufferDesc.Width	= InWidth;
		SwapChainDesc.BufferDesc.Height	= InHeight;
		SwapChainDesc.BufferDesc.Format	= SwapChainFormat;
		SwapChainDesc.SampleDesc.Count	= 1u;
		SwapChainDesc.SampleDesc.Quality= 0u;
		SwapChainDesc.BufferUsage		= DXGI_USAGE_RENDER_TARGET_OUTPUT;
		// One buffer is enough for a tool window: ImGui records and presents it in the same
		// frame, and the flip-model bookkeeping a second buffer buys is not worth it there.
		SwapChainDesc.BufferCount		= 1u;
		SwapChainDesc.OutputWindow		= InWindowHandle;
		SwapChainDesc.Windowed			= TRUE;
		SwapChainDesc.SwapEffect		= DXGI_SWAP_EFFECT_DISCARD;
		SwapChainDesc.Flags				= 0u;

		Microsoft::WRL::ComPtr<IDXGISwapChain> WindowSwapChain;
		if (FAILED(Factory->CreateSwapChain(Device.Get(), &SwapChainDesc, WindowSwapChain.GetAddressOf())) || (!WindowSwapChain))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), ("RDeviceD3D11::CreateSwapChainForWindow - CreateSwapChain failed."));
			return nullptr;
		}
		Factory->MakeWindowAssociation(InWindowHandle, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);

		RD3D11WindowSwapChain* Chain = new RD3D11WindowSwapChain(Device.Get(), WindowSwapChain, InWidth, InHeight);
		if (Chain->IsValid() == FALSE)
		{
			delete Chain;
			return nullptr;
		}
		return Chain;
	}

	// ----- Resource creation -----

	BOOL8 RDeviceD3D11::CreateBuffer(const RBufferDesc& InDesc, const RRHISubresourceData& InInitialData, IRRHIBuffer** OutBuffer) noexcept
	{
		if (!OutBuffer)
		{
			return FALSE;
		}
		*OutBuffer = nullptr;

		// The RHI expresses "no initial data" by leaving RRHISubresourceData::Data
		// null (same convention the D3D12 back-end uses); the D3D11 factory takes a
		// nullable RSubresourceDataDesc* instead.
		RSubresourceDataDesc Legacy;
		const RSubresourceDataDesc* LegacyPtr = nullptr;
		if (InInitialData.Data)
		{
			Legacy.pSysMem			= InInitialData.Data;
			Legacy.SysMemPitch		= InInitialData.RowPitch;
			Legacy.SysMemSlicePitch	= InInitialData.SlicePitch;
			LegacyPtr = &Legacy;
		}

		RRHIBufferD3D11* NewBuffer = new RRHIBufferD3D11();
		// A structured buffer needs its SRV and UAV built with the resource, which the
		// structured factory does; the plain buffer factory only produces the buffer.
		const BOOL8 bIsStructured = ((static_cast<UINT8>(InDesc.MiscFlags)
			& static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_BUFFER_STRUCTURED)) != 0u) ? TRUE : FALSE;
		BOOL8 bCreated = FALSE;
		if ((bIsStructured != FALSE) && (InDesc.StructureByteStride > 0u))
		{
			const UINT32 ElementNum = static_cast<UINT32>(InDesc.ByteWidth / InDesc.StructureByteStride);
			const BOOL32 bGPUWritable = ((InDesc.BindFlags & static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS)) != 0u) ? TRUE : FALSE;
			const RStructuredBufferDesc StructuredDesc(InDesc.StructureByteStride, ElementNum, bGPUWritable, InDesc.CPUAccessFlags);
			bCreated = CreateStructuredBuffer(*NewBuffer, StructuredDesc, LegacyPtr);
		}
		else
		{
			bCreated = CreateBuffer(*NewBuffer, InDesc, LegacyPtr);
		}
		if (bCreated == FALSE)
		{
			delete NewBuffer;
			return FALSE;
		}
		*OutBuffer = NewBuffer;
		return TRUE;
	}

	BOOL8 RDeviceD3D11::CreateTexture(const RTextureDesc& InDesc, const Color4& /*InClearColor*/, const RRHISubresourceData& InInitialSubresources, IRRHITexture** OutTexture) noexcept
	{
		if (!OutTexture)
		{
			return FALSE;
		}
		*OutTexture = nullptr;

		// InClearColor only matters to the D3D12 back-end, which bakes it into the
		// resource's clear-value hint. D3D11 has no per-resource clear value, so the
		// engine's explicit ClearRenderTargetView calls stay authoritative.

		const BOOL8 bIsCube = (static_cast<UINT8>(InDesc.MiscFlags) & static_cast<UINT8>(RResourceMiscFlagType::RESOURCE_MISC_TEXTURECUBE)) != 0u;
		if (bIsCube != FALSE)
		{
			// The RHI hands over a single subresource, while the cube factory wants one
			// desc per face. The payload seeds face 0; the remaining faces stay
			// uninitialized and are filled through IRRHIDevice::UploadTexture.
			RSubresourceDataDesc LegacyArray[6] = {};
			const RSubresourceDataDesc* LegacyArrayPtr = nullptr;
			if (InInitialSubresources.Data)
			{
				LegacyArray[0].pSysMem			= InInitialSubresources.Data;
				LegacyArray[0].SysMemPitch		= InInitialSubresources.RowPitch;
				LegacyArray[0].SysMemSlicePitch	= InInitialSubresources.SlicePitch;
				LegacyArrayPtr = LegacyArray;
			}
			RRHITextureD3D11* Tex = new RRHITextureD3D11();
			if (!CreateTextureCube(*Tex, InDesc, LegacyArrayPtr))
			{
				delete Tex;
				return FALSE;
			}
			*OutTexture = Tex;
			return TRUE;
		}

		// Non-cube paths: the RHI carries a single subresource per creation call, so
		// only that one is forwarded; mip / array uploads go through UploadTexture
		// (legacy CreateTexture2D handles a single subresource).
		RSubresourceDataDesc Legacy;
		const RSubresourceDataDesc* LegacyPtr = nullptr;
		if (InInitialSubresources.Data)
		{
			Legacy.pSysMem			= InInitialSubresources.Data;
			Legacy.SysMemPitch		= InInitialSubresources.RowPitch;
			Legacy.SysMemSlicePitch	= InInitialSubresources.SlicePitch;
			LegacyPtr = &Legacy;
		}

		const UINT8 BindFlags = InDesc.BindFlags;
		const UINT8 RTorDSorUAVMask = static_cast<UINT8>(RBindFlagType::BIND_RENDER_TARGET) |
			static_cast<UINT8>(RBindFlagType::BIND_DEPTH_STENCIL) |
			static_cast<UINT8>(RBindFlagType::BIND_UNORDERED_ACCESS);
		if ((BindFlags & RTorDSorUAVMask) != 0u)
		{
			RRHITextureD3D11* Tex = new RRHITextureD3D11();
			if (!CreateRenderTexture2D(*Tex, InDesc, LegacyPtr))
			{
				delete Tex;
				return FALSE;
			}
			*OutTexture = Tex;
			return TRUE;
		}

		RRHITextureD3D11* Tex = new RRHITextureD3D11();
		if (!CreateTexture2D(*Tex, InDesc, LegacyPtr))
		{
			delete Tex;
			return FALSE;
		}
		*OutTexture = Tex;
		return TRUE;
	}

	BOOL8 RDeviceD3D11::CreateShader(const RRHIShaderDesc& InDesc, IRRHIShader** OutShader) noexcept
	{
		if (!OutShader)
		{
			return FALSE;
		}
		*OutShader = nullptr;

		RD3D11Shader* Shader = new RD3D11Shader();
		if (!CreateShaderObject(InDesc, *Shader))
		{
			delete Shader;
			return FALSE;
		}
		*OutShader = Shader;
		return TRUE;
	}

	BOOL8 RDeviceD3D11::CreateRootSignature(const RRHIRootSignatureDesc& InDesc, IRRHIRootSignature** OutSignature) noexcept
	{
		if (!OutSignature)
		{
			return FALSE;
		}

		const UINT64 LayoutHash = ((InDesc.LayoutHash != 0ull) ? InDesc.LayoutHash : HashRHIRootSignatureDesc(InDesc));

		// Signatures are shared by layout, exactly as on D3D12: an equal desc hands back
		// the object that is already live. There is no native object to build here - the
		// back-end binds constant buffers straight to register slots and has no descriptor
		// tables - so the desc is used for its identity alone.
		RD3D11RootSignature* Cached = nullptr;
		RootSignatureCache.FindValue(LayoutHash, Cached);
		if (Cached != nullptr)
		{
			*OutSignature = Cached;
			return TRUE;
		}

		RD3D11RootSignature* Signature = new RD3D11RootSignature();
		Signature->LayoutHash = LayoutHash;
		RootSignaturePool.Add(Signature);
		RootSignatureCache.Add(LayoutHash, Signature);
		*OutSignature = Signature;
		return TRUE;
	}

	void RDeviceD3D11::DestroyRootSignature(IRRHIRootSignature* InSignature) noexcept
	{
		if (!InSignature)
		{
			return;
		}

		RD3D11RootSignature* Signature = static_cast<RD3D11RootSignature*>(InSignature);
		RootSignatureCache.Remove(Signature->LayoutHash);
		for (INT32 i = static_cast<INT32>(RootSignaturePool.Num()) - 1; i >= 0; i--)
		{
			if (RootSignaturePool[i] == Signature)
			{
				RootSignaturePool.RemoveAt(i);
				// The wrapper is the caller's to release (see the interface contract: it
				// must not be called while live PSOs still reference the layout). Nothing
				// native hangs off it here, so the delete is the whole release.
				delete Signature;
				break;
			}
		}
	}

	BOOL8 RDeviceD3D11::CreateGraphicsPipelineState(const RRHIGraphicsPipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept
	{
		if (!OutPipelineState)
		{
			return FALSE;
		}
		*OutPipelineState = nullptr;

		RPipelineStateD3D11* PSO = new RPipelineStateD3D11();
		PSO->bIsCompute			= FALSE;
		PSO->StageMask			= InDesc.StageMask;
		PSO->PrimitiveTopology	= InDesc.PrimitiveTopology;
		// Every caller takes its signature from the pipeline state cache, which derives it from
		// the program's reflection. This back-end has no root signature concept, so the object
		// only records which one the program was laid out with and the layout stays empty: a
		// root index is a register slot here, which is what the binding side reads the zero
		// layout as (see RRHIPipelineLayoutInfo). A desc without one is refused rather than
		// filled in, so no state can end up claiming a layout it was not built for.
		if (InDesc.RootSignature == nullptr)
		{
			delete PSO;
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11 PSO: the desc names no root signature; build it through RPipelineStateCache so it carries its program's layout.")));
			return FALSE;
		}
		PSO->RootSignature		= InDesc.RootSignature;

		if (InDesc.VertexShader)
		{
			IRD3D11Shader* VS = static_cast<IRD3D11Shader*>(InDesc.VertexShader);
			PSO->VertexShader = VS->GetD3D11VS();
			if (ID3D11InputLayout* BakedInputLayout = VS->GetD3D11InputLayout())
			{
				PSO->InputLayout = BakedInputLayout;
			}

			// A desc always carries an input layout (the render layer fills in the vertex stage's own
			// one), so this rebuilds an equivalent layout for the default path too. That is a
			// deliberate trade: the check is exact only for a layout that differs, and comparing
			// arrays here would mean carrying the shader's own layout around for the one caller that
			// declares a different vertex format. The rebuilt layout is byte for byte what the baked
			// one describes, so nothing about the pipeline changes; the pass layer that owns pipeline
			// creation can tighten this once it knows which declarations are overrides.
			if (InDesc.InputLayouts && (InDesc.InputLayoutCount > 0u))
			{
				if ((VS->GetByteCode() == nullptr) || (VS->GetByteCodeSize() == 0ull))
				{
					delete PSO;
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create input layout for a declared vertex data layout failed (no vertex shader byte code).")));
					return FALSE;
				}
				TArray<D3D11_INPUT_ELEMENT_DESC> DataLayouts;
				DataLayouts.SetNum(InDesc.InputLayoutCount);
				for (UINT32 LayoutIndex = 0u; LayoutIndex < InDesc.InputLayoutCount; LayoutIndex++)
				{
					RDeviceD3D11::TranslateInputLayoutDesc(DataLayouts[LayoutIndex], InDesc.InputLayouts[LayoutIndex]);
				}
				Microsoft::WRL::ComPtr<ID3D11InputLayout> DeclaredInputLayout;
				if (FAILED(Device->CreateInputLayout(DataLayouts.GetData(), InDesc.InputLayoutCount
					, VS->GetByteCode(), static_cast<ULONG>(VS->GetByteCodeSize())
					, DeclaredInputLayout.ReleaseAndGetAddressOf())))
				{
					delete PSO;
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("Create input layout for a declared vertex data layout failed.")));
					return FALSE;
				}
				PSO->InputLayout = DeclaredInputLayout;
			}
		}
		if (InDesc.PixelShader)
		{
			IRD3D11Shader* PS = static_cast<IRD3D11Shader*>(InDesc.PixelShader);
			PSO->PixelShader = PS->GetD3D11PS();
		}

		Microsoft::WRL::ComPtr<ID3D11RasterizerState> RS;
		if (CreateRasterizerState(RS, InDesc.Rasterizer))
		{
			PSO->RasterizerState = RS;
		}
		Microsoft::WRL::ComPtr<ID3D11BlendState> BS;
		if (CreateBlendState(BS, InDesc.Blend))
		{
			PSO->BlendState = BS;
		}
		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> DSS;
		if (CreateDepthStencilState(DSS, InDesc.Depth, &InDesc.Stencil))
		{
			PSO->DepthStencilState = DSS;
		}

		*OutPipelineState = PSO;
		return TRUE;
	}

	BOOL8 RDeviceD3D11::CreateComputePipelineState(const RRHIComputePipelineDesc& InDesc, IRRHIPipelineState** OutPipelineState) noexcept
	{
		if (!OutPipelineState || !InDesc.ComputeShader)
		{
			return FALSE;
		}
		*OutPipelineState = nullptr;

		RPipelineStateD3D11* PSO = new RPipelineStateD3D11();
		PSO->bIsCompute = TRUE;
		IRD3D11Shader* CS = static_cast<IRD3D11Shader*>(InDesc.ComputeShader);
		PSO->ComputeShader = CS->GetD3D11CS();
		// Same signature rule as the graphics factory above.
		if (InDesc.RootSignature == nullptr)
		{
			delete PSO;
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11 PSO: the desc names no root signature; build it through RPipelineStateCache so it carries its program's layout.")));
			return FALSE;
		}
		PSO->RootSignature = InDesc.RootSignature;
		*OutPipelineState = PSO;
		return TRUE;
	}

	BOOL8 RDeviceD3D11::CreateSampler(const RSamplerState& InDesc, IRRHISampler** OutSampler) noexcept
	{
		if (!OutSampler)
		{
			return FALSE;
		}
		*OutSampler = nullptr;

		RRHISamplerD3D11* Sampler = new RRHISamplerD3D11();
		if (!CreateSamplerState(Sampler->SamplerState, InDesc))
		{
			delete Sampler;
			return FALSE;
		}
		*OutSampler = Sampler;
		return TRUE;
	}

	void RDeviceD3D11::DestroyResource(IRRHIResource* InResource) noexcept
	{
		if (!InResource)
		{
			return;
		}

		// The RHI thread may still have a queued packet that names this object: uploads are
		// replayed from the command stream, so the object has to outlive every packet in
		// flight. The bindless index waits with it, because handing it to a new resource
		// before those packets ran would rename what they read.
		FDeferredRelease Entry;
		Entry.Resource = InResource;
		Entry.RetirePacketCount = ExecutedPacketCount.Load() + static_cast<UINT64>((FrameInFlightCount > 0u) ? FrameInFlightCount : 1u);
		{
			EScopedLock Lock(DeferredReleasesMutex);
			DeferredReleases.Add(Entry);
		}
	}

	void RDeviceD3D11::DrainDeferredReleases(const BOOL8 InForceAll)
	{
		const UINT64 ExecutedCount = ExecutedPacketCount.Load();
		EScopedLock Lock(DeferredReleasesMutex);
		// Backwards so removing the visited entry cannot skip the next one.
		for (INT32 Index = static_cast<INT32>(DeferredReleases.Num()) - 1; Index >= 0; Index--)
		{
			FDeferredRelease& Entry = DeferredReleases[Index];
			if ((InForceAll == FALSE) && (Entry.RetirePacketCount > ExecutedCount))
			{
				continue;
			}
			RRHIBindlessManager::GetManagerSingleton()->ReleaseResource(Entry.Resource);
			delete (Entry.Resource);
			DeferredReleases.RemoveAt(Index);
		}
	}

	BOOL8 RDeviceD3D11::CreateTextureUAVView(IRRHITexture* InTexture, const RRHITextureUAVDesc& InDesc, IRRHITextureUAVView** OutView) noexcept
	{
		if ((!InTexture) || (!OutView) || (!Device))
		{
			return FALSE;
		}
		*OutView = nullptr;
		if ((InDesc.MipSlice >= InTexture->GetMipLevels()) || (InDesc.ArraySize == 0u))
		{
			return FALSE;
		}

		// A UAV view cannot carry an sRGB format; the linear counterpart is what the view names.
		RFormatType ViewFormat = RFormatTraits::GetFormatForColorSpace(InTexture->GetFormat(), FALSE);
		if (ViewFormat == RFormatType::FORMAT_UNKNOWN)
		{
			ViewFormat = RFormatTraits::GetLinearCounterpart(InTexture->GetFormat());
		}
		DXGI_FORMAT DXGIViewFormat = RDXGIFormatTranslate::ToDXGIOrUnknown(ViewFormat);
		if (DXGIViewFormat == DXGI_FORMAT_UNKNOWN)
		{
			return FALSE;
		}

		IRD3D11Texture* Texture = static_cast<IRD3D11Texture*>(InTexture);
		ID3D11Resource* TextureResource = Texture->GetD3D11Resource();
		if (!TextureResource)
		{
			return FALSE;
		}

		D3D11_UNORDERED_ACCESS_VIEW_DESC UAVDesc = {};
		UAVDesc.Format = DXGIViewFormat;
		if (InTexture->GetDepth() > 1u)
		{
			UAVDesc.ViewDimension = D3D11_UAV_DIMENSION::D3D11_UAV_DIMENSION_TEXTURE3D;
			UAVDesc.Texture3D.MipSlice = InDesc.MipSlice;
			UAVDesc.Texture3D.FirstWSlice = InDesc.FirstWSlice;
			UAVDesc.Texture3D.WSize = InDesc.WSize;
		}
		else if (InTexture->GetArraySize() > 1u)
		{
			UAVDesc.ViewDimension = D3D11_UAV_DIMENSION::D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
			UAVDesc.Texture2DArray.MipSlice = InDesc.MipSlice;
			UAVDesc.Texture2DArray.FirstArraySlice = InDesc.FirstArraySlice;
			// A cube is a six face array; there is no cube UAV dimension in D3D11 either.
			UAVDesc.Texture2DArray.ArraySize = InDesc.ArraySize;
		}
		else
		{
			UAVDesc.ViewDimension = D3D11_UAV_DIMENSION::D3D11_UAV_DIMENSION_TEXTURE2D;
			UAVDesc.Texture2D.MipSlice = InDesc.MipSlice;
		}

		RD3D11TextureUAVView* View = new RD3D11TextureUAVView();
		View->Texture = InTexture;
		if (FAILED(Device->CreateUnorderedAccessView(TextureResource, &UAVDesc, View->UAV.GetAddressOf())))
		{
			delete View;
			return FALSE;
		}
		*OutView = View;
		return TRUE;
	}

	void RDeviceD3D11::DestroyTextureUAVView(IRRHITextureUAVView* InView) noexcept
	{
		delete InView;
	}

	// ----- Bindless virtual handle tables -----

	UINT32 RDeviceD3D11::RegisterBindlessSRV(IRRHITexture* InTexture) noexcept
	{
		if (BindlessSRVFreeIndices.Num() > 0)
		{
			const UINT32 Idx = BindlessSRVFreeIndices[BindlessSRVFreeIndices.Num() - 1];
			BindlessSRVFreeIndices.Pop();
			BindlessSRVTable[Idx] = InTexture;
			return Idx;
		}
		const UINT32 Idx = BindlessSRVTable.Num<UINT32>();
		BindlessSRVTable.Add(InTexture);
		return Idx;
	}

	UINT32 RDeviceD3D11::RegisterBindlessSRV(IRRHIBuffer* InBuffer) noexcept
	{
		if (BindlessSRVFreeIndices.Num() > 0)
		{
			const UINT32 Idx = BindlessSRVFreeIndices[BindlessSRVFreeIndices.Num() - 1];
			BindlessSRVFreeIndices.Pop();
			BindlessSRVTable[Idx] = InBuffer;
			return Idx;
		}
		const UINT32 Idx = BindlessSRVTable.Num<UINT32>();
		BindlessSRVTable.Add(InBuffer);
		return Idx;
	}

	UINT32 RDeviceD3D11::RegisterBindlessUAV(IRRHITexture* InTexture) noexcept
	{
		if (BindlessUAVFreeIndices.Num() > 0)
		{
			const UINT32 Idx = BindlessUAVFreeIndices[BindlessUAVFreeIndices.Num() - 1];
			BindlessUAVFreeIndices.Pop();
			BindlessUAVTable[Idx] = InTexture;
			return Idx;
		}
		const UINT32 Idx = BindlessUAVTable.Num<UINT32>();
		BindlessUAVTable.Add(InTexture);
		return Idx;
	}

	UINT32 RDeviceD3D11::RegisterBindlessUAV(IRRHIBuffer* InBuffer) noexcept
	{
		if (BindlessUAVFreeIndices.Num() > 0)
		{
			const UINT32 Idx = BindlessUAVFreeIndices[BindlessUAVFreeIndices.Num() - 1];
			BindlessUAVFreeIndices.Pop();
			BindlessUAVTable[Idx] = InBuffer;
			return Idx;
		}
		const UINT32 Idx = BindlessUAVTable.Num<UINT32>();
		BindlessUAVTable.Add(InBuffer);
		return Idx;
	}

	void RDeviceD3D11::ReleaseBindlessIndex(UINT32 InIndex) noexcept
	{
		// We don't know whether the index was an SRV or UAV; try both tables.
		if (InIndex < BindlessSRVTable.Num<UINT32>() && BindlessSRVTable[InIndex])
		{
			BindlessSRVTable[InIndex] = nullptr;
			BindlessSRVFreeIndices.Add(InIndex);
		}
		if (InIndex < BindlessUAVTable.Num<UINT32>() && BindlessUAVTable[InIndex])
		{
			BindlessUAVTable[InIndex] = nullptr;
			BindlessUAVFreeIndices.Add(InIndex);
		}
	}

	IRRHIResource* RDeviceD3D11::GetBindlessResource(UINT32 InIndex) const noexcept
	{
		if (InIndex < BindlessSRVTable.Num<UINT32>() && BindlessSRVTable[InIndex])
		{
			return BindlessSRVTable[InIndex];
		}
		if (InIndex < BindlessUAVTable.Num<UINT32>() && BindlessUAVTable[InIndex])
		{
			return BindlessUAVTable[InIndex];
		}
		return nullptr;
	}

	// ----- Upload -----

	void RDeviceD3D11::BeginDeferredUploads() noexcept
	{
		bDeferUploads = TRUE;
	}

	void RDeviceD3D11::FlushDeferredUploads() noexcept
	{
		bDeferUploads = FALSE;
		if ((DeferredBufferUploads.IsEmpty() != FALSE) && (DeferredTextureUploads.IsEmpty() != FALSE)
			&& (DeferredTextureRegionUploads.IsEmpty() != FALSE))
		{
			return;
		}

		AcquireFrameSlot();

		for (UINT32 UploadIndex = 0u, UploadNum = DeferredBufferUploads.Num<UINT32>(); UploadIndex < UploadNum; UploadIndex++)
		{
			const FDeferredBufferUpload& Pending = DeferredBufferUploads[UploadIndex];
			UploadBuffer(Pending.Dest, Pending.Data.GetData(), Pending.Data.Num<UINT64>(), Pending.DestOffset);
		}
		DeferredBufferUploads.Empty();

		TArray<RRHISubresourceData> Subresources;
		for (UINT32 UploadIndex = 0u, UploadNum = DeferredTextureUploads.Num<UINT32>(); UploadIndex < UploadNum; UploadIndex++)
		{
			const FDeferredTextureUpload& Pending = DeferredTextureUploads[UploadIndex];
			const UINT32 SubresourceNum = Pending.Subresources.Num<UINT32>();
			Subresources.SetNum(SubresourceNum);
			for (UINT32 SubresourceIndex = 0u; SubresourceIndex < SubresourceNum; SubresourceIndex++)
			{
				const FDeferredTextureSubresource& Stored = Pending.Subresources[SubresourceIndex];
				const UINT8* Data = ((Stored.DataSize > 0u) ? (Pending.Data.GetData() + Stored.DataOffset) : nullptr);
				Subresources[SubresourceIndex] = RRHISubresourceData(Data, static_cast<UINT64>(Stored.DataSize), Stored.RowPitch, Stored.SlicePitch);
			}
			UploadTexture(Pending.Dest, Subresources.GetData(), SubresourceNum, Pending.FirstSubresource);
		}
		DeferredTextureUploads.Empty();

		for (UINT32 UploadIndex = 0u, UploadNum = DeferredTextureRegionUploads.Num<UINT32>(); UploadIndex < UploadNum; UploadIndex++)
		{
			const FDeferredTextureRegionUpload& Pending = DeferredTextureRegionUploads[UploadIndex];
			RRHITextureRegionUpdate Region = Pending.Region;
			Region.Data = Pending.Data.GetData();
			Region.DataSize = Pending.Data.Num<UINT64>();
			UpdateTextureRegion(Pending.Dest, Region);
		}
		DeferredTextureRegionUploads.Empty();
	}

	void RDeviceD3D11::UploadBuffer(IRRHIBuffer* InDest, const UINT8* InData, UINT64 InSize, UINT64 InDestOffset) noexcept
	{
		if (!InDest || !InData || InSize == 0u)
		{
			return;
		}
		if (bDeferUploads != FALSE)
		{
			if (InSize > static_cast<UINT64>(0xffffffffu))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: deferred buffer upload exceeds the staging limit.")));
				return;
			}
			FDeferredBufferUpload& Pending = DeferredBufferUploads.AddDefaultGetRef();
			Pending.Dest = InDest;
			Pending.DestOffset = InDestOffset;
			Pending.Data.SetNum(static_cast<UINT32>(InSize));
			memcpy(Pending.Data.GetData(), InData, static_cast<SIZE_T>(InSize));
			return;
		}
		AcquireFrameSlot();
		if (CurrentFrameIndex >= D3D11_MAX_FRAME_IN_FLIGHT)
		{
			return;
		}

		// D3D11 forbids a non-null pDstBox for shader-constant buffers, so those always take
		// the full-buffer form. A write that covers the whole buffer can too.
		const UINT8 BindFlags = InDest->GetBindFlags();
		const BOOL8 bIsConstantBuffer = !!(BindFlags & static_cast<UINT8>(RBindFlagType::BIND_CONSTANT_BUFFER));
		const BOOL8 bFullUpdate = (InDestOffset == 0u) && (InSize == InDest->GetByteSize());

		const UINT32 StagingOffset = StageUpload(InData, static_cast<UINT32>(InSize));
		FRHID3D11UpdateBufferCommand& Command = UploadStreams[CurrentFrameIndex].Push<FRHID3D11UpdateBufferCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_UPDATE_BUFFER));
		Command.Dest          = InDest;
		Command.StagingOffset = StagingOffset;
		Command.Size          = static_cast<UINT32>(InSize);
		Command.DestOffset    = InDestOffset;
		Command.bFullBuffer   = ((bIsConstantBuffer || bFullUpdate) ? TRUE : FALSE);
	}

	void RDeviceD3D11::UploadTexture(IRRHITexture* InDest, const RRHISubresourceData* InSubresources, UINT32 InSubresourceCount, UINT32 InFirstSubresource) noexcept
	{
		if ((!InDest) || (!InSubresources) || (InSubresourceCount == 0u))
		{
			return;
		}
		if (bDeferUploads != FALSE)
		{
			FDeferredTextureUpload& Pending = DeferredTextureUploads.AddDefaultGetRef();
			Pending.Dest = InDest;
			Pending.FirstSubresource = InFirstSubresource;
			Pending.Subresources.SetNum(InSubresourceCount);
			for (UINT32 SubresourceIndex = 0u; SubresourceIndex < InSubresourceCount; SubresourceIndex++)
			{
				const RRHISubresourceData& Sub = InSubresources[SubresourceIndex];
				FDeferredTextureSubresource& Stored = Pending.Subresources[SubresourceIndex];
				Stored.RowPitch = Sub.RowPitch;
				Stored.SlicePitch = Sub.SlicePitch;
				if ((!Sub.Data) || (Sub.DataSize == 0u))
				{
					continue;
				}
				if ((Sub.DataSize > static_cast<UINT64>(0xffffffffu))
					|| ((Pending.Data.Num<UINT64>() + Sub.DataSize) > static_cast<UINT64>(0xffffffffu)))
				{
					PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: deferred texture upload exceeds the staging limit.")));
					continue;
				}
				Stored.DataOffset = Pending.Data.Num<UINT32>();
				Stored.DataSize = static_cast<UINT32>(Sub.DataSize);
				const UINT32 OldNum = Pending.Data.Num<UINT32>();
				Pending.Data.SetNum(OldNum + Stored.DataSize);
				memcpy(Pending.Data.GetData() + OldNum, Sub.Data, Stored.DataSize);
			}
			return;
		}
		AcquireFrameSlot();
		if (CurrentFrameIndex >= D3D11_MAX_FRAME_IN_FLIGHT)
		{
			return;
		}
		for (UINT32 SubresourceIndex = 0u, SubresourceNum = InSubresourceCount; SubresourceIndex < SubresourceNum; SubresourceIndex++)
		{
			const RRHISubresourceData& Sub = InSubresources[SubresourceIndex];
			if ((!Sub.Data) || (Sub.DataSize == 0u))
			{
				continue;
			}
			const UINT32 StagingOffset = StageUpload(Sub.Data, static_cast<UINT32>(Sub.DataSize));
			FRHID3D11UpdateTextureCommand& Command = UploadStreams[CurrentFrameIndex].Push<FRHID3D11UpdateTextureCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_UPDATE_TEXTURE));
			Command.Dest          = InDest;
			Command.StagingOffset = StagingOffset;
			Command.Subresource   = InFirstSubresource + SubresourceIndex;
			Command.RowPitch      = Sub.RowPitch;
			Command.SlicePitch    = Sub.SlicePitch;
		}
	}

	// A mip level's own dimension: the base size shifted down, with a chain that has run
	// past the size clamping to 1 rather than to 0.
	static UINT32 MipDimension(const UINT32 InBaseSize, const UINT32 InMipLevel) noexcept
	{
		const UINT32 ShiftedSize = InBaseSize >> InMipLevel;
		return ((ShiftedSize != 0u) ? ShiftedSize : 1u);
	}

	BOOL8 RDeviceD3D11::UpdateTextureRegion(IRRHITexture* InDest, const RRHITextureRegionUpdate& InRegion) noexcept
	{
		if ((!InDest) || (!InRegion.Data) || (InRegion.Width == 0u) || (InRegion.Height == 0u) || (InRegion.Depth == 0u))
		{
			return FALSE;
		}
		if (bDeferUploads != FALSE)
		{
			UINT64 CopyBytes = InRegion.DataSize;
			if (CopyBytes == 0ull)
			{
				CopyBytes = static_cast<UINT64>(InRegion.RowPitch) * static_cast<UINT64>(InRegion.Height) * static_cast<UINT64>(InRegion.Depth);
			}
			if (CopyBytes > static_cast<UINT64>(0xffffffffu))
			{
				PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: deferred texture region upload exceeds the staging limit.")));
				return FALSE;
			}
			FDeferredTextureRegionUpload& Pending = DeferredTextureRegionUploads.AddDefaultGetRef();
			Pending.Dest = InDest;
			Pending.Region = InRegion;
			Pending.Region.Data = nullptr;
			Pending.Region.DataSize = 0ull;
			Pending.Data.SetNum(static_cast<UINT32>(CopyBytes));
			if (CopyBytes > 0ull)
			{
				memcpy(Pending.Data.GetData(), InRegion.Data, static_cast<SIZE_T>(CopyBytes));
			}
			return TRUE;
		}
		AcquireFrameSlot();
		if (CurrentFrameIndex >= D3D11_MAX_FRAME_IN_FLIGHT)
		{
			return FALSE;
		}

		// A region is stated in the texels of the level it writes, so the bounds belong to
		// that level's own size and not to the resource's. Refusing an oversized region is
		// what keeps a mistake visible: the API would otherwise clamp it in silence and the
		// patch would land somewhere other than where the caller put it.
		const UINT32 MipLevels = InDest->GetMipLevels();
		if ((InRegion.MipLevel >= MipLevels) || (InRegion.ArraySlice >= InDest->GetArraySize()))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: UpdateTextureRegion names a mip level or array slice the texture does not have.")));
			return FALSE;
		}
		const UINT32 MipWidth = MipDimension(InDest->GetWidth(), InRegion.MipLevel);
		const UINT32 MipHeight = MipDimension(InDest->GetHeight(), InRegion.MipLevel);
		const UINT32 MipDepth = MipDimension(InDest->GetDepth(), InRegion.MipLevel);
		if ((static_cast<UINT64>(InRegion.DestinationX) + InRegion.Width > MipWidth)
			|| (static_cast<UINT64>(InRegion.DestinationY) + InRegion.Height > MipHeight)
			|| (static_cast<UINT64>(InRegion.DestinationZ) + InRegion.Depth > MipDepth))
		{
			PE_FAILED((ENGINE_RENDER_CORE_ERROR), (PE_TEXT("D3D11: UpdateTextureRegion region does not fit the mip level it names.")));
			return FALSE;
		}

		const UINT32 Subresource = D3D11CalcSubresource(InRegion.MipLevel, InRegion.ArraySlice, MipLevels);
		D3D11_BOX DestinationBox = {};
		DestinationBox.left = InRegion.DestinationX;
		DestinationBox.top = InRegion.DestinationY;
		DestinationBox.front = InRegion.DestinationZ;
		DestinationBox.right = InRegion.DestinationX + InRegion.Width;
		DestinationBox.bottom = InRegion.DestinationY + InRegion.Height;
		DestinationBox.back = InRegion.DestinationZ + InRegion.Depth;

		// UpdateSubresource is a CPU side copy into a default usage resource; the staged rows
		// are exactly what the box reads. The patch is copied now because the caller reuses
		// its buffer as soon as this returns.
		UINT64 CopyBytes = InRegion.DataSize;
		if (CopyBytes == 0ull)
		{
			CopyBytes = static_cast<UINT64>(InRegion.RowPitch) * static_cast<UINT64>(InRegion.Height) * static_cast<UINT64>(InRegion.Depth);
		}
		const UINT32 StagingOffset = StageUpload(InRegion.Data, static_cast<UINT32>(CopyBytes));
		FRHID3D11UpdateTextureRegionCommand& Command = UploadStreams[CurrentFrameIndex].Push<FRHID3D11UpdateTextureRegionCommand>(static_cast<UINT16>(ERHID3D11CommandType::RHI_D3D11_COMMAND_UPDATE_TEXTURE_REGION));
		Command.Dest          = InDest;
		Command.StagingOffset = StagingOffset;
		Command.Subresource   = Subresource;
		Command.RowPitch      = InRegion.RowPitch;
		Command.SlicePitch    = InRegion.SlicePitch;
		Command.Box           = DestinationBox;
		return TRUE;
	}

	// ----- Command lists -----

	IRCommandList* RDeviceD3D11::AcquireCommandList(const ERHIRecordScopeType InScope, const UINT32 InScopeIndex)
	{
		// The slot has to be leased before the pool below reads its per-slot state.
		AcquireFrameSlot();

		// The immediate context is one lane, so the scope index buys no extra list; every
		// acquisition gets its own stream and all of them replay in submission order.
		(void)InScopeIndex;
		if (CurrentFrameIndex >= D3D11_MAX_FRAME_IN_FLIGHT)
		{
			return nullptr;
		}

		const UINT32 SlotIndex = CurrentFrameIndex;
		const UINT32 StreamIndex = CommandStreamUsed[SlotIndex];
		CommandStreamUsed[SlotIndex] = StreamIndex + 1u;

		TArray<TUniquePtr<FCommandStreamSlot>>& Pool = CommandStreamPool[SlotIndex];
		while (Pool.Num<UINT32>() <= StreamIndex)
		{
			TUniquePtr<FCommandStreamSlot> NewSlot = EMemory::MakeUnique<FCommandStreamSlot>();
			NewSlot->Stream   = EMemory::MakeUnique<RRHICommandStream>();
			NewSlot->Recorder = EMemory::MakeUnique<RCommandListD3D11>(this);
			Pool.Add(EMemory::Move(NewSlot));
		}

		FCommandStreamSlot& CommandSlot = *Pool[StreamIndex];
		CommandSlot.Stream->Reset();
		CommandSlot.Recorder->SetCommandStream(EMemory::GetPtr(CommandSlot.Stream), 0u);
		CommandSlot.Recorder->SetRecordMode((InScope == ERHIRecordScopeType::RHI_RECORD_SCOPE_WORKER)
			? ERHIRecordModeType::RHI_RECORD_MODE_EXTERNAL : ERHIRecordModeType::RHI_RECORD_MODE_IMMEDIATE);
		return EMemory::GetPtr(CommandSlot.Recorder);
	}

	void RDeviceD3D11::AppendFrameCommandList(IRCommandList* InCommandList) noexcept
	{
		if (!InCommandList)
		{
			return;
		}
		IRCommandList* Lists[1] = { InCommandList };
		AppendFrameCommandLists(Lists, 1u);
	}

	void RDeviceD3D11::AppendFrameCommandLists(IRCommandList* const* InCommandLists, UINT32 InCount) noexcept
	{
		if (!InCommandLists)
		{
			return;
		}
		for (UINT32 ListIndex = 0u; ListIndex < InCount; ListIndex++)
		{
			RCommandListD3D11* Recorder = static_cast<RCommandListD3D11*>(InCommandLists[ListIndex]);
			Recorder->Close();
			PendingFramePacket.Recorders.Add(static_cast<IRCommandList*>(Recorder));
		}
	}

	// =========================================================================
	// IRRHIFrameExecutor
	// =========================================================================

	UINT32 RDeviceD3D11::StageUpload(const void* InData, const UINT32 InSize)
	{
		if ((!InData) || (InSize == 0u) || (CurrentFrameIndex >= D3D11_MAX_FRAME_IN_FLIGHT))
		{
			return 0u;
		}
		const UINT32 SlotIndex = CurrentFrameIndex;
		const UINT32 AlignedUsed = (UploadStagingUsed[SlotIndex] + 15u) & ~15u;
		UploadStaging[SlotIndex].SetNum(AlignedUsed + InSize);
		EMemory::Memcpy(UploadStaging[SlotIndex].GetData() + AlignedUsed, InData, InSize);
		UploadStagingUsed[SlotIndex] = AlignedUsed + InSize;
		return AlignedUsed;
	}

	void RDeviceD3D11::ExecuteFramePacket(const FRHIFramePacket& InPacket)
	{
		if ((!ImmediateContext) || (InPacket.SlotIndex >= D3D11_MAX_FRAME_IN_FLIGHT))
		{
			return;
		}

		// Default scissor: after CreateRasterizerState enabled the scissor test the context
		// starts with an empty rectangle, so a draw recorded before the first SetScissorRects
		// would be clipped away. Views, shadow tiles and ImGui commands each replace it.
		if ((BackBufferWrapper.Width > 0u) && (BackBufferWrapper.Height > 0u))
		{
			D3D11_RECT FullRect = {};
			FullRect.left	= 0;
			FullRect.top	= 0;
			FullRect.right	= static_cast<LONG>(BackBufferWrapper.Width);
			FullRect.bottom	= static_cast<LONG>(BackBufferWrapper.Height);
			ImmediateContext->RSSetScissorRects(1u, &FullRect);
		}

		// Uploads first, from this slot's staging memory.
		ReplayExecutor.SetStaging(UploadStaging[InPacket.SlotIndex].GetData());
		RRHICommandStream& UploadStream = UploadStreams[InPacket.SlotIndex];
		if (UploadStream.IsEmpty() == FALSE)
		{
			ReplayExecutor.BeginStream();
			ReplayExecutor.Execute(UploadStream);
			ReplayExecutor.EndStream();
			UploadStream.Reset();
		}

		for (UINT32 RecorderIndex = 0u; RecorderIndex < InPacket.Recorders.Num<UINT32>(); RecorderIndex++)
		{
			RCommandListD3D11* Recorder = static_cast<RCommandListD3D11*>(InPacket.Recorders[RecorderIndex]);
			RRHICommandStream* Stream = Recorder->GetCommandStream();
			if (!Stream)
			{
				continue;
			}
			ReplayExecutor.BeginStream();
			ReplayExecutor.Execute(*Stream);
			ReplayExecutor.EndStream();
		}
		ReplayExecutor.SetStaging(nullptr);

		// One more packet has executed; the deferred release queue reads this to decide what
		// can no longer be named.
		ExecutedPacketCount.FetchAdd(1ull);
	}

	void RDeviceD3D11::WaitFrameSlot(const UINT32 InSlotIndex)
	{
		// D3D11 has no frame fence: the immediate context calls are submitted in order and
		// Present is the only throttle.
		(void)InSlotIndex;
	}

	void RDeviceD3D11::ReleaseFrameSlot(const UINT32 InSlotIndex)
	{
		(void)InSlotIndex;
	}

	void RDeviceD3D11::PresentFrame(const UINT32 InBackBufferIndex)
	{
		(void)InBackBufferIndex;
		Present(0u);
	}

	void RDeviceD3D11::WaitForIdle()
	{
		WaitForGPUIdleInternal();
	}

	// ----- Frame output -----

	IRRHITexture* RD3D11DeviceOutput::GetColorTexture() const noexcept
	{
		return ((Device != nullptr) ? Device->GetCurrentBackBuffer() : nullptr);
	}

	void RD3D11DeviceOutput::Present()
	{
		if (Device != nullptr)
		{
			Device->Present(0u);
		}
	}

	IRRHITexture* RDeviceD3D11::GetCurrentBackBuffer() const noexcept
	{
		// BackBufferWrapper is logically owned by the device and always returned as a writable
		// handle; the const-ness is only because the accessor is const.
		return const_cast<RRHITextureD3D11*>(&BackBufferWrapper);
	}

	UINT64 RDeviceD3D11::GetEditorTextureId(IRRHITexture* InTexture) noexcept
	{
		if (!InTexture)
		{
			return 0ull;
		}
		UINT32 Index = InTexture->GetBindlessSRVIndex();
		if (Index == RHI_INVALID_BINDLESS_INDEX)
		{
			Index = RRHIBindlessManager::GetManagerSingleton()->AcquireIndex(
				InTexture, ERHIBindlessIndexKind::RHI_BINDLESS_INDEX_SRV);
		}
		// Zero means invalid, so the handle is the index plus one. The editor layer is the
		// only consumer; it subtracts the one before reading the bindless slot.
		return ((Index == RHI_INVALID_BINDLESS_INDEX) ? 0ull : (static_cast<UINT64>(Index) + 1ull));
	}

	// ----- GPU timestamp queries (Phase P.c) -----

	// Backend-specific heap layout lives in DeviceD3D11.h so CommandListD3D11
	// can reach TimestampQueries[] directly. Every frame slice owns its own
	// disjoint query: the profiler resolves an older frame while a newer one
	// is still being recorded, and one disjoint cannot describe both. The
	// frequency is latched on each successful resolve, because under D3D11 the
	// GPU clock CAN throttle between frames.

	BOOL8 RDeviceD3D11::CreateTimestampHeap(UINT32 InCapacity, UINT32 InFrameInFlight, RRHITimestampHeap** OutHeap) noexcept
	{
		if ((!OutHeap) || (InCapacity == 0u))
		{
			return FALSE;
		}
		*OutHeap = nullptr;
		if (!Device)
		{
			return FALSE;
		}

		RRHITimestampHeapD3D11* Heap = new RRHITimestampHeapD3D11();
		Heap->Capacity		= InCapacity;
		Heap->FrameInFlight	= ((InFrameInFlight > 0u) ? InFrameInFlight : 1u);

		RQueryDesc DisjointDescription;
		DisjointDescription.QueryType	= RQueryType::QUERY_TIMESTAMP_DISJOINT;
		DisjointDescription.MiscFlags	= RQueryMiscFlagType::QUERY_MISC_DEFAULT;
		Heap->DisjointQueries.SetNum(Heap->FrameInFlight);
		Heap->DisjointOpen.SetNum(Heap->FrameInFlight);
		for (UINT32 FrameSlot = 0u; FrameSlot < Heap->FrameInFlight; FrameSlot++)
		{
			if (!CreateQuery(Heap->DisjointQueries[FrameSlot], DisjointDescription))
			{
				// Heap dtor releases the disjoints created so far.
				delete Heap;
				return FALSE;
			}
			Heap->DisjointOpen[FrameSlot] = FALSE;
		}

		// Zero-init the raw pointer array so the dtor's cleanup loop is
		// always well-defined (even if a CreateQuery partway through fails).
		Heap->TimestampQueries = new ID3D11Query*[InCapacity]();

		RQueryDesc TimestampDescription;
		TimestampDescription.QueryType	= RQueryType::QUERY_TIMESTAMP;
		TimestampDescription.MiscFlags	= RQueryMiscFlagType::QUERY_MISC_DEFAULT;
		for (UINT32 SlotIndex = 0u; SlotIndex < InCapacity; SlotIndex++)
		{
			Microsoft::WRL::ComPtr<ID3D11Query> TimestampQuery;
			if (!CreateQuery(TimestampQuery, TimestampDescription))
			{
				// Heap dtor releases the slots we've populated so far.
				delete Heap;
				return FALSE;
			}
			Heap->TimestampQueries[SlotIndex] = TimestampQuery.Detach();   // transfer to raw pointer
		}

		*OutHeap = Heap;
		return TRUE;
	}

	void RDeviceD3D11::DestroyTimestampHeap(RRHITimestampHeap* InHeap) noexcept
	{
		if (!InHeap)
		{
			return;
		}
		// All ComPtr members release their underlying ID3D11Query interfaces
		// through the heap's dtor - nothing else to teardown.
		delete InHeap;
	}

	void RDeviceD3D11::BeginTimestampFrame(RRHITimestampHeap* InHeap, UINT32 InFrameSlot) noexcept
	{
		RRHITimestampHeapD3D11* Heap = static_cast<RRHITimestampHeapD3D11*>(InHeap);
		if ((!Heap) || (!ImmediateContext))
		{
			return;
		}
		if (InFrameSlot >= Heap->DisjointQueries.Num<UINT32>())
		{
			return;
		}
		ID3D11Query* DisjointQuery = Heap->DisjointQueries[InFrameSlot].Get();
		if (!DisjointQuery)
		{
			return;
		}
		if (Heap->DisjointOpen[InFrameSlot] != FALSE)
		{
			return;
		}
		ImmediateContext->Begin(DisjointQuery);
		Heap->DisjointOpen[InFrameSlot] = TRUE;
	}

	void RDeviceD3D11::EndTimestampFrame(RRHITimestampHeap* InHeap, UINT32 InFrameSlot) noexcept
	{
		RRHITimestampHeapD3D11* Heap = static_cast<RRHITimestampHeapD3D11*>(InHeap);
		if ((!Heap) || (!ImmediateContext))
		{
			return;
		}
		if (InFrameSlot >= Heap->DisjointQueries.Num<UINT32>())
		{
			return;
		}
		ID3D11Query* DisjointQuery = Heap->DisjointQueries[InFrameSlot].Get();
		if (!DisjointQuery)
		{
			return;
		}
		if (Heap->DisjointOpen[InFrameSlot] == FALSE)
		{
			return;
		}
		ImmediateContext->End(DisjointQuery);
		Heap->DisjointOpen[InFrameSlot] = FALSE;
		// LastResolvedFrequency stays as it was: it is refreshed only by a
		// successful ResolveTimestamps, so a caller that reads the frequency
		// before the data is ready sees the previous frame's value instead of
		// a clock-reading that was never validated.
	}

	BOOL8 RDeviceD3D11::ResolveTimestamps(RRHITimestampHeap* InHeap, UINT32 InFrameSlot, UINT32 InBeginSlot, UINT32 InCount, UINT64* OutTicks) noexcept
	{
		RRHITimestampHeapD3D11* Heap = static_cast<RRHITimestampHeapD3D11*>(InHeap);
		if ((!Heap) || (!OutTicks) || (InCount == 0u))
		{
			return FALSE;
		}
		if (InFrameSlot >= Heap->DisjointQueries.Num<UINT32>())
		{
			return FALSE;
		}
		if ((InBeginSlot + InCount) > Heap->Capacity)
		{
			return FALSE;
		}
		if ((!ImmediateContext) || (!Heap->TimestampQueries))
		{
			return FALSE;
		}

		// DONOTFLUSH on purpose: a not-ready query must come back as S_FALSE
		// rather than make the runtime submit the pending commands and wait.
		// The profiler keeps the frame pending and retries on a later frame,
		// which is the delay the heap ring is sized for.
		const UINT32 AsyncFlags = D3D11_ASYNC_GETDATA_DONOTFLUSH;

		// Pull the disjoint payload first. Both the validity flag and the
		// frequency live here; bailing if Disjoint == TRUE means we refuse
		// to emit ticks the GPU itself has flagged as untrustworthy.
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT DisjointData = {};
		HRESULT Result = ImmediateContext->GetData(Heap->DisjointQueries[InFrameSlot].Get(), &DisjointData, sizeof(DisjointData), AsyncFlags);
		if (Result != S_OK)
		{
			return FALSE;
		}
		if (DisjointData.Disjoint != FALSE)
		{
			return FALSE;
		}
		Heap->LastResolvedFrequency = static_cast<UINT64>(DisjointData.Frequency);

		for (UINT32 SlotIndex = 0u; SlotIndex < InCount; SlotIndex++)
		{
			ID3D11Query* TimestampQuery = Heap->TimestampQueries[InBeginSlot + SlotIndex];
			if (!TimestampQuery)
			{
				OutTicks[SlotIndex] = 0u;
				continue;
			}
			UINT64 Tick = 0u;
			Result = ImmediateContext->GetData(TimestampQuery, &Tick, sizeof(Tick), AsyncFlags);
			if (Result != S_OK)
			{
				return FALSE;
			}
			OutTicks[SlotIndex] = Tick;
		}
		return TRUE;
	}

	UINT64 RDeviceD3D11::GetGPUTicksPerSecond(const RRHITimestampHeap* InHeap) const noexcept
	{
		const RRHITimestampHeapD3D11* Heap = static_cast<const RRHITimestampHeapD3D11*>(InHeap);
		if (!Heap)
		{
			return 0u;
		}
		return Heap->LastResolvedFrequency;
	}

};
