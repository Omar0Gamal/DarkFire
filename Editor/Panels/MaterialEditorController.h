#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Assets/AssetGuid.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include "Engine/Renderer/Material.h"
#include "Editor/Commands/ICommand.h"
#include <memory>
#include <string>

namespace df::rhi
{
	class IRHIDevice;
	class IGpuTexture;
}

namespace df::renderer
{
	class SceneRenderer;
}

namespace df::editor
{
	class CommandHistory;
	class MaterialEditorController;

	enum class PreviewGeometryType : uint8_t
	{
		Sphere = 0,
		RoundedCube,
		Teapot,
		Plane
	};

	enum class MaterialPropertyId : uint8_t
	{
		BaseColor = 0,
		Roughness,
		Metallic,
		NormalStrength,
		EmissiveColor,
		EmissiveIntensity,
		AlphaCutoff,
		AoMultiplier,
		PermutationFlags
	};

	struct MaterialPreviewState
	{
		PreviewGeometryType geometry = PreviewGeometryType::Sphere;
		df::Vector3 lightDirection{-0.577f, -0.577f, -0.577f};
		df::Color lightColor{1.0f, 1.0f, 1.0f, 1.0f};
		float lightIntensity = 2.5f;
		float cameraDistance = 2.5f;
		float cameraYaw = 45.0f;
		float cameraPitch = 25.0f;
		bool rotateLight = false;
		bool wireframe = false;
	};

	struct MaterialPropertySnapshot
	{
		df::Vector4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
		float roughness = 0.5f;
		float metallic = 0.0f;
		float normalStrength = 1.0f;
		df::Vector3 emissiveColor{0.0f, 0.0f, 0.0f};
		float emissiveIntensity = 1.0f;
		float alphaCutoff = 0.5f;
		float aoMultiplier = 1.0f;
		df::renderer::ShaderPermutationFlags permutationFlags = df::renderer::ShaderPermutationFlags::None;
	};

	class ModifyMaterialPropertyCommand : public ICommand
	{
	public:
		ModifyMaterialPropertyCommand(MaterialEditorController* controller, MaterialPropertyId propertyId,
			const MaterialPropertySnapshot& oldState, const MaterialPropertySnapshot& newState,
			std::string name = "Modify Material Property");

		void execute() override;
		void undo() override;
		size_t getMemorySize() const override;
		std::string_view getName() const override { return m_name; }

	private:
		MaterialEditorController* m_controller = nullptr;
		MaterialPropertyId m_propertyId;
		MaterialPropertySnapshot m_oldState;
		MaterialPropertySnapshot m_newState;
		std::string m_name;
	};

	class MaterialEditorController
	{
	public:
		MaterialEditorController(df::rhi::IRHIDevice* device = nullptr,
			df::renderer::ShaderLibrary* shaderLib = nullptr, CommandHistory* history = nullptr);
		MaterialEditorController(df::rhi::IRHIDevice& device, df::renderer::ShaderLibrary& shaderLib);
		~MaterialEditorController();

		void setCommandHistory(CommandHistory* history) noexcept { m_history = history; }
		void setTargetMaterial(df::AssetGuid materialGuid);
		void setTargetMaterial(std::shared_ptr<df::renderer::Material> material);
		std::shared_ptr<df::renderer::Material> getTargetMaterial() const noexcept { return m_activeMaterial; }
		df::AssetGuid getActiveMaterialGuid() const noexcept { return m_activeMaterialGuid; }

		void onImGuiRender(bool* p_open = nullptr);
		void updatePreview(float dt);

		[[nodiscard]] std::shared_ptr<df::rhi::IGpuTexture> getPreviewTexture() const noexcept { return m_previewRT; }
		[[nodiscard]] bool isDirty() const noexcept { return m_isDirty; }
		void setDirty(bool dirty) noexcept { m_isDirty = dirty; }

		void saveMaterial();
		void revertChanges();

		// Property mutations (with undo history if configured)
		void setBaseColor(const df::Vector4& color);
		void setRoughness(float roughness);
		void setMetallic(float metallic);
		void setNormalStrength(float strength);
		void setEmissiveColor(const df::Vector3& color);
		void setEmissiveIntensity(float intensity);
		void setAlphaCutoff(float cutoff);
		void setAoMultiplier(float ao);
		void setPermutationFlags(df::renderer::ShaderPermutationFlags flags);

		[[nodiscard]] df::Vector4 getBaseColor() const noexcept;
		[[nodiscard]] float getRoughness() const noexcept;
		[[nodiscard]] float getMetallic() const noexcept;
		[[nodiscard]] float getNormalStrength() const noexcept;
		[[nodiscard]] df::Vector3 getEmissiveColor() const noexcept;
		[[nodiscard]] float getEmissiveIntensity() const noexcept;
		[[nodiscard]] float getAlphaCutoff() const noexcept;
		[[nodiscard]] float getAoMultiplier() const noexcept;
		[[nodiscard]] df::renderer::ShaderPermutationFlags getPermutationFlags() const noexcept
		{
			return m_permutationFlags;
		}

		// Snapshot application for CommandHistory
		MaterialPropertySnapshot getSnapshot() const;
		void applyPropertySnapshot(const MaterialPropertySnapshot& snapshot, MaterialPropertyId propertyId);

		MaterialPreviewState& getPreviewState() noexcept { return m_previewState; }
		const MaterialPreviewState& getPreviewState() const noexcept { return m_previewState; }

	private:
		void initPreviewResources();
		void pushPropertyCommand(MaterialPropertyId propertyId, const MaterialPropertySnapshot& oldSnapshot,
			const MaterialPropertySnapshot& newSnapshot);

		df::rhi::IRHIDevice* m_device = nullptr;
		df::renderer::ShaderLibrary* m_shaderLib = nullptr;
		CommandHistory* m_history = nullptr;

		std::unique_ptr<df::renderer::SceneRenderer> m_previewRenderer;
		std::shared_ptr<df::rhi::IGpuTexture> m_previewRT;

		df::AssetGuid m_activeMaterialGuid{};
		std::shared_ptr<df::renderer::Material> m_activeMaterial;
		MaterialPropertySnapshot m_savedSnapshot{};
		df::renderer::ShaderPermutationFlags m_permutationFlags = df::renderer::ShaderPermutationFlags::None;
		MaterialPreviewState m_previewState{};
		bool m_isDirty = false;
	};
}
