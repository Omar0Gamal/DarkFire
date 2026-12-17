#include "D3D11RHI.h"
#include "D3D11FormatUtils.h"
#include "Engine/Core/Log/Log.h"

#include <algorithm>

namespace Core::RHI
{
	Result<std::shared_ptr<IVertexShader>, std::string> D3D11RHIDevice::createVertexShader(
		std::span<const uint8_t> bytecode)
	{
		if (!m_device || bytecode.empty())
		{
			return Result<std::shared_ptr<IVertexShader>, std::string>::error("Invalid device or bytecode");
		}

		ComPtr<ID3D11VertexShader> vs;
		const HRESULT hr = m_device->CreateVertexShader(bytecode.data(), bytecode.size(), nullptr, vs.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IVertexShader>, std::string>::error(
				"CreateVertexShader failed with HRESULT " + std::to_string(hr));
		}

		return Result<std::shared_ptr<IVertexShader>, std::string>::ok(
			std::make_shared<D3D11VertexShader>(vs, bytecode));
	}

	Result<std::shared_ptr<IPixelShader>, std::string> D3D11RHIDevice::createPixelShader(
		std::span<const uint8_t> bytecode)
	{
		if (!m_device || bytecode.empty())
		{
			return Result<std::shared_ptr<IPixelShader>, std::string>::error("Invalid device or bytecode");
		}

		ComPtr<ID3D11PixelShader> ps;
		const HRESULT hr = m_device->CreatePixelShader(bytecode.data(), bytecode.size(), nullptr, ps.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IPixelShader>, std::string>::error(
				"CreatePixelShader failed with HRESULT " + std::to_string(hr));
		}

		return Result<std::shared_ptr<IPixelShader>, std::string>::ok(std::make_shared<D3D11PixelShader>(ps, bytecode));
	}

	Result<std::shared_ptr<IHullShader>, std::string> D3D11RHIDevice::createHullShader(
		std::span<const uint8_t> bytecode)
	{
		if (!m_device || bytecode.empty())
		{
			return Result<std::shared_ptr<IHullShader>, std::string>::error("Invalid device or bytecode");
		}

		ComPtr<ID3D11HullShader> hs;
		const HRESULT hr = m_device->CreateHullShader(bytecode.data(), bytecode.size(), nullptr, hs.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IHullShader>, std::string>::error(
				"CreateHullShader failed with HRESULT " + std::to_string(hr));
		}

		return Result<std::shared_ptr<IHullShader>, std::string>::ok(std::make_shared<D3D11HullShader>(hs, bytecode));
	}

	Result<std::shared_ptr<IDomainShader>, std::string> D3D11RHIDevice::createDomainShader(
		std::span<const uint8_t> bytecode)
	{
		if (!m_device || bytecode.empty())
		{
			return Result<std::shared_ptr<IDomainShader>, std::string>::error("Invalid device or bytecode");
		}

		ComPtr<ID3D11DomainShader> ds;
		const HRESULT hr = m_device->CreateDomainShader(bytecode.data(), bytecode.size(), nullptr, ds.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IDomainShader>, std::string>::error(
				"CreateDomainShader failed with HRESULT " + std::to_string(hr));
		}

		return Result<std::shared_ptr<IDomainShader>, std::string>::ok(
			std::make_shared<D3D11DomainShader>(ds, bytecode));
	}

