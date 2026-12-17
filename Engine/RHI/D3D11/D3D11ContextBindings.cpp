#include "D3D11RHI.h"
#include "D3D11FormatUtils.h"
#include "Engine/Core/Log/Log.h"

#include <algorithm>

namespace Core::RHI
{
	void D3D11DeviceContext::setVertexShader(const std::shared_ptr<IVertexShader>& vs)
	{
		ID3D11VertexShader* d3dVS = vs ? static_cast<D3D11VertexShader*>(vs.get())->getD3D11VS() : nullptr;
		if (m_tracker.currentVS != d3dVS)
		{
			m_context->VSSetShader(d3dVS, nullptr, 0);
			m_tracker.currentVS = d3dVS;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setPixelShader(const std::shared_ptr<IPixelShader>& ps)
	{
		ID3D11PixelShader* d3dPS = ps ? static_cast<D3D11PixelShader*>(ps.get())->getD3D11PS() : nullptr;
		if (m_tracker.currentPS != d3dPS)
		{
			m_context->PSSetShader(d3dPS, nullptr, 0);
			m_tracker.currentPS = d3dPS;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setHullShader(const std::shared_ptr<IHullShader>& hs)
	{
		ID3D11HullShader* d3dHS = hs ? static_cast<D3D11HullShader*>(hs.get())->getD3D11HS() : nullptr;
		if (m_tracker.currentHS != d3dHS)
		{
			m_context->HSSetShader(d3dHS, nullptr, 0);
			m_tracker.currentHS = d3dHS;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setDomainShader(const std::shared_ptr<IDomainShader>& ds)
	{
		ID3D11DomainShader* d3dDS = ds ? static_cast<D3D11DomainShader*>(ds.get())->getD3D11DS() : nullptr;
		if (m_tracker.currentDS != d3dDS)
		{
			m_context->DSSetShader(d3dDS, nullptr, 0);
			m_tracker.currentDS = d3dDS;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setComputeShader(IComputeShader* shader)
	{
		ID3D11ComputeShader* d3dCS = shader ? static_cast<ID3D11ComputeShader*>(shader->getNativeHandle()) : nullptr;
		if (m_tracker.currentCS != d3dCS)
		{
			m_context->CSSetShader(d3dCS, nullptr, 0);
			m_tracker.currentCS = d3dCS;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setConstantBufferVS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_tracker.currentVSConstantBuffers[slot] != d3dBuffer)
		{
			m_context->VSSetConstantBuffers(slot, 1, &d3dBuffer);
			m_tracker.currentVSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setConstantBufferPS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_tracker.currentPSConstantBuffers[slot] != d3dBuffer)
		{
			m_context->PSSetConstantBuffers(slot, 1, &d3dBuffer);
			m_tracker.currentPSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setConstantBufferHS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_tracker.currentHSConstantBuffers[slot] != d3dBuffer)
		{
			m_context->HSSetConstantBuffers(slot, 1, &d3dBuffer);
			m_tracker.currentHSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setConstantBufferDS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_tracker.currentDSConstantBuffers[slot] != d3dBuffer)
		{
			m_context->DSSetConstantBuffers(slot, 1, &d3dBuffer);
			m_tracker.currentDSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setConstantBufferCS(uint32_t slot, IGpuBuffer* buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer)->getD3D11Buffer() : nullptr;
		if (m_tracker.currentCSConstantBuffers[slot] != d3dBuffer)
		{
			m_context->CSSetConstantBuffers(slot, 1, &d3dBuffer);
			m_tracker.currentCSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setConstantBufferSubrangeVS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer,
		uint32_t firstConstant16, uint32_t numConstants16)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_context1 && numConstants16 > 0)
		{
			UINT first = firstConstant16;
			UINT count = numConstants16;
			m_context1->VSSetConstantBuffers1(slot, 1, &d3dBuffer, &first, &count);
			m_tracker.currentVSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			setConstantBufferVS(slot, buffer);
		}
	}

	void D3D11DeviceContext::setConstantBufferSubrangePS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer,
		uint32_t firstConstant16, uint32_t numConstants16)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_context1 && numConstants16 > 0)
		{
			UINT first = firstConstant16;
			UINT count = numConstants16;
			m_context1->PSSetConstantBuffers1(slot, 1, &d3dBuffer, &first, &count);
			m_tracker.currentPSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			setConstantBufferPS(slot, buffer);
		}
	}

	void D3D11DeviceContext::setConstantBufferSubrangeDS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer,
		uint32_t firstConstant16, uint32_t numConstants16)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_context1 && numConstants16 > 0)
		{
			UINT first = firstConstant16;
			UINT count = numConstants16;
			m_context1->DSSetConstantBuffers1(slot, 1, &d3dBuffer, &first, &count);
			m_stats.stateChanges++;
		}
		else
		{
			setConstantBufferDS(slot, buffer);
		}
	}

	void D3D11DeviceContext::setConstantBufferSubrangeCS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer,
		uint32_t firstConstant16, uint32_t numConstants16)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11Buffer* d3dBuffer = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer() : nullptr;
		if (m_context1 && numConstants16 > 0)
		{
			UINT first = firstConstant16;
			UINT count = numConstants16;
			m_context1->CSSetConstantBuffers1(slot, 1, &d3dBuffer, &first, &count);
			m_tracker.currentCSConstantBuffers[slot] = d3dBuffer;
			m_stats.stateChanges++;
		}
		else
		{
			setConstantBufferCS(slot, buffer);
		}
	}

