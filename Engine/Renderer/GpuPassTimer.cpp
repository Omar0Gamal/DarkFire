#include "Engine/Renderer/GpuPassTimer.h"
#include <d3d11.h>

namespace df::renderer
{
	namespace
	{
		ID3D11DeviceContext* asContext(void* p)
		{
			return static_cast<ID3D11DeviceContext*>(p);
		}
		ID3D11Query* asQuery(void* p)
		{
			return static_cast<ID3D11Query*>(p);
		}

		template<typename T>
		bool readQuery(ID3D11DeviceContext* ctx, void* query, T& out, bool wait)
		{
			for (;;)
			{
				const HRESULT hr = ctx->GetData(asQuery(query), &out, sizeof(T), 0);
				if (hr == S_OK) return true;
				if (hr != S_FALSE || !wait) return false;
			}
		}
	}

	GpuPassTimer::~GpuPassTimer()
	{
		release();
	}

	bool GpuPassTimer::enable(void* nativeDevice, void* nativeContext)
	{
		if (m_device || !nativeDevice || !nativeContext) return m_device != nullptr;
		m_device = nativeDevice;
		m_context = nativeContext;

		auto* device = static_cast<ID3D11Device*>(m_device);
		D3D11_QUERY_DESC disjointDesc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
		for (auto& frame : m_frames)
		{
			ID3D11Query* disjoint = nullptr;
			if (FAILED(device->CreateQuery(&disjointDesc, &disjoint)))
			{
				release();
				return false;
			}
			frame.disjoint = disjoint;
			frame.frameBegin = createTimestampQuery();
			frame.frameEnd = createTimestampQuery();
			for (auto& pass : frame.passes)
			{
				pass.begin = createTimestampQuery();
				pass.end = createTimestampQuery();
			}
		}
		return true;
	}

	void* GpuPassTimer::createTimestampQuery() const
	{
		D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP, 0};
		ID3D11Query* query = nullptr;
		static_cast<ID3D11Device*>(m_device)->CreateQuery(&desc, &query);
		return query;
	}

	void GpuPassTimer::release()
	{
		auto releaseQuery = [](void*& q)
		{
			if (q) asQuery(q)->Release();
			q = nullptr;
		};
		for (auto& frame : m_frames)
		{
			releaseQuery(frame.disjoint);
			releaseQuery(frame.frameBegin);
			releaseQuery(frame.frameEnd);
			for (auto& pass : frame.passes)
			{
				releaseQuery(pass.begin);
				releaseQuery(pass.end);
			}
			frame.pending = false;
		}
		m_device = nullptr;
		m_context = nullptr;
	}

	void GpuPassTimer::beginFrame()
	{
		if (!isEnabled() || m_inFrame) return;
		FrameQueries& frame = m_frames[m_current];
		if (frame.pending) resolve(frame, true);

		frame.passCount = 0;
		frame.frameIndex = m_frameCounter;
		auto* ctx = asContext(m_context);
		ctx->Begin(asQuery(frame.disjoint));
		ctx->End(asQuery(frame.frameBegin));
		m_inFrame = true;
		m_depth = 0;
	}

	void GpuPassTimer::endFrame()
	{
		if (!isEnabled() || !m_inFrame) return;
		FrameQueries& frame = m_frames[m_current];
		auto* ctx = asContext(m_context);
		ctx->End(asQuery(frame.frameEnd));
		ctx->End(asQuery(frame.disjoint));
		frame.pending = true;
		m_inFrame = false;
		++m_frameCounter;
		m_current = (m_current + 1) % kFramesInFlight;
	}

	void GpuPassTimer::beginPass(const char* name)
	{
		if (!isEnabled() || !m_inFrame) return;
		if (m_depth++ > 0) return; // only top-level passes are timed
		FrameQueries& frame = m_frames[m_current];
		if (frame.passCount >= kMaxPassesPerFrame) return;
		PassQueries& pass = frame.passes[frame.passCount];
		pass.name = name;
		asContext(m_context)->End(asQuery(pass.begin));
	}

	void GpuPassTimer::endPass()
	{
		if (!isEnabled() || !m_inFrame || m_depth == 0) return;
		if (--m_depth > 0) return;
		FrameQueries& frame = m_frames[m_current];
		if (frame.passCount >= kMaxPassesPerFrame) return;
		asContext(m_context)->End(asQuery(frame.passes[frame.passCount].end));
		++frame.passCount;
	}

	void GpuPassTimer::flush()
	{
		if (!isEnabled()) return;
		for (uint32_t i = 0; i < kFramesInFlight; ++i)
		{
			FrameQueries& frame = m_frames[(m_current + i) % kFramesInFlight];
			if (frame.pending) resolve(frame, true);
		}
	}

	void GpuPassTimer::resolve(FrameQueries& frame, bool wait)
	{
		auto* ctx = asContext(m_context);
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
		if (!readQuery(ctx, frame.disjoint, disjoint, wait)) return;
		frame.pending = false;
		if (disjoint.Disjoint || disjoint.Frequency == 0 || frame.frameIndex < m_skipFrames) return;

		const double toMs = 1000.0 / static_cast<double>(disjoint.Frequency);
		UINT64 frameBegin = 0, frameEnd = 0;
		if (readQuery(ctx, frame.frameBegin, frameBegin, true) && readQuery(ctx, frame.frameEnd, frameEnd, true) &&
			frameEnd >= frameBegin)
		{
			m_frameMsSum += static_cast<double>(frameEnd - frameBegin) * toMs;
			++m_frameSamples;
		}
		for (uint32_t i = 0; i < frame.passCount; ++i)
		{
			UINT64 begin = 0, end = 0;
			if (readQuery(ctx, frame.passes[i].begin, begin, true) && readQuery(ctx, frame.passes[i].end, end, true) &&
				end >= begin)
			{
				addSample(frame.passes[i].name, static_cast<double>(end - begin) * toMs);
			}
		}
	}

	// Running mean per pass name. Names come from IRenderPass::getName() and stay valid for the pass's life.
	void GpuPassTimer::addSample(const char* name, double ms)
	{
		if (!name) return;
		for (auto& avg : m_averages)
		{
			if (avg.name == name)
			{
				++avg.samples;
				avg.averageMs += (ms - avg.averageMs) / static_cast<double>(avg.samples);
				return;
			}
		}
		m_averages.push_back(PassAverage{name, ms, 1});
	}

	double GpuPassTimer::getAverageFrameMs() const noexcept
	{
		return m_frameSamples > 0 ? m_frameMsSum / static_cast<double>(m_frameSamples) : 0.0;
	}
}
