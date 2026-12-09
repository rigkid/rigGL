#pragma once

#include "core/U_core.h"
#include "packs/rigRendering/src/GpuHandles.h"

#include <cstdint>
#include <vector>

/**
 * @brief CPU presenter on the rigGL leaf.
 * @details Fills a small RGBA buffer on the CPU each frame, uploads it to one texture,
 * and presents it fullscreen with blitToScreen - the path software rasterizers use.
 */
class GlApp : public rigkit::IApp {
  public:
	void setup() override;
	void update(float dt) override;
	void draw() override;
	void exit() override;

  private:
	static constexpr int kW = 320;
	static constexpr int kH = 240;
	std::vector<uint8_t> m_pixels;
	rig::rendering::TextureHandle m_tex{};
	float m_time = 0.f;
};
