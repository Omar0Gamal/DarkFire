#include "Engine/Renderer/RenderGraph.h"
#include "Engine/RHI/Null/NullRHI.h"

#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

using namespace df::renderer;

namespace
{
	df::rhi::GpuTextureDesc colorTarget(df::rhi::PixelFormat format = df::rhi::PixelFormat::R8G8B8A8_UNORM)
	{
		df::rhi::GpuTextureDesc desc{};
		desc.width = 64;
		desc.height = 64;
		desc.format = format;
		desc.bindFlags = df::rhi::BufferBindFlags::RenderTarget | df::rhi::BufferBindFlags::ShaderResource;
		return desc;
	}

	RenderGraph::ExecuteFn noop()
	{
		return [](RGPassContext&) {};
	}

	// P0 writes A; P1 reads A, writes B; P2 reads B, writes C; P3 reads C. A lives in passes 0-1 and C in 2-3, so
	// they may share memory when their descriptions match; B overlaps both.
	struct Chain
	{
		RGTextureHandle a, b, c;
	};

	Chain buildChain(RenderGraph& graph, const df::rhi::GpuTextureDesc& descA, const df::rhi::GpuTextureDesc& descC)
	{
		Chain chain;
		chain.a = graph.declareTransientTexture("A", descA);
		chain.b = graph.declareTransientTexture("B", colorTarget());
		chain.c = graph.declareTransientTexture("C", descC);
		graph.addPass("P0", [&chain](RGPassBuilder& b) { b.writeTexture(chain.a); }, noop());
		graph.addPass(
			"P1",
			[&chain](RGPassBuilder& b)
			{
				b.readTexture(chain.a);
				b.writeTexture(chain.b);
			},
			noop());
		graph.addPass(
			"P2",
			[&chain](RGPassBuilder& b)
			{
				b.readTexture(chain.b);
				b.writeTexture(chain.c);
			},
			noop());
		graph.addPass("P3", true, [&chain](RGPassBuilder& b) { b.readTexture(chain.c); }, noop());
		return chain;
	}
}

TEST_SUITE("Renderer: render graph resources")
{
	TEST_CASE("textures alive at the same time never share memory")
	{
		df::rhi::NullRHIDevice device;
		RenderGraph graph(device);
		const Chain chain = buildChain(graph, colorTarget(), colorTarget());
		REQUIRE(graph.compile());

		const auto a = graph.getPhysicalTexture(chain.a);
		const auto b = graph.getPhysicalTexture(chain.b);
		const auto c = graph.getPhysicalTexture(chain.c);
		REQUIRE(a.get() != nullptr);
		REQUIRE(b.get() != nullptr);
		REQUIRE(c.get() != nullptr);
		CHECK(a.get() != b.get());
		CHECK(b.get() != c.get());

		// A (passes 0-1) and C (passes 2-3) do not overlap and match, so the pool reuses one texture.
		CHECK(a.get() == c.get());
		CHECK(graph.getPhysicalAllocatedTextureCount() == 2);
	}

	TEST_CASE("textures with different descriptions are not aliased")
	{
		df::rhi::NullRHIDevice device;
		RenderGraph graph(device);
		const Chain chain = buildChain(graph, colorTarget(), colorTarget(df::rhi::PixelFormat::R16G16B16A16_FLOAT));
		REQUIRE(graph.compile());

		CHECK(graph.getPhysicalTexture(chain.a).get() != graph.getPhysicalTexture(chain.c).get());
		CHECK(graph.getPhysicalAllocatedTextureCount() == 3);
	}

	TEST_CASE("rebuilding the graph after reset reuses the pooled textures")
	{
		df::rhi::NullRHIDevice device;
		TransientResourcePool pool(device);
		RenderGraph graph(pool);

		buildChain(graph, colorTarget(), colorTarget());
		REQUIRE(graph.compile());
		const std::vector<std::string> firstOrder = graph.getCompiledPassOrder();
		const uint32_t firstAllocated = pool.getAllocatedTextureCount();

		for (int frame = 0; frame < 3; ++frame)
		{
			graph.reset();
			buildChain(graph, colorTarget(), colorTarget());
			REQUIRE(graph.compile());
			CHECK(graph.getCompiledPassOrder() == firstOrder);
			CHECK(pool.getAllocatedTextureCount() == firstAllocated);
		}
	}

	TEST_CASE("execute runs the compiled passes in order and skips culled ones")
	{
		df::rhi::NullRHIDevice device;
		RenderGraph graph(device);
		const RGTextureHandle used = graph.declareTransientTexture("Used", colorTarget());
		const RGTextureHandle unused = graph.declareTransientTexture("Unused", colorTarget());

		std::vector<std::string> executed;
		auto record = [&executed](std::string name)
		{ return [&executed, name](RGPassContext&) { executed.push_back(name); }; };

		graph.addPass("Produce", [&](RGPassBuilder& b) { b.writeTexture(used); }, record("Produce"));
		graph.addPass("Orphan", [&](RGPassBuilder& b) { b.writeTexture(unused); }, record("Orphan"));
		graph.addPass("Present", true, [&](RGPassBuilder& b) { b.readTexture(used); }, record("Present"));
		REQUIRE(graph.compile());
		CHECK(graph.getCulledPassCount() == 1);

		graph.execute(*device.getImmediate());
		CHECK(executed == std::vector<std::string>{"Produce", "Present"});
		CHECK(executed == graph.getCompiledPassOrder());
	}
}
