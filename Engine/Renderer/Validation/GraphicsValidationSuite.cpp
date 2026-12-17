#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/Material.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Math/Math.h"

#include <DirectXPackedVector.h>
#include <d3d11.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace Core::Renderer::Validation
{
	namespace
	{
		struct CpuTexture2D
		{
			uint32_t width = 0;
			uint32_t height = 0;
			std::vector<Math::Vector4> pixels;

			bool valid() const noexcept
			{
				return width > 0 && height > 0 && pixels.size() == static_cast<size_t>(width) * height;
			}

			Math::Vector4 at(int x, int y) const noexcept
			{
				if (!valid()) return Math::Vector4(0.0f, 0.0f, 0.0f, 0.0f);
				int cx = std::clamp(x, 0, static_cast<int>(width) - 1);
				int cy = std::clamp(y, 0, static_cast<int>(height) - 1);
				return pixels[static_cast<size_t>(cy) * width + static_cast<size_t>(cx)];
			}

			Math::Vector4 averageBox(int cx, int cy, int halfRadius = 1) const noexcept
			{
				if (!valid()) return Math::Vector4(0.0f, 0.0f, 0.0f, 0.0f);
				Math::Vector4 sum(0.0f, 0.0f, 0.0f, 0.0f);
				int count = 0;
				for (int dy = -halfRadius; dy <= halfRadius; ++dy)
				{
					for (int dx = -halfRadius; dx <= halfRadius; ++dx)
					{
						sum += at(cx + dx, cy + dy);
						++count;
					}
				}
				return (count > 0) ? (sum * (1.0f / static_cast<float>(count))) : sum;
			}
		};

		struct CpuUint2D
		{
			uint32_t width = 0;
			uint32_t height = 0;
			std::vector<uint32_t> values;

			bool valid() const noexcept
			{
				return width > 0 && height > 0 && values.size() == static_cast<size_t>(width) * height;
			}

			uint32_t at(int x, int y) const noexcept
			{
				if (!valid()) return 0u;
				int cx = std::clamp(x, 0, static_cast<int>(width) - 1);
				int cy = std::clamp(y, 0, static_cast<int>(height) - 1);
				return values[static_cast<size_t>(cy) * width + static_cast<size_t>(cx)];
			}
		};

		inline float Luminance709(const Math::Vector3& rgb) noexcept
		{
			return rgb.x * 0.2126f + rgb.y * 0.7152f + rgb.z * 0.0722f;
		}

		inline float Luminance709(const Math::Vector4& rgba) noexcept
		{
			return rgba.x * 0.2126f + rgba.y * 0.7152f + rgba.z * 0.0722f;
		}

		inline std::string FormatFloat(float v, int precision = 4)
		{
			std::ostringstream oss;
			oss << std::fixed << std::setprecision(precision) << v;
			return oss.str();
		}

		bool ReadbackFloatTexture(SceneRenderer& renderer, const std::shared_ptr<RHI::IGpuTexture>& tex,
			CpuTexture2D& outTex)
		{
			outTex = {};
			if (!tex || !tex->getNativeHandle()) return false;

			auto* nativeDev = static_cast<ID3D11Device*>(renderer.getDevice().getNativeDevice());
			auto* nativeCtx = static_cast<ID3D11DeviceContext*>(renderer.getDevice().getNativeContext());
			if (!nativeDev || !nativeCtx) return false;

			auto* srcTex = static_cast<ID3D11Texture2D*>(tex->getNativeHandle());
			D3D11_TEXTURE2D_DESC srcDesc{};
			srcTex->GetDesc(&srcDesc);

			D3D11_TEXTURE2D_DESC stagingDesc = srcDesc;
			stagingDesc.MipLevels = 1;
			stagingDesc.ArraySize = 1;
			stagingDesc.SampleDesc.Count = 1;
			stagingDesc.SampleDesc.Quality = 0;
			stagingDesc.Usage = D3D11_USAGE_STAGING;
			stagingDesc.BindFlags = 0;
			stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			stagingDesc.MiscFlags = 0;

			ID3D11Texture2D* staging = nullptr;
			if (FAILED(nativeDev->CreateTexture2D(&stagingDesc, nullptr, &staging)) || !staging)
			{
				return false;
			}

			nativeCtx->CopySubresourceRegion(staging, 0, 0, 0, 0, srcTex, 0, nullptr);

			D3D11_MAPPED_SUBRESOURCE mapped{};
			HRESULT hr = nativeCtx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
			if (FAILED(hr) || !mapped.pData)
			{
				staging->Release();
				return false;
			}

			outTex.width = srcDesc.Width;
			outTex.height = srcDesc.Height;
			outTex.pixels.resize(static_cast<size_t>(srcDesc.Width) * srcDesc.Height);

			const uint8_t* base = static_cast<const uint8_t*>(mapped.pData);
			for (uint32_t y = 0; y < srcDesc.Height; ++y)
			{
				const uint8_t* row = base + static_cast<size_t>(y) * mapped.RowPitch;
				for (uint32_t x = 0; x < srcDesc.Width; ++x)
				{
					Math::Vector4 val(0.0f, 0.0f, 0.0f, 1.0f);
					if (srcDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
					{
						const uint16_t* p = reinterpret_cast<const uint16_t*>(row) + static_cast<size_t>(x) * 4;
						val.x = DirectX::PackedVector::XMConvertHalfToFloat(p[0]);
						val.y = DirectX::PackedVector::XMConvertHalfToFloat(p[1]);
						val.z = DirectX::PackedVector::XMConvertHalfToFloat(p[2]);
						val.w = DirectX::PackedVector::XMConvertHalfToFloat(p[3]);
					}
					else if (srcDesc.Format == DXGI_FORMAT_R16G16_FLOAT)
					{
						const uint16_t* p = reinterpret_cast<const uint16_t*>(row) + static_cast<size_t>(x) * 2;
						val.x = DirectX::PackedVector::XMConvertHalfToFloat(p[0]);
						val.y = DirectX::PackedVector::XMConvertHalfToFloat(p[1]);
					}
					else if (srcDesc.Format == DXGI_FORMAT_R32G32B32A32_FLOAT)
					{
						const float* p = reinterpret_cast<const float*>(row) + static_cast<size_t>(x) * 4;
						val = Math::Vector4(p[0], p[1], p[2], p[3]);
					}
					else if (srcDesc.Format == DXGI_FORMAT_R32_FLOAT || srcDesc.Format == DXGI_FORMAT_R32_TYPELESS)
					{
						const float* p = reinterpret_cast<const float*>(row) + x;
						val = Math::Vector4(p[0], p[0], p[0], 1.0f);
					}
					else if (srcDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
							 srcDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
					{
						const uint8_t* p = row + static_cast<size_t>(x) * 4;
						val.x = static_cast<float>(p[0]) / 255.0f;
						val.y = static_cast<float>(p[1]) / 255.0f;
						val.z = static_cast<float>(p[2]) / 255.0f;
						val.w = static_cast<float>(p[3]) / 255.0f;
					}
					else if (srcDesc.Format == DXGI_FORMAT_R8_UNORM)
					{
						float r = static_cast<float>(row[x]) / 255.0f;
						val = Math::Vector4(r, r, r, 1.0f);
					}
					outTex.pixels[static_cast<size_t>(y) * srcDesc.Width + x] = val;
				}
			}

			nativeCtx->Unmap(staging, 0);
			staging->Release();
			return true;
		}

		bool ReadbackUintTexture(SceneRenderer& renderer, const std::shared_ptr<RHI::IGpuTexture>& tex,
			CpuUint2D& outTex)
		{
			outTex = {};
			if (!tex || !tex->getNativeHandle()) return false;

			auto* nativeDev = static_cast<ID3D11Device*>(renderer.getDevice().getNativeDevice());
			auto* nativeCtx = static_cast<ID3D11DeviceContext*>(renderer.getDevice().getNativeContext());
			if (!nativeDev || !nativeCtx) return false;

			auto* srcTex = static_cast<ID3D11Texture2D*>(tex->getNativeHandle());
			D3D11_TEXTURE2D_DESC srcDesc{};
			srcTex->GetDesc(&srcDesc);

			D3D11_TEXTURE2D_DESC stagingDesc = srcDesc;
			stagingDesc.MipLevels = 1;
			stagingDesc.ArraySize = 1;
			stagingDesc.SampleDesc.Count = 1;
			stagingDesc.SampleDesc.Quality = 0;
			stagingDesc.Usage = D3D11_USAGE_STAGING;
			stagingDesc.BindFlags = 0;
			stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			stagingDesc.MiscFlags = 0;

			ID3D11Texture2D* staging = nullptr;
			if (FAILED(nativeDev->CreateTexture2D(&stagingDesc, nullptr, &staging)) || !staging)
			{
				return false;
			}

			nativeCtx->CopySubresourceRegion(staging, 0, 0, 0, 0, srcTex, 0, nullptr);
			D3D11_MAPPED_SUBRESOURCE mapped{};
			HRESULT hr = nativeCtx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
			if (FAILED(hr) || !mapped.pData)
			{
				staging->Release();
				return false;
			}

			outTex.width = srcDesc.Width;
			outTex.height = srcDesc.Height;
			outTex.values.resize(static_cast<size_t>(srcDesc.Width) * srcDesc.Height);

			const uint8_t* base = static_cast<const uint8_t*>(mapped.pData);
			for (uint32_t y = 0; y < srcDesc.Height; ++y)
			{
				const uint32_t* row =
					reinterpret_cast<const uint32_t*>(base + static_cast<size_t>(y) * mapped.RowPitch);
				std::memcpy(outTex.values.data() + static_cast<size_t>(y) * srcDesc.Width, row,
					static_cast<size_t>(srcDesc.Width) * sizeof(uint32_t));
			}

			nativeCtx->Unmap(staging, 0);
			staging->Release();
			return true;
		}

		std::shared_ptr<RHI::IGpuTexture> CreateMipmappedEquirectHDR(RHI::IRHIDevice& device, uint32_t baseWidth,
			uint32_t baseHeight, const std::vector<Math::Vector3>& mip0RGB, bool isUniform = false)
		{
			constexpr uint32_t kMipCount = 6;
			std::vector<std::vector<Math::Vector3>> floatMips(kMipCount);
			floatMips[0] = mip0RGB;

			if (isUniform)
			{
				uint32_t prevW = baseWidth;
				uint32_t prevH = baseHeight;
				Math::Vector3 uniformVal = mip0RGB.empty() ? Math::Vector3(1.0f, 1.0f, 1.0f) : mip0RGB[0];
				for (uint32_t m = 1; m < kMipCount; ++m)
				{
					uint32_t w = std::max(1u, prevW >> 1u);
					uint32_t h = std::max(1u, prevH >> 1u);
					floatMips[m].assign(static_cast<size_t>(w) * h, uniformVal);
					prevW = w;
					prevH = h;
				}
			}
			else
			{
				// Build an area-weighted box-filtered source mip pyramid for noise-free Filtered Importance Sampling
				std::vector<std::vector<Math::Vector3>> srcMips(kMipCount);
				std::vector<uint32_t> mipWidths(kMipCount);
				std::vector<uint32_t> mipHeights(kMipCount);
				srcMips[0] = mip0RGB;
				mipWidths[0] = baseWidth;
				mipHeights[0] = baseHeight;

				for (uint32_t m = 1; m < kMipCount; ++m)
				{
					uint32_t pw = mipWidths[m - 1];
					uint32_t ph = mipHeights[m - 1];
					uint32_t w = std::max(1u, pw >> 1u);
					uint32_t h = std::max(1u, ph >> 1u);
					mipWidths[m] = w;
					mipHeights[m] = h;
					srcMips[m].resize(static_cast<size_t>(w) * h);

					for (uint32_t y = 0; y < h; ++y)
					{
						uint32_t y0 = std::min(y * 2u, ph - 1u);
						uint32_t y1 = std::min(y * 2u + 1u, ph - 1u);
						float v0 = (static_cast<float>(y0) + 0.5f) / static_cast<float>(ph);
						float v1 = (static_cast<float>(y1) + 0.5f) / static_cast<float>(ph);
						float w0 = std::max(std::cos((0.5f - v0) * Math::PI), 1e-3f);
						float w1 = std::max(std::cos((0.5f - v1) * Math::PI), 1e-3f);
						float invSum = 0.5f / (w0 + w1);

						for (uint32_t x = 0; x < w; ++x)
						{
							uint32_t x0 = (x * 2u) % pw;
							uint32_t x1 = (x * 2u + 1u) % pw;
							const Math::Vector3& c00 = srcMips[m - 1][static_cast<size_t>(y0) * pw + x0];
							const Math::Vector3& c10 = srcMips[m - 1][static_cast<size_t>(y0) * pw + x1];
							const Math::Vector3& c01 = srcMips[m - 1][static_cast<size_t>(y1) * pw + x0];
							const Math::Vector3& c11 = srcMips[m - 1][static_cast<size_t>(y1) * pw + x1];
							srcMips[m][static_cast<size_t>(y) * w + x] = ((c00 + c10) * w0 + (c01 + c11) * w1) * invSum;
						}
					}
				}

				auto sampleSrcMipBilinear = [&](uint32_t mipIdx, float u, float v) -> Math::Vector3
				{
					uint32_t mw = mipWidths[mipIdx];
					uint32_t mh = mipHeights[mipIdx];
					const auto& data = srcMips[mipIdx];

					float fx = u * static_cast<float>(mw) - 0.5f;
					float fy = v * static_cast<float>(mh) - 0.5f;
					int x0 = static_cast<int>(std::floor(fx));
					int y0 = static_cast<int>(std::floor(fy));
					float tx = fx - static_cast<float>(x0);
					float ty = fy - static_cast<float>(y0);

					int wInt = static_cast<int>(mw);
					uint32_t ix0 = static_cast<uint32_t>((x0 % wInt + wInt) % wInt);
					uint32_t ix1 = static_cast<uint32_t>(((x0 + 1) % wInt + wInt) % wInt);
					uint32_t iy0 = static_cast<uint32_t>(std::clamp(y0, 0, static_cast<int>(mh) - 1));
					uint32_t iy1 = static_cast<uint32_t>(std::clamp(y0 + 1, 0, static_cast<int>(mh) - 1));

					const Math::Vector3& c00 = data[static_cast<size_t>(iy0) * mw + ix0];
					const Math::Vector3& c10 = data[static_cast<size_t>(iy0) * mw + ix1];
					const Math::Vector3& c01 = data[static_cast<size_t>(iy1) * mw + ix0];
					const Math::Vector3& c11 = data[static_cast<size_t>(iy1) * mw + ix1];
					Math::Vector3 top = Math::Vector3::Lerp(c00, c10, tx);
					Math::Vector3 bot = Math::Vector3::Lerp(c01, c11, tx);
					return Math::Vector3::Lerp(top, bot, ty);
				};

				auto sampleEquirectTrilinear = [&](const Math::Vector3& dir, float mipLevel) -> Math::Vector3
				{
					float u = std::atan2(dir.z, dir.x) * (0.5f / Math::PI) + 0.5f;
					u = u - std::floor(u);
					float v = 0.5f - std::asin(std::clamp(dir.y, -1.0f, 1.0f)) / Math::PI;
					v = std::clamp(v, 0.0005f, 0.9995f);

					float clampedMip = std::clamp(mipLevel, 0.0f, static_cast<float>(kMipCount - 1));
					uint32_t m0 = static_cast<uint32_t>(clampedMip);
					uint32_t m1 = std::min(m0 + 1u, kMipCount - 1u);
					float frac = clampedMip - static_cast<float>(m0);
					Math::Vector3 c0 = sampleSrcMipBilinear(m0, u, v);
					if (frac <= 1e-4f || m0 == m1) return c0;
					Math::Vector3 c1 = sampleSrcMipBilinear(m1, u, v);
					return Math::Vector3::Lerp(c0, c1, frac);
				};

				auto radicalInverseVdC = [](uint32_t bits) -> float
				{
					bits = (bits << 16u) | (bits >> 16u);
					bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
					bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
					bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
					bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
					return static_cast<float>(bits) * 2.3283064365386963e-10f;
				};

				const float baseTexelArea =
					(Math::TWO_PI / static_cast<float>(baseWidth)) * (Math::PI / static_cast<float>(baseHeight));
				for (uint32_t m = 1; m < kMipCount; ++m)
				{
					uint32_t w = mipWidths[m];
					uint32_t h = mipHeights[m];
					float roughness = static_cast<float>(m) / static_cast<float>(kMipCount - 1);
					float alpha = roughness * roughness;
					float alphaSq = alpha * alpha;
					const uint32_t numSamples = (m == 1u) ? 64u : ((m == 2u) ? 128u : 512u);

					floatMips[m].resize(static_cast<size_t>(w) * h);
					for (uint32_t y = 0; y < h; ++y)
					{
						float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
						float theta = (0.5f - v) * Math::PI;
						float cosT = std::cos(theta);
						float sinT = std::sin(theta);

						for (uint32_t x = 0; x < w; ++x)
						{
							float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
							float phi = (u - 0.5f) * Math::TWO_PI;
							Math::Vector3 N(cosT * std::cos(phi), sinT, cosT * std::sin(phi));
							N.Normalize();

							Math::Vector3 up = (std::abs(N.z) < 0.999f) ? Math::Vector3(0.0f, 0.0f, 1.0f)
																		: Math::Vector3(1.0f, 0.0f, 0.0f);
							Math::Vector3 T = up.Cross(N);
							T.Normalize();
							Math::Vector3 B = N.Cross(T);

							Math::Vector3 prefiltered(0.0f, 0.0f, 0.0f);
							float totalW = 0.0f;
							for (uint32_t s = 0; s < numSamples; ++s)
							{
								float xi1 = (static_cast<float>(s) + 0.5f) / static_cast<float>(numSamples);
								float xi2 = radicalInverseVdC(s);
								float sPhi = Math::TWO_PI * xi1;
								float cosH = std::sqrt(std::max(0.0f, (1.0f - xi2) / (1.0f + (alphaSq - 1.0f) * xi2)));
								float sinH = std::sqrt(std::max(0.0f, 1.0f - cosH * cosH));
								Math::Vector3 H = T * (std::cos(sPhi) * sinH) + B * (std::sin(sPhi) * sinH) + N * cosH;
								Math::Vector3 L = H * (2.0f * N.Dot(H)) - N;
								float NoL = N.Dot(L);
								if (NoL > 0.0f)
								{
									float denom = (cosH * cosH) * (alphaSq - 1.0f) + 1.0f;
									float D = alphaSq / std::max(Math::PI * denom * denom, 1e-6f);
									float pdf = std::max(D * 0.25f, 1e-6f);
									float saSample = 1.0f / (static_cast<float>(numSamples) * pdf);
									float cosLat = std::max(std::sqrt(std::max(1.0f - L.y * L.y, 0.0f)), 0.08f);
									float saTexel = baseTexelArea * cosLat;
									float mipLevel = std::max(0.0f,
										0.5f * std::log2(std::max(saSample / std::max(saTexel, 1e-9f), 1.0f)));

									prefiltered += sampleEquirectTrilinear(L, mipLevel) * NoL;
									totalW += NoL;
								}
							}
							floatMips[m][static_cast<size_t>(y) * w + x] =
								(totalW > 1e-4f) ? (prefiltered / totalW)
												 : sampleEquirectTrilinear(N, static_cast<float>(m));
						}
					}
				}
			}

			std::vector<std::vector<uint16_t>> halfMips(kMipCount);
			std::vector<RHI::SubresourceData> subs(kMipCount);
			uint32_t mw = baseWidth;
			uint32_t mh = baseHeight;
			for (uint32_t m = 0; m < kMipCount; ++m)
			{
				halfMips[m].resize(static_cast<size_t>(mw) * mh * 4);
				for (size_t i = 0; i < static_cast<size_t>(mw) * mh; ++i)
				{
					const Math::Vector3& c = floatMips[m][i];
					halfMips[m][i * 4 + 0] = DirectX::PackedVector::XMConvertFloatToHalf(c.x);
					halfMips[m][i * 4 + 1] = DirectX::PackedVector::XMConvertFloatToHalf(c.y);
					halfMips[m][i * 4 + 2] = DirectX::PackedVector::XMConvertFloatToHalf(c.z);
					halfMips[m][i * 4 + 3] = DirectX::PackedVector::XMConvertFloatToHalf(1.0f);
				}
				subs[m].data = halfMips[m].data();
				subs[m].rowPitch = mw * 4 * static_cast<uint32_t>(sizeof(uint16_t));
				subs[m].slicePitch = mh * subs[m].rowPitch;
				mw = std::max(1u, mw >> 1u);
				mh = std::max(1u, mh >> 1u);
			}

			RHI::GpuTextureDesc desc{};
			desc.width = baseWidth;
			desc.height = baseHeight;
			desc.mipLevels = kMipCount;
			desc.arraySize = 1;
			desc.format = RHI::PixelFormat::R16G16B16A16_FLOAT;
			desc.usage = RHI::BufferUsage::Default;
			desc.bindFlags = RHI::BufferBindFlags::ShaderResource;

			auto res =
				device.createTextureSubresources(desc, std::span<const RHI::SubresourceData>(subs.data(), subs.size()));
			return res.isOk() ? *res : nullptr;
		}

		std::shared_ptr<RHI::IGpuTexture> CreateUniformWhiteHDRSky(RHI::IRHIDevice& device)
		{
			constexpr uint32_t kW = 256;
			constexpr uint32_t kH = 128;
			std::vector<Math::Vector3> pixels(static_cast<size_t>(kW) * kH, Math::Vector3(1.0f, 1.0f, 1.0f));
			return CreateMipmappedEquirectHDR(device, kW, kH, pixels, true);
		}

		std::shared_ptr<RHI::IGpuTexture> CreateStudioHDRSky(RHI::IRHIDevice& device)
		{
			constexpr uint32_t kW = 1024;
			constexpr uint32_t kH = 512;
			std::vector<Math::Vector3> pixels(static_cast<size_t>(kW) * kH);

			// Solid circular Gaussian studio key disc aligned with Test 2 directional light (+0.32, +0.42, -0.849),
			// paired with smooth fill gradients so smooth metals show clean circular highlights with zero C-arch
			// artifact.
			Math::Vector3 keyDir(0.32f, 0.42f, -0.849f);
			keyDir.Normalize();
			Math::Vector3 fillDir(-0.65f, 0.45f, -0.60f);
			fillDir.Normalize();

			for (uint32_t y = 0; y < kH; ++y)
			{
				float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kH);
				float theta = (0.5f - v) * Math::PI;
				float cosT = std::cos(theta);
				float sinT = std::sin(theta);
				for (uint32_t x = 0; x < kW; ++x)
				{
					float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kW);
					float phi = (u - 0.5f) * Math::TWO_PI;
					Math::Vector3 dir(cosT * std::cos(phi), sinT, cosT * std::sin(phi));

					// Dark studio floor/walls (0.08 .. 0.17) with broad cool studio dome
					float upBlend = std::clamp(dir.y * 0.5f + 0.5f, 0.0f, 1.0f);
					Math::Vector3 col = Math::Vector3::Lerp(Math::Vector3(0.08f, 0.085f, 0.095f),
						Math::Vector3(0.16f, 0.165f, 0.175f), upBlend);

					float skyDome = std::max(dir.y, 0.0f);
					col += Math::Vector3(0.28f, 0.29f, 0.31f) * (skyDome * skyDome);

					float fillDot = std::max(dir.Dot(fillDir), 0.0f);
					col += Math::Vector3(0.45f, 0.48f, 0.55f) * (fillDot * fillDot * fillDot);

					float keyDot = std::clamp(dir.Dot(keyDir), -1.0f, 1.0f);
					float keyAngle = std::acos(keyDot);
					float keyCore = std::exp(-0.5f * (keyAngle / 0.18f) * (keyAngle / 0.18f));
					float keyHalo = std::pow(std::max(keyDot, 0.0f), 6.0f);
					col += Math::Vector3(6.2f, 6.0f, 5.7f) * keyCore + Math::Vector3(0.65f, 0.65f, 0.68f) * keyHalo;

					pixels[static_cast<size_t>(y) * kW + x] = col;
				}
			}
			return CreateMipmappedEquirectHDR(device, kW, kH, pixels);
		}

		std::shared_ptr<RHI::IGpuTexture> CreateLookdevDaySky(RHI::IRHIDevice& device)
		{
			constexpr uint32_t kW = 1024;
			constexpr uint32_t kH = 512;
			std::vector<Math::Vector3> pixels(static_cast<size_t>(kW) * kH);

			// Align broad atmospheric sky glow strictly to the analytical sun direction (-sun.direction)
			Math::Vector3 sunDir(0.48f, 0.48f, -0.734f);
			sunDir.Normalize();
			const Math::Vector3 horizonCol(0.65f, 0.72f, 0.82f);
			const Math::Vector3 skyHorizonTop(0.98f, 1.02f, 1.10f);
			const Math::Vector3 darkTile(0.35f, 0.37f, 0.42f);
			const Math::Vector3 lightTile(1.05f, 1.10f, 1.20f);
			const float dAngleU = Math::TWO_PI / static_cast<float>(kW);
			const float dAngleV = Math::PI / static_cast<float>(kH);

			for (uint32_t y = 0; y < kH; ++y)
			{
				float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kH);
				float theta = (0.5f - v) * Math::PI;
				float sinT = std::sin(theta);
				float cosT = std::cos(theta);

				for (uint32_t x = 0; x < kW; ++x)
				{
					float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kW);
					float phi = (u - 0.5f) * Math::TWO_PI;
					Math::Vector3 dir(cosT * std::cos(phi), sinT, cosT * std::sin(phi));

					Math::Vector3 col;
					if (dir.y >= 0.0f)
					{
						float tUp = std::pow(std::clamp(dir.y, 0.0f, 1.0f), 0.65f);
						col = Math::Vector3::Lerp(skyHorizonTop, Math::Vector3(0.26f, 0.50f, 0.96f), tUp);
						float sunGlow = std::pow(std::max(dir.Dot(sunDir), 0.0f), 8.0f);
						col += Math::Vector3(0.24f, 0.22f, 0.18f) * sunGlow;
					}
					else if (dir.y >= -0.005f)
					{
						float tBand = std::clamp((dir.y + 0.005f) / 0.005f, 0.0f, 1.0f);
						col = Math::Vector3::Lerp(horizonCol, skyHorizonTop, tBand);
					}
					else
					{
						// Ray-intersect virtual ground plane so smooth chrome sphere reflects the checkerboard floor
						float t = -2.3f / dir.y;
						Math::Vector3 p = dir * t;
						float footprint =
							std::clamp(std::max(t * dAngleU, (t * dAngleV) / std::max(-dir.y, 0.01f)), 0.005f, 1.5f);
						float stepX =
							std::clamp(std::sin(Math::PI * p.x) / std::max(footprint * Math::PI, 0.01f), -1.0f, 1.0f);
						float stepZ =
							std::clamp(std::sin(Math::PI * p.z) / std::max(footprint * Math::PI, 0.01f), -1.0f, 1.0f);
						float checker = 0.5f - 0.5f * stepX * stepZ;
						Math::Vector3 groundCol = Math::Vector3::Lerp(darkTile, lightTile, checker);
						float fog = std::exp(-0.04f * t);
						col = Math::Vector3::Lerp(horizonCol, groundCol, fog);
					}

					pixels[static_cast<size_t>(y) * kW + x] = col;
				}
			}
			return CreateMipmappedEquirectHDR(device, kW, kH, pixels);
		}

		RenderCamera MakeCamera(const Math::Vector3& eye, const Math::Vector3& target, float fovDeg, uint32_t width,
			uint32_t height, float nearZ = 0.1f, float farZ = 200.0f)
		{
			RenderCamera cam{};
			cam.position = eye;
			cam.forward = target - eye;
			cam.forward.Normalize();
			cam.nearZ = nearZ;
			cam.farZ = farZ;
			cam.fov = Math::toRadians(fovDeg);
			cam.aspect = (height > 0) ? (static_cast<float>(width) / static_cast<float>(height)) : (16.0f / 9.0f);
			cam.isOrthographic = false;
			cam.viewMatrix = Math::lookAtLH(eye, target, Math::Vector3(0.0f, 1.0f, 0.0f));
			cam.projMatrix = Math::perspectiveFovLH_ReversedZ(cam.fov, cam.aspect, nearZ, farZ);
			cam.viewProjMatrix = cam.viewMatrix * cam.projMatrix;
			cam.invViewMatrix = cam.viewMatrix.Invert();
			cam.invProjMatrix = cam.projMatrix.Invert();
			cam.invViewProjMatrix = cam.viewProjMatrix.Invert();
			return cam;
		}

		bool ProjectWorldToPixel(const Math::Vector3& worldPos, const RenderCamera& cam, uint32_t width,
			uint32_t height, int& outX, int& outY) noexcept
		{
			Math::Vector4 clip =
				Math::Vector4::Transform(Math::Vector4(worldPos.x, worldPos.y, worldPos.z, 1.0f), cam.viewProjMatrix);
			if (clip.w <= 1e-5f) return false;
			float ndcX = clip.x / clip.w;
			float ndcY = clip.y / clip.w;
			float u = ndcX * 0.5f + 0.5f;
			float v = 0.5f - ndcY * 0.5f;
			if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return false;
			outX =
				std::clamp(static_cast<int>(std::floor(u * static_cast<float>(width))), 0, static_cast<int>(width) - 1);
			outY = std::clamp(static_cast<int>(std::floor(v * static_cast<float>(height))), 0,
				static_cast<int>(height) - 1);
			return true;
		}

		std::shared_ptr<Material> MakeSolidMaterial(const Math::Vector3& linearAlbedo, float roughness, float metallic)
		{
			auto mat = std::make_shared<Material>();
			mat->setBaseColor(Math::Vector4(linearAlbedo.x, linearAlbedo.y, linearAlbedo.z, 1.0f));
			mat->setRoughness(roughness);
			mat->setMetallic(metallic);
			mat->setOcclusionStrength(1.0f);
			return mat;
		}

		void AddPrimitiveMesh(RenderScene& scene, const std::string& meshPath, const Math::Vector3& position,
			const Math::Vector3& rotationEulerDeg, const Math::Vector3& scale, const std::shared_ptr<Material>& mat,
			uint32_t entityId, bool castShadows = true, bool receiveShadows = true)
		{
			RenderMeshInstance inst{};
			Math::Vector3 rad(Math::toRadians(rotationEulerDeg.x), Math::toRadians(rotationEulerDeg.y),
				Math::toRadians(rotationEulerDeg.z));
			inst.world = Math::createTransformEuler(position, rad, scale);
			inst.prevWorld = inst.world;
			inst.entityId = entityId;
			inst.meshPath = meshPath;
			inst.material = mat;
			inst.layer = RenderLayer::Opaque;
			inst.castShadows = castShadows;
			inst.receiveShadows = receiveShadows;
			scene.meshes.push_back(std::move(inst));
		}

		void InitValidationEnvironment(RenderEnvironment& env)
		{
			env = RenderEnvironment{};
			env.renderPipeline = 1; // Deferred PBR
			env.enableTAA = false;
			env.enableFXAA = false;
			env.enableAutoExposure = false;
			env.exposure = 1.0f;
			env.gamma = 2.2f;
			env.contrast = 1.0f;
			env.saturation = 1.0f;
			env.vignetteIntensity = 0.0f;
			env.enableMotionBlur = false;
			env.enableBloom = false;
			env.enableSSR = false;
			env.enableSSS = false;
			env.enableFog = false;
			env.enableBoxProjectedIBL = false;
			env.meshLodBias = -1; // Force LOD0 for exact analytical geometry
			env.ssaoDirectLightInfluence = 0.0f;
			env.debugView = 0;
		}

		void RenderWarmupFrames(SceneRenderer& renderer, const RenderScene& scene, const RenderView& view,
			uint32_t count)
		{
			for (uint32_t i = 0; i < count; ++i)
			{
				renderer.render(scene, view);
			}
		}

		bool CapturePng(SceneRenderer& renderer, const std::string& filePath)
		{
			std::error_code ec;
			std::filesystem::path p(filePath);
			if (p.has_parent_path())
			{
				std::filesystem::create_directories(p.parent_path(), ec);
			}
			return renderer.saveScreenshot(filePath, nullptr);
		}

		// Canonical 24-patch GretagMacbeth ColorChecker sRGB values converted to linear
		constexpr std::array<std::array<uint8_t, 3>, 24> kMacbethSRGB = {
			{{115, 82, 68}, {194, 150, 130}, {98, 122, 157}, {87, 108, 67}, {133, 128, 177}, {103, 189, 170},
				{214, 126, 44}, {80, 91, 166}, {193, 90, 99}, {94, 60, 108}, {157, 188, 64}, {224, 163, 46},
				{56, 61, 150}, {70, 148, 73}, {175, 54, 60}, {231, 199, 31}, {187, 86, 149}, {8, 133, 161},
				{243, 243, 242}, {200, 200, 200}, {160, 160, 160}, {122, 122, 121}, {85, 85, 85}, {52, 52, 52}}};

		inline float SRGBByteToLinear(uint8_t b) noexcept
		{
			float s = static_cast<float>(b) / 255.0f;
			return (s <= 0.04045f) ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
		}

		void BuildTest1Scene(SceneRenderer& renderer, RenderScene& scene, uint32_t w, uint32_t h)
		{
			scene.clear();
			InitValidationEnvironment(scene.environment);
			scene.environment.skyType = SkyType::SkyboxTexture;
			scene.environment.skyboxTexture = CreateUniformWhiteHDRSky(renderer.getDevice());
			scene.environment.skyIntensity = 1.0f;
			scene.environment.enableShadows = false;
			scene.environment.enableSSAO = false;
			scene.environment.enableDDGI = false;
			scene.environment.enableBloom = false;
			scene.environment.enableTonemapping = false;
			scene.environment.tonemapper = TonemapperType::Linear;
			scene.environment.gamma = 1.0f;

			scene.camera = MakeCamera(Math::Vector3(0.0f, 0.0f, -14.0f), Math::Vector3(0.0f, 0.0f, 0.0f), 45.0f, w, h);

			uint32_t entityId = 100;
			for (int row = 0; row < 2; ++row)
			{
				float metallic = static_cast<float>(row);
				float y = (row == 0) ? 0.9f : -0.9f;
				for (int col = 0; col < 11; ++col)
				{
					float roughness = static_cast<float>(col) / 10.0f;
					float x = (static_cast<float>(col) - 5.0f) * 1.5f;
					auto mat = MakeSolidMaterial(Math::Vector3(1.0f, 1.0f, 1.0f), roughness, metallic);
					AddPrimitiveMesh(scene, "builtin:sphere", Math::Vector3(x, y, 0.0f),
						Math::Vector3(0.0f, 0.0f, 0.0f), Math::Vector3(1.0f, 1.0f, 1.0f), mat, entityId++, false,
						false);
				}
			}
		}

		void BuildTest2Scene(SceneRenderer& renderer, RenderScene& scene, uint32_t w, uint32_t h)
		{
			scene.clear();
			InitValidationEnvironment(scene.environment);
			scene.environment.skyType = SkyType::SkyboxTexture;
			scene.environment.skyboxTexture = CreateStudioHDRSky(renderer.getDevice());
			scene.environment.skyIntensity = 0.55f;
			scene.environment.enableShadows = false;
			scene.environment.enableSSAO = false;
			scene.environment.enableDDGI = false;
			scene.environment.tonemapper = TonemapperType::ACES;
			scene.environment.gamma = 2.2f;

			scene.camera = MakeCamera(Math::Vector3(0.0f, 0.0f, -19.5f), Math::Vector3(0.0f, 0.0f, 0.0f), 45.0f, w, h);

			RenderLight dir{};
			dir.type = 0;
			dir.direction = Math::Vector3(-0.32f, -0.42f, 0.849f);
			dir.direction.Normalize();
			dir.color = Math::Vector3(1.0f, 0.99f, 0.98f);
			dir.intensity = 4.2f;
			dir.castShadows = false;
			scene.lights.push_back(dir);

			uint32_t entityId = 200;
			for (int iy = 0; iy < 11; ++iy)
			{
				float metallic = static_cast<float>(iy) / 10.0f;
				float y = (static_cast<float>(iy) - 5.0f) * 1.25f;
				for (int ix = 0; ix < 11; ++ix)
				{
					float roughness = static_cast<float>(ix) / 10.0f;
					float x = (static_cast<float>(ix) - 5.0f) * 1.25f;
					auto mat = MakeSolidMaterial(Math::Vector3(0.8f, 0.8f, 0.8f), roughness, metallic);
					AddPrimitiveMesh(scene, "builtin:sphere", Math::Vector3(x, y, 0.0f),
						Math::Vector3(0.0f, 0.0f, 0.0f), Math::Vector3(1.0f, 1.0f, 1.0f), mat, entityId++, false,
						false);
				}
			}
		}

		void BuildTest3Scene(SceneRenderer& renderer, RenderScene& scene, uint32_t w, uint32_t h)
		{
			scene.clear();
			InitValidationEnvironment(scene.environment);
			scene.environment.skyType = SkyType::SkyboxTexture;
			scene.environment.skyboxTexture = CreateLookdevDaySky(renderer.getDevice());
			scene.environment.skyIntensity = 0.27f;
			scene.environment.enableShadows = true;
			scene.environment.enableSSAO = false;
			scene.environment.enableDDGI = false;
			scene.environment.tonemapper = TonemapperType::ACES;
			scene.environment.gamma = 2.2f;

			scene.camera = MakeCamera(Math::Vector3(0.0f, 0.85f, -8.4f), Math::Vector3(0.0f, 0.35f, 0.0f), 45.0f, w, h);

			RenderLight sun{};
			sun.type = 0;
			sun.direction = Math::Vector3(-0.48f, -0.48f, 0.734f);
			sun.direction.Normalize();
			sun.color = Math::Vector3(1.0f, 1.0f, 1.0f);
			sun.intensity = 2.72f;
			sun.castShadows = true;
			sun.shadowBias = 0.0005f;
			sun.shadowNormalBias = 0.01f;
			sun.shadowDistance = 40.0f;
			scene.lights.push_back(sun);

			// Real 3D checkerboard ground plane at y = -1.5 with derivative AA (receives cast shadows)
			auto groundMat = MakeSolidMaterial(Math::Vector3(1.0f, 1.0f, 1.0f), 0.90f, 0.0f);
			groundMat->setProceduralChecker(true);
			groundMat->setTiling(Math::Vector2(1.0f, 1.0f));
			AddPrimitiveMesh(scene, "builtin:plane", Math::Vector3(0.0f, -1.5f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(80.0f, 1.0f, 80.0f), groundMat, 304, false, true);

			// 3 Calibration spheres: 100% Chrome (M=1, R=0), 18% Middle Gray (R=1), 90% Matte White (R=1)
			AddPrimitiveMesh(scene, "builtin:sphere", Math::Vector3(-1.5f, 1.78f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(1.0f, 1.0f, 1.0f), MakeSolidMaterial(Math::Vector3(1.0f, 1.0f, 1.0f), 0.0f, 1.0f), 300,
				true, true);
			AddPrimitiveMesh(scene, "builtin:sphere", Math::Vector3(0.0f, 1.78f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(1.0f, 1.0f, 1.0f), MakeSolidMaterial(Math::Vector3(0.18f, 0.18f, 0.18f), 1.0f, 0.0f), 301,
				true, true);
			AddPrimitiveMesh(scene, "builtin:sphere", Math::Vector3(1.5f, 1.78f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(1.0f, 1.0f, 1.0f), MakeSolidMaterial(Math::Vector3(0.90f, 0.90f, 0.90f), 1.0f, 0.0f), 302,
				true, true);

			// Dark matte backboard resting directly on the y = -1.5 ground plane
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, -0.27f, 0.12f), Math::Vector3(0, 0, 0),
				Math::Vector3(3.55f, 2.45f, 0.10f), MakeSolidMaterial(Math::Vector3(0.04f, 0.04f, 0.04f), 0.95f, 0.0f),
				303, true, true);

			// 24 Macbeth patches (6x4 grid)
			uint32_t patchId = 310;
			for (int row = 0; row < 4; ++row)
			{
				float y = 0.56f - static_cast<float>(row) * 0.55f;
				for (int col = 0; col < 6; ++col)
				{
					int idx = row * 6 + col;
					float x = (static_cast<float>(col) - 2.5f) * 0.55f;
					Math::Vector3 lin(SRGBByteToLinear(kMacbethSRGB[idx][0]), SRGBByteToLinear(kMacbethSRGB[idx][1]),
						SRGBByteToLinear(kMacbethSRGB[idx][2]));
					AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(x, y, 0.0f), Math::Vector3(0, 0, 0),
						Math::Vector3(0.46f, 0.46f, 0.10f), MakeSolidMaterial(lin, 0.95f, 0.0f), patchId++, true, true);
				}
			}
		}

		void BuildTest4Scene(SceneRenderer&, RenderScene& scene, uint32_t w, uint32_t h)
		{
			scene.clear();
			InitValidationEnvironment(scene.environment);
			scene.environment.skyType = SkyType::CustomColor;
			scene.environment.skyColor = Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			scene.environment.horizonColor = Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			scene.environment.groundColor = Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			scene.environment.ambientColor = Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			scene.environment.skyIntensity = 0.0f;
			scene.environment.enableShadows = true;
			scene.environment.enableSSAO = true;
			scene.environment.ssaoRadius = 0.45f;
			scene.environment.ssaoBias = 0.025f;
			scene.environment.ssaoIntensity = 1.15f;
			scene.environment.tonemapper = TonemapperType::ACES;
			scene.environment.gamma = 2.2f;

			scene.environment.enableDDGI = true;
			scene.environment.ddgiOrigin = Math::Vector3(0.0f, 2.0f, 0.0f);
			scene.environment.ddgiProbeCounts = Math::Vector3(6.0f, 5.0f, 6.0f);
			scene.environment.ddgiProbeSpacing = 0.80f;
			scene.environment.ddgiNormalBias = 0.08f;
			scene.environment.ddgiHysteresis = 0.90f;
			scene.environment.ddgiIntensity = 1.0f;
			scene.environment.ddgiEnergyPreservation = 0.92f;

			scene.camera =
				MakeCamera(Math::Vector3(0.0f, 1.85f, -3.05f), Math::Vector3(0.0f, 1.45f, 0.55f), 68.0f, w, h);

			// Downward ceiling spotlight placed below ceiling (y = 3.90) with wide cone so upper red/green walls
			// receive strong bounce energy
			RenderLight spot{};
			spot.type = 2;
			spot.position = Math::Vector3(0.0f, 3.90f, 0.0f);
			spot.direction = Math::Vector3(0.0f, -1.0f, 0.0f);
			spot.color = Math::Vector3(1.0f, 0.98f, 0.94f);
			spot.intensity = 30.0f;
			spot.range = 10.0f;
			spot.innerConeAngle = Math::toRadians(58.0f);
			spot.outerConeAngle = Math::toRadians(80.0f);
			spot.castShadows = true;
			spot.shadowBias = 0.002f;
			spot.shadowNormalBias = 0.03f;
			scene.lights.push_back(spot);

			auto whiteMat = MakeSolidMaterial(Math::Vector3(0.8f, 0.8f, 0.8f), 0.95f, 0.0f);
			auto redMat = MakeSolidMaterial(Math::Vector3(0.8f, 0.05f, 0.05f), 0.95f, 0.0f);
			auto greenMat = MakeSolidMaterial(Math::Vector3(0.05f, 0.8f, 0.05f), 0.95f, 0.0f);

			// Closed Cornell Box (cavity X[-2.5,2.5], Y[0,4], Z[-2.5,2.5], 0.4m thick walls)
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, -0.2f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(5.8f, 0.4f, 6.8f), whiteMat, 400);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 4.2f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(5.8f, 0.4f, 6.8f), whiteMat, 401);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 2.0f, 2.7f), Math::Vector3(0, 0, 0),
				Math::Vector3(5.8f, 4.8f, 0.4f), whiteMat, 402);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 2.0f, -3.4f), Math::Vector3(0, 0, 0),
				Math::Vector3(5.8f, 4.8f, 0.4f), whiteMat, 403);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(-2.7f, 2.0f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(0.4f, 4.8f, 6.8f), redMat, 404);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(2.7f, 2.0f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(0.4f, 4.8f, 6.8f), greenMat, 405);

			// Two interior white boxes; floor contact bases & direct floor shadows kept inside camera frame
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(-0.65f, 1.0f, 0.55f),
				Math::Vector3(0.0f, -32.0f, 0.0f), Math::Vector3(1.1f, 2.0f, 1.1f), whiteMat, 406);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(1.05f, 0.65f, 0.05f),
				Math::Vector3(0.0f, 18.0f, 0.0f), Math::Vector3(1.0f, 1.3f, 1.0f), whiteMat, 407);
		}

		void BuildTest5Scene(SceneRenderer& renderer, RenderScene& scene, uint32_t w, uint32_t h)
		{
			scene.clear();
			InitValidationEnvironment(scene.environment);
			scene.environment.skyType = SkyType::SkyboxTexture;
			scene.environment.skyboxTexture = CreateLookdevDaySky(renderer.getDevice());
			scene.environment.skyIntensity = 1.0f;
			scene.environment.enableShadows = true;
			scene.environment.enableSSAO = false;
			scene.environment.tonemapper = TonemapperType::ACES;
			scene.environment.gamma = 2.2f;

			// DDGI volume covers both sealed dark room (+-2.5m) AND exterior sunlit space (+-4.9m)
			scene.environment.enableDDGI = true;
			scene.environment.ddgiOrigin = Math::Vector3(0.0f, 2.0f, 0.0f);
			scene.environment.ddgiProbeCounts = Math::Vector3(8.0f, 5.0f, 8.0f);
			scene.environment.ddgiProbeSpacing = 1.25f;
			scene.environment.ddgiNormalBias = 0.08f;
			scene.environment.ddgiHysteresis = 0.90f;
			scene.environment.ddgiIntensity = 1.0f;
			scene.environment.ddgiEnergyPreservation = 0.85f;

			// Camera inside the sealed light-tight room
			scene.camera = MakeCamera(Math::Vector3(0.0f, 1.8f, -1.75f), Math::Vector3(0.0f, 1.35f, 0.8f), 60.0f, w, h);

			// Extreme exterior directional sun (Intensity = 50.0)
			RenderLight sun{};
			sun.type = 0;
			sun.direction = Math::Vector3(-0.40f, -0.75f, 0.525f);
			sun.direction.Normalize();
			sun.color = Math::Vector3(1.0f, 1.0f, 1.0f);
			sun.intensity = 50.0f;
			sun.castShadows = true;
			sun.shadowBias = 0.001f;
			sun.shadowNormalBias = 0.01f;
			sun.shadowDistance = 40.0f;
			scene.lights.push_back(sun);

			auto wallMat = MakeSolidMaterial(Math::Vector3(0.8f, 0.8f, 0.8f), 0.9f, 0.0f);
			auto extGroundMat = MakeSolidMaterial(Math::Vector3(0.7f, 0.7f, 0.7f), 0.95f, 0.0f);

			// Sealed light-tight hollow room with 0.8m thick overlapping walls/floor/roof (cavity +-2.5 in XZ, 0..4 in
			// Y)
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, -0.4f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(6.6f, 0.8f, 6.6f), wallMat, 500);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 4.4f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(6.6f, 0.8f, 6.6f), wallMat, 501);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(-2.9f, 2.0f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(0.8f, 5.6f, 6.6f), wallMat, 502);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(2.9f, 2.0f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(0.8f, 5.6f, 6.6f), wallMat, 503);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 2.0f, 2.9f), Math::Vector3(0, 0, 0),
				Math::Vector3(6.6f, 5.6f, 0.8f), wallMat, 504);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 2.0f, -2.9f), Math::Vector3(0, 0, 0),
				Math::Vector3(6.6f, 5.6f, 0.8f), wallMat, 505);

			// Interior reference box + exterior sunlit plane outside the sealed walls
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 0.65f, 0.75f), Math::Vector3(0, 22.0f, 0),
				Math::Vector3(1.1f, 1.3f, 1.1f), wallMat, 506);
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, -0.95f, 0.0f), Math::Vector3(0, 0, 0),
				Math::Vector3(24.0f, 0.2f, 24.0f), extGroundMat, 507);
		}

		void BuildTest6Scene(SceneRenderer& renderer, RenderScene& scene, uint32_t w, uint32_t h)
		{
			scene.clear();
			InitValidationEnvironment(scene.environment);
			scene.environment.skyType = SkyType::SkyboxTexture;
			scene.environment.skyboxTexture = CreateLookdevDaySky(renderer.getDevice());
			scene.environment.skyIntensity = 0.35f;
			scene.environment.enableShadows = true;
			scene.environment.enableDDGI = false;
			scene.environment.enableSSAO = true;
			scene.environment.ssaoRadius = 0.55f;
			scene.environment.ssaoBias = 0.025f;
			scene.environment.ssaoIntensity = 1.25f;
			scene.environment.ssaoDirectLightInfluence = 0.0f;
			scene.environment.tonemapper = TonemapperType::ACES;
			scene.environment.gamma = 2.2f;

			// Clean ~20 deg camera overlooking open flat ground toward the 90-deg corner crease + shadow-casting
			// floating sphere
			scene.camera =
				MakeCamera(Math::Vector3(0.0f, 2.10f, -2.20f), Math::Vector3(0.0f, 0.35f, 3.00f), 45.0f, w, h);

			RenderLight sun{};
			sun.type = 0;
			sun.direction = Math::Vector3(0.25f, -0.92f, 0.30f);
			sun.direction.Normalize();
			sun.color = Math::Vector3(1.0f, 1.0f, 1.0f);
			sun.intensity = 2.6f;
			sun.castShadows = true;
			sun.shadowBias = 0.0008f;
			sun.shadowNormalBias = 0.01f;
			sun.shadowDistance = 30.0f;
			scene.lights.push_back(sun);

			auto whiteMat = MakeSolidMaterial(Math::Vector3(0.85f, 0.85f, 0.85f), 0.90f, 0.0f);

			// 1. Flat matte white ground plane (top face at y = 0.0)
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, -0.10f, 0.5f), Math::Vector3(0, 0, 0),
				Math::Vector3(12.0f, 0.2f, 12.0f), whiteMat, 600, true, true);
			// 2. Vertical back wall creating a 90-degree corner crease along z = +3.0, y = 0.0
			AddPrimitiveMesh(scene, "builtin:cube", Math::Vector3(0.0f, 1.5f, 3.20f), Math::Vector3(0, 0, 0),
				Math::Vector3(12.0f, 3.0f, 0.4f), whiteMat, 601, true, true);
			// 3. Sphere floating 1.5m in front of the back wall (z = 1.5, wall front = 3.0)
			AddPrimitiveMesh(scene, "builtin:sphere", Math::Vector3(-1.2f, 0.95f, 1.50f), Math::Vector3(0, 0, 0),
				Math::Vector3(0.9f, 0.9f, 0.9f), whiteMat, 602, true, true);
		}

		ValidationTestResult RunTest1WhiteFurnace(SceneRenderer& renderer, const std::string& outputDir)
		{
			ValidationTestResult result{};
			result.testId = 1;
			result.testName = GraphicsValidationSuite::GetTestDisplayName(1);

			RenderScene scene{};
			BuildTest1Scene(renderer, scene, GraphicsValidationSuite::kDefaultWidth,
				GraphicsValidationSuite::kDefaultHeight);
			RenderView view{};
			view.width = GraphicsValidationSuite::kDefaultWidth;
			view.height = GraphicsValidationSuite::kDefaultHeight;

			RenderWarmupFrames(renderer, scene, view, 4);

			std::string pngLit = outputDir + "/test1_white_furnace.png";
			if (CapturePng(renderer, pngLit)) result.screenshotPaths.push_back(pngLit);

			CpuTexture2D hdr{};
			CpuUint2D ids{};
			ReadbackFloatTexture(renderer, renderer.getHDRTexture(), hdr);
			ReadbackUintTexture(renderer, renderer.getEntityIdTexture(), ids);

			float minL = (std::numeric_limits<float>::max)();
			float maxL = -(std::numeric_limits<float>::max)();
			float minDielectricL = minL;
			float maxDielectricL = maxL;
			float minConductorL = minL;
			float maxConductorL = maxL;
			bool allSpheresInRange = true;
			bool anyRimGlow = false;
			bool anyRoughDark = false;
			int validSpheres = 0;

			uint32_t entityId = 100;
			for (int row = 0; row < 2; ++row)
			{
				float y = (row == 0) ? 0.9f : -0.9f;
				for (int col = 0; col < 11; ++col)
				{
					float x = (static_cast<float>(col) - 5.0f) * 1.5f;
					int cx = 0, cy = 0, gx = 0, gy = 0;
					bool okCenter =
						ProjectWorldToPixel(Math::Vector3(x, y, -0.5f), scene.camera, view.width, view.height, cx, cy);
					bool okGrazing = ProjectWorldToPixel(Math::Vector3(x + 0.41f, y, -0.25f), scene.camera, view.width,
						view.height, gx, gy);
					if (okCenter && okGrazing && hdr.valid())
					{
						++validSpheres;
						float lc = Luminance709(hdr.averageBox(cx, cy, 1));
						// Prefer grazing pixel that strictly belongs to this sphere's entityId
						int useGx = gx;
						for (int step = 0; step < 6 && ids.valid() && ids.at(useGx, gy) != entityId; ++step)
						{
							useGx = (useGx > cx) ? (useGx - 1) : (useGx + 1);
						}
						float lg = Luminance709(hdr.at(useGx, gy));

						for (float lum : {lc, lg})
						{
							minL = (std::min)(minL, lum);
							maxL = (std::max)(maxL, lum);
							if (row == 0)
							{
								minDielectricL = (std::min)(minDielectricL, lum);
								maxDielectricL = (std::max)(maxDielectricL, lum);
							}
							else
							{
								minConductorL = (std::min)(minConductorL, lum);
								maxConductorL = (std::max)(maxConductorL, lum);
							}
							if (lum < 0.98f || lum > 1.02f) allSpheresInRange = false;
							if (lum > 1.02f) anyRimGlow = true;
							if (lum < 0.95f) anyRoughDark = true;
						}
					}
					++entityId;
				}
			}

			// Also capture Debug View 5 (White Furnace Error Heatmap)
			scene.environment.debugView = 5;
			renderer.render(scene, view);
			std::string pngHeat = outputDir + "/test1_view5_furnace_heatmap.png";
			if (CapturePng(renderer, pngHeat)) result.screenshotPaths.push_back(pngHeat);

			ValidationCheckResult chkRange{};
			chkRange.name = "All 22 spheres center & grazing luminance in [0.98, 1.02]";
			chkRange.passed = (validSpheres == 22) && allSpheresInRange;
			chkRange.measuredValue = "[" + FormatFloat(minL, 4) + ", " + FormatFloat(maxL, 4) + "]";
			chkRange.expectedRange = "[0.9800, 1.0200]";
			chkRange.details = "Dielectric [" + FormatFloat(minDielectricL, 4) + ", " + FormatFloat(maxDielectricL, 4) +
							   "], Conductor [" + FormatFloat(minConductorL, 4) + ", " + FormatFloat(maxConductorL, 4) +
							   "]" + (anyRimGlow ? " [RIM GLOW > 1.02]" : "") +
							   (anyRoughDark ? " [DARKENING < 0.95]" : "");
			result.checks.push_back(chkRange);

			result.passed = chkRange.passed;
			result.summaryMetrics = "Luminance min=" + FormatFloat(minL, 4) + ", max=" + FormatFloat(maxL, 4) +
									" (Dielectric [" + FormatFloat(minDielectricL, 4) + "," +
									FormatFloat(maxDielectricL, 4) + "], Conductor [" + FormatFloat(minConductorL, 4) +
									"," + FormatFloat(maxConductorL, 4) + "])";
			return result;
		}

		ValidationTestResult RunTest2PBRMatrix(SceneRenderer& renderer, const std::string& outputDir)
		{
			ValidationTestResult result{};
			result.testId = 2;
			result.testName = GraphicsValidationSuite::GetTestDisplayName(2);

			RenderScene scene{};
			BuildTest2Scene(renderer, scene, GraphicsValidationSuite::kDefaultWidth,
				GraphicsValidationSuite::kDefaultHeight);
			RenderView view{};
			view.width = GraphicsValidationSuite::kDefaultWidth;
			view.height = GraphicsValidationSuite::kDefaultHeight;

			RenderWarmupFrames(renderer, scene, view, 4);

			std::string pngMatrix = outputDir + "/validation_pbr_matrix.png";
			std::string pngT2 = outputDir + "/test2_pbr_matrix.png";
			if (CapturePng(renderer, pngMatrix)) result.screenshotPaths.push_back(pngMatrix);
			if (CapturePng(renderer, pngT2)) result.screenshotPaths.push_back(pngT2);
			CapturePng(renderer, "validation_pbr_matrix.png");

			// Measure specular highlight spread using direct-light-only render (isolates analytical BRDF specular lobe
			// & diffuse term)
			RenderScene directOnly = scene;
			directOnly.environment.skyIntensity = 0.0f;
			directOnly.environment.skyType = SkyType::CustomColor;
			directOnly.environment.skyColor = Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			directOnly.environment.horizonColor = Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			directOnly.environment.groundColor = Math::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			RenderWarmupFrames(renderer, directOnly, view, 2);

			CpuTexture2D hdr{};
			CpuUint2D ids{};
			ReadbackFloatTexture(renderer, renderer.getHDRTexture(), hdr);
			ReadbackUintTexture(renderer, renderer.getEntityIdTexture(), ids);

			// Measure effective specular width along X-axis on Conductor row (Metallic = 1.0 -> zero diffuse, pure
			// specular!) Use spread metric: sum(L_px * dist_from_peak_px^2) / sum(L_px) inside each sphere's disk (or
			// FWHM ratio peak vs wing)
			std::vector<float> spreadPx(11, 0.0f);
			float minSpreadDiff = 0.0f;
			if (hdr.valid() && ids.valid())
			{
				for (int ix = 0; ix < 11; ++ix)
				{
					uint32_t sphereEntity = 200u + 10u * 11u + static_cast<uint32_t>(ix); // Row iy=10 (Metallic=1.0)
					float xWorld = (static_cast<float>(ix) - 5.0f) * 1.25f;
					float yWorld = (10.0f - 5.0f) * 1.25f;
					int cx = 0, cy = 0;
					if (!ProjectWorldToPixel(Math::Vector3(xWorld, yWorld, -0.5f), directOnly.camera, view.width,
							view.height, cx, cy))
						continue;

					int peakX = cx, peakY = cy;
					float peakL = -1.0f;
					for (int dy = -20; dy <= 20; ++dy)
					{
						for (int dx = -20; dx <= 20; ++dx)
						{
							int px = cx + dx;
							int py = cy + dy;
							if (ids.at(px, py) != sphereEntity) continue;
							float l = Luminance709(hdr.at(px, py));
							if (l > peakL)
							{
								peakL = l;
								peakX = px;
								peakY = py;
							}
						}
					}

					double sumW = 0.0;
					double sumWR2 = 0.0;
					for (int dy = -20; dy <= 20; ++dy)
					{
						for (int dx = -20; dx <= 20; ++dx)
						{
							int px = cx + dx;
							int py = cy + dy;
							if (ids.at(px, py) != sphereEntity) continue;
							float l = (std::max)(Luminance709(hdr.at(px, py)), 0.0f);
							double r2 = static_cast<double>((px - peakX) * (px - peakX) + (py - peakY) * (py - peakY));
							sumW += l;
							sumWR2 += l * r2;
						}
					}
					spreadPx[ix] = (sumW > 1e-6) ? static_cast<float>(std::sqrt(sumWR2 / sumW)) : 0.0f;
				}
			}

			// Verify monotonic specular highlight spread across increasing roughness samples [0.1, 0.3, 0.5, 0.7, 0.9]
			const std::array<int, 5> sampleCols = {1, 3, 5, 7, 9};
			bool monotonicWidth = true;
			minSpreadDiff = 999.0f;
			for (size_t i = 1; i < sampleCols.size(); ++i)
			{
				float diff = spreadPx[sampleCols[i]] - spreadPx[sampleCols[i - 1]];
				minSpreadDiff = (std::min)(minSpreadDiff, diff);
				if (diff <= 0.0f) monotonicWidth = false;
			}

			// Verify zero diffuse contribution at Metallic=1.0 vs Dielectric Metallic=0.0 at Roughness=0.05
			// off-specular limb
			float metalOffPeakL = 999.0f;
			float dielecOffPeakL = 0.0f;
			{
				int cxM = 0, cyM = 0;
				ProjectWorldToPixel(Math::Vector3((0.0f - 5.0f) * 1.25f, (10.0f - 5.0f) * 1.25f, -0.5f),
					directOnly.camera, view.width, view.height, cxM, cyM);
				metalOffPeakL = Luminance709(hdr.averageBox(cxM - 6, cyM + 6, 1));

				int cxD = 0, cyD = 0;
				ProjectWorldToPixel(Math::Vector3((0.0f - 5.0f) * 1.25f, (0.0f - 5.0f) * 1.25f, -0.5f),
					directOnly.camera, view.width, view.height, cxD, cyD);
				dielecOffPeakL = Luminance709(hdr.averageBox(cxD - 6, cyD + 6, 1));
			}

			ValidationCheckResult chkWidth{};
			chkWidth.name = "Monotonic specular highlight width along Roughness X-axis";
			chkWidth.passed = monotonicWidth;
			chkWidth.measuredValue = "r[0.1..0.9] RMS px = " + FormatFloat(spreadPx[1], 2) + " < " +
									 FormatFloat(spreadPx[3], 2) + " < " + FormatFloat(spreadPx[5], 2) + " < " +
									 FormatFloat(spreadPx[7], 2) + " < " + FormatFloat(spreadPx[9], 2);
			chkWidth.expectedRange = "Strictly increasing";
			chkWidth.details = "Min step delta = " + FormatFloat(minSpreadDiff, 3) + " px";
			result.checks.push_back(chkWidth);

			ValidationCheckResult chkZeroDiff{};
			chkZeroDiff.name = "Zero diffuse contribution at Metallic = 1.0 (off-peak Roughness=0.0)";
			chkZeroDiff.passed = (metalOffPeakL < 0.002f) && (dielecOffPeakL > 0.10f);
			chkZeroDiff.measuredValue =
				"M=1: " + FormatFloat(metalOffPeakL, 5) + ", M=0: " + FormatFloat(dielecOffPeakL, 4);
			chkZeroDiff.expectedRange = "M=1 < 0.00200, M=0 > 0.1000";
			chkZeroDiff.details = "Off-specular lit face radiance under zero ambient";
			result.checks.push_back(chkZeroDiff);

			result.passed = chkWidth.passed && chkZeroDiff.passed;
			result.summaryMetrics = "Highlight RMS px [0.1,0.5,0.9]=[" + FormatFloat(spreadPx[1], 2) + ", " +
									FormatFloat(spreadPx[5], 2) + ", " + FormatFloat(spreadPx[9], 2) +
									"], M=1 off-peak=" + FormatFloat(metalOffPeakL, 5);
			return result;
		}

		ValidationTestResult RunTest3LookdevMacbeth(SceneRenderer& renderer, const std::string& outputDir)
		{
			ValidationTestResult result{};
			result.testId = 3;
			result.testName = GraphicsValidationSuite::GetTestDisplayName(3);

			RenderScene scene{};
			BuildTest3Scene(renderer, scene, GraphicsValidationSuite::kDefaultWidth,
				GraphicsValidationSuite::kDefaultHeight);
			RenderView view{};
			view.width = GraphicsValidationSuite::kDefaultWidth;
			view.height = GraphicsValidationSuite::kDefaultHeight;

			RenderWarmupFrames(renderer, scene, view, 4);

			std::string pngPath = outputDir + "/test3_lookdev_macbeth.png";
			if (CapturePng(renderer, pngPath)) result.screenshotPaths.push_back(pngPath);

			CpuTexture2D hdr{};
			CpuTexture2D ldr{};
			ReadbackFloatTexture(renderer, renderer.getHDRTexture(), hdr);
			ReadbackFloatTexture(renderer, renderer.getFinalLDRTexture(), ldr);

			// Sample lit hemisphere of the 18% middle gray ball (entity 301 at (0, 1.78, 0), front-upper-right toward
			// light)
			int gx = 0, gy = 0;
			ProjectWorldToPixel(Math::Vector3(0.07f, 1.90f, -0.48f), scene.camera, view.width, view.height, gx, gy);
			float gray18HDR = hdr.valid() ? Luminance709(hdr.averageBox(gx, gy, 2)) : 0.0f;

			// Sample bottom 6 grayscale Macbeth swatches (entities 328..333) from post-tonemapped LDR buffer
			std::array<float, 6> patchLuma{};
			bool monotonic = true;
			bool noClipping = true;
			for (int col = 0; col < 6; ++col)
			{
				float x = (static_cast<float>(col) - 2.5f) * 0.55f;
				float y = 0.56f - 3.0f * 0.55f;
				int px = 0, py = 0;
				ProjectWorldToPixel(Math::Vector3(x, y, -0.05f), scene.camera, view.width, view.height, px, py);
				float lum = ldr.valid() ? Luminance709(ldr.averageBox(px, py, 3)) : 0.0f;
				patchLuma[col] = lum;
				if (lum <= 0.01f || lum >= 0.99f) noClipping = false;
				if (col > 0 && lum >= patchLuma[col - 1]) monotonic = false;
			}

			ValidationCheckResult chk18{};
			chk18.name = "Pre-tonemapped HDR luminance on 18% middle gray sphere near 0.18 * intensity";
			chk18.passed = (gray18HDR >= 0.15f && gray18HDR <= 0.21f);
			chk18.measuredValue = FormatFloat(gray18HDR, 4);
			chk18.expectedRange = "[0.1500, 0.2100] (target ~0.1800)";
			chk18.details = "Lit hemisphere linear HDR luminance under 1.0 sun + daylight IBL";
			result.checks.push_back(chk18);

			ValidationCheckResult chkMono{};
			chkMono.name = "Post-tonemapped Macbeth bottom 6 grayscale swatches strictly monotonic & unclipped";
			chkMono.passed = monotonic && noClipping;
			chkMono.measuredValue = FormatFloat(patchLuma[0], 3) + " > " + FormatFloat(patchLuma[1], 3) + " > " +
									FormatFloat(patchLuma[2], 3) + " > " + FormatFloat(patchLuma[3], 3) + " > " +
									FormatFloat(patchLuma[4], 3) + " > " + FormatFloat(patchLuma[5], 3);
			chkMono.expectedRange = "Strictly decreasing, all in (0.01, 0.99)";
			chkMono.details = noClipping ? "No 0.0 or 1.0 clipping detected" : "Clipping detected";
			result.checks.push_back(chkMono);

			result.passed = chk18.passed && chkMono.passed;
			result.summaryMetrics = "18% Gray HDR=" + FormatFloat(gray18HDR, 4) + ", Macbeth Gray LDR=[" +
									FormatFloat(patchLuma[0], 3) + ".." + FormatFloat(patchLuma[5], 3) + "]";
			return result;
		}

		ValidationTestResult RunTest4DDGICornell(SceneRenderer& renderer, const std::string& outputDir)
		{
			ValidationTestResult result{};
			result.testId = 4;
			result.testName = GraphicsValidationSuite::GetTestDisplayName(4);

			RenderScene scene{};
			BuildTest4Scene(renderer, scene, GraphicsValidationSuite::kDefaultWidth,
				GraphicsValidationSuite::kDefaultHeight);
			RenderView view{};
			view.width = GraphicsValidationSuite::kDefaultWidth;
			view.height = GraphicsValidationSuite::kDefaultHeight;

			renderer.resetDDGIHistory();
			RenderWarmupFrames(renderer, scene, view, 120);

			std::string mainShot = outputDir + "/test4_ddgi_cornell.jpg";
			if (CapturePng(renderer, mainShot)) result.screenshotPaths.push_back(mainShot);

			CpuTexture2D hdr{};
			CpuTexture2D atlas{};
			ReadbackFloatTexture(renderer, renderer.getHDRTexture(), hdr);
			ReadbackFloatTexture(renderer, renderer.getDDGIRadianceAtlas(), atlas);

			// 1. Ceiling pixel luminance (receives 0 direct light; solely multi-bounce DDGI)
			int ceilX = 0, ceilY = 0;
			const bool ceilProjected = ProjectWorldToPixel(Math::Vector3(0.0f, 3.99f, 2.2f), scene.camera, view.width,
				view.height, ceilX, ceilY);
			Math::Vector4 ceilColor =
				(ceilProjected && hdr.valid()) ? hdr.averageBox(ceilX, ceilY, 2) : Math::Vector4(0, 0, 0, 0);
			float ceilLum = Luminance709(ceilColor);

			// 2. Left white box face facing the red wall (-X rotated -32 deg -> center near (-1.08, 1.0, 0.25))
			int boxX = 0, boxY = 0;
			ProjectWorldToPixel(Math::Vector3(-1.05f, 1.0f, 0.20f), scene.camera, view.width, view.height, boxX, boxY);
			Math::Vector4 bleedColor = hdr.valid() ? hdr.averageBox(boxX, boxY, 2) : Math::Vector4(0, 0, 0, 0);
			bool redBleedPass =
				(bleedColor.x > bleedColor.y * 1.5f) && (bleedColor.x > bleedColor.z * 1.5f) && (bleedColor.x > 0.01f);

			// 3. Verify octahedral 1-texel border wrap matching wrapped opposite interior texels in DDGI radiance atlas
			bool borderMatch = true;
			float maxBorderErr = 0.0f;
			if (atlas.valid())
			{
				const uint32_t probeCountX = 6, probeCountY = 5, probeCountZ = 6;
				const uint32_t tileSize = 8; // 6x6 interior + 1px border
				for (uint32_t iz = 0; iz < probeCountZ; ++iz)
				{
					for (uint32_t iy = 0; iy < probeCountY; ++iy)
					{
						for (uint32_t ix = 0; ix < probeCountX; ++ix)
						{
							uint32_t ox = (ix + iz * probeCountX) * tileSize;
							uint32_t oy = iy * tileSize;

							// Check corners & edges against DDGICommon.hlsli ddgiWrapBorderTexelCoord(localXY, 8)
							for (int ly = 0; ly < 8; ++ly)
							{
								for (int lx = 0; lx < 8; ++lx)
								{
									if (lx >= 1 && lx <= 6 && ly >= 1 && ly <= 6) continue;
									int mx = lx, my = ly;
									if (lx == 0 && ly == 0)
									{
										mx = 6;
										my = 6;
									}
									else if (lx == 7 && ly == 0)
									{
										mx = 1;
										my = 6;
									}
									else if (lx == 0 && ly == 7)
									{
										mx = 6;
										my = 1;
									}
									else if (lx == 7 && ly == 7)
									{
										mx = 1;
										my = 1;
									}
									else if (lx == 0)
									{
										mx = 1;
										my = 7 - ly;
									}
									else if (lx == 7)
									{
										mx = 6;
										my = 7 - ly;
									}
									else if (ly == 0)
									{
										mx = 7 - lx;
										my = 1;
									}
									else if (ly == 7)
									{
										mx = 7 - lx;
										my = 6;
									}

									Math::Vector4 b = atlas.at(static_cast<int>(ox) + lx, static_cast<int>(oy) + ly);
									Math::Vector4 interior =
										atlas.at(static_cast<int>(ox) + mx, static_cast<int>(oy) + my);
									float err = (std::max)({std::abs(b.x - interior.x), std::abs(b.y - interior.y),
										std::abs(b.z - interior.z)});
									maxBorderErr = (std::max)(maxBorderErr, err);
									if (err > 1e-3f) borderMatch = false;
								}
							}
						}
					}
				}
			}
			else
			{
				borderMatch = false;
			}

			// Capture Phase 3 debug views on Cornell Box (View 1 clay, View 3 raw DDGI, View 4 DDGI probe spheres)
			scene.environment.debugView = 1;
			renderer.render(scene, view);
			if (CapturePng(renderer, outputDir + "/test4_view1_clay.jpg"))
				result.screenshotPaths.push_back(outputDir + "/test4_view1_clay.jpg");

			scene.environment.debugView = 3;
			renderer.render(scene, view);
			if (CapturePng(renderer, outputDir + "/test4_view3_ddgi_irradiance.png"))
				result.screenshotPaths.push_back(outputDir + "/test4_view3_ddgi_irradiance.png");

			scene.environment.debugView = 4;
			renderer.render(scene, view);
			if (CapturePng(renderer, outputDir + "/test4_view4_ddgi_probes.jpg"))
				result.screenshotPaths.push_back(outputDir + "/test4_view4_ddgi_probes.jpg");

			ValidationCheckResult chkCeil{};
			chkCeil.name = "Cornell Box indirect ceiling linear luminance > 0.02";
			chkCeil.passed = (ceilLum > 0.02f);
			chkCeil.measuredValue = FormatFloat(ceilLum, 4);
			chkCeil.expectedRange = "> 0.0200";
			chkCeil.details = "RGB = (" + FormatFloat(ceilColor.x, 4) + ", " + FormatFloat(ceilColor.y, 4) + ", " +
							  FormatFloat(ceilColor.z, 4) + ")";
			result.checks.push_back(chkCeil);

			ValidationCheckResult chkBleed{};
			chkBleed.name = "Left white box red color bleeding (R > 1.5*G and R > 1.5*B)";
			chkBleed.passed = redBleedPass;
			chkBleed.measuredValue = "R=" + FormatFloat(bleedColor.x, 4) + ", G=" + FormatFloat(bleedColor.y, 4) +
									 ", B=" + FormatFloat(bleedColor.z, 4);
			chkBleed.expectedRange = "R/G > 1.50 and R/B > 1.50";
			chkBleed.details = "Ratios R/G=" + FormatFloat(bleedColor.x / (std::max)(bleedColor.y, 1e-4f), 2) +
							   ", R/B=" + FormatFloat(bleedColor.x / (std::max)(bleedColor.z, 1e-4f), 2);
			result.checks.push_back(chkBleed);

			ValidationCheckResult chkBorder{};
			chkBorder.name = "Octahedral probe border texels match wrapped opposite edges";
			chkBorder.passed = borderMatch;
			chkBorder.measuredValue = "Max border delta = " + FormatFloat(maxBorderErr, 6);
			chkBorder.expectedRange = "<= 0.001000";
			chkBorder.details = "Verified all 180 DDGI probe 8x8 tiles";
			result.checks.push_back(chkBorder);

			result.passed = chkCeil.passed && chkBleed.passed && chkBorder.passed;
			result.summaryMetrics = "Ceiling L=" + FormatFloat(ceilLum, 4) +
									", BoxBleed R/G=" + FormatFloat(bleedColor.x / (std::max)(bleedColor.y, 1e-4f), 2) +
									", BorderMaxErr=" + FormatFloat(maxBorderErr, 6);
			return result;
		}

		ValidationTestResult RunTest5DDGIDarkRoom(SceneRenderer& renderer, const std::string& outputDir)
		{
			ValidationTestResult result{};
			result.testId = 5;
			result.testName = GraphicsValidationSuite::GetTestDisplayName(5);

			RenderScene scene{};
			BuildTest5Scene(renderer, scene, GraphicsValidationSuite::kDefaultWidth,
				GraphicsValidationSuite::kDefaultHeight);
			RenderView view{};
			view.width = GraphicsValidationSuite::kDefaultWidth;
			view.height = GraphicsValidationSuite::kDefaultHeight;

			renderer.resetDDGIHistory();
			RenderWarmupFrames(renderer, scene, view, 120);

			std::string pngMain = outputDir + "/test5_ddgi_dark_room.png";
			if (CapturePng(renderer, pngMain)) result.screenshotPaths.push_back(pngMain);

			CpuTexture2D hdr{};
			ReadbackFloatTexture(renderer, renderer.getHDRTexture(), hdr);

			float maxLum = 0.0f;
			int maxX = 0, maxY = 0;
			if (hdr.valid())
			{
				for (uint32_t y = 0; y < hdr.height; ++y)
				{
					for (uint32_t x = 0; x < hdr.width; ++x)
					{
						float lum = Luminance709(hdr.pixels[static_cast<size_t>(y) * hdr.width + x]);
						if (lum > maxLum)
						{
							maxLum = lum;
							maxX = static_cast<int>(x);
							maxY = static_cast<int>(y);
						}
					}
				}
			}

			scene.environment.debugView = 4;
			renderer.render(scene, view);
			if (CapturePng(renderer, outputDir + "/test5_view4_ddgi_probes.png"))
				result.screenshotPaths.push_back(outputDir + "/test5_view4_ddgi_probes.png");

			ValidationCheckResult chkLeak{};
			chkLeak.name = "Sealed dark room maximum HDR luminance < 0.001 under 50.0 exterior sun";
			chkLeak.passed = hdr.valid() && (maxLum < 0.001f);
			chkLeak.measuredValue = FormatFloat(maxLum, 6);
			chkLeak.expectedRange = "< 0.001000";
			chkLeak.details = (maxLum >= 0.001f)
								  ? ("FAIL at pixel (" + std::to_string(maxX) + "," + std::to_string(maxY) +
										"): check DDGI Chebyshev bias, normalBias/viewBias, back-face detection, or "
										"probe relocation inside wall geometry")
								  : ("Zero light/shadow leakage across 120 DDGI frames (max pixel at " +
										std::to_string(maxX) + "," + std::to_string(maxY) + ")");
			result.checks.push_back(chkLeak);

			result.passed = chkLeak.passed;
			result.summaryMetrics = "Max interior luminance = " + FormatFloat(maxLum, 6);
			return result;
		}

		ValidationTestResult RunTest6SSAOHaloCrevice(SceneRenderer& renderer, const std::string& outputDir)
		{
			ValidationTestResult result{};
			result.testId = 6;
			result.testName = GraphicsValidationSuite::GetTestDisplayName(6);

			RenderScene scene{};
			BuildTest6Scene(renderer, scene, GraphicsValidationSuite::kDefaultWidth,
				GraphicsValidationSuite::kDefaultHeight);
			RenderView view{};
			view.width = GraphicsValidationSuite::kDefaultWidth;
			view.height = GraphicsValidationSuite::kDefaultHeight;

			RenderWarmupFrames(renderer, scene, view, 4);

			if (CapturePng(renderer, outputDir + "/test6_ssao_scene.jpg"))
				result.screenshotPaths.push_back(outputDir + "/test6_ssao_scene.jpg");
			CapturePng(renderer, outputDir + "/test6_ssao_scene.png");

			CpuTexture2D hdrWithSSAO{};
			CpuTexture2D ssaoRaw{};
			CpuTexture2D ssaoBlurred{};
			CpuUint2D ids{};
			ReadbackFloatTexture(renderer, renderer.getHDRTexture(), hdrWithSSAO);
			ReadbackFloatTexture(renderer, renderer.getSSAORawTexture(), ssaoRaw);
			ReadbackFloatTexture(renderer, renderer.getSSAOBlurredTexture(), ssaoBlurred);
			ReadbackUintTexture(renderer, renderer.getEntityIdTexture(), ids);

			// 1. Flat open ground plane check (mid-ground + foreground bottom strip inside camera frustum)
			int flatX = 0, flatY = 0;
			ProjectWorldToPixel(Math::Vector3(0.5f, 0.0f, 1.2f), scene.camera, view.width, view.height, flatX, flatY);
			float midGrazingSSAO = ssaoRaw.valid() ? ssaoRaw.averageBox(flatX, flatY, 2).x : 0.0f;
			float fgGrazingSSAO =
				ssaoRaw.valid()
					? ssaoRaw.averageBox(static_cast<int>(view.width / 2), static_cast<int>(view.height) - 14, 2).x
					: 0.0f;
			float grazingSSAO = (std::min)(midGrazingSSAO, fgGrazingSSAO);

			// 2. 90-degree floor-wall corner crease check around (1.0f, 0.01f, 2.99f)
			int creaseX = 0, creaseY = 0;
			ProjectWorldToPixel(Math::Vector3(1.0f, 0.01f, 2.99f), scene.camera, view.width, view.height, creaseX,
				creaseY);
			float minCreaseSSAO = 1.0f;
			if (ssaoRaw.valid())
			{
				for (int dy = -6; dy <= 6; ++dy)
				{
					for (int dx = -4; dx <= 4; ++dx)
					{
						minCreaseSSAO = (std::min)(minCreaseSSAO, ssaoRaw.at(creaseX + dx, creaseY + dy).x);
					}
				}
			}

			// 3. Depth discontinuity halo check around silhouette of floating sphere (entity 602) against back wall
			// (entity 601)
			float minBorderWallSSAO = 1.0f;
			int borderSampleCount = 0;
			if (ids.valid() && ssaoBlurred.valid())
			{
				int creaseTopX = 0, creaseTopY = creaseY;
				ProjectWorldToPixel(Math::Vector3(1.0f, 0.25f, 2.99f), scene.camera, view.width, view.height,
					creaseTopX, creaseTopY);
				int spX = 0, spY = 0;
				ProjectWorldToPixel(Math::Vector3(-1.2f, 0.95f, 1.50f), scene.camera, view.width, view.height, spX,
					spY);
				for (int y = std::max(4, spY - 90); y <= std::min(static_cast<int>(view.height) - 5, spY + 90); ++y)
				{
					for (int x = std::max(4, spX - 90); x <= std::min(static_cast<int>(view.width) - 5, spX + 90); ++x)
					{
						if (ids.at(x, y) != 601u) continue; // Back wall only
						bool nearSphere = false;
						for (int oy = -3; oy <= 3 && !nearSphere; ++oy)
						{
							for (int ox = -3; ox <= 3; ++ox)
							{
								if (ids.at(x + ox, y + oy) == 602u)
								{
									nearSphere = true;
									break;
								}
							}
						}
						if (nearSphere)
						{
							// Check clear of the lower 0.25m floor-wall 90-deg corner crease band
							if (y < creaseTopY)
							{
								minBorderWallSSAO = (std::min)(minBorderWallSSAO, ssaoBlurred.at(x, y).x);
								++borderSampleCount;
							}
						}
					}
				}
			}

			// 4. Direct light isolation check: toggle SSAO ON vs OFF on directly sunlit open flat plane (1.2, 0.0, 1.4)
			RenderScene sceneNoSSAO = scene;
			sceneNoSSAO.environment.enableSSAO = false;
			RenderWarmupFrames(renderer, sceneNoSSAO, view, 2);
			CpuTexture2D hdrNoSSAO{};
			ReadbackFloatTexture(renderer, renderer.getHDRTexture(), hdrNoSSAO);

			int sunX = 0, sunY = 0;
			ProjectWorldToPixel(Math::Vector3(1.2f, 0.0f, 1.4f), scene.camera, view.width, view.height, sunX, sunY);
			float lumSSAOOn = hdrWithSSAO.valid() ? Luminance709(hdrWithSSAO.averageBox(sunX, sunY, 2)) : 0.0f;
			float lumSSAOOff = hdrNoSSAO.valid() ? Luminance709(hdrNoSSAO.averageBox(sunX, sunY, 2)) : 0.0f;
			float relDelta = std::abs(lumSSAOOn - lumSSAOOff) / (std::max)(lumSSAOOff, 1e-4f);

			// Capture Debug View 2 (Raw SSAO Buffer)
			scene.environment.debugView = 2;
			RenderWarmupFrames(renderer, scene, view, 2);
			if (CapturePng(renderer, outputDir + "/test6_view2_ssao_raw.png"))
				result.screenshotPaths.push_back(outputDir + "/test6_view2_ssao_raw.png");

			ValidationCheckResult chkGrazing{};
			chkGrazing.name = "Flat ground plane at 15 deg grazing angle raw SSAO >= 0.99";
			chkGrazing.passed = (grazingSSAO >= 0.99f);
			chkGrazing.measuredValue = FormatFloat(grazingSSAO, 4);
			chkGrazing.expectedRange = ">= 0.9900";
			chkGrazing.details = "No self-occlusion acne or banding on grazing open surface";
			result.checks.push_back(chkGrazing);

			ValidationCheckResult chkCrease{};
			chkCrease.name = "90-degree corner crease raw SSAO < 0.65";
			chkCrease.passed = (minCreaseSSAO < 0.65f);
			chkCrease.measuredValue = FormatFloat(minCreaseSSAO, 4);
			chkCrease.expectedRange = "< 0.6500";
			chkCrease.details = "Strong contact occlusion inside floor-wall 90 deg crease";
			result.checks.push_back(chkCrease);

			ValidationCheckResult chkHalo{};
			chkHalo.name = "Floating sphere back-wall silhouette border SSAO >= 0.98 (no dark halo)";
			chkHalo.passed = (borderSampleCount > 0) && (minBorderWallSSAO >= 0.98f);
			chkHalo.measuredValue =
				FormatFloat(minBorderWallSSAO, 4) + " (" + std::to_string(borderSampleCount) + " px)";
			chkHalo.expectedRange = ">= 0.9800";
			chkHalo.details = "Bilateral blur depth-stopping weight & range check around foreground sphere";
			result.checks.push_back(chkHalo);

			ValidationCheckResult chkIsolation{};
			chkIsolation.name = "Direct light isolation (SSAO ON vs OFF delta < 1% on sunlit plane)";
			chkIsolation.passed = (relDelta < 0.01f);
			chkIsolation.measuredValue = FormatFloat(relDelta * 100.0f, 3) + "%";
			chkIsolation.expectedRange = "< 1.000%";
			chkIsolation.details = "ON=" + FormatFloat(lumSSAOOn, 4) + ", OFF=" + FormatFloat(lumSSAOOff, 4);
			result.checks.push_back(chkIsolation);

			result.passed = chkGrazing.passed && chkCrease.passed && chkHalo.passed && chkIsolation.passed;
			result.summaryMetrics = "Grazing=" + FormatFloat(grazingSSAO, 4) +
									", Crease=" + FormatFloat(minCreaseSSAO, 4) +
									", HaloBorder=" + FormatFloat(minBorderWallSSAO, 4) +
									", DirectDelta=" + FormatFloat(relDelta * 100.0f, 3) + "%";
			return result;
		}
	}

	std::string GraphicsValidationSuite::GetTestDisplayName(uint32_t testId)
	{
		switch (testId)
		{
			case 1:
				return "Test 1: White Furnace Energy Conservation";
			case 2:
				return "Test 2: Khronos Metallic-Roughness Calibration Matrix";
			case 3:
				return "Test 3: Lookdev Exposure & Macbeth ColorChecker Rig";
			case 4:
				return "Test 4: DDGI Multi-Bounce & Color Bleeding (Cornell Box)";
			case 5:
				return "Test 5: DDGI Light & Shadow Leak Stress Test";
			case 6:
				return "Test 6: SSAO Crevice, Halo, and Grazing-Angle Test";
			default:
				return "Unknown Validation Test";
		}
	}

	std::string GraphicsValidationSuite::GetDebugViewDisplayName(uint32_t debugView)
	{
		switch (debugView)
		{
			case 0:
				return "View 0: Final Lit + Tonemapped";
			case 1:
				return "View 1: BaseColor / Albedo Clay Override (0.8 Gray)";
			case 2:
				return "View 2: Raw SSAO Buffer (Grayscale)";
			case 3:
				return "View 3: Raw DDGI Diffuse Irradiance Only";
			case 4:
				return "View 4: DDGI Probe Debug Spheres";
			case 5:
				return "View 5: White Furnace Error Heatmap";
			default:
				return "Legacy / Extended View";
		}
	}

	bool GraphicsValidationSuite::BuildTestScene(uint32_t testId, SceneRenderer& renderer, RenderScene& outScene,
		uint32_t width, uint32_t height)
	{
		switch (testId)
		{
			case 1:
				BuildTest1Scene(renderer, outScene, width, height);
				return true;
			case 2:
				BuildTest2Scene(renderer, outScene, width, height);
				return true;
			case 3:
				BuildTest3Scene(renderer, outScene, width, height);
				return true;
			case 4:
				BuildTest4Scene(renderer, outScene, width, height);
				return true;
			case 5:
				BuildTest5Scene(renderer, outScene, width, height);
				return true;
			case 6:
				BuildTest6Scene(renderer, outScene, width, height);
				return true;
			default:
				return false;
		}
	}

	ValidationTestResult GraphicsValidationSuite::RunSingleTest(uint32_t testId, SceneRenderer& renderer,
		const std::string& outputDir)
	{
		std::error_code ec;
		std::filesystem::create_directories(outputDir, ec);
		renderer.resize(kDefaultWidth, kDefaultHeight);

		switch (testId)
		{
			case 1:
				return RunTest1WhiteFurnace(renderer, outputDir);
			case 2:
				return RunTest2PBRMatrix(renderer, outputDir);
			case 3:
				return RunTest3LookdevMacbeth(renderer, outputDir);
			case 4:
				return RunTest4DDGICornell(renderer, outputDir);
			case 5:
				return RunTest5DDGIDarkRoom(renderer, outputDir);
			case 6:
				return RunTest6SSAOHaloCrevice(renderer, outputDir);
			default:
			{
				ValidationTestResult invalid{};
				invalid.testId = testId;
				invalid.testName = "Invalid Validation Test ID";
				invalid.passed = false;
				return invalid;
			}
		}
	}

	ValidationSuiteReport GraphicsValidationSuite::RunAll(SceneRenderer& renderer, const std::string& outputDir)
	{
		ValidationSuiteReport report{};
		report.allPassed = true;
		for (uint32_t id = 1; id <= 6; ++id)
		{
			ValidationTestResult tr = RunSingleTest(id, renderer, outputDir);
			if (!tr.passed)
			{
				report.allPassed = false;
			}
			DF_LOG_INFO("GfxValidation", "[{}] {} -> {}", tr.passed ? "PASS" : "FAIL", tr.testName, tr.summaryMetrics);
			for (const auto& c : tr.checks)
			{
				DF_LOG_INFO("GfxValidation", "  - [{}] {} | measured={} | expected={} | {}", c.passed ? "PASS" : "FAIL",
					c.name, c.measuredValue, c.expectedRange, c.details);
			}
			report.results.push_back(std::move(tr));
		}

		std::string reportPath = outputDir + "/validation_report.md";
		WriteReportMarkdown(report, reportPath);
		WriteReportMarkdown(report, "validation_report.md");
		report.reportMarkdownPath = reportPath;
		return report;
	}

	bool GraphicsValidationSuite::WriteReportMarkdown(const ValidationSuiteReport& report, const std::string& filePath)
	{
		std::error_code ec;
		std::filesystem::path p(filePath);
		if (p.has_parent_path())
		{
			std::filesystem::create_directories(p.parent_path(), ec);
		}

		std::ofstream out(filePath, std::ios::trunc);
		if (!out.is_open()) return false;

		out << "# DarkFire Graphics Validation & Rendering Benchmark Report\n\n";
		out << "**Overall Status:** " << (report.allPassed ? "PASS" : "FAIL") << "\n\n";

		out << "## 1. Static Shader & Pipeline Audit Fixes Applied\n";
		out << "- **Texture Color Space Invariants:** Emissive/emission stems added to `BC7_UNORM_SRGB` cooking "
			   "(`Tools/dfcook/CookTextures.cpp`); `SceneRendererTextureLoader.cpp` respects `sRGB` flag for "
			   "`BC1`/`BC3`/`BC7` (`_SRGB` vs `_UNORM`), keeping `Normal`/`Roughness`/`Metallic`/`AO`/`BRDF_LUT` "
			   "strictly linear.\n";
		out << "- **BRDF & IBL Energy Conservation:** Perceptual roughness squared (`a = roughness^2`) cleanly guarded "
			   "in GGX NDF & Smith/Walter Geometry (`Engine/Shaders/BRDF.hlsli`); lowered minimum material roughness "
			   "clamp to `0.0` (`Engine/Renderer/Material.h`) and shader `0.01f`; added Fdez-Aguera multi-scattering "
			   "IBL compensation (`evaluateIBLMultiScatter`) and analytical direct multi-scatter scale "
			   "(`Engine/Shaders/Lighting.hlsli`), plus removed `horizonOcclusion` / `skyVisibility` darkening on "
			   "unoccluded exterior surfaces.\n";
		out << "- **Lighting Composition & SSAO Isolation:** Zeroed `ssaoDirectLightInfluence` default (`0.0f` in "
			   "`RenderingComponents.h` / `RenderScene.h`); isolated `ao`/`SSAO` strictly to indirect diffuse/specular "
			   "ambient (`Lighting.hlsli`); refined grazing-angle bias and hard depth-discontinuity bilateral blur "
			   "weights (`SSAOPS.hlsl` / `SSAOBlurPS.hlsl`).\n";
		out << "- **DDGI Multi-Bounce, Bindings & Leak Prevention:** Fixed `g_TextureDDGIDepth` declaration in "
			   "`Engine/Shaders/Common.hlsli` (`Texture2D<float2>`) to match `ddgiSampleVolume` (`error X3017` across "
			   "5 lighting PS shaders); implemented analytical scene primitive raytracing (`DDGICommon.hlsli`), "
			   "trapped-probe marking (`alpha=0, depth=0`), recursive multi-bounce irradiance "
			   "(`DDGIRadianceGatherCS.hlsl`), and 1-texel octahedral border edge wrapping "
			   "(`ddgiWrapBorderTexelCoord`), removing outdoor sky leaks in sealed dark rooms.\n";
		out << "- **Shader Hot-Reload & Geometry Winding Fixes:** Fixed `tryLoadPrecompiledCSO` "
			   "(`Engine/Renderer/ShaderFallbacks.cpp`) and `ShaderLibrary::loadComputeShader` "
			   "(`Engine/Renderer/ShaderLibrary.cpp`) to skip stale precompiled `.cso` caches when `.hlsl`/`.hlsli` "
			   "sources are newer or keywords are non-empty; fixed `CreateSphereMesh` "
			   "(`Engine/Renderer/MeshPrimitives.cpp`) triangle winding from CCW to DirectX Left-Handed CW.\n";
		out << "- **Debug Visualization Views:** Implemented Views `0..5` (`Final Lit`, `0.8 Clay Override`, `Raw "
			   "SSAO`, `Raw DDGI Irradiance`, `DDGI Probe Debug Spheres`, `White Furnace Error Heatmap`) in "
			   "`TonemapPS.hlsl` / `PostProcessPass.cpp`.\n\n";

		out << "## 2. Automated Test Suite Summary\n\n";
		out << "| Test ID | Suite | Status | Summary Metrics |\n";
		out << "| :---: | :--- | :---: | :--- |\n";
		for (const auto& r : report.results)
		{
			out << "| " << r.testId << " | " << r.testName << " | **" << (r.passed ? "PASS" : "FAIL") << "** | "
				<< r.summaryMetrics << " |\n";
		}
		out << "\n";

		out << "## 3. Detailed Readback Assertions & Captures\n\n";
		for (const auto& r : report.results)
		{
			out << "### " << r.testName << " (" << (r.passed ? "PASS" : "FAIL") << ")\n\n";
			for (const auto& c : r.checks)
			{
				out << "- **[" << (c.passed ? "PASS" : "FAIL") << "] " << c.name << "**\n";
				out << "  - Measured: `" << c.measuredValue << "` | Expected: `" << c.expectedRange << "`\n";
				if (!c.details.empty())
				{
					out << "  - Details: " << c.details << "\n";
				}
			}
			if (!r.screenshotPaths.empty())
			{
				out << "- Captures:\n";
				for (const auto& s : r.screenshotPaths)
				{
					out << "  - `" << s << "`\n";
				}
			}
			out << "\n";
		}

		return true;
	}
}
