#include "D3D11RHI.h"
#include "D3D11FormatUtils.h"
#include "Engine/Core/Log/Log.h"

#include <algorithm>

namespace Core::RHI
{
	void D3D11StateTracker::reset()
	{
		currentRTVCount = 0;
		for (size_t i = 0; i < 8; ++i)
		{
			currentRTVs[i] = nullptr;
		}
		currentDSV = nullptr;

		currentInputLayout = nullptr;
		currentTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
		currentVS = nullptr;
		currentPS = nullptr;
		currentHS = nullptr;
		currentDS = nullptr;
		currentCS = nullptr;
		currentRS = nullptr;
		currentDSS = nullptr;
		currentStencilRef = 0;
		currentBS = nullptr;
		currentBlendFactor[0] = currentBlendFactor[1] = currentBlendFactor[2] = currentBlendFactor[3] = 1.0f;

		for (size_t i = 0; i < MAX_SLOTS; ++i)
		{
			currentVBs[i] = nullptr;
			currentVBStrides[i] = 0;
			currentVBOffsets[i] = 0;
			currentVSConstantBuffers[i] = nullptr;
			currentPSConstantBuffers[i] = nullptr;
			currentCSConstantBuffers[i] = nullptr;
			currentHSConstantBuffers[i] = nullptr;
			currentDSConstantBuffers[i] = nullptr;
			currentVSSRVs[i] = nullptr;
			currentPSSRVs[i] = nullptr;
			currentCSSRVs[i] = nullptr;
			currentDSSRVs[i] = nullptr;
			currentCSUAVs[i] = nullptr;
			currentVSSamplers[i] = nullptr;
			currentPSSamplers[i] = nullptr;
			currentCSSamplers[i] = nullptr;
			currentDSSamplers[i] = nullptr;
		}

		currentIB = nullptr;
		currentIBFormat = DXGI_FORMAT_UNKNOWN;
		currentIBOffset = 0;
		currentViewport = {};
	}

	D3D11DeviceContext::D3D11DeviceContext(ComPtr<ID3D11DeviceContext> context, ComPtr<ID3D11DeviceContext1> context1)
		: m_context(std::move(context))
		, m_context1(std::move(context1))
	{
		m_tracker.reset();
	}

	D3D11DeviceContext::~D3D11DeviceContext() = default;

	void D3D11DeviceContext::clearTrackedState()
	{
		m_tracker.reset();
		if (m_context)
		{
			m_context->ClearState();
		}
	}

	void D3D11DeviceContext::setViewport(const Viewport& viewport)
	{
		if (m_tracker.currentViewport.TopLeftX == viewport.x && m_tracker.currentViewport.TopLeftY == viewport.y &&
			m_tracker.currentViewport.Width == viewport.width && m_tracker.currentViewport.Height == viewport.height &&
			m_tracker.currentViewport.MinDepth == viewport.minDepth &&
			m_tracker.currentViewport.MaxDepth == viewport.maxDepth)
		{
			m_stats.redundantBindsSkipped++;
			return;
		}

		m_stats.stateChanges++;
		D3D11_VIEWPORT vp{};
		vp.TopLeftX = viewport.x;
		vp.TopLeftY = viewport.y;
		vp.Width = viewport.width;
		vp.Height = viewport.height;
		vp.MinDepth = viewport.minDepth;
		vp.MaxDepth = viewport.maxDepth;

		m_context->RSSetViewports(1, &vp);
		m_tracker.currentViewport = vp;
	}

	void D3D11DeviceContext::setScissorRect(int32_t x, int32_t y, uint32_t width, uint32_t height)
	{
		m_stats.stateChanges++;
		D3D11_RECT rect{};
		rect.left = static_cast<LONG>(x);
		rect.top = static_cast<LONG>(y);
		rect.right = static_cast<LONG>(x + static_cast<int32_t>(width));
		rect.bottom = static_cast<LONG>(y + static_cast<int32_t>(height));
		m_context->RSSetScissorRects(1, &rect);
	}

	void D3D11DeviceContext::setRenderTargets(std::span<const std::shared_ptr<IGpuTexture>> rtvTextures,
		std::shared_ptr<IGpuTexture> dsvTexture)
	{
		ID3D11RenderTargetView* rtvs[8] = {};
		const UINT count = static_cast<UINT>(std::min<size_t>(rtvTextures.size(), 8));
		for (UINT i = 0; i < count; ++i)
		{
			if (rtvTextures[i])
			{
				rtvs[i] = static_cast<D3D11Texture*>(rtvTextures[i].get())->getD3D11RTV();
			}
		}

		ID3D11DepthStencilView* dsv = nullptr;
		if (dsvTexture)
		{
			dsv = static_cast<D3D11Texture*>(dsvTexture.get())->getD3D11DSV();
		}

		if (count == m_tracker.currentRTVCount && dsv == m_tracker.currentDSV)
		{
			bool match = true;
			for (UINT i = 0; i < count; ++i)
			{
				if (rtvs[i] != m_tracker.currentRTVs[i])
				{
					match = false;
					break;
				}
			}
			if (match)
			{
				m_stats.redundantBindsSkipped++;
				return;
			}
		}

		m_stats.stateChanges++;
		m_context->OMSetRenderTargets(count, rtvs, dsv);

		m_tracker.currentRTVCount = count;
		m_tracker.currentDSV = dsv;
		for (UINT i = 0; i < 8; ++i)
		{
			m_tracker.currentRTVs[i] = (i < count) ? rtvs[i] : nullptr;
		}
	}