	void D3D11DeviceContext::setShaderResourceVS(uint32_t slot, const std::shared_ptr<IGpuTexture>& texture)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11ShaderResourceView* srv = texture ? static_cast<D3D11Texture*>(texture.get())->getD3D11SRV() : nullptr;
		if (m_tracker.currentVSSRVs[slot] != srv)
		{
			m_context->VSSetShaderResources(slot, 1, &srv);
			m_tracker.currentVSSRVs[slot] = srv;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setShaderResourceBufferVS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11ShaderResourceView* srv = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11SRV() : nullptr;
		if (m_tracker.currentVSSRVs[slot] != srv)
		{
			m_context->VSSetShaderResources(slot, 1, &srv);
			m_tracker.currentVSSRVs[slot] = srv;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setShaderResourcePS(uint32_t slot, const std::shared_ptr<IGpuTexture>& texture)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11ShaderResourceView* srv = texture ? static_cast<D3D11Texture*>(texture.get())->getD3D11SRV() : nullptr;
		if (m_tracker.currentPSSRVs[slot] != srv)
		{
			m_context->PSSetShaderResources(slot, 1, &srv);
			m_tracker.currentPSSRVs[slot] = srv;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setShaderResourceBufferPS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11ShaderResourceView* srv = buffer ? static_cast<D3D11Buffer*>(buffer.get())->getD3D11SRV() : nullptr;
		if (m_tracker.currentPSSRVs[slot] != srv)
		{
			m_context->PSSetShaderResources(slot, 1, &srv);
			m_tracker.currentPSSRVs[slot] = srv;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setShaderResourceDS(uint32_t slot, const std::shared_ptr<IGpuTexture>& texture)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11ShaderResourceView* srv = texture ? static_cast<D3D11Texture*>(texture.get())->getD3D11SRV() : nullptr;
		if (m_tracker.currentDSSRVs[slot] != srv)
		{
			m_context->DSSetShaderResources(slot, 1, &srv);
			m_tracker.currentDSSRVs[slot] = srv;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setShaderResourceCS(uint32_t slot, IGpuTexture* texture)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11ShaderResourceView* srv = texture ? static_cast<D3D11Texture*>(texture)->getD3D11SRV() : nullptr;
		if (m_tracker.currentCSSRVs[slot] != srv)
		{
			m_context->CSSetShaderResources(slot, 1, &srv);
			m_tracker.currentCSSRVs[slot] = srv;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setShaderResourceBufferCS(uint32_t slot, IGpuBuffer* buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11ShaderResourceView* srv = buffer ? static_cast<D3D11Buffer*>(buffer)->getD3D11SRV() : nullptr;
		if (m_tracker.currentCSSRVs[slot] != srv)
		{
			m_context->CSSetShaderResources(slot, 1, &srv);
			m_tracker.currentCSSRVs[slot] = srv;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setShaderResourceBufferCS(uint32_t slot, const std::shared_ptr<IGpuBuffer>& buffer)
	{
		setShaderResourceBufferCS(slot, buffer.get());
	}

	void D3D11DeviceContext::setUnorderedAccessViewCS(uint32_t slot, IGpuTexture* texture, uint32_t mipSlice)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11UnorderedAccessView* uav = texture ? static_cast<D3D11Texture*>(texture)->getD3D11UAV(mipSlice) : nullptr;
		UINT initCount = 0xFFFFFFFF;
		m_context->CSSetUnorderedAccessViews(slot, 1, &uav, &initCount);
		m_tracker.currentCSUAVs[slot] = uav;
		m_stats.stateChanges++;
	}

	void D3D11DeviceContext::setUnorderedAccessViewCS(uint32_t slot, ID3D11UnorderedAccessView* uav,
		uint32_t initialCount)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		UINT initCount = initialCount;
		m_context->CSSetUnorderedAccessViews(slot, 1, &uav, &initCount);
		m_tracker.currentCSUAVs[slot] = uav;
		m_stats.stateChanges++;
	}

	void D3D11DeviceContext::setUnorderedAccessBufferCS(uint32_t slot, IGpuBuffer* buffer)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11UnorderedAccessView* uav = buffer ? static_cast<D3D11Buffer*>(buffer)->getD3D11UAV() : nullptr;
		UINT initCount = 0xFFFFFFFF;
		m_context->CSSetUnorderedAccessViews(slot, 1, &uav, &initCount);
		m_tracker.currentCSUAVs[slot] = uav;
		m_stats.stateChanges++;
	}

	void D3D11DeviceContext::setSamplerVS(uint32_t slot, const std::shared_ptr<ISamplerState>& sampler)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11SamplerState* s = sampler ? static_cast<D3D11SamplerState*>(sampler.get())->getD3D11State() : nullptr;
		if (m_tracker.currentVSSamplers[slot] != s)
		{
			m_context->VSSetSamplers(slot, 1, &s);
			m_tracker.currentVSSamplers[slot] = s;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setSamplerPS(uint32_t slot, const std::shared_ptr<ISamplerState>& sampler)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11SamplerState* s = sampler ? static_cast<D3D11SamplerState*>(sampler.get())->getD3D11State() : nullptr;
		if (m_tracker.currentPSSamplers[slot] != s)
		{
			m_context->PSSetSamplers(slot, 1, &s);
			m_tracker.currentPSSamplers[slot] = s;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setSamplerDS(uint32_t slot, const std::shared_ptr<ISamplerState>& sampler)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11SamplerState* s = sampler ? static_cast<D3D11SamplerState*>(sampler.get())->getD3D11State() : nullptr;
		if (m_tracker.currentDSSamplers[slot] != s)
		{
			m_context->DSSetSamplers(slot, 1, &s);
			m_tracker.currentDSSamplers[slot] = s;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

	void D3D11DeviceContext::setSamplerCS(uint32_t slot, IGpuSampler* sampler)
	{
		if (slot >= D3D11StateTracker::MAX_SLOTS) return;
		ID3D11SamplerState* s = sampler ? static_cast<D3D11SamplerState*>(sampler)->getD3D11State() : nullptr;
		if (m_tracker.currentCSSamplers[slot] != s)
		{
			m_context->CSSetSamplers(slot, 1, &s);
			m_tracker.currentCSSamplers[slot] = s;
			m_stats.stateChanges++;
		}
		else
		{
			m_stats.redundantBindsSkipped++;
		}
	}

}
