#include <doctest/doctest.h>
#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/Renderer/ShaderLibrary.h"
#include "Engine/UI/UICanvas.h"
#include "Engine/UI/UIBatcher.h"
#include "Engine/UI/MsdfFont.h"
#include "Engine/UI/LocalizationTable.h"
#include "Engine/UI/UIFocusNavigator.h"

using namespace Core;
using namespace Core::UI;
using namespace Core::RHI;
using namespace Core::Renderer;

TEST_SUITE("Milestone 11: In-Game UI, Typography & HUD Polish")
{
	TEST_CASE("M11.1: UI Canvas, Safe-Area & RectTransform Solver")
	{
		UICanvas canvas;
		canvas.setReferenceResolution(1920, 1080);

		// 1. ScaleWithScreenSize tests
		canvas.setScaleMode(CanvasScaleMode::ScaleWithScreenSize, 0.5f);
		CHECK(canvas.getCanvasScale(1920, 1080) == doctest::Approx(1.0f));
		CHECK(canvas.getCanvasScale(3840, 2160) == doctest::Approx(2.0f));

		// Match width (w = 0.0f)
		canvas.setScaleMode(CanvasScaleMode::ScaleWithScreenSize, 0.0f);
		CHECK(canvas.getCanvasScale(3840, 1080) == doctest::Approx(2.0f));
		CHECK(canvas.getCanvasScale(1920, 2160) == doctest::Approx(1.0f));

		// Match height (w = 1.0f)
		canvas.setScaleMode(CanvasScaleMode::ScaleWithScreenSize, 1.0f);
		CHECK(canvas.getCanvasScale(3840, 1080) == doctest::Approx(1.0f));
		CHECK(canvas.getCanvasScale(1920, 2160) == doctest::Approx(2.0f));

		// ConstantPixelSize & Expand
		canvas.setScaleMode(CanvasScaleMode::ConstantPixelSize);
		CHECK(canvas.getCanvasScale(3840, 2160) == doctest::Approx(1.0f));

		canvas.setScaleMode(CanvasScaleMode::Expand);
		// 2560x1080: scaleX = 2560/1920 = 1.333, scaleY = 1080/1080 = 1.0 -> min = 1.0
		CHECK(canvas.getCanvasScale(2560, 1080) == doctest::Approx(1.0f));

		// 2. Safe-Area Rect Calculation
		canvas.setSafeAreaMargins(0.05f, 0.05f, 0.05f, 0.05f); // 5% insets
		ComputedRect safeRect = canvas.getSafeAreaRect(1920, 1080);
		CHECK(safeRect.x == doctest::Approx(96.0f));
		CHECK(safeRect.y == doctest::Approx(54.0f));
		CHECK(safeRect.width == doctest::Approx(1728.0f));
		CHECK(safeRect.height == doctest::Approx(972.0f));

		// 3. RectTransform Layout Solver
		const ComputedRect parentRect{ 0.0f, 0.0f, 1920.0f, 1080.0f };

		// Center anchor, fixed size (200x100)
		RectTransform centerTransform{};
		centerTransform.anchorMin = Vector2(0.5f, 0.5f);
		centerTransform.anchorMax = Vector2(0.5f, 0.5f);
		centerTransform.pivot = Vector2(0.5f, 0.5f);
		centerTransform.anchoredPosition = Vector2(0.0f, 0.0f);
		centerTransform.sizeDelta = Vector2(200.0f, 100.0f);

		ComputedRect rCenter = canvas.solveRect(centerTransform, parentRect);
		CHECK(rCenter.x == doctest::Approx(860.0f));
		CHECK(rCenter.y == doctest::Approx(490.0f));
		CHECK(rCenter.width == doctest::Approx(200.0f));
		CHECK(rCenter.height == doctest::Approx(100.0f));

		// Full stretch with 20px padding (sizeDelta = -40, -40)
		RectTransform stretchTransform{};
		stretchTransform.anchorMin = Vector2(0.0f, 0.0f);
		stretchTransform.anchorMax = Vector2(1.0f, 1.0f);
		stretchTransform.pivot = Vector2(0.5f, 0.5f);
		stretchTransform.anchoredPosition = Vector2(0.0f, 0.0f);
		stretchTransform.sizeDelta = Vector2(-40.0f, -40.0f);

		ComputedRect rStretch = canvas.solveRect(stretchTransform, parentRect);
		CHECK(rStretch.x == doctest::Approx(20.0f));
		CHECK(rStretch.y == doctest::Approx(20.0f));
		CHECK(rStretch.width == doctest::Approx(1880.0f));
		CHECK(rStretch.height == doctest::Approx(1040.0f));

		// 4. Steady-state zero heap allocation verification
		for (int frame = 0; frame < 10; ++frame)
		{
			ScopedZeroHeapScope zeroHeap(false);
			ComputedRect r = canvas.solveRect(stretchTransform, parentRect);
			CHECK_FALSE(zeroHeap.hasAllocations());
			CHECK(r.width == doctest::Approx(1880.0f));
		}
	}

	TEST_CASE("M11.2: Batched 2D Sprite, Nine-Slice & Clipping Renderer")
	{
		NullRHIDevice device;
		ShaderLibrary shaderLib(device);
		UIBatcher batcher(device, shaderLib);

		GpuTextureDesc texDesc{};
		texDesc.width = 256;
		texDesc.height = 256;
		texDesc.format = PixelFormat::R8G8B8A8_UNORM;
		texDesc.bindFlags = BufferBindFlags::ShaderResource;
		auto texA = *device.createTexture(texDesc);
		auto texB = *device.createTexture(texDesc);

		batcher.begin(1920, 1080);

		// 1. Draw 3 sprites sharing texA -> 1 batch with 18 indices
		batcher.drawSprite(ComputedRect{ 0.0f, 0.0f, 100.0f, 100.0f }, texA);
		batcher.drawSprite(ComputedRect{ 100.0f, 0.0f, 100.0f, 100.0f }, texA);
		batcher.drawSprite(ComputedRect{ 200.0f, 0.0f, 100.0f, 100.0f }, texA);

		CHECK(batcher.getBatchCount() == 1);
		CHECK(batcher.getVertexCount() == 12);
		CHECK(batcher.getIndexCount() == 18);

		// 2. Draw 1 sprite with texB -> creates a second batch
		batcher.drawSprite(ComputedRect{ 300.0f, 0.0f, 100.0f, 100.0f }, texB);
		CHECK(batcher.getBatchCount() == 2);
		CHECK(batcher.getVertexCount() == 16);
		CHECK(batcher.getIndexCount() == 24);

		// 3. Nine-slice border rendering (9 quads = 36 vertices, 54 indices)
		NineSliceBorder border{ 16.0f, 16.0f, 16.0f, 16.0f };
		const size_t vBefore = batcher.getVertexCount();
		const size_t iBefore = batcher.getIndexCount();
		batcher.drawNineSlice(ComputedRect{ 0.0f, 200.0f, 300.0f, 200.0f }, texB, border, Color(1, 1, 1, 1), 256, 256);
		CHECK(batcher.getVertexCount() - vBefore == 36);
		CHECK(batcher.getIndexCount() - iBefore == 54);

		// 4. Hierarchical Scissor Clipping Stack
		batcher.pushClipRect(ComputedRect{ 50.0f, 50.0f, 400.0f, 400.0f });
		CHECK(batcher.getCurrentClipRect() == ComputedRect(50.0f, 50.0f, 400.0f, 400.0f));

		batcher.pushClipRect(ComputedRect{ 100.0f, 100.0f, 200.0f, 200.0f });
		CHECK(batcher.getCurrentClipRect() == ComputedRect(100.0f, 100.0f, 200.0f, 200.0f));

		batcher.popClipRect();
		CHECK(batcher.getCurrentClipRect() == ComputedRect(50.0f, 50.0f, 400.0f, 400.0f));

		// 5. Tween Easing evaluation
		CHECK(evaluateTweenEase(UIEaseType::Linear, 0.0f) == doctest::Approx(0.0f));
		CHECK(evaluateTweenEase(UIEaseType::Linear, 1.0f) == doctest::Approx(1.0f));
		CHECK(evaluateTweenEase(UIEaseType::EaseInQuad, 0.5f) == doctest::Approx(0.25f));
		CHECK(evaluateTweenEase(UIEaseType::EaseOutCubic, 1.0f) == doctest::Approx(1.0f));
		CHECK(evaluateTweenEase(UIEaseType::Bounce, 1.0f) == doctest::Approx(1.0f));

		// 6. End submission
		auto immediateCtx = device.getImmediate();
		REQUIRE(immediateCtx != nullptr);
		batcher.end(*immediateCtx);

		// 7. Steady-state zero heap allocation verification
		for (int frame = 0; frame < 10; ++frame)
		{
			ScopedZeroHeapScope zeroHeap(false);
			batcher.begin(1920, 1080);
			batcher.drawSprite(ComputedRect{ 10.0f, 10.0f, 50.0f, 50.0f }, texA);
			batcher.pushClipRect(ComputedRect{ 0.0f, 0.0f, 500.0f, 500.0f });
			batcher.drawNineSlice(ComputedRect{ 20.0f, 20.0f, 100.0f, 100.0f }, texA, border);
			batcher.popClipRect();
			CHECK_FALSE(zeroHeap.hasAllocations());
		}
	}

	TEST_CASE("M11.3: MSDF Typography, Unicode UTF-8 & Localization")
	{
		// 1. MSDF Median & Alpha Math
		CHECK(MsdfFont::evaluateMsdfMedian(0.1f, 0.6f, 0.9f) == doctest::Approx(0.6f));
		CHECK(MsdfFont::computeMsdfAlpha(0.5f, 0.5f, 0.5f, 4.0f) == doctest::Approx(0.5f));
		CHECK(MsdfFont::computeMsdfAlpha(1.0f, 1.0f, 1.0f, 4.0f) == doctest::Approx(1.0f));
		CHECK(MsdfFont::computeMsdfAlpha(0.0f, 0.0f, 0.0f, 4.0f) == doctest::Approx(0.0f));

		// 2. Unicode UTF-8 Decoder
		std::vector<uint32_t> codepoints;
		MsdfFont::decodeUtf8("DarkFire", codepoints);
		CHECK(codepoints.size() == 8);
		CHECK(codepoints[0] == 'D');

		// Multi-byte Latin (2 bytes)
		MsdfFont::decodeUtf8("Caf\xc3\xa9", codepoints); // Café (é = U+00E9)
		CHECK(codepoints.size() == 4);
		CHECK(codepoints[3] == 0x00E9);

		// CJK (3 bytes)
		MsdfFont::decodeUtf8("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", codepoints); // 日本語
		CHECK(codepoints.size() == 3);
		CHECK(codepoints[0] == 0x65E5);
		CHECK(codepoints[1] == 0x672C);
		CHECK(codepoints[2] == 0x8A9E);

		// Emoji (4 bytes)
		MsdfFont::decodeUtf8("\xf0\x9f\x8e\xae", codepoints); // 🎮 U+1F3AE
		CHECK(codepoints.size() == 1);
		CHECK(codepoints[0] == 0x1F3AE);

		// 3. Glyph Fallback Font Chain
		auto primaryFont = std::make_shared<MsdfFont>();
		auto fallbackFont = std::make_shared<MsdfFont>();

		GlyphMetric latinA{};
		latinA.codepoint = 'A';
		latinA.advance = 0.65f;
		primaryFont->registerGlyph(latinA);

		GlyphMetric cjkChar{};
		cjkChar.codepoint = 0x65E5; // 日
		cjkChar.advance = 1.0f;
		fallbackFont->registerGlyph(cjkChar);

		primaryFont->addFallbackFont(fallbackFont);

		// Primary font has 'A'
		const auto* gA = primaryFont->getGlyph('A');
		REQUIRE(gA != nullptr);
		CHECK(gA->advance == doctest::Approx(0.65f));

		// Primary misses CJK, fallback resolves it
		const auto* gCJK = primaryFont->getGlyph(0x65E5);
		REQUIRE(gCJK != nullptr);
		CHECK(gCJK->advance == doctest::Approx(1.0f));

		// Missing codepoint returns nullptr
		CHECK(primaryFont->getGlyph(0x1234) == nullptr);

		// 4. LocalizationTable
		LocalizationTable locTable;
		locTable.setEntry("en-US", "HUD_HEALTH", "Health: {0}/{1}");
		locTable.setEntry("en-US", "HUD_SCORE", "Score");
		locTable.setEntry("ja-JP", "HUD_SCORE", "スコア");

		locTable.setCulture("ja-JP");
		CHECK(locTable.getString("HUD_SCORE") == "スコア");
		// Falls back to en-US for HUD_HEALTH
		std::string args[2] = { "75", "100" };
		CHECK(locTable.format("HUD_HEALTH", args) == "Health: 75/100");

		// Unknown key returns raw key
		CHECK(locTable.getString("UNKNOWN_KEY") == "UNKNOWN_KEY");
	}

	TEST_CASE("M11.4: Input Routing, Focus Graph & Accessibility")
	{
		UIFocusNavigator nav;

		// Build a cross layout:
		//            Widget 2 (Up)
		// Widget 4 (Left) - Widget 1 (Center) - Widget 5 (Right)
		//            Widget 3 (Down)
		FocusWidget wCenter{ 1, ComputedRect{ 100.0f, 100.0f, 50.0f, 50.0f }, true, { 0, 0, 0, 0 } };
		FocusWidget wUp{ 2, ComputedRect{ 100.0f, 20.0f, 50.0f, 50.0f }, true, { 0, 0, 0, 0 } };
		FocusWidget wDown{ 3, ComputedRect{ 100.0f, 180.0f, 50.0f, 50.0f }, true, { 0, 0, 0, 0 } };
		FocusWidget wLeft{ 4, ComputedRect{ 20.0f, 100.0f, 50.0f, 50.0f }, true, { 0, 0, 0, 0 } };
		FocusWidget wRight{ 5, ComputedRect{ 180.0f, 100.0f, 50.0f, 50.0f }, true, { 0, 0, 0, 0 } };

		nav.registerWidget(wCenter);
		nav.registerWidget(wUp);
		nav.registerWidget(wDown);
		nav.registerWidget(wLeft);
		nav.registerWidget(wRight);

		nav.setFocusedWidget(1); // Start at Center
		CHECK(nav.getFocusedWidget() == 1);

		// Spatial navigation
		CHECK(nav.navigate(NavDirection::Up));
		CHECK(nav.getFocusedWidget() == 2);

		CHECK(nav.navigate(NavDirection::Down));
		CHECK(nav.getFocusedWidget() == 1);

		CHECK(nav.navigate(NavDirection::Left));
		CHECK(nav.getFocusedWidget() == 4);

		CHECK(nav.navigate(NavDirection::Right));
		CHECK(nav.getFocusedWidget() == 1);

		// Explicit link override
		FocusWidget wSpecial{ 6, ComputedRect{ 100.0f, 100.0f, 50.0f, 50.0f }, true, { 0, 0, 0, 2 } }; // Right -> Up (2)
		nav.registerWidget(wSpecial);
		nav.setFocusedWidget(6);
		CHECK(nav.navigate(NavDirection::Right));
		CHECK(nav.getFocusedWidget() == 2);

		// Mouse Hover
		nav.onMouseHover(25.0f, 105.0f); // Hover over wLeft
		CHECK(nav.getFocusedWidget() == 4);

		// Accessibility settings
		AccessibilitySettings acc{};
		acc.textScaleMultiplier = 2.5f; // Clamped to 2.0f
		acc.highContrastMode = true;
		acc.colorblindMode = ColorblindMode::Protanopia;
		nav.setAccessibilitySettings(acc);
		CHECK(nav.getAccessibilitySettings().textScaleMultiplier == doctest::Approx(2.0f));
		CHECK(nav.getAccessibilitySettings().highContrastMode == true);

		// Colorblind filter
		Color testCol(1.0f, 0.0f, 0.0f, 1.0f); // Pure Red
		Color protanopia = UIFocusNavigator::applyColorblindFilter(testCol, ColorblindMode::Protanopia);
		CHECK(protanopia.x == doctest::Approx(0.56667f));
		CHECK(protanopia.w == doctest::Approx(1.0f));

		// Steady-state zero heap allocation verification
		for (int frame = 0; frame < 10; ++frame)
		{
			ScopedZeroHeapScope zeroHeap(false);
			nav.navigate(NavDirection::Up);
			nav.navigate(NavDirection::Down);
			CHECK_FALSE(zeroHeap.hasAllocations());
		}
	}

	TEST_CASE("M11.5: Milestone 11 Lifecycle & Memory Leak Audit")
	{
		const size_t baselineAllocs = MemoryTracker::getActiveAllocationCount();

		{
			NullRHIDevice device;
			ShaderLibrary shaderLib(device);

			auto canvas = std::make_unique<UICanvas>();
			canvas->setReferenceResolution(1920, 1080);

			auto batcher = std::make_unique<UIBatcher>(device, shaderLib);
			batcher->begin(1920, 1080);

			auto font = std::make_shared<MsdfFont>();
			GlyphMetric g{};
			g.codepoint = 65;
			font->registerGlyph(g);

			auto loc = std::make_unique<LocalizationTable>();
			loc->setEntry("en-US", "TEST", "Value");

			auto nav = std::make_unique<UIFocusNavigator>();
			FocusWidget fw{ 1, ComputedRect{ 0.0f, 0.0f, 10.0f, 10.0f }, true, {} };
			nav->registerWidget(fw);
		}

		CHECK(MemoryTracker::getActiveAllocationCount() == baselineAllocs);
		CHECK(MemoryTracker::dumpLeaks() == 0);
	}
}
