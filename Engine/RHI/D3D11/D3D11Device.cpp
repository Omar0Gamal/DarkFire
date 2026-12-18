#include "D3D11RHI.h"
#include "D3D11FormatUtils.h"
#include "Engine/Core/Log/Log.h"

#include <d3dcompiler.h>
#include <dxgidebug.h>
#include <algorithm>
#include <string>

namespace df::rhi
{
	D3D11RHIDevice::D3D11RHIDevice(bool enableDebugLayer)
		: m_enableDebugLayer(enableDebugLayer)
	{
	}

	D3D11RHIDevice::~D3D11RHIDevice()
	{
		shutdown();
	}

	namespace
	{
		std::string utf8FromWide(const WCHAR* text)
		{
			char nameBuf[256];
			WideCharToMultiByte(CP_UTF8, 0, text, -1, nameBuf, sizeof(nameBuf), nullptr, nullptr);
			return nameBuf;
		}

		// The non-software adapter with the most dedicated VRAM (the first one on ties), logging each candidate.
		ComPtr<IDXGIAdapter1> selectHighestVramAdapter()
		{
			ComPtr<IDXGIFactory1> dxgiFactory1;
			CreateDXGIFactory1(IID_PPV_ARGS(dxgiFactory1.GetAddressOf()));

			ComPtr<IDXGIAdapter1> selectedAdapter;
			SIZE_T maxDedicatedVram = 0;
			if (!dxgiFactory1) return selectedAdapter;

			ComPtr<IDXGIAdapter1> curAdapter;
			for (UINT i = 0;
				dxgiFactory1->EnumAdapters1(i, curAdapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++i)
			{
				DXGI_ADAPTER_DESC1 desc{};
				curAdapter->GetDesc1(&desc);
				if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
				{
					continue;
				}

				DF_LOG_INFO("RHI", "Found GPU Adapter [{}]: '{}' (Dedicated VRAM: {} MB, Shared: {} MB)", i,
					utf8FromWide(desc.Description), static_cast<uint32_t>(desc.DedicatedVideoMemory / (1024 * 1024)),
					static_cast<uint32_t>(desc.SharedSystemMemory / (1024 * 1024)));

				if (desc.DedicatedVideoMemory > maxDedicatedVram || !selectedAdapter)
				{
					maxDedicatedVram = desc.DedicatedVideoMemory;
					selectedAdapter = curAdapter;
				}
			}
			return selectedAdapter;
		}

		struct DeviceCreation
		{
			ComPtr<ID3D11Device>& device;
			ComPtr<ID3D11DeviceContext>& context;
			D3D_FEATURE_LEVEL& featureLevel;
		};

		HRESULT createDevice(IDXGIAdapter1* adapter, D3D_DRIVER_TYPE driverType, UINT flags, DeviceCreation& out)
		{
			static const D3D_FEATURE_LEVEL kFeatureLevels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
			return D3D11CreateDevice(adapter, driverType, nullptr, flags, kFeatureLevels,
				static_cast<UINT>(std::size(kFeatureLevels)), D3D11_SDK_VERSION, out.device.GetAddressOf(),
				&out.featureLevel, out.context.GetAddressOf());
		}

		// Selected adapter (D3D_DRIVER_TYPE_UNKNOWN is required with an explicit adapter), then the default hardware
		// adapter, then WARP for headless machines and CI.
		HRESULT createDeviceChain(IDXGIAdapter1* adapter, UINT flags, bool logWarpFallback, DeviceCreation& out)
		{
			HRESULT hr = E_FAIL;
			if (adapter) hr = createDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, flags, out);
			if (FAILED(hr)) hr = createDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, flags, out);
			if (FAILED(hr))
			{
				if (logWarpFallback)
				{
					DF_LOG_WARN("RHI", "D3D11CreateDevice with HARDWARE failed (0x{:08X}). Falling back to WARP.", hr);
				}
				hr = createDevice(nullptr, D3D_DRIVER_TYPE_WARP, flags, out);
			}
			return hr;
		}

