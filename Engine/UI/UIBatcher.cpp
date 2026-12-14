#include "Engine/UI/UIBatcher.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <cmath>

namespace Core::UI
{
	float evaluateTweenEase(UIEaseType type, float t) noexcept
	{
		t = std::clamp(t, 0.0f, 1.0f);
		switch (type)
		{
		case UIEaseType::Linear:
			return t;
		case UIEaseType::EaseInQuad:
			return t * t;
		case UIEaseType::EaseOutCubic:
		{
			const float f = 1.0f - t;
			return 1.0f - f * f * f;
		}
		case UIEaseType::Elastic:
		{
			if (t <= 0.0f) return 0.0f;
			if (t >= 1.0f) return 1.0f;
			constexpr float c4 = 2.0943951f; // (2 * PI) / 3
			return std::pow(2.0f, -10.0f * t) * std::sin((t * 10.0f - 0.75f) * c4) + 1.0f;
		}
		case UIEaseType::Bounce:
		{
			constexpr float n1 = 7.5625f;
			constexpr float d1 = 2.75f;
			if (t < 1.0f / d1)
			{
				return n1 * t * t;
			}
			else if (t < 2.0f / d1)
			{
				t -= 1.5f / d1;
				return n1 * t * t + 0.75f;
			}
			else if (t < 2.5f / d1)
			{
				t -= 2.25f / d1;
				return n1 * t * t + 0.9375f;
			}
			else
			{
				t -= 2.625f / d1;
				return n1 * t * t + 0.984375f;
			}
		}
		}
		return t;
	}

	UIBatcher::UIBatcher(RHI::IRHIDevice& device, Renderer::ShaderLibrary& shaderLib)
		: m_device(device), m_shaderLib(shaderLib)
	{
		// Pre-reserve to eliminate mid-frame steady-state heap allocations
		m_vertexBuffer.reserve(16384);
		m_indexBuffer.reserve(24576);
		m_clipStack.reserve(64);
		m_batches.reserve(128);

		// Initialize GPU dynamic buffers
		RHI::GpuBufferDesc vbDesc{};
		vbDesc.size = 16384 * sizeof(UIVertex);
		vbDesc.usage = RHI::BufferUsage::Dynamic;
		vbDesc.bindFlags = RHI::BufferBindFlags::VertexBuffer;
		auto vbRes = m_device.createBuffer(vbDesc);
		if (vbRes)
			m_gpuVertexBuffer = *vbRes;

		RHI::GpuBufferDesc ibDesc{};
		ibDesc.size = 24576 * sizeof(uint32_t);
		ibDesc.usage = RHI::BufferUsage::Dynamic;
		ibDesc.bindFlags = RHI::BufferBindFlags::IndexBuffer;
		auto ibRes = m_device.createBuffer(ibDesc);
		if (ibRes)
			m_gpuIndexBuffer = *ibRes;

		RHI::GpuBufferDesc cbDesc{};
		cbDesc.size = 64;
		cbDesc.usage = RHI::BufferUsage::Dynamic;
		cbDesc.bindFlags = RHI::BufferBindFlags::ConstantBuffer;
		auto cbRes = m_device.createBuffer(cbDesc);
		if (cbRes)
			m_gpuConstantBuffer = *cbRes;

		// Render states
		RHI::BlendStateDesc blendDesc{};
		blendDesc.blendEnable = true;
		blendDesc.srcBlend = RHI::BlendFactor::SrcAlpha;
		blendDesc.destBlend = RHI::BlendFactor::InvSrcAlpha;
		blendDesc.blendOp = RHI::BlendOp::Add;
		blendDesc.srcBlendAlpha = RHI::BlendFactor::One;
		blendDesc.destBlendAlpha = RHI::BlendFactor::InvSrcAlpha;
		blendDesc.blendOpAlpha = RHI::BlendOp::Add;
		blendDesc.renderTargetWriteMask = 0x0F;
		m_blendState = m_device.getOrCreateBlendState(blendDesc);

		RHI::RasterizerStateDesc rastDesc{};
		rastDesc.cullMode = RHI::CullMode::None;
		rastDesc.fillMode = RHI::FillMode::Solid;
		m_rasterizerState = m_device.getOrCreateRasterizerState(rastDesc);

		RHI::DepthStencilStateDesc dsDesc{};
		dsDesc.depthEnable = false;
		dsDesc.depthWrite = false;
		m_depthStencilState = m_device.getOrCreateDepthStencilState(dsDesc);

		RHI::SamplerStateDesc sampDesc{};
		sampDesc.filter = RHI::FilterMode::Linear;
		sampDesc.addressU = RHI::AddressMode::Clamp;
		sampDesc.addressV = RHI::AddressMode::Clamp;
		sampDesc.addressW = RHI::AddressMode::Clamp;
		m_samplerState = m_device.getOrCreateSamplerState(sampDesc);

		// Compile / retrieve UI batch shaders
		auto vsRes = m_shaderLib.getOrCreateVertexShader("UIBatchVS.hlsl");
		if (vsRes)
			m_vertexShader = *vsRes;

		auto psRes = m_shaderLib.getOrCreatePixelShader("UIBatchPS.hlsl");
		if (psRes)
			m_pixelShader = *psRes;

		if (m_vertexShader)
		{
			std::vector<RHI::InputElementDesc> elements = {
				{ "POSITION", 0, RHI::PixelFormat::R32G32_FLOAT, 0, 0, false },
				{ "TEXCOORD", 0, RHI::PixelFormat::R32G32_FLOAT, 0, sizeof(Vector2), false },
				{ "COLOR", 0, RHI::PixelFormat::R32G32B32A32_FLOAT, 0, sizeof(Vector2) + sizeof(Vector2), false }
			};
			auto layoutRes = m_device.createInputLayout(elements, m_vertexShader->getBytecode());
			if (layoutRes)
				m_inputLayout = *layoutRes;
		}
	}

