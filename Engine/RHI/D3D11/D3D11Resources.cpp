#include "D3D11RHI.h"
#include "D3D11FormatUtils.h"
#include "Engine/Core/Log/Log.h"

#include <algorithm>

namespace df::rhi
{
	Result<std::shared_ptr<IGpuBuffer>, std::string> D3D11RHIDevice::createBuffer(const GpuBufferDesc& desc,
		const void* initialData)
	{
		if (!m_device)
		{
			return Result<std::shared_ptr<IGpuBuffer>, std::string>::error("D3D11 Device not initialized");
		}

		D3D11_BUFFER_DESC bDesc{};
		bDesc.ByteWidth = static_cast<UINT>(desc.size);
		bDesc.Usage = toD3D11Usage(desc.usage);
		bDesc.BindFlags = toD3D11BindFlags(desc.bindFlags);
		bDesc.CPUAccessFlags = (desc.usage == BufferUsage::Dynamic) ? D3D11_CPU_ACCESS_WRITE : 0;
		bDesc.StructureByteStride = static_cast<UINT>(desc.structureByteStride);
		if (desc.structureByteStride > 0)
		{
			bDesc.MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			bDesc.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
		}
		if (hasFlag(desc.bindFlags, BufferBindFlags::UnorderedAccess))
		{
			bDesc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
		}
		if (hasFlag(desc.bindFlags, BufferBindFlags::IndirectDrawArgs))
		{
			bDesc.MiscFlags |= D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
		}

		D3D11_SUBRESOURCE_DATA subData{};
		subData.pSysMem = initialData;

		ComPtr<ID3D11Buffer> buffer;
		const HRESULT hr = m_device->CreateBuffer(&bDesc, initialData ? &subData : nullptr, buffer.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IGpuBuffer>, std::string>::error(
				"CreateBuffer failed with HRESULT " + std::to_string(hr));
		}

		ComPtr<ID3D11ShaderResourceView> srv;
		if ((bDesc.BindFlags & D3D11_BIND_SHADER_RESOURCE) && desc.structureByteStride > 0)
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			srvDesc.Format = DXGI_FORMAT_UNKNOWN;
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
			srvDesc.Buffer.FirstElement = 0;
			srvDesc.Buffer.NumElements = static_cast<UINT>(desc.size / desc.structureByteStride);
			const HRESULT srvHr = m_device->CreateShaderResourceView(buffer.Get(), &srvDesc, srv.GetAddressOf());
			if (FAILED(srvHr))
			{
				DF_LOG_ERROR("RHI", "Failed to create SRV for structured buffer: HRESULT 0x{:08X}", srvHr);
			}
		}