	Result<std::shared_ptr<IComputeShader>, std::string> D3D11RHIDevice::createComputeShader(
		std::span<const uint8_t> bytecode)
	{
		if (!m_device || bytecode.empty())
		{
			return Result<std::shared_ptr<IComputeShader>, std::string>::error("Invalid device or bytecode");
		}

		ComPtr<ID3D11ComputeShader> cs;
		const HRESULT hr = m_device->CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, cs.GetAddressOf());
		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IComputeShader>, std::string>::error(
				"CreateComputeShader failed with HRESULT " + std::to_string(hr));
		}

		return Result<std::shared_ptr<IComputeShader>, std::string>::ok(
			std::make_shared<D3D11ComputeShader>(cs, bytecode));
	}

	Result<std::shared_ptr<IInputLayout>, std::string> D3D11RHIDevice::createInputLayout(
		std::span<const InputElementDesc> elements, std::span<const uint8_t> vsBytecode)
	{
		if (!m_device || elements.empty() || vsBytecode.empty())
		{
			return Result<std::shared_ptr<IInputLayout>, std::string>::error(
				"Invalid parameters for createInputLayout");
		}

		std::vector<D3D11_INPUT_ELEMENT_DESC> d3dElements;
		d3dElements.reserve(elements.size());

		for (const auto& elem : elements)
		{
			D3D11_INPUT_ELEMENT_DESC d{};
			d.SemanticName = elem.semanticName.c_str();
			d.SemanticIndex = elem.semanticIndex;
			d.Format = ToDXGIFormat(elem.format);
			d.InputSlot = elem.inputSlot;
			d.AlignedByteOffset =
				(elem.alignedByteOffset == 0xFFFFFFFF) ? D3D11_APPEND_ALIGNED_ELEMENT : elem.alignedByteOffset;
			d.InputSlotClass = elem.isPerInstance ? D3D11_INPUT_PER_INSTANCE_DATA : D3D11_INPUT_PER_VERTEX_DATA;
			d.InstanceDataStepRate = elem.isPerInstance ? 1 : 0;
			d3dElements.push_back(d);
		}

		ComPtr<ID3D11InputLayout> layout;
		const HRESULT hr = m_device->CreateInputLayout(d3dElements.data(), static_cast<UINT>(d3dElements.size()),
			vsBytecode.data(), vsBytecode.size(), layout.GetAddressOf());

		if (FAILED(hr))
		{
			return Result<std::shared_ptr<IInputLayout>, std::string>::error(
				"CreateInputLayout failed with HRESULT " + std::to_string(hr));
		}

		return Result<std::shared_ptr<IInputLayout>, std::string>::ok(std::make_shared<D3D11InputLayout>(layout));
	}

	std::shared_ptr<IRasterizerState> D3D11RHIDevice::getOrCreateRasterizerState(const RasterizerStateDesc& desc)
	{
		const uint64_t hash = NullRHIDevice::hashRasterizerDesc(desc);
		return m_rasterizerCache.getOrCreate(desc, hash,
			[&]() -> std::shared_ptr<IRasterizerState>
			{
				D3D11_RASTERIZER_DESC rDesc{};
				rDesc.CullMode = ToD3D11CullMode(desc.cullMode);
				rDesc.FillMode = ToD3D11FillMode(desc.fillMode);
				rDesc.FrontCounterClockwise = desc.frontCounterClockwise ? TRUE : FALSE;
				rDesc.DepthBias = desc.depthBias;
				rDesc.SlopeScaledDepthBias = desc.slopeScaledDepthBias;
				rDesc.DepthClipEnable = desc.depthClipEnable ? TRUE : FALSE;
				rDesc.ScissorEnable = desc.scissorEnable ? TRUE : FALSE;

				ComPtr<ID3D11RasterizerState> state;
				m_device->CreateRasterizerState(&rDesc, state.GetAddressOf());
				return std::make_shared<D3D11RasterizerState>(desc, state);
			});
	}

	std::shared_ptr<IDepthStencilState> D3D11RHIDevice::getOrCreateDepthStencilState(const DepthStencilStateDesc& desc)
	{
		const uint64_t hash = NullRHIDevice::hashDepthStencilDesc(desc);
		return m_depthStencilCache.getOrCreate(desc, hash,
			[&]() -> std::shared_ptr<IDepthStencilState>
			{
				D3D11_DEPTH_STENCIL_DESC dDesc{};
				dDesc.DepthEnable = desc.depthEnable ? TRUE : FALSE;
				dDesc.DepthWriteMask = desc.depthWrite ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
				dDesc.DepthFunc = ToD3D11Comparison(desc.depthFunc);
				dDesc.StencilEnable = desc.stencilEnable ? TRUE : FALSE;

				ComPtr<ID3D11DepthStencilState> state;
				m_device->CreateDepthStencilState(&dDesc, state.GetAddressOf());
				return std::make_shared<D3D11DepthStencilState>(desc, state);
			});
	}

	std::shared_ptr<IBlendState> D3D11RHIDevice::getOrCreateBlendState(const BlendStateDesc& desc)
	{
		const uint64_t hash = NullRHIDevice::hashBlendDesc(desc);
		return m_blendCache.getOrCreate(desc, hash,
			[&]() -> std::shared_ptr<IBlendState>
			{
				D3D11_BLEND_DESC bDesc{};
				bDesc.RenderTarget[0].BlendEnable = desc.blendEnable ? TRUE : FALSE;
				bDesc.RenderTarget[0].SrcBlend = ToD3D11BlendFactor(desc.srcBlend);
				bDesc.RenderTarget[0].DestBlend = ToD3D11BlendFactor(desc.destBlend);
				bDesc.RenderTarget[0].BlendOp = ToD3D11BlendOp(desc.blendOp);
				bDesc.RenderTarget[0].SrcBlendAlpha = ToD3D11BlendFactor(desc.srcBlendAlpha);
				bDesc.RenderTarget[0].DestBlendAlpha = ToD3D11BlendFactor(desc.destBlendAlpha);
				bDesc.RenderTarget[0].BlendOpAlpha = ToD3D11BlendOp(desc.blendOpAlpha);
				bDesc.RenderTarget[0].RenderTargetWriteMask = desc.renderTargetWriteMask;

				ComPtr<ID3D11BlendState> state;
				m_device->CreateBlendState(&bDesc, state.GetAddressOf());
				return std::make_shared<D3D11BlendState>(desc, state);
			});
	}

	std::shared_ptr<ISamplerState> D3D11RHIDevice::getOrCreateSamplerState(const SamplerStateDesc& desc)
	{
		const uint64_t hash = NullRHIDevice::hashSamplerDesc(desc);
		return m_samplerCache.getOrCreate(desc, hash,
			[&]() -> std::shared_ptr<ISamplerState>
			{
				D3D11_SAMPLER_DESC sDesc{};
				bool isComparison = (desc.comparisonFunc != ComparisonFunc::Never);
				sDesc.Filter = ToD3D11Filter(desc.filter, isComparison);
				sDesc.AddressU = ToD3D11Address(desc.addressU);
				sDesc.AddressV = ToD3D11Address(desc.addressV);
				sDesc.AddressW = ToD3D11Address(desc.addressW);
				sDesc.ComparisonFunc = ToD3D11Comparison(desc.comparisonFunc);
				sDesc.MinLOD = desc.minLOD;
				sDesc.MaxLOD = desc.maxLOD;
				sDesc.BorderColor[0] = desc.borderColor[0];
				sDesc.BorderColor[1] = desc.borderColor[1];
				sDesc.BorderColor[2] = desc.borderColor[2];
				sDesc.BorderColor[3] = desc.borderColor[3];
				sDesc.MaxAnisotropy = std::clamp(desc.maxAnisotropy, 1u, 16u);

				ComPtr<ID3D11SamplerState> state;
				m_device->CreateSamplerState(&sDesc, state.GetAddressOf());
				return std::make_shared<D3D11SamplerState>(desc, state);
			});
	}
}
