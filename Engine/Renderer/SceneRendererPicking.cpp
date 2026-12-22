#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <d3d11.h>

namespace df::renderer
{
	uint32_t SceneRenderer::readEntityId(uint32_t x, uint32_t y, uint32_t viewSlot) const
	{
		uint32_t slotWidth = 0;
		uint32_t slotHeight = 0;
		const FrameTargets& targets = getSlotTargets(viewSlot, slotWidth, slotHeight);
		if (!targets.entityIdTexture || x >= slotWidth || y >= slotHeight)
		{
			return 0;
		}

		auto* nativeDev = static_cast<ID3D11Device*>(m_device.getNativeDevice());
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (!nativeDev || !nativeCtx)
		{
			return 0;
		}

		auto* staging = static_cast<ID3D11Texture2D*>(m_stagingEntityId);
		if (!staging)
		{
			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = 1;
			desc.Height = 1;
			desc.MipLevels = 1;
			desc.ArraySize = 1;
			desc.Format = DXGI_FORMAT_R32_UINT;
			desc.SampleDesc.Count = 1;
			desc.Usage = D3D11_USAGE_STAGING;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			ID3D11Texture2D* newTex = nullptr;
			HRESULT hr = nativeDev->CreateTexture2D(&desc, nullptr, &newTex);
			if (SUCCEEDED(hr) && newTex)
			{
				m_stagingEntityId = newTex;
				staging = newTex;
			}
		}

		if (!staging) return 0;

		D3D11_BOX srcBox{};
		srcBox.left = x;
		srcBox.right = x + 1;
		srcBox.top = y;
		srcBox.bottom = y + 1;
		srcBox.front = 0;
		srcBox.back = 1;

		auto* srcTex = static_cast<ID3D11Resource*>(targets.entityIdTexture->getNativeHandle());
		if (!srcTex) return 0;

		nativeCtx->CopySubresourceRegion(staging, 0, 0, 0, 0, srcTex, 0, &srcBox);

		D3D11_MAPPED_SUBRESOURCE mapped{};
		HRESULT hr = nativeCtx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
		if (FAILED(hr)) return 0;

		uint32_t id = *reinterpret_cast<const uint32_t*>(mapped.pData);
		nativeCtx->Unmap(staging, 0);
		return id;
	}

	math::Ray SceneRenderer::unprojectRayReversedZ(float screenX, float screenY, float viewportWidth,
		float viewportHeight, const math::Matrix& invViewProj) noexcept
	{
		// Reversed-Z NDC: Near plane is at Z = 1.0f, Far plane is at Z = 0.0f
		const float ndcX = (2.0f * screenX) / viewportWidth - 1.0f;
		const float ndcY = 1.0f - (2.0f * screenY) / viewportHeight;

		math::Vector4 nearCS(ndcX, ndcY, 1.0f, 1.0f);
		math::Vector4 farCS(ndcX, ndcY, 0.0f, 1.0f);

		math::Vector4 nearWS = math::Vector4::Transform(nearCS, invViewProj);
		math::Vector4 farWS = math::Vector4::Transform(farCS, invViewProj);

		if (std::abs(nearWS.w) > 0.00001f) nearWS /= nearWS.w;
		if (std::abs(farWS.w) > 0.00001f) farWS /= farWS.w;

		math::Vector3 rayOrigin(nearWS.x, nearWS.y, nearWS.z);
		math::Vector3 rayDir = math::Vector3(farWS.x - nearWS.x, farWS.y - nearWS.y, farWS.z - nearWS.z);
		rayDir.Normalize();

		return math::Ray(rayOrigin, rayDir);
	}
}
