#include "D3D11RHI.h"
#include "D3D11FormatUtils.h"
#include "Engine/Core/Log/Log.h"
#include <chrono>
#include <thread>

namespace df::rhi
{
	D3D11SwapChain::D3D11SwapChain(ComPtr<IDXGISwapChain1> swapChain, std::shared_ptr<D3D11Texture> backBuffer,
		HWND hwnd, bool allowTearing, HANDLE waitableObject)
		: m_swapChain(std::move(swapChain))
		, m_backBuffer(std::move(backBuffer))
		, m_hwnd(hwnd)
		, m_allowTearing(allowTearing)
		, m_waitableObject(waitableObject)
	{
		if (m_swapChain)
		{
			m_swapChain.As(&m_swapChain2);
		}
	}

	D3D11SwapChain::~D3D11SwapChain()
	{
		if (m_waitableObject)
		{
			CloseHandle(m_waitableObject);
			m_waitableObject = nullptr;
		}
	}

	std::shared_ptr<IGpuTexture> D3D11SwapChain::getBackBufferTexture()
	{
		return m_backBuffer;
	}

	void D3D11SwapChain::createRenderTarget(uint32_t width, uint32_t height)
	{
		if (!m_swapChain)
		{
			return;
		}

		ComPtr<ID3D11Texture2D> backBufferTex;
		const HRESULT getBufHr = m_swapChain->GetBuffer(0, IID_PPV_ARGS(backBufferTex.GetAddressOf()));
		if (FAILED(getBufHr) || !backBufferTex)
		{
			DF_LOG_ERROR("RHI", "D3D11SwapChain::createRenderTarget: GetBuffer failed with HRESULT 0x{:08X}", getBufHr);
			return;
		}

		ComPtr<ID3D11Device> device;
		backBufferTex->GetDevice(device.GetAddressOf());
		if (!device)
		{
			return;
		}

		ComPtr<ID3D11RenderTargetView> rtv;
		const HRESULT rtvHr = device->CreateRenderTargetView(backBufferTex.Get(), nullptr, rtv.GetAddressOf());
		if (FAILED(rtvHr))
		{
			DF_LOG_ERROR("RHI",
				"D3D11SwapChain::createRenderTarget: CreateRenderTargetView failed with HRESULT 0x{:08X}", rtvHr);
			return;
		}

		GpuTextureDesc desc{};
		desc.width = width;
		desc.height = height;
		desc.depth = 1;
		desc.mipLevels = 1;
		desc.arraySize = 1;
		desc.format = PixelFormat::R8G8B8A8_UNORM;
		desc.bindFlags = BufferBindFlags::RenderTarget | BufferBindFlags::ShaderResource;

		m_backBuffer = std::make_shared<D3D11Texture>(desc, backBufferTex, nullptr, rtv, nullptr);
	}

	void D3D11SwapChain::present(bool vsync)
	{
		if (m_swapChain)
		{
			UINT syncInterval = vsync ? 1 : 0;
			UINT flags = (m_allowTearing && !vsync) ? DXGI_PRESENT_ALLOW_TEARING : 0;
			HRESULT hr = m_swapChain->Present(syncInterval, flags);
			if (hr == DXGI_STATUS_OCCLUDED)
			{
				m_occluded = true;
			}
			else if (SUCCEEDED(hr))
			{
				m_occluded = false;
			}
			else if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
			{
				m_deviceRemoved = true;
				DF_LOG_ERROR("RHI", "D3D11SwapChain::present: Device removed or reset! HRESULT 0x{:08X}",
					static_cast<uint32_t>(hr));
			}
			signalFrameFence();
		}
	}

	void D3D11SwapChain::signalFrameFence()
	{
		if (!m_fenceContext && m_backBuffer)
		{
			ComPtr<ID3D11Device> device;
			m_swapChain->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
			if (device)
			{
				device->GetImmediateContext(m_fenceContext.GetAddressOf());
				D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT, 0};
				for (auto& fence : m_frameFences)
				{
					if (FAILED(device->CreateQuery(&desc, fence.GetAddressOf())))
					{
						m_fenceContext.Reset();
						break;
					}
				}
			}
		}
		if (!m_fenceContext) return;
		m_fenceContext->End(m_frameFences[m_presentCount % kFrameFenceCount].Get());
		++m_presentCount;
	}

	void D3D11SwapChain::waitForGpuFrames(uint32_t timeoutMs)
	{
		// A maximum frame latency of L lets L frames sit between input and the display, counting the frame about
		// to be built, so wait until all but L - 1 submitted frames have finished on the GPU.
		const uint64_t inFlight = (m_maxFrameLatency > 0) ? m_maxFrameLatency - 1u : 0u;
		if (!m_fenceContext || m_presentCount <= inFlight) return;
		ID3D11Query* fence = m_frameFences[(m_presentCount - 1u - inFlight) % kFrameFenceCount].Get();
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
		BOOL done = FALSE;
		for (;;)
		{
			const HRESULT hr = m_fenceContext->GetData(fence, &done, sizeof(done), 0);
			if (FAILED(hr) || (hr == S_OK && done)) return; // finished, or the device is gone
			if (std::chrono::steady_clock::now() > deadline) return;
			std::this_thread::yield();
		}
	}

	void D3D11SwapChain::resize(uint32_t width, uint32_t height)
	{
		if (!m_swapChain || width == 0 || height == 0)
		{
			return;
		}

		m_backBuffer.reset();
		UINT flags = m_allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
		if (m_waitableObject)
		{
			flags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
		}
		const HRESULT hr = m_swapChain->ResizeBuffers(3, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, flags);
		if (FAILED(hr))
		{
			DF_LOG_ERROR("RHI", "D3D11SwapChain::resize: ResizeBuffers failed with HRESULT 0x{:08X}", hr);
			return;
		}

		createRenderTarget(width, height);
	}

	bool D3D11SwapChain::setMaximumFrameLatency(uint32_t maxLatency)
	{
		if (maxLatency == 0 || maxLatency > 16)
		{
			return false;
		}
		m_maxFrameLatency = maxLatency;
		if (m_swapChain2)
		{
			HRESULT hr = m_swapChain2->SetMaximumFrameLatency(maxLatency);
			return SUCCEEDED(hr);
		}
		return false;
	}

	bool D3D11SwapChain::waitForNextFrame(uint32_t timeoutMs)
	{
		if (m_deviceRemoved || m_occluded)
		{
			return false;
		}
		bool ok = true;
		if (m_waitableObject)
		{
			ok = (WaitForSingleObjectEx(m_waitableObject, timeoutMs, TRUE) == WAIT_OBJECT_0);
		}
		waitForGpuFrames(timeoutMs);
		return ok;
	}
}