	UIBatcher::~UIBatcher() = default;

	void UIBatcher::begin(uint32_t screenWidth, uint32_t screenHeight)
	{
		m_screenWidth = screenWidth;
		m_screenHeight = screenHeight;

		m_vertexBuffer.clear();
		m_indexBuffer.clear();
		m_clipStack.clear();
		m_batches.clear();

		m_clipStack.push_back(ComputedRect{ 0.0f, 0.0f, static_cast<float>(screenWidth), static_cast<float>(screenHeight) });
	}

	void UIBatcher::addQuad(const Vector2& p0, const Vector2& p1, const Vector2& uv0, const Vector2& uv1, const Color& tint)
	{
		const uint32_t baseVertex = static_cast<uint32_t>(m_vertexBuffer.size());

		m_vertexBuffer.push_back(UIVertex{ Vector2(p0.x, p0.y), Vector2(uv0.x, uv0.y), tint });
		m_vertexBuffer.push_back(UIVertex{ Vector2(p1.x, p0.y), Vector2(uv1.x, uv0.y), tint });
		m_vertexBuffer.push_back(UIVertex{ Vector2(p1.x, p1.y), Vector2(uv1.x, uv1.y), tint });
		m_vertexBuffer.push_back(UIVertex{ Vector2(p0.x, p1.y), Vector2(uv0.x, uv1.y), tint });

		m_indexBuffer.push_back(baseVertex + 0);
		m_indexBuffer.push_back(baseVertex + 1);
		m_indexBuffer.push_back(baseVertex + 2);
		m_indexBuffer.push_back(baseVertex + 0);
		m_indexBuffer.push_back(baseVertex + 2);
		m_indexBuffer.push_back(baseVertex + 3);
	}

	void UIBatcher::drawSprite(const ComputedRect& rect, std::shared_ptr<RHI::IGpuTexture> texture, const Color& tint)
	{
		DF_PROFILE_SCOPE("UIBatcher::drawSprite");
		if (rect.width <= 0.0f || rect.height <= 0.0f)
			return;

		const ComputedRect currentClip = getCurrentClipRect();
		const ComputedRect visibleRect = rect.intersect(currentClip);
		if (visibleRect.width <= 0.0f || visibleRect.height <= 0.0f)
			return;

		const uint32_t startIndex = static_cast<uint32_t>(m_indexBuffer.size());
		if (m_batches.empty() || m_batches.back().texture != texture || m_batches.back().clipRect != currentClip)
		{
			UIBatchDrawCmd cmd{};
			cmd.texture = texture;
			cmd.clipRect = currentClip;
			cmd.indexOffset = startIndex;
			cmd.indexCount = 0;
			cmd.vertexOffset = 0;
			m_batches.push_back(cmd);
		}

		addQuad(Vector2(rect.x, rect.y), Vector2(rect.x + rect.width, rect.y + rect.height),
			Vector2(0.0f, 0.0f), Vector2(1.0f, 1.0f), tint);

		m_batches.back().indexCount += 6;
	}