	void D3D11DeviceContext::clearRenderTarget(const std::shared_ptr<IGpuTexture>& texture, const Color& color)
	{
		if (!texture)
		{
			return;
		}
		auto* d3dTex = static_cast<D3D11Texture*>(texture.get());
		if (auto* rtv = d3dTex->getD3D11RTV())
		{
			const float clearColor[4] = {color.x, color.y, color.z, color.w};
			m_context->ClearRenderTargetView(rtv, clearColor);
		}
	}

	void D3D11DeviceContext::clearDepthStencil(const std::shared_ptr<IGpuTexture>& texture, float depth,
		uint8_t stencil)
	{
		if (!texture)
		{
			return;
		}
		auto* d3dTex = static_cast<D3D11Texture*>(texture.get());
		if (auto* dsv = d3dTex->getD3D11DSV())
		{
			m_context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, depth, stencil);
		}
	}

	void D3D11DeviceContext::setPrimitiveTopology(PrimitiveTopology topology)
	{
		const D3D11_PRIMITIVE_TOPOLOGY d3dTopology = ToD3D11Topology(topology);
		if (m_tracker.currentTopology != d3dTopology)
		{
			m_context->IASetPrimitiveTopology(d3dTopology);
			m_tracker.currentTopology = d3dTopology;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setInputLayout(const std::shared_ptr<IInputLayout>& layout)
	{
		ID3D11InputLayout* d3dLayout =
			layout ? static_cast<D3D11InputLayout*>(layout.get())->getD3D11Layout() : nullptr;
		if (m_tracker.currentInputLayout != d3dLayout)
		{
			m_context->IASetInputLayout(d3dLayout);
			m_tracker.currentInputLayout = d3dLayout;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setVertexBuffer(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer, uint32_t stride,
		uint32_t offset)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_tracker.currentVBs[slot] != d3dBuffer || m_tracker.currentVBStrides[slot] != stride ||
			m_tracker.currentVBOffsets[slot] != offset)
		{
			UINT d3dStride = stride;
			UINT d3dOffset = offset;
			m_context->IASetVertexBuffers(slot, 1, &d3dBuffer, &d3dStride, &d3dOffset);
			m_tracker.currentVBs[slot] = d3dBuffer;
			m_tracker.currentVBStrides[slot] = stride;
			m_tracker.currentVBOffsets[slot] = offset;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setIndexBuffer(const std::shared_ptr<IGpuBuffer>& buffer, PixelFormat format,
		uint32_t offset)
	{
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		const DXGI_FORMAT dxgiFormat = ToDXGIFormat(format);
		if (m_tracker.currentIB != d3dBuffer || m_tracker.currentIBFormat != dxgiFormat ||
			m_tracker.currentIBOffset != offset)
		{
			m_context->IASetIndexBuffer(d3dBuffer, dxgiFormat, offset);
			m_tracker.currentIB = d3dBuffer;
			m_tracker.currentIBFormat = dxgiFormat;
			m_tracker.currentIBOffset = offset;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setRasterizerState(const std::shared_ptr<IRasterizerState>& state)
	{
		ID3D11RasterizerState* rs = state ? static_cast<D3D11RasterizerState*>(state.get())->getD3D11State() : nullptr;
		if (m_tracker.currentRS != rs)
		{
			m_context->RSSetState(rs);
			m_tracker.currentRS = rs;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setDepthStencilState(const std::shared_ptr<IDepthStencilState>& state, uint32_t stencilRef)
	{
		ID3D11DepthStencilState* dss =
			state ? static_cast<D3D11DepthStencilState*>(state.get())->getD3D11State() : nullptr;
		if (m_tracker.currentDSS != dss || m_tracker.currentStencilRef != stencilRef)
		{
			m_context->OMSetDepthStencilState(dss, stencilRef);
			m_tracker.currentDSS = dss;
			m_tracker.currentStencilRef = stencilRef;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setBlendState(const std::shared_ptr<IBlendState>& state, const float blendFactor[4])
	{
		ID3D11BlendState* bs = state ? static_cast<D3D11BlendState*>(state.get())->getD3D11State() : nullptr;
		float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
		if (blendFactor)
		{
			bf[0] = blendFactor[0];
			bf[1] = blendFactor[1];
			bf[2] = blendFactor[2];
			bf[3] = blendFactor[3];
		}

		if (m_tracker.currentBS != bs || m_tracker.currentBlendFactor[0] != bf[0] ||
			m_tracker.currentBlendFactor[1] != bf[1] || m_tracker.currentBlendFactor[2] != bf[2] ||
			m_tracker.currentBlendFactor[3] != bf[3])
		{
			m_context->OMSetBlendState(bs, bf, 0xFFFFFFFF);
			m_tracker.currentBS = bs;
			m_tracker.currentBlendFactor[0] = bf[0];
			m_tracker.currentBlendFactor[1] = bf[1];
			m_tracker.currentBlendFactor[2] = bf[2];
			m_tracker.currentBlendFactor[3] = bf[3];
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

}
