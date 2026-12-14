#include "Engine/Runtime/Module.h"
#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Engine/Core/Scripting/ScriptRegistry.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Log/Log.h"
#include "Templates/GraphicsTest3D/Source/BenchmarkController.h"

namespace GraphicsTest3D
{
	using Core::Vector3;

	class AstrolabeRotator : public Core::ScriptableEntity
	{
	public:
		void onCreate() override
		{
			exposeVec3("Axis Speeds", m_axisSpeeds, 2.0f);
		}

		void onStart() override
		{
			std::string name = getEntity().getName();
			if (name.find("Outer") != std::string::npos)
			{
				m_axisSpeeds = Vector3(25.0f, 40.0f, 15.0f);
			}
			else if (name.find("Inner") != std::string::npos)
			{
				m_axisSpeeds = Vector3(-40.0f, 30.0f, 60.0f);
			}
			else if (name.find("Core") != std::string::npos || name.find("Sun") != std::string::npos)
			{
				m_axisSpeeds = Vector3(10.0f, 75.0f, 20.0f);
			}
		}

		void onUpdate(float deltaTime) override
		{
			auto& t = transform();
			Vector3 degs = t.eulerDegrees;
			degs += m_axisSpeeds * deltaTime;
			for (int i = 0; i < 3; ++i)
			{
				float* pVal = (i == 0) ? &degs.x : ((i == 1) ? &degs.y : &degs.z);
				while (*pVal >= 360.0f) *pVal -= 360.0f;
				while (*pVal < 0.0f) *pVal += 360.0f;
			}
			t.setEulerDegrees(degs);
		}

	private:
		Vector3 m_axisSpeeds = Vector3(20.0f, 35.0f, 15.0f);
	};
}

extern "C"
{
	DF_MODULE_API Core::ModuleInfo DF_GetModuleInfo()
	{
		return Core::ModuleInfo{
			"GraphicsTest3D",
			"1.0.0",
			Core::DARKFIRE_API_VERSION
		};
	}

	DF_MODULE_API void DF_RegisterTypes(Core::EngineContext& ctx)
	{
		ctx.log.info("GraphicsTest3D", "Registering GraphicsTest3D benchmark scripts...");
		Core::ScriptRegistry::Get().registerScript<GraphicsTest3D::AstrolabeRotator>("AstrolabeRotator");
		Core::ScriptRegistry::Get().registerScript<GraphicsTest3D::BenchmarkController>("BenchmarkController");
	}

	DF_MODULE_API void DF_OnLoad(Core::EngineContext& ctx)
	{
		ctx.log.info("GraphicsTest3D", "GraphicsTest3D benchmark module loaded successfully!");
	}

	DF_MODULE_API void DF_OnUnload()
	{
		Core::ScriptRegistry::Get().clear();
		Core::Log::Get().info("GraphicsTest3D", "GraphicsTest3D module unloaded.");
	}

	DF_MODULE_API void DF_RegisterEditorTools([[maybe_unused]] Core::EditorContext& ctx)
	{
	}
}
