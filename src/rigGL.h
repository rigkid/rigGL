#pragma once

#include "core/pack/IPack.h"
#include "GlGpuBackend.h"

#include <memory>

namespace rigkit {

/**
 * @brief OpenGL / GLES2 leaf on rigRendering.
 * @details Owns a `GlGpuBackend` and registers it with the engine in setup().
 */
class rigGL : public IPack {
  public:
	rigGL();
	bool init() override;
	void setup() override;
	void cleanup() override;

  private:
	std::unique_ptr<rig::gl::GlGpuBackend> m_backend;
};

} // namespace rigkit
