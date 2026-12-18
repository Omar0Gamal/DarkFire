// DDGI hit shading shared by DDGIRadianceGatherCS and IrradianceReferenceCS: direct light at a ray hit
// (shadowed by a BVH ray) and the sky radiance of an escaped ray. Include after declaring g_DDGIPrimitives,
// g_DDGIBVHNodes and g_DDGITriangles.
#ifndef DF_DDGI_HIT_LIGHTING
#define DF_DDGI_HIT_LIGHTING

float3 evalHitDirectLighting(
	float3 hitPos,
	float3 hitN,
	float3 hitAlbedo,
	uint hitFlags,
	uint primCount,
	uint bvhNodeCount)
{
	float3 totalDirect = float3(0.0f, 0.0f, 0.0f);
	uint numLights = min(g_Pass.lightCount, 64u);

	[loop]
	for (uint li = 0u; li < numLights; ++li)
	{
		LightData light = g_Lights[li];
		int type = (int)light.positionType.w;
		float3 L = float3(0.0f, 1.0f, 0.0f);
		float attenuation = 1.0f;
		float maxShadowDist = 50.0f;

		if (type == 0)
		{
			L = safeNormalize(-light.directionRange.xyz);
			maxShadowDist = 100.0f;
		}
		else if (type == 1)
		{
			float3 toLight = light.positionType.xyz - hitPos;
			float dist = length(toLight);
			float range = max(light.directionRange.w, 0.001f);
			if (dist > range) continue;
			L = (dist > 1e-4f) ? (toLight / dist) : float3(0.0f, 1.0f, 0.0f);
			float distOverRange = dist / range;
			float falloff = saturate(1.0f - distOverRange * distOverRange * distOverRange * distOverRange);
			attenuation = (falloff * falloff) / (dist * dist + 0.01f);
			maxShadowDist = max(dist - 0.03f, 0.01f);
		}
		else if (type == 2)
		{
			float3 toLight = light.positionType.xyz - hitPos;
			float dist = length(toLight);
			float range = max(light.directionRange.w, 0.001f);
			if (dist > range) continue;
			L = (dist > 1e-4f) ? (toLight / dist) : float3(0.0f, 1.0f, 0.0f);
			float cosAngle = dot(-L, safeNormalize(light.directionRange.xyz));
			float innerCos = light.spotAnglesPad.x;
			float outerCos = light.spotAnglesPad.y;
			float spotFactor = saturate((cosAngle - outerCos) / max(innerCos - outerCos, 0.0001f));
			float spotAtten = spotFactor * spotFactor;
			float distOverRange = dist / range;
			float falloff = saturate(1.0f - distOverRange * distOverRange * distOverRange * distOverRange);
			attenuation = spotAtten * (falloff * falloff) / (dist * dist + 0.01f);
			maxShadowDist = max(dist - 0.03f, 0.01f);
		}

		float NdotL = max(dot(hitN, L), 0.0f);
		if (NdotL > 0.0f)
		{
			float vis = 1.0f;
			if (primCount > 0u || bvhNodeCount > 0u)
			{
				if (ddgiTraceShadowRayBVH(g_DDGIPrimitives, primCount, g_DDGIBVHNodes, bvhNodeCount, g_DDGITriangles, hitPos + hitN * 0.02f, L, maxShadowDist))
				{
					vis = 0.0f;
				}
			}
			else if (type == 0)
			{
				vis = sampleVolumetricShadow(hitPos + hitN * 0.05f);
			}

			if (vis > 0.0f)
			{
				float3 radiance = light.colorIntensity.rgb * light.colorIntensity.a * attenuation * vis;
				totalDirect += hitAlbedo * INV_PI * radiance * NdotL;
			}
		}

		// Thin-cloth transmission: sunlit hanging curtains transmit warm filtered light into shaded corridors
		if ((hitFlags & 2u) != 0u)
		{
			float backNdotL = max(dot(-hitN, L), 0.0f);
			if (backNdotL > 0.0f)
			{
				float backVis = 1.0f;
				if (primCount > 0u || bvhNodeCount > 0u)
				{
					if (ddgiTraceShadowRayBVH(g_DDGIPrimitives, primCount, g_DDGIBVHNodes, bvhNodeCount, g_DDGITriangles, hitPos - hitN * 0.03f, L, maxShadowDist))
					{
						backVis = 0.0f;
					}
				}
				else if (type == 0)
				{
					backVis = sampleVolumetricShadow(hitPos - hitN * 0.05f);
				}

				if (backVis > 0.0f)
				{
					float3 radiance = light.colorIntensity.rgb * light.colorIntensity.a * attenuation * backVis;
					totalDirect += hitAlbedo * INV_PI * radiance * backNdotL * 0.18f;
				}
			}
		}
	}

	return totalDirect;
}

// Radiance of a ray that escaped the scene geometry (BVH path): occlusion is already resolved by the
// trace, so return the sky as-is (no horizon fade). Same multiplier as the visible sky and surface IBL.
float3 evalEscapedRayRadiance(float3 rayDir)
{
	float phi = atan2(rayDir.z, rayDir.x);
	float theta = acos(clamp(rayDir.y, -1.0f, 1.0f));
	float2 eqUV = float2(phi * (0.5f * INV_PI) + 0.5f, theta * INV_PI);
	return g_TextureSkyEquirect.SampleLevel(g_SamplerLinearWrap, eqUV, 4.0f).rgb * g_Pass.ambientLightColor.a;
}

#endif
