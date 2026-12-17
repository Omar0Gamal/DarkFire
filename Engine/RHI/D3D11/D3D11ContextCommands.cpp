#include "D3D11RHI.h"
#include "D3D11FormatUtils.h"
#include "Engine/Core/Log/Log.h"

#include <algorithm>

namespace Core::RHI
{
	void D3D11DeviceContext::draw(uint32_t vertexCount, uint32_t startVertexLocation)
	{
		m_context->Draw(vertexCount, startVertexLocation);
	}

	void D3D11DeviceContext::drawIndexed(uint32_t indexCount, uint32_t startIndexLocation, int32_t baseVertexLocation)
	{
		m_context->DrawIndexed(indexCount, startIndexLocation, baseVertexLocation);
	}

	void D3D11DeviceContext::drawIndexedInstanced(uint32_t indexCountPerInstance, uint32_t instanceCount,
		uint32_t startIndexLocation, int32_t baseVertexLocation, uint32_t startInstanceLocation)
	{
		m_context->DrawIndexedInstanced(indexCountPerInstance, instanceCount, startIndexLocation, baseVertexLocation,
			startInstanceLocation);
	}

	void D3D11DeviceContext::drawIndexedInstancedIndirect(const std::shared_ptr<IGpuBuffer>& argumentBuffer,
		uint32_t offsetBytes)
	{
		if (!argumentBuffer) return;
		auto* nativeBuf = static_cast<D3D11Buffer*>(argumentBuffer.get())->getD3D11Buffer();
		if (nativeBuf)
		{
			m_context->DrawIndexedInstancedIndirect(nativeBuf, offsetBytes);
		}
	}

	void D3D11DeviceContext::dispatch(uint32_t threadGroupCountX, uint32_t threadGroupCountY,
		uint32_t threadGroupCountZ)
	{
		m_context->Dispatch(threadGroupCountX, threadGroupCountY, threadGroupCountZ);
	}

	Result<void*, std::string> D3D11DeviceContext::map(const std::shared_ptr<IGpuBuffer>& buffer, bool discard)
	{
		if (!buffer)
		{
			return Result<void*, std::string>::error("Null buffer in D3D11DeviceContext::map");
		}
		auto* d3dBuf = static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer();
		D3D11_MAPPED_SUBRESOURCE mapped{};
		const D3D11_MAP mapType = discard ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE;
		HRESULT hr = m_context->Map(d3dBuf, 0, mapType, 0, &mapped);
		if (FAILED(hr) && !discard)
		{
			// Fallback to WRITE_DISCARD if NO_OVERWRITE is rejected (e.g. constant buffers)
			hr = m_context->Map(d3dBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
		}
		if (FAILED(hr))
		{
			return Result<void*, std::string>::error("D3D11 Map failed with HRESULT " + std::to_string(hr));
		}
		return Result<void*, std::string>::ok(mapped.pData);
	}

	void D3D11DeviceContext::unmap(const std::shared_ptr<IGpuBuffer>& buffer)
	{
		if (buffer)
		{
			auto* d3dBuf = static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer();
			m_context->Unmap(d3dBuf, 0);
		}
	}

	void D3D11DeviceContext::updateSubresource(const std::shared_ptr<IGpuBuffer>& buffer, const void* data, size_t size)
	{
		if (buffer && data)
		{
			auto* d3dBuf = static_cast<D3D11Buffer*>(buffer.get())->getD3D11Buffer();
			const auto& desc = buffer->getDesc();
			const bool isCB = (desc.bindFlags & BufferBindFlags::ConstantBuffer);
			if (!isCB && size > 0 && size < desc.size)
			{
				D3D11_BOX box{};
				box.left = 0;
				box.right = static_cast<UINT>(size);
				box.top = 0;
				box.bottom = 1;
				box.front = 0;
				box.back = 1;
				m_context->UpdateSubresource(d3dBuf, 0, &box, data, 0, 0);
			}
			else
			{
				m_context->UpdateSubresource(d3dBuf, 0, nullptr, data, 0, 0);
			}
		}
	}
}