		GpuVendor vendorFromPciId(UINT vendorId)
		{
			switch (vendorId)
			{
				case 0x10DE:
					return GpuVendor::Nvidia;
				case 0x1002:
				case 0x1022:
					return GpuVendor::AMD;
				case 0x8086:
					return GpuVendor::Intel;
				case 0x1414:
					return GpuVendor::MicrosoftSoftware;
				default:
					return GpuVendor::Unknown;
			}
		}
	}

	bool D3D11RHIDevice::initialize()
	{
		UINT createDeviceFlags = 0;
#if defined(DF_DEBUG)
		createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#else
		if (m_enableDebugLayer)
		{
			createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
		}
#endif

		D3D_FEATURE_LEVEL featureLevelOut = D3D_FEATURE_LEVEL_11_0;
		ComPtr<ID3D11DeviceContext> context;
		DeviceCreation creation{m_device, context, featureLevelOut};

		// 1. Enumerate adapters via DXGI Factory to find dedicated high-performance discrete GPU
		ComPtr<IDXGIAdapter1> selectedAdapter = selectHighestVramAdapter();
		if (selectedAdapter)
		{
			DXGI_ADAPTER_DESC1 selDesc{};
			selectedAdapter->GetDesc1(&selDesc);
			DF_LOG_INFO("RHI", "Selecting High-Performance Discrete GPU: '{}' ({} MB VRAM)",
				utf8FromWide(selDesc.Description), static_cast<uint32_t>(selDesc.DedicatedVideoMemory / (1024 * 1024)));
		}

		HRESULT hr = createDeviceChain(selectedAdapter.Get(), createDeviceFlags, true, creation);
		if (FAILED(hr) && (createDeviceFlags & D3D11_CREATE_DEVICE_DEBUG))
		{
			// If debug layer failed to load (SDK layer not installed), retry without debug flag
			createDeviceFlags &= ~D3D11_CREATE_DEVICE_DEBUG;
			hr = createDeviceChain(selectedAdapter.Get(), createDeviceFlags, false, creation);
		}

		if (FAILED(hr))
		{
			DF_LOG_ERROR("RHI", "D3D11CreateDevice completely failed with HRESULT 0x{:08X}", hr);
			return false;
		}

		// Query D3D11.1 interfaces
		m_device.As(&m_device1);
		ComPtr<ID3D11DeviceContext1> context1;
		context.As(&context1);

		m_immediateContext = std::make_shared<D3D11DeviceContext>(context, context1);
		queryActiveAdapter();

		DF_LOG_INFO("RHI", "Active GPU: '{}' (Dedicated VRAM: {} MB, Feature Level {})", m_adapterDescription,
			m_dedicatedVramMB, (featureLevelOut == D3D_FEATURE_LEVEL_11_1 ? "11_1" : "11_0"));
		return true;
	}

	// Adapter name, VRAM, DXGI factory and vendor low-latency capabilities of the device actually created.
	void D3D11RHIDevice::queryActiveAdapter()
	{
		ComPtr<IDXGIDevice> dxgiDevice;
		if (FAILED(m_device.As(&dxgiDevice))) return;
		ComPtr<IDXGIAdapter> adapter;
		if (FAILED(dxgiDevice->GetAdapter(adapter.GetAddressOf()))) return;

		DXGI_ADAPTER_DESC desc{};
		adapter->GetDesc(&desc);
		m_adapterDescription = utf8FromWide(desc.Description);
		m_dedicatedVramMB = static_cast<uint32_t>(desc.DedicatedVideoMemory / (1024 * 1024));
		adapter->GetParent(IID_PPV_ARGS(m_dxgiFactory.GetAddressOf()));

		m_lowLatencyCaps.vendorId = desc.VendorId;
		m_lowLatencyCaps.vendor = vendorFromPciId(desc.VendorId);
		m_lowLatencyCaps.waitableSwapChainSupported = true;

		const HMODULE hNvApi = GetModuleHandleA("nvapi64.dll");
		m_lowLatencyCaps.reflexSupported = (m_lowLatencyCaps.vendor == GpuVendor::Nvidia && hNvApi != nullptr);

		const HMODULE hAmdAgs = GetModuleHandleA("amd_ags_x64.dll");
		m_lowLatencyCaps.antiLagSupported = (m_lowLatencyCaps.vendor == GpuVendor::AMD && hAmdAgs != nullptr);

		DF_LOG_INFO("RHI", "Vendor Detection: ID=0x{:04X}, Vendor={}, Reflex={}, AntiLag={}, WaitableSwapChain={}",
			m_lowLatencyCaps.vendorId, static_cast<int>(m_lowLatencyCaps.vendor), m_lowLatencyCaps.reflexSupported,
			m_lowLatencyCaps.antiLagSupported, m_lowLatencyCaps.waitableSwapChainSupported);
	}

	void D3D11RHIDevice::shutdown()
	{
		if (m_immediateContext)
		{
			m_immediateContext->clearTrackedState();
			m_immediateContext.reset();
		}

		m_rasterizerCache.clear();
		m_depthStencilCache.clear();
		m_blendCache.clear();
		m_samplerCache.clear();

		m_dxgiFactory.Reset();
		m_device1.Reset();

#if defined(DF_DEBUG)
		if (m_device)
		{
			ComPtr<ID3D11Debug> d3dDebug;
			if (SUCCEEDED(m_device.As(&d3dDebug)))
			{
				d3dDebug->ReportLiveDeviceObjects(D3D11_RLDO_SUMMARY | D3D11_RLDO_DETAIL | D3D11_RLDO_IGNORE_INTERNAL);
			}
		}
#endif

		m_device.Reset();
	}

	Result<std::unique_ptr<ISwapChain>, std::string> D3D11RHIDevice::createSwapChain(void* windowHandle, uint32_t width,
		uint32_t height)
	{
		auto hwnd = static_cast<HWND>(windowHandle);
		if (!hwnd || !m_dxgiFactory || width == 0 || height == 0)
		{
			return Result<std::unique_ptr<ISwapChain>, std::string>::error("Invalid parameters for createSwapChain");
		}

		BOOL allowTearing = FALSE;
		ComPtr<IDXGIFactory5> factory5;
		if (SUCCEEDED(m_dxgiFactory.As(&factory5)))
		{
			factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing));
		}

		DXGI_SWAP_CHAIN_DESC1 desc{};
		desc.Width = width;
		desc.Height = height;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.Stereo = FALSE;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 3; // Triple buffering for smooth non-blocking flip presentation
		desc.Scaling = DXGI_SCALING_STRETCH;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
		desc.Flags = (allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0) |
					 DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

		ComPtr<IDXGISwapChain1> swapChain1;
		HRESULT hr = m_dxgiFactory->CreateSwapChainForHwnd(m_device.Get(), hwnd, &desc, nullptr, nullptr,
			swapChain1.GetAddressOf());

		if (FAILED(hr))
		{
			// Fallback without waitable object flag if unsupported
			desc.Flags = allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
			hr = m_dxgiFactory->CreateSwapChainForHwnd(m_device.Get(), hwnd, &desc, nullptr, nullptr,
				swapChain1.GetAddressOf());
		}

		if (FAILED(hr))
		{
			return Result<std::unique_ptr<ISwapChain>, std::string>::error(
				"CreateSwapChainForHwnd failed with HRESULT " + std::to_string(hr));
		}

		// Disable automatic Alt+Enter
		m_dxgiFactory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

		ComPtr<ID3D11Texture2D> backBufferTex;
		swapChain1->GetBuffer(0, IID_PPV_ARGS(backBufferTex.GetAddressOf()));

		ComPtr<ID3D11RenderTargetView> rtv;
		m_device->CreateRenderTargetView(backBufferTex.Get(), nullptr, rtv.GetAddressOf());

		GpuTextureDesc tDesc{};
		tDesc.width = width;
		tDesc.height = height;
		tDesc.depth = 1;
		tDesc.mipLevels = 1;
		tDesc.arraySize = 1;
		tDesc.format = PixelFormat::R8G8B8A8_UNORM;
		tDesc.bindFlags = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;

		HANDLE waitableObject = nullptr;
		ComPtr<IDXGISwapChain2> swapChain2;
		if (SUCCEEDED(swapChain1.As(&swapChain2)))
		{
			swapChain2->SetMaximumFrameLatency(1);
			waitableObject = swapChain2->GetFrameLatencyWaitableObject();
		}

		auto backBuffer = std::make_shared<D3D11Texture>(tDesc, backBufferTex, nullptr, rtv, nullptr);
		return Result<std::unique_ptr<ISwapChain>, std::string>::ok(
			std::make_unique<D3D11SwapChain>(swapChain1, backBuffer, hwnd, allowTearing != FALSE, waitableObject));
	}

	GpuMemoryStats D3D11RHIDevice::queryMemoryStats() const
	{
		GpuMemoryStats stats{};
		if (!m_device)
		{
			return stats;
		}

		ComPtr<IDXGIDevice> dxgiDevice;
		if (SUCCEEDED(m_device.As(&dxgiDevice)))
		{
			ComPtr<IDXGIAdapter> adapter;
			if (SUCCEEDED(dxgiDevice->GetAdapter(adapter.GetAddressOf())))
			{
				ComPtr<IDXGIAdapter3> adapter3;
				if (SUCCEEDED(adapter.As(&adapter3)))
				{
					DXGI_QUERY_VIDEO_MEMORY_INFO info{};
					if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
					{
						stats.totalBudget = info.Budget;
						stats.currentUsage = info.CurrentUsage;
						stats.availableForReservation = info.AvailableForReservation;
						stats.currentReservation = info.CurrentReservation;
					}
				}
			}
		}

		return stats;
	}

	bool D3D11RHIDevice::setLowLatencyMode(LowLatencyMode mode, uint32_t minimumIntervalUs) noexcept
	{
		(void)minimumIntervalUs;
		m_lowLatencyCaps.activeMode = mode;
		// If vendor SDK DLL is dynamically loaded, route to NvAPI_D3D_SetSleepMode /
		// agsDriverExtensionsDX11_SetLowLatencyMode. Safe fallback: mode tracking is active and waitable swap chain
		// (latency 1) is used.
		return true;
	}

	void D3D11RHIDevice::setLowLatencyMarker(LowLatencyMarker marker, uint64_t frameId) noexcept
	{
		(void)marker;
		m_lastLatencyFrameId = frameId;
		// If vendor SDK DLL is dynamically loaded, route to NvAPI_D3D_SetLatencyMarker /
		// agsDriverExtensionsDX11_SetLatencyMarker.
	}

	void D3D11RHIDevice::lowLatencySleep() noexcept
	{
		// If vendor SDK DLL is dynamically loaded, route to NvAPI_D3D_Sleep / agsDriverExtensionsDX11_Sleep.
	}

	std::shared_ptr<IRHIDevice> createD3D11Device(bool enableDebugLayer)
	{
		auto device = std::make_shared<D3D11RHIDevice>(enableDebugLayer);
		if (device->initialize())
		{
			return device;
		}
		return nullptr;
	}
}
