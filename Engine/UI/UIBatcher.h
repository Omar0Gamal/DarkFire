#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/RHI/IRHI.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include "Engine/UI/UICanvas.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace Core::UI
{
	struct UIVertex
	{
		Vector2 position;
		Vector2 uv;
		Color color;
	};

	struct NineSliceBorder
	{
		float left = 0.0f;
		float right = 0.0f;
		float top = 0.0f;
		float bottom = 0.0f;
	};

	struct UIBatchDrawCmd
	{
		std::shared_ptr<RHI::IGpuTexture> texture;
		ComputedRect clipRect;
		uint32_t indexOffset = 0;
		uint32_t indexCount = 0;
		uint32_t vertexOffset = 0;
	};

	enum class UIEaseType : uint8_t
	{
		Linear = 0,
		EaseInQuad,
		EaseOutCubic,
		Elastic,
		Bounce
	};

	[[nodiscard]] DF_API float evaluateTweenEase(UIEaseType type, float t) noexcept;

	class DF_API UIBatcher
	{
	public:
		UIBatcher(RHI::IRHIDevice& device, Renderer::ShaderLibrary& shaderLib);
		~UIBatcher();

		UIBatcher(const UIBatcher&) = delete;
		UIBatcher& operator=(const UIBatcher&) = delete;
		UIBatcher(UIBatcher&&) noexcept = default;
		UIBatcher& operator=(UIBatcher&&) noexcept = default;

		void begin(uint32_t screenWidth, uint32_t screenHeight);
		void drawSprite(const ComputedRect& rect, std::shared_ptr<RHI::IGpuTexture> texture,
			const Color& tint = Color(1.0f, 1.0f, 1.0f, 1.0f));
		void drawNineSlice(const ComputedRect& rect, std::shared_ptr<RHI::IGpuTexture> texture,
			const NineSliceBorder& border, const Color& tint = Color(1.0f, 1.0f, 1.0f, 1.0f), uint32_t texWidth = 256,
			uint32_t texHeight = 256);
		void pushClipRect(const ComputedRect& clipRect);
		void popClipRect();
		void end(RHI::IDeviceContext& context);

		[[nodiscard]] ComputedRect getCurrentClipRect() const noexcept;
		[[nodiscard]] size_t getVertexCount() const noexcept { return m_vertexBuffer.size(); }
		[[nodiscard]] size_t getIndexCount() const noexcept { return m_indexBuffer.size(); }
		[[nodiscard]] size_t getBatchCount() const noexcept { return m_batches.size(); }
		[[nodiscard]] const std::vector<UIVertex>& getVertices() const noexcept { return m_vertexBuffer; }
		[[nodiscard]] const std::vector<uint32_t>& getIndices() const noexcept { return m_indexBuffer; }
		[[nodiscard]] const std::vector<UIBatchDrawCmd>& getBatches() const noexcept { return m_batches; }

	private:
		void addQuad(const Vector2& p0, const Vector2& p1, const Vector2& uv0, const Vector2& uv1, const Color& tint);

		RHI::IRHIDevice& m_device;
		Renderer::ShaderLibrary& m_shaderLib;

		std::vector<UIVertex> m_vertexBuffer;
		std::vector<uint32_t> m_indexBuffer;
		std::vector<ComputedRect> m_clipStack;
		std::vector<UIBatchDrawCmd> m_batches;

		std::shared_ptr<RHI::IGpuBuffer> m_gpuVertexBuffer;
		std::shared_ptr<RHI::IGpuBuffer> m_gpuIndexBuffer;
		std::shared_ptr<RHI::IGpuBuffer> m_gpuConstantBuffer;
		std::shared_ptr<RHI::IVertexShader> m_vertexShader;
		std::shared_ptr<RHI::IPixelShader> m_pixelShader;
		std::shared_ptr<RHI::IInputLayout> m_inputLayout;
		std::shared_ptr<RHI::IRasterizerState> m_rasterizerState;
		std::shared_ptr<RHI::IDepthStencilState> m_depthStencilState;
		std::shared_ptr<RHI::IBlendState> m_blendState;
		std::shared_ptr<RHI::ISamplerState> m_samplerState;

		uint32_t m_screenWidth = 1920;
		uint32_t m_screenHeight = 1080;
	};
}
