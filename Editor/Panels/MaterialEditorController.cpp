#include "Editor/Panels/MaterialEditorController.h"
#include "Editor/Commands/CommandHistory.h"
#include "Engine/RHI/IRHI.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Assets/AssetManager.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace Editor
{
	ModifyMaterialPropertyCommand::ModifyMaterialPropertyCommand(
		MaterialEditorController* controller,
		MaterialPropertyId propertyId,
		const MaterialPropertySnapshot& oldState,
		const MaterialPropertySnapshot& newState,
		std::string name)
		: m_controller(controller)
		, m_propertyId(propertyId)
		, m_oldState(oldState)
		, m_newState(newState)
		, m_name(std::move(name))
	{
	}

	void ModifyMaterialPropertyCommand::execute()
	{
		if (m_controller)
		{
			m_controller->applyPropertySnapshot(m_newState, m_propertyId);
		}
	}

	void ModifyMaterialPropertyCommand::undo()
	{
		if (m_controller)
		{
			m_controller->applyPropertySnapshot(m_oldState, m_propertyId);
		}
	}

	size_t ModifyMaterialPropertyCommand::getMemorySize() const
	{
		return sizeof(*this) + m_name.capacity();
	}

	MaterialEditorController::MaterialEditorController(
		Core::RHI::IRHIDevice* device,
		Core::Renderer::ShaderLibrary* shaderLib,
		CommandHistory* history)
		: m_device(device)
		, m_shaderLib(shaderLib)
		, m_history(history)
	{
		initPreviewResources();
	}

	MaterialEditorController::MaterialEditorController(
		Core::RHI::IRHIDevice& device,
		Core::Renderer::ShaderLibrary& shaderLib)
		: m_device(&device)
		, m_shaderLib(&shaderLib)
	{
		initPreviewResources();
	}

	MaterialEditorController::~MaterialEditorController() = default;

	void MaterialEditorController::initPreviewResources()
	{
		if (!m_device) return;

		Core::RHI::GpuTextureDesc desc{};
		desc.width = 512;
		desc.height = 512;
		desc.format = Core::RHI::PixelFormat::R8G8B8A8_UNORM;
		desc.bindFlags = Core::RHI::BufferBindFlags::RenderTarget | Core::RHI::BufferBindFlags::ShaderResource;
		desc.usage = Core::RHI::BufferUsage::Default;

		auto res = m_device->createTexture(desc);
		if (res.isOk())
		{
			m_previewRT = res.value();
		}

		try
		{
			m_previewRenderer = std::make_unique<Core::Renderer::SceneRenderer>(*m_device);
			m_previewRenderer->resize(512, 512);
		}
		catch (...)
		{
			m_previewRenderer.reset();
		}
	}

	void MaterialEditorController::setTargetMaterial(Core::AssetGuid materialGuid)
	{
		m_activeMaterialGuid = materialGuid;
		auto path = Core::AssetManager::Get().getPathFromGuid(materialGuid);
		auto mat = std::make_shared<Core::Renderer::Material>("Material_" + materialGuid.toString());
		if (!path.empty() && std::filesystem::exists(path))
		{
			mat->setAssetPath(path.string());
		}
		setTargetMaterial(mat);
	}

	void MaterialEditorController::setTargetMaterial(std::shared_ptr<Core::Renderer::Material> material)
	{
		m_activeMaterial = std::move(material);
		m_savedSnapshot = getSnapshot();
		m_isDirty = false;
	}

	void MaterialEditorController::saveMaterial()
	{
		if (!m_activeMaterial) return;
		if (!m_activeMaterial->getAssetPath().empty())
		{
			m_activeMaterial->saveToFile(m_activeMaterial->getAssetPath());
		}
		m_savedSnapshot = getSnapshot();
		m_isDirty = false;
	}

	void MaterialEditorController::revertChanges()
	{
		if (!m_activeMaterial) return;
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::BaseColor);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::Roughness);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::Metallic);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::NormalStrength);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::EmissiveColor);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::EmissiveIntensity);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::AlphaCutoff);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::AoMultiplier);
		applyPropertySnapshot(m_savedSnapshot, MaterialPropertyId::PermutationFlags);
		m_isDirty = false;
	}

	void MaterialEditorController::pushPropertyCommand(
		MaterialPropertyId propertyId,
		const MaterialPropertySnapshot& oldSnapshot,
		const MaterialPropertySnapshot& newSnapshot)
	{
		if (m_history)
		{
			m_history->execute(std::make_unique<ModifyMaterialPropertyCommand>(
				this, propertyId, oldSnapshot, newSnapshot));
		}
		else
		{
			applyPropertySnapshot(newSnapshot, propertyId);
		}
	}

	void MaterialEditorController::setBaseColor(const Core::Vector4& color)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.baseColor = color;
		pushPropertyCommand(MaterialPropertyId::BaseColor, oldSnap, newSnap);
	}

	void MaterialEditorController::setRoughness(float roughness)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.roughness = std::clamp(roughness, 0.04f, 1.0f);
		pushPropertyCommand(MaterialPropertyId::Roughness, oldSnap, newSnap);
	}

	void MaterialEditorController::setMetallic(float metallic)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.metallic = std::clamp(metallic, 0.0f, 1.0f);
		pushPropertyCommand(MaterialPropertyId::Metallic, oldSnap, newSnap);
	}

	void MaterialEditorController::setNormalStrength(float strength)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.normalStrength = strength;
		pushPropertyCommand(MaterialPropertyId::NormalStrength, oldSnap, newSnap);
	}

	void MaterialEditorController::setEmissiveColor(const Core::Vector3& color)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.emissiveColor = color;
		pushPropertyCommand(MaterialPropertyId::EmissiveColor, oldSnap, newSnap);
	}

	void MaterialEditorController::setEmissiveIntensity(float intensity)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.emissiveIntensity = std::max(intensity, 0.0f);
		pushPropertyCommand(MaterialPropertyId::EmissiveIntensity, oldSnap, newSnap);
	}

	void MaterialEditorController::setAlphaCutoff(float cutoff)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.alphaCutoff = std::clamp(cutoff, 0.0f, 1.0f);
		pushPropertyCommand(MaterialPropertyId::AlphaCutoff, oldSnap, newSnap);
	}

	void MaterialEditorController::setAoMultiplier(float ao)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.aoMultiplier = std::clamp(ao, 0.0f, 1.0f);
		pushPropertyCommand(MaterialPropertyId::AoMultiplier, oldSnap, newSnap);
	}

	void MaterialEditorController::setPermutationFlags(Core::Renderer::ShaderPermutationFlags flags)
	{
		auto oldSnap = getSnapshot();
		auto newSnap = oldSnap;
		newSnap.permutationFlags = flags;
		pushPropertyCommand(MaterialPropertyId::PermutationFlags, oldSnap, newSnap);
	}

	Core::Vector4 MaterialEditorController::getBaseColor() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getBaseColor() : Core::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
	}

	float MaterialEditorController::getRoughness() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getRoughness() : 0.5f;
	}

	float MaterialEditorController::getMetallic() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getMetallic() : 0.0f;
	}

	float MaterialEditorController::getNormalStrength() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getNormalScale() : 1.0f;
	}

	Core::Vector3 MaterialEditorController::getEmissiveColor() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getEmissiveColor() : Core::Vector3(0.0f, 0.0f, 0.0f);
	}

	float MaterialEditorController::getEmissiveIntensity() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getEmissiveIntensity() : 1.0f;
	}

	float MaterialEditorController::getAlphaCutoff() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getAlphaCutoff() : 0.5f;
	}

	float MaterialEditorController::getAoMultiplier() const noexcept
	{
		return m_activeMaterial ? m_activeMaterial->getOcclusionStrength() : 1.0f;
	}

	MaterialPropertySnapshot MaterialEditorController::getSnapshot() const
	{
		MaterialPropertySnapshot s{};
		if (m_activeMaterial)
		{
			s.baseColor = m_activeMaterial->getBaseColor();
			s.roughness = m_activeMaterial->getRoughness();
			s.metallic = m_activeMaterial->getMetallic();
			s.normalStrength = m_activeMaterial->getNormalScale();
			s.emissiveColor = m_activeMaterial->getEmissiveColor();
			s.emissiveIntensity = m_activeMaterial->getEmissiveIntensity();
			s.alphaCutoff = m_activeMaterial->getAlphaCutoff();
			s.aoMultiplier = m_activeMaterial->getOcclusionStrength();
		}
		s.permutationFlags = m_permutationFlags;
		return s;
	}

	void MaterialEditorController::applyPropertySnapshot(
		const MaterialPropertySnapshot& snapshot,
		MaterialPropertyId propertyId)
	{
		if (!m_activeMaterial) return;

		switch (propertyId)
		{
		case MaterialPropertyId::BaseColor:
			m_activeMaterial->setBaseColor(snapshot.baseColor);
			break;
		case MaterialPropertyId::Roughness:
			m_activeMaterial->setRoughness(snapshot.roughness);
			break;
		case MaterialPropertyId::Metallic:
			m_activeMaterial->setMetallic(snapshot.metallic);
			break;
		case MaterialPropertyId::NormalStrength:
			m_activeMaterial->setNormalScale(snapshot.normalStrength);
			break;
		case MaterialPropertyId::EmissiveColor:
			m_activeMaterial->setEmissiveColor(snapshot.emissiveColor);
			break;
		case MaterialPropertyId::EmissiveIntensity:
			m_activeMaterial->setEmissiveIntensity(snapshot.emissiveIntensity);
			break;
		case MaterialPropertyId::AlphaCutoff:
			m_activeMaterial->setAlphaCutoff(snapshot.alphaCutoff);
			break;
		case MaterialPropertyId::AoMultiplier:
			m_activeMaterial->setOcclusionStrength(snapshot.aoMultiplier);
			break;
		case MaterialPropertyId::PermutationFlags:
			m_permutationFlags = snapshot.permutationFlags;
			break;
		}
		m_isDirty = true;
	}

	void MaterialEditorController::updatePreview(float dt)
	{
		if (m_previewState.rotateLight)
		{
			float angle = dt * 0.5f;
			float cosA = std::cos(angle);
			float sinA = std::sin(angle);
			float x = m_previewState.lightDirection.x;
			float z = m_previewState.lightDirection.z;
			m_previewState.lightDirection.x = x * cosA - z * sinA;
			m_previewState.lightDirection.z = x * sinA + z * cosA;
		}
	}

	void MaterialEditorController::onImGuiRender(bool* p_open)
	{
		std::string title = "Material Editor###MaterialEditor";
		if (m_isDirty) title = "Material Editor*###MaterialEditor";

		if (!ImGui::Begin(title.c_str(), p_open))
		{
			ImGui::End();
			return;
		}

		if (ImGui::Button("Save") && m_isDirty)
		{
			saveMaterial();
		}
		ImGui::SameLine();
		if (ImGui::Button("Revert") && m_isDirty)
		{
			revertChanges();
		}

		ImGui::Separator();

		const char* geomNames[] = { "Sphere", "Rounded Cube", "Teapot", "Plane" };
		int currentGeom = static_cast<int>(m_previewState.geometry);
		if (ImGui::Combo("Geometry", &currentGeom, geomNames, IM_ARRAYSIZE(geomNames)))
		{
			m_previewState.geometry = static_cast<PreviewGeometryType>(currentGeom);
		}

		if (m_previewRT && m_previewRT->getShaderResourceView())
		{
			ImGui::Image(m_previewRT->getShaderResourceView(), ImVec2(256, 256));
		}
		else
		{
			ImGui::Dummy(ImVec2(256, 256));
		}

		ImGui::Separator();
		if (m_activeMaterial)
		{
			auto baseCol = getBaseColor();
			float colArr[4] = { baseCol.x, baseCol.y, baseCol.z, baseCol.w };
			if (ImGui::ColorEdit4("Base Color", colArr))
			{
				setBaseColor(Core::Vector4(colArr[0], colArr[1], colArr[2], colArr[3]));
			}

			float roughness = getRoughness();
			if (ImGui::SliderFloat("Roughness", &roughness, 0.04f, 1.0f))
			{
				setRoughness(roughness);
			}

			float metallic = getMetallic();
			if (ImGui::SliderFloat("Metallic", &metallic, 0.0f, 1.0f))
			{
				setMetallic(metallic);
			}

			float normalStr = getNormalStrength();
			if (ImGui::SliderFloat("Normal Strength", &normalStr, 0.0f, 2.0f))
			{
				setNormalStrength(normalStr);
			}

			auto emissiveCol = getEmissiveColor();
			float emArr[3] = { emissiveCol.x, emissiveCol.y, emissiveCol.z };
			if (ImGui::ColorEdit3("Emissive Color", emArr))
			{
				setEmissiveColor(Core::Vector3(emArr[0], emArr[1], emArr[2]));
			}

			float emissiveInt = getEmissiveIntensity();
			if (ImGui::DragFloat("Emissive Intensity", &emissiveInt, 0.1f, 0.0f, 100.0f))
			{
				setEmissiveIntensity(emissiveInt);
			}

			float alphaCutoff = getAlphaCutoff();
			if (ImGui::SliderFloat("Alpha Cutoff", &alphaCutoff, 0.0f, 1.0f))
			{
				setAlphaCutoff(alphaCutoff);
			}

			float ao = getAoMultiplier();
			if (ImGui::SliderFloat("AO Multiplier", &ao, 0.0f, 1.0f))
			{
				setAoMultiplier(ao);
			}
		}

		ImGui::End();
	}
}