	void UIBatcher::drawNineSlice(const ComputedRect& rect, std::shared_ptr<RHI::IGpuTexture> texture,
		const NineSliceBorder& border, const Color& tint, uint32_t texWidth, uint32_t texHeight)
	{
		DF_PROFILE_SCOPE("UIBatcher::drawNineSlice");
		if (rect.width <= 0.0f || rect.height <= 0.0f || texWidth == 0 || texHeight == 0)
			return;

		const ComputedRect currentClip = getCurrentClipRect();
		const ComputedRect visibleRect = rect.intersect(currentClip);
		if (visibleRect.width <= 0.0f || visibleRect.height <= 0.0f)
			return;

		const uint32_t startIndex = static_cast<uint32_t>(m_indexBuffer.size());
		if (m_batches.empty() || m_batches.back().texture != texture || m_batches.back().clipRect != currentClip)
		{
			UIBatchDrawCmd cmd{};
			cmd.texture = texture;
			cmd.clipRect = currentClip;
			cmd.indexOffset = startIndex;
			cmd.indexCount = 0;
			cmd.vertexOffset = 0;
			m_batches.push_back(cmd);
		}

		const float tw = static_cast<float>(texWidth);
		const float th = static_cast<float>(texHeight);

		const float uCoords[4] = { 0.0f, border.left / tw, (tw - border.right) / tw, 1.0f };
		const float vCoords[4] = { 0.0f, border.top / th, (th - border.bottom) / th, 1.0f };

		const float xCoords[4] = { rect.x, rect.x + border.left, rect.x + rect.width - border.right, rect.x + rect.width };
		const float yCoords[4] = { rect.y, rect.y + border.top, rect.y + rect.height - border.bottom, rect.y + rect.height };

		uint32_t quadCount = 0;
		for (int row = 0; row < 3; ++row)
		{
			for (int col = 0; col < 3; ++col)
			{
				const float x0 = xCoords[col];
				const float x1 = xCoords[col + 1];
				const float y0 = yCoords[row];
				const float y1 = yCoords[row + 1];

				if (x1 > x0 && y1 > y0)
				{
					addQuad(Vector2(x0, y0), Vector2(x1, y1),
						Vector2(uCoords[col], vCoords[row]), Vector2(uCoords[col + 1], vCoords[row + 1]),
						tint);
					quadCount++;
				}
			}
		}

		m_batches.back().indexCount += quadCount * 6;
	}

	void UIBatcher::pushClipRect(const ComputedRect& clipRect)
	{
		if (m_clipStack.empty())
		{
			m_clipStack.push_back(clipRect);
		}
		else
		{
			const ComputedRect effective = m_clipStack.back().intersect(clipRect);
			m_clipStack.push_back(effective);
		}
	}

	void UIBatcher::popClipRect()
	{
		if (m_clipStack.size() > 1)
		{
			m_clipStack.pop_back();
		}
	}

	ComputedRect UIBatcher::getCurrentClipRect() const noexcept
	{
		return m_clipStack.empty() ? ComputedRect{} : m_clipStack.back();
	}

	void UIBatcher::end(RHI::IDeviceContext& context)
	{
		if (m_batches.empty() || m_vertexBuffer.empty() || m_indexBuffer.empty())
			return;

		if (m_gpuVertexBuffer)
		{
			context.updateSubresource(m_gpuVertexBuffer, m_vertexBuffer.data(), m_vertexBuffer.size() * sizeof(UIVertex));
		}
		if (m_gpuIndexBuffer)
		{
			context.updateSubresource(m_gpuIndexBuffer, m_indexBuffer.data(), m_indexBuffer.size() * sizeof(uint32_t));
		}
		if (m_gpuConstantBuffer)
		{
			struct alignas(16) UIConstants
			{
				Vector2 screenSize;
				Vector2 padding0;
				Vector4 padding1[3];
			} cbData{};
			cbData.screenSize = Vector2(static_cast<float>(m_screenWidth), static_cast<float>(m_screenHeight));
			context.updateSubresource(m_gpuConstantBuffer, &cbData, sizeof(cbData));
		}

		context.setPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		if (m_inputLayout)
			context.setInputLayout(m_inputLayout);
		if (m_gpuVertexBuffer)
			context.setVertexBuffer(0, m_gpuVertexBuffer, sizeof(UIVertex), 0);
		if (m_gpuIndexBuffer)
			context.setIndexBuffer(m_gpuIndexBuffer, RHI::PixelFormat::R32_UINT, 0);
		if (m_vertexShader)
			context.setVertexShader(m_vertexShader);
		if (m_pixelShader)
			context.setPixelShader(m_pixelShader);
		if (m_blendState)
			context.setBlendState(m_blendState);
		if (m_rasterizerState)
			context.setRasterizerState(m_rasterizerState);
		if (m_depthStencilState)
			context.setDepthStencilState(m_depthStencilState);
		if (m_samplerState)
			context.setSamplerPS(0, m_samplerState);
		if (m_gpuConstantBuffer)
			context.setConstantBufferVS(0, m_gpuConstantBuffer);

		for (const auto& batch : m_batches)
		{
			if (batch.indexCount == 0)
				continue;

			if (batch.texture)
				context.setShaderResourcePS(0, batch.texture);

			context.drawIndexed(batch.indexCount, batch.indexOffset, static_cast<int32_t>(batch.vertexOffset));
		}
	}
}
