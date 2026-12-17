#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/RHI/IRHI.h"
#include "Engine/RHI/D3D11/D3D11FormatUtils.h"

#include <d3d11_1.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include <vector>

// D3D11 implementations of the RHI resource, shader and pipeline-state interfaces.
namespace Core::RHI
{
	using Microsoft::WRL::ComPtr;

	class D3D11Buffer : public IGpuBuffer
	{
	public:
		D3D11Buffer(const GpuBufferDesc& desc, ComPtr<ID3D11Buffer> buffer, ComPtr<ID3D11ShaderResourceView> srv = nullptr);
		D3D11Buffer(const GpuBufferDesc& desc, ComPtr<ID3D11Buffer> buffer, ComPtr<ID3D11ShaderResourceView> srv, ComPtr<ID3D11UnorderedAccessView> uav)
			: m_desc(desc), m_buffer(std::move(buffer)), m_srv(std::move(srv)), m_uav(std::move(uav)) {}
		~D3D11Buffer() override;

		void* getNativeHandle() const override { return m_buffer.Get(); }
		const GpuBufferDesc& getDesc() const override { return m_desc; }
		ID3D11Buffer* getD3D11Buffer() const noexcept { return m_buffer.Get(); }
		void* getShaderResourceView() const override { return m_srv.Get(); }
		ID3D11ShaderResourceView* getD3D11SRV() const noexcept { return m_srv.Get(); }
		void* getUnorderedAccessView() const override { return m_uav.Get(); }
		ID3D11UnorderedAccessView* getD3D11UAV() const noexcept { return m_uav.Get(); }

	private:
		GpuBufferDesc m_desc;
		ComPtr<ID3D11Buffer> m_buffer;
		ComPtr<ID3D11ShaderResourceView> m_srv;
		ComPtr<ID3D11UnorderedAccessView> m_uav;
	};

	using D3D11GpuBuffer = D3D11Buffer;

	class D3D11Texture : public IGpuTexture
	{
	public:
		D3D11Texture(
			const GpuTextureDesc& desc,
			ComPtr<ID3D11Resource> resource,
			ComPtr<ID3D11ShaderResourceView> srv,
			ComPtr<ID3D11RenderTargetView> rtv,
			ComPtr<ID3D11DepthStencilView> dsv);
		D3D11Texture(
			const GpuTextureDesc& desc,
			ComPtr<ID3D11Resource> resource,
			ComPtr<ID3D11ShaderResourceView> srv,
			ComPtr<ID3D11RenderTargetView> rtv,
			ComPtr<ID3D11DepthStencilView> dsv,
			ComPtr<ID3D11UnorderedAccessView> uav,
			std::vector<ComPtr<ID3D11UnorderedAccessView>> mipUAVs = {})
			: m_desc(desc)
			, m_resource(std::move(resource))
			, m_srv(std::move(srv))
			, m_rtv(std::move(rtv))
			, m_dsv(std::move(dsv))
			, m_uav(std::move(uav))
			, m_mipUAVs(std::move(mipUAVs)) {}
		~D3D11Texture() override;

		void* getNativeHandle() const override { return m_resource.Get(); }
		const GpuTextureDesc& getDesc() const override { return m_desc; }
		void* getShaderResourceView() const override { return m_srv.Get(); }
		void* getRenderTargetView() const override { return m_rtv.Get(); }
		void* getDepthStencilView() const override { return m_dsv.Get(); }
		void* getUnorderedAccessView() const override { return m_uav.Get(); }

		ID3D11ShaderResourceView* getD3D11SRV() const noexcept { return m_srv.Get(); }
		ID3D11RenderTargetView* getD3D11RTV() const noexcept { return m_rtv.Get(); }
		ID3D11DepthStencilView* getD3D11DSV() const noexcept { return m_dsv.Get(); }
		ID3D11UnorderedAccessView* getD3D11UAV(uint32_t mipSlice = 0) const noexcept
		{
			if (mipSlice == 0) return m_uav.Get();
			if (mipSlice < m_mipUAVs.size()) return m_mipUAVs[mipSlice].Get();
			return nullptr;
		}
		ID3D11UnorderedAccessView* getUAV(uint32_t mipSlice = 0) const noexcept { return getD3D11UAV(mipSlice); }

	private:
		GpuTextureDesc m_desc;
		ComPtr<ID3D11Resource> m_resource;
		ComPtr<ID3D11ShaderResourceView> m_srv;
		ComPtr<ID3D11RenderTargetView> m_rtv;
		ComPtr<ID3D11DepthStencilView> m_dsv;
		ComPtr<ID3D11UnorderedAccessView> m_uav;
		std::vector<ComPtr<ID3D11UnorderedAccessView>> m_mipUAVs;
	};

	using D3D11GpuTexture = D3D11Texture;

	class D3D11VertexShader : public IVertexShader
	{
	public:
		D3D11VertexShader(ComPtr<ID3D11VertexShader> vs, std::span<const uint8_t> bytecode);
		~D3D11VertexShader() override;
		void* getNativeHandle() const override { return m_vs.Get(); }
		const std::vector<uint8_t>& getBytecode() const override { return m_bytecode; }
		ID3D11VertexShader* getD3D11VS() const noexcept { return m_vs.Get(); }