		ComPtr<ID3D11UnorderedAccessView> uav;
		if (hasFlag(desc.bindFlags, BufferBindFlags::UnorderedAccess))
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
			uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
			uavDesc.Buffer.FirstElement = 0;
			if (desc.structureByteStride > 0)
			{
				uavDesc.Format = DXGI_FORMAT_UNKNOWN;
				uavDesc.Buffer.NumElements = static_cast<UINT>(desc.size / desc.structureByteStride);
				uavDesc.Buffer.Flags = 0;
			}
			else
			{
				uavDesc.Format = DXGI_FORMAT_R32_UINT;
				uavDesc.Buffer.NumElements = static_cast<UINT>(desc.size / sizeof(uint32_t));
				uavDesc.Buffer.Flags = 0;
			}
			const HRESULT uavHr = m_device->CreateUnorderedAccessView(buffer.Get(), &uavDesc, uav.GetAddressOf());
			if (FAILED(uavHr))
			{
				DF_LOG_ERROR("RHI", "Failed to create UAV for buffer: HRESULT 0x{:08X}", uavHr);
			}
		}

		return Result<std::shared_ptr<IGpuBuffer>, std::string>::ok(
			std::make_shared<D3D11Buffer>(desc, buffer, srv, uav));
	}

	Result<std::shared_ptr<IGpuTexture>, std::string> D3D11RHIDevice::createTexture(const GpuTextureDesc& desc,
		const void* initialData)
	{
		if (initialData)
		{
			SubresourceData sub{};
			sub.data = initialData;
			sub.rowPitch = desc.width * getFormatBytesPerPixel(desc.format);
			sub.slicePitch = sub.rowPitch * desc.height;
			return createTextureSubresources(desc, std::span<const SubresourceData>(&sub, 1));
		}
		return createTextureSubresources(desc, {});
	}

	namespace
	{
		std::vector<D3D11_SUBRESOURCE_DATA> toD3DSubresources(std::span<const SubresourceData> subresources)
		{
			std::vector<D3D11_SUBRESOURCE_DATA> d3dSub(subresources.size());
			for (size_t i = 0; i < subresources.size(); ++i)
			{
				d3dSub[i].pSysMem = subresources[i].data;
				d3dSub[i].SysMemPitch = subresources[i].rowPitch;
				d3dSub[i].SysMemSlicePitch = subresources[i].slicePitch;
			}
			return d3dSub;
		}

		// Depth textures are created typeless so they can have both a depth view and a shader-resource view.
		D3D11_TEXTURE2D_DESC texture2DDesc(const GpuTextureDesc& desc)
		{
			D3D11_TEXTURE2D_DESC tDesc{};
			tDesc.Width = desc.width;
			tDesc.Height = desc.height;
			tDesc.MipLevels = desc.mipLevels;
			tDesc.ArraySize = desc.arraySize;
			tDesc.SampleDesc.Count = desc.sampleCount;
			tDesc.SampleDesc.Quality = 0;
			tDesc.Usage = toD3D11Usage(desc.usage);
			tDesc.BindFlags = toD3D11BindFlags(desc.bindFlags);
			if (hasFlag(desc.bindFlags, BufferBindFlags::UnorderedAccess))
			{
				tDesc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
			}
			if (desc.usage == BufferUsage::Dynamic)
			{
				tDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			}
			else if (desc.usage == BufferUsage::Staging)
			{
				tDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
			}
			else
			{
				tDesc.CPUAccessFlags = 0;
			}
			if (desc.bindFlags & BufferBindFlags::DepthStencil)
			{
				tDesc.Format = toTypicalTypeless(desc.format);
			}
			else
			{
				tDesc.Format = toDXGIFormat(desc.format);
			}
			return tDesc;
		}
	}

	Result<std::shared_ptr<IGpuTexture>, std::string> D3D11RHIDevice::createTextureSubresources(
		const GpuTextureDesc& desc, std::span<const SubresourceData> subresources)
	{
		if (!m_device)
		{
			return Result<std::shared_ptr<IGpuTexture>, std::string>::error("D3D11 Device not initialized");
		}

		if (desc.depth > 1)
		{
			return createTexture3DWithViews(desc, subresources);
		}

		const D3D11_TEXTURE2D_DESC tDesc = texture2DDesc(desc);
		const bool isDepth = (desc.bindFlags & BufferBindFlags::DepthStencil);

		const std::vector<D3D11_SUBRESOURCE_DATA> d3dSub = toD3DSubresources(subresources);

		ComPtr<ID3D11Texture2D> texture;
		const HRESULT hr =
			m_device->CreateTexture2D(&tDesc, d3dSub.empty() ? nullptr : d3dSub.data(), texture.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IGpuTexture>, std::string>::error(
				"CreateTexture2D failed with HRESULT " + std::to_string(hr));
		}

		ComPtr<ID3D11ShaderResourceView> srv;
		if (desc.bindFlags & BufferBindFlags::ShaderResource)
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			srvDesc.Texture2D.MostDetailedMip = 0;
			srvDesc.Texture2D.MipLevels = (desc.mipLevels > 0) ? desc.mipLevels : static_cast<UINT>(-1);
			srvDesc.Format = isDepth ? toDepthSRVFormat(desc.format) : toDXGIFormat(desc.format);

			m_device->CreateShaderResourceView(texture.Get(), &srvDesc, srv.GetAddressOf());
		}

		ComPtr<ID3D11RenderTargetView> rtv;
		if (desc.bindFlags & BufferBindFlags::RenderTarget)
		{
			D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
			rtvDesc.Format = toDXGIFormat(desc.format);
			rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
			m_device->CreateRenderTargetView(texture.Get(), &rtvDesc, rtv.GetAddressOf());
		}

		ComPtr<ID3D11DepthStencilView> dsv;
		if (isDepth)
		{
			D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
			dsvDesc.Format = toDSVFormat(desc.format);
			dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
			m_device->CreateDepthStencilView(texture.Get(), &dsvDesc, dsv.GetAddressOf());
		}

		std::vector<ComPtr<ID3D11UnorderedAccessView>> mipUAVs;
		if (hasFlag(desc.bindFlags, BufferBindFlags::UnorderedAccess))
		{
			mipUAVs = createMipUAVs(texture.Get(), desc);
		}
		ComPtr<ID3D11UnorderedAccessView> uav = mipUAVs.empty() ? nullptr : mipUAVs[0];

		return Result<std::shared_ptr<IGpuTexture>, std::string>::ok(
			std::make_shared<D3D11Texture>(desc, texture, srv, rtv, dsv, uav, std::move(mipUAVs)));
	}

	Result<std::shared_ptr<IGpuTexture>, std::string> D3D11RHIDevice::createTexture3DWithViews(
		const GpuTextureDesc& desc, std::span<const SubresourceData> subresources)
	{
		D3D11_TEXTURE3D_DESC t3Desc{};
		t3Desc.Width = desc.width;
		t3Desc.Height = desc.height;
		t3Desc.Depth = desc.depth;
		t3Desc.MipLevels = desc.mipLevels;
		t3Desc.Format = toDXGIFormat(desc.format);
		t3Desc.Usage = toD3D11Usage(desc.usage);
		t3Desc.BindFlags = toD3D11BindFlags(desc.bindFlags);
		t3Desc.CPUAccessFlags = (desc.usage == BufferUsage::Dynamic) ? D3D11_CPU_ACCESS_WRITE : 0;

		const std::vector<D3D11_SUBRESOURCE_DATA> d3dSub = toD3DSubresources(subresources);

		ComPtr<ID3D11Texture3D> texture3D;
		const HRESULT hr =
			m_device->CreateTexture3D(&t3Desc, d3dSub.empty() ? nullptr : d3dSub.data(), texture3D.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IGpuTexture>, std::string>::error(
				"CreateTexture3D failed with HRESULT " + std::to_string(hr));
		}

		ComPtr<ID3D11ShaderResourceView> srv;
		if (desc.bindFlags & BufferBindFlags::ShaderResource)
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			srvDesc.Format = toDXGIFormat(desc.format);
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
			srvDesc.Texture3D.MostDetailedMip = 0;
			srvDesc.Texture3D.MipLevels = (desc.mipLevels > 0) ? desc.mipLevels : static_cast<UINT>(-1);
			m_device->CreateShaderResourceView(texture3D.Get(), &srvDesc, srv.GetAddressOf());
		}

		ComPtr<ID3D11UnorderedAccessView> uav;
		if (hasFlag(desc.bindFlags, BufferBindFlags::UnorderedAccess))
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
			uavDesc.Format = toDXGIFormat(desc.format);
			uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE3D;
			uavDesc.Texture3D.MipSlice = 0;
			uavDesc.Texture3D.FirstWSlice = 0;
			uavDesc.Texture3D.WSize = desc.depth;
			m_device->CreateUnorderedAccessView(texture3D.Get(), &uavDesc, uav.GetAddressOf());
		}

		return Result<std::shared_ptr<IGpuTexture>, std::string>::ok(
			std::make_shared<D3D11Texture>(desc, texture3D, srv, nullptr, nullptr, uav));
	}

	// One UAV per mip; a mip whose view fails is logged and left empty.
	std::vector<ComPtr<ID3D11UnorderedAccessView>> D3D11RHIDevice::createMipUAVs(ID3D11Texture2D* texture,
		const GpuTextureDesc& desc)
	{
		std::vector<ComPtr<ID3D11UnorderedAccessView>> mipUAVs;
		const uint32_t numMips = (desc.mipLevels > 0) ? desc.mipLevels : 1;
		mipUAVs.resize(numMips);
		for (uint32_t mip = 0; mip < numMips; ++mip)
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
			uavDesc.Format = toDXGIFormat(desc.format);
			uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
			uavDesc.Texture2D.MipSlice = mip;
			const HRESULT uavHr = m_device->CreateUnorderedAccessView(texture, &uavDesc, mipUAVs[mip].GetAddressOf());
			if (FAILED(uavHr))
			{
				DF_LOG_ERROR("RHI", "Failed to create UAV for texture mip {}: HRESULT 0x{:08X}", mip, uavHr);
			}
		}
		return mipUAVs;
	}
}
