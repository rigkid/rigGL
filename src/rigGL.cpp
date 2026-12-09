#include "rigGL.h"

#include "core/RigKitEngine.h"
#include "core/pack/PackRegistry.h"
#include "IGpuBackend.h"

#include <spdlog/spdlog.h>

namespace rigkit {

rigGL::rigGL() : IPack("rigGL") {}

bool rigGL::init() {
	spdlog::info("[rigGL] init");
	m_backend = std::make_unique<rig::gl::GlGpuBackend>();
	return true;
}

void rigGL::setup() {
	auto* engine = getEngine();
	if (!engine || !m_backend) {
		return;
	}
	rig::rendering::registerGpuBackend(engine, m_backend.get());
	spdlog::info("[rigGL] setup - GlGpuBackend registered");
}

void rigGL::cleanup() {
	auto* engine = getEngine();
	if (engine) {
		rig::rendering::registerGpuBackend(engine, nullptr);
	}
	if (m_backend) {
		m_backend->shutdown();
	}
	m_backend.reset();
	spdlog::info("[rigGL] cleanup");
}

} // namespace rigkit

namespace {
struct rigGLRegistrar {
	rigGLRegistrar() {
		rigkit::PackRegistry::instance().addFactory("rigGL", []() {
			return std::shared_ptr<rigkit::IPack>(std::make_shared<rigkit::rigGL>());
		});
	}
};
static rigGLRegistrar rigGL_auto_reg;
} // namespace
