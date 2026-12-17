#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/RHI/RHIDefines.h"

#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <cstdint>

namespace Core::RHI
{
	class D3D11Buffer;
	class D3D11Texture;
	using D3D11GpuBuffer = D3D11Buffer;
	using D3D11GpuTexture = D3D11Texture;

	// Format conversions
	DXGI_FORMAT toDXGIFormat(PixelFormat format) noexcept;
	inline DXGI_FORMAT toDxgiFormat(PixelFormat format) noexcept
	{
		return toDXGIFormat(format);
	}

	DXGI_FORMAT toTypicalTypeless(PixelFormat format) noexcept;
	DXGI_FORMAT toDepthSRVFormat(PixelFormat format) noexcept;
	DXGI_FORMAT toDSVFormat(PixelFormat format) noexcept;
	uint32_t getFormatBytesPerPixel(PixelFormat format) noexcept;
	inline uint32_t getBytesPerPixel(PixelFormat format) noexcept
	{
		return getFormatBytesPerPixel(format);
	}

	// Usage and Bind flags
	D3D11_USAGE toD3D11Usage(BufferUsage usage) noexcept;
	inline D3D11_USAGE toDxgiUsage(BufferUsage usage) noexcept
	{
		return toD3D11Usage(usage);
	}

	UINT toD3D11BindFlags(BufferBindFlags flags) noexcept;
	inline UINT toDxgiBindFlags(BufferBindFlags flags) noexcept
	{
		return toD3D11BindFlags(flags);
	}

	// Topology
	D3D11_PRIMITIVE_TOPOLOGY toD3D11Topology(PrimitiveTopology topo) noexcept;
	inline D3D11_PRIMITIVE_TOPOLOGY toDxgiTopology(PrimitiveTopology topo) noexcept
	{
		return toD3D11Topology(topo);
	}

	// Pipeline states
	D3D11_CULL_MODE toD3D11CullMode(CullMode mode) noexcept;
	inline D3D11_CULL_MODE toDxgiCullMode(CullMode mode) noexcept
	{
		return toD3D11CullMode(mode);
	}

	D3D11_FILL_MODE toD3D11FillMode(FillMode mode) noexcept;
	inline D3D11_FILL_MODE toDxgiFillMode(FillMode mode) noexcept
	{
		return toD3D11FillMode(mode);
	}

	D3D11_COMPARISON_FUNC toD3D11Comparison(ComparisonFunc func) noexcept;
	inline D3D11_COMPARISON_FUNC toDxgiComparison(ComparisonFunc func) noexcept
	{
		return toD3D11Comparison(func);
	}

	D3D11_BLEND toD3D11BlendFactor(BlendFactor factor) noexcept;
	inline D3D11_BLEND toDxgiBlendFactor(BlendFactor factor) noexcept
	{
		return toD3D11BlendFactor(factor);
	}

	D3D11_BLEND_OP toD3D11BlendOp(BlendOp op) noexcept;
	inline D3D11_BLEND_OP toDxgiBlendOp(BlendOp op) noexcept
	{
		return toD3D11BlendOp(op);
	}

	D3D11_FILTER toD3D11Filter(FilterMode filter, bool isComparison = false) noexcept;
	inline D3D11_FILTER toDxgiFilter(FilterMode filter, bool isComparison = false) noexcept
	{
		return toD3D11Filter(filter, isComparison);
	}

	D3D11_TEXTURE_ADDRESS_MODE toD3D11Address(AddressMode mode) noexcept;
	inline D3D11_TEXTURE_ADDRESS_MODE toDxgiAddress(AddressMode mode) noexcept
	{
		return toD3D11Address(mode);
	}
}