	private:
		ComPtr<ID3D11VertexShader> m_vs;
		std::vector<uint8_t> m_bytecode;
	};

	class D3D11PixelShader : public IPixelShader
	{
	public:
		D3D11PixelShader(ComPtr<ID3D11PixelShader> ps, std::span<const uint8_t> bytecode);
		~D3D11PixelShader() override;
		void* getNativeHandle() const override { return m_ps.Get(); }
		const std::vector<uint8_t>& getBytecode() const override { return m_bytecode; }
		ID3D11PixelShader* getD3D11PS() const noexcept { return m_ps.Get(); }

	private:
		ComPtr<ID3D11PixelShader> m_ps;
		std::vector<uint8_t> m_bytecode;
	};

	class D3D11HullShader : public IHullShader
	{
	public:
		D3D11HullShader(ComPtr<ID3D11HullShader> hs, std::span<const uint8_t> bytecode);
		~D3D11HullShader() override;
		void* getNativeHandle() const override { return m_hs.Get(); }
		const std::vector<uint8_t>& getBytecode() const override { return m_bytecode; }
		ID3D11HullShader* getD3D11HS() const noexcept { return m_hs.Get(); }

	private:
		ComPtr<ID3D11HullShader> m_hs;
		std::vector<uint8_t> m_bytecode;
	};

	class D3D11DomainShader : public IDomainShader
	{
	public:
		D3D11DomainShader(ComPtr<ID3D11DomainShader> ds, std::span<const uint8_t> bytecode);
		~D3D11DomainShader() override;
		void* getNativeHandle() const override { return m_ds.Get(); }
		const std::vector<uint8_t>& getBytecode() const override { return m_bytecode; }
		ID3D11DomainShader* getD3D11DS() const noexcept { return m_ds.Get(); }

	private:
		ComPtr<ID3D11DomainShader> m_ds;
		std::vector<uint8_t> m_bytecode;
	};

	class D3D11ComputeShader : public IComputeShader
	{
	public:
		D3D11ComputeShader(ComPtr<ID3D11ComputeShader> cs, std::span<const uint8_t> bytecode);
		~D3D11ComputeShader() override;
		void* getNativeHandle() const override { return m_cs.Get(); }
		const std::vector<uint8_t>& getBytecode() const override { return m_bytecode; }
		ID3D11ComputeShader* getD3D11CS() const noexcept { return m_cs.Get(); }

	private:
		ComPtr<ID3D11ComputeShader> m_cs;
		std::vector<uint8_t> m_bytecode;
	};

	class D3D11InputLayout : public IInputLayout
	{
	public:
		explicit D3D11InputLayout(ComPtr<ID3D11InputLayout> layout);
		~D3D11InputLayout() override;
		void* getNativeHandle() const override { return m_layout.Get(); }
		ID3D11InputLayout* getD3D11Layout() const noexcept { return m_layout.Get(); }

	private:
		ComPtr<ID3D11InputLayout> m_layout;
	};

	class D3D11RasterizerState : public IRasterizerState
	{
	public:
		D3D11RasterizerState(const RasterizerStateDesc& desc, ComPtr<ID3D11RasterizerState> state);
		~D3D11RasterizerState() override;
		void* getNativeHandle() const override { return m_state.Get(); }
		ID3D11RasterizerState* getD3D11State() const noexcept { return m_state.Get(); }
		const RasterizerStateDesc& getDesc() const noexcept { return m_desc; }

	private:
		RasterizerStateDesc m_desc;
		ComPtr<ID3D11RasterizerState> m_state;
	};

	class D3D11DepthStencilState : public IDepthStencilState
	{
	public:
		D3D11DepthStencilState(const DepthStencilStateDesc& desc, ComPtr<ID3D11DepthStencilState> state);
		~D3D11DepthStencilState() override;
		void* getNativeHandle() const override { return m_state.Get(); }
		ID3D11DepthStencilState* getD3D11State() const noexcept { return m_state.Get(); }
		const DepthStencilStateDesc& getDesc() const noexcept { return m_desc; }

	private:
		DepthStencilStateDesc m_desc;
		ComPtr<ID3D11DepthStencilState> m_state;
	};

	class D3D11BlendState : public IBlendState
	{
	public:
		D3D11BlendState(const BlendStateDesc& desc, ComPtr<ID3D11BlendState> state);
		~D3D11BlendState() override;
		void* getNativeHandle() const override { return m_state.Get(); }
		ID3D11BlendState* getD3D11State() const noexcept { return m_state.Get(); }
		const BlendStateDesc& getDesc() const noexcept { return m_desc; }

	private:
		BlendStateDesc m_desc;
		ComPtr<ID3D11BlendState> m_state;
	};

	class D3D11SamplerState : public ISamplerState
	{
	public:
		D3D11SamplerState(const SamplerStateDesc& desc, ComPtr<ID3D11SamplerState> state);
		~D3D11SamplerState() override;
		void* getNativeHandle() const override { return m_state.Get(); }
		ID3D11SamplerState* getD3D11State() const noexcept { return m_state.Get(); }
		const SamplerStateDesc& getDesc() const noexcept { return m_desc; }

	private:
		SamplerStateDesc m_desc;
		ComPtr<ID3D11SamplerState> m_state;
	};
}
