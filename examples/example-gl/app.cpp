#include "app.h"

#include "core/RigKitEngine.h"
#include "core/pack/MPack.h"
#include "packs/rigComponent/src/rigComponent.h"
#include "packs/rigGL/src/rigGL.h"
#include "packs/rigRendering/src/IGpuBackend.h"
#include "packs/rigRendering/src/rigRendering.h"

#include <cmath>
#include <spdlog/spdlog.h>

namespace rr = rig::rendering;

void GlApp::setup() {
	spdlog::info("example-gl - CPU pixels, uploadTexture, blitToScreen");
	if (auto* packs = m_engine->getPackManager()) {
		packs->registerPack<rigkit::rigComponent>();
		packs->registerPack<rigkit::rigRendering>();
		packs->registerPack<rigkit::rigGL>();
		packs->initAll();
		packs->setupAll();
	}
	m_pixels.assign(static_cast<size_t>(kW) * kH * 4, 255);
}

void GlApp::update(float dt) {
	m_time += dt;
	uint8_t* p = m_pixels.data();
	for (int y = 0; y < kH; ++y) {
		for (int x = 0; x < kW; ++x) {
			const float u = static_cast<float>(x) / kW;
			const float v = static_cast<float>(y) / kH;
			const float wave = 0.5f + 0.5f * std::sin(10.f * u + 6.f * v + 2.f * m_time);
			p[0] = static_cast<uint8_t>(255.f * u);
			p[1] = static_cast<uint8_t>(255.f * wave);
			p[2] = static_cast<uint8_t>(255.f * v);
			p += 4;
		}
	}
}

void GlApp::draw() {
	auto* gpu = rr::gpuBackend(m_engine);
	if (!gpu || !gpu->ready()) {
		return;
	}
	if (!m_tex) {
		m_tex = gpu->createTexture(kW, kH, rr::PixelFormat::Rgba8, rr::TexFilter::Nearest);
	}
	if (gpu->uploadTexture(m_tex, m_pixels.data(), kW, kH, rr::PixelFormat::Rgba8,
						   rr::TexFilter::Nearest)) {
		gpu->blitToScreen(m_tex, rr::TextureYOrigin::TopLeft);
	}
}

void GlApp::exit() {
	if (auto* gpu = rr::gpuBackend(m_engine)) {
		gpu->destroyTexture(m_tex);
	}
}
