#include "Engine/Renderer/RenderGraph.h"
#include "Engine/RHI/Null/NullRHI.h"

#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

using namespace df::renderer;

TEST_SUITE("Renderer: render graph scheduling")
{
	TEST_CASE("Independent passes keep their declaration order")
	{
		df::rhi::NullRHIDevice device;
		RenderGraph graph(device);

		df::rhi::GpuTextureDesc desc{};
		desc.width = 64;
		desc.height = 64;
		desc.format = df::rhi::PixelFormat::R8G8B8A8_UNORM;
		desc.bindFlags = df::rhi::BufferBindFlags::RenderTarget | df::rhi::BufferBindFlags::ShaderResource;
		const RGTextureHandle ab = graph.declareTransientTexture("AB", desc);
		const RGTextureHandle bd = graph.declareTransientTexture("BD", desc);

		std::vector<std::string> executed;
		auto record = [&executed](std::string name)
		{ return [&executed, name](RGPassContext&) { executed.push_back(name); }; };

		// A -> B -> D is a dependency chain; C depends on nothing. A FIFO topological sort runs C before B.
		graph.addPass("A", true, [&](RGPassBuilder& b) { b.writeTexture(ab); }, record("A"));
		graph.addPass(
			"B", true,
			[&](RGPassBuilder& b)
			{
				b.readTexture(ab);
				b.writeTexture(bd);
			},
			record("B"));
		graph.addPass("C", true, [](RGPassBuilder&) {}, record("C"));
		graph.addPass("D", true, [&](RGPassBuilder& b) { b.readTexture(bd); }, record("D"));

		REQUIRE(graph.compile());
		const std::vector<std::string> expected{"A", "B", "C", "D"};
		CHECK(graph.getCompiledPassOrder() == expected);

		auto context = device.getImmediate();
		REQUIRE(context.get() != nullptr);
		graph.execute(*context);
		graph.execute(*context);
		CHECK(executed == std::vector<std::string>{"A", "B", "C", "D", "A", "B", "C", "D"});
	}
}
