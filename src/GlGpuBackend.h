#pragma once

/**
 * @file
 * @brief GLES2 / GL 3.3 fulfillment of `rig::rendering::IGpuBackend`.
 */

#include "IGpuBackend.h"
#include "ShaderLibrary.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rig {
namespace gl {

class GlGpuBackend final : public rendering::IGpuBackend {
  public:
	GlGpuBackend() = default;
	~GlGpuBackend() override;

	bool ready() const override;
	bool supportsFloatTargets() const override;

	rendering::TextureHandle createTexture(int w, int h, rendering::PixelFormat fmt,
										   rendering::TexFilter filter) override;
	bool uploadTexture(rendering::TextureHandle tex, const void* data, int w, int h,
					   rendering::PixelFormat fmt, rendering::TexFilter filter) override;
	bool uploadTextureRect(rendering::TextureHandle tex, const void* data, int w, int h, int x,
						   int y, int rw, int rh, rendering::PixelFormat fmt) override;
	void destroyTexture(rendering::TextureHandle& tex) override;

	rendering::TargetHandle createTarget(
		int w, int h, rendering::PixelFormat fmt = rendering::PixelFormat::Rgba8,
		rendering::TexFilter filter = rendering::TexFilter::Linear) override;
	bool resizeTarget(rendering::TargetHandle target, int w, int h) override;
	void destroyTarget(rendering::TargetHandle& target) override;
	rendering::TextureHandle targetColor(rendering::TargetHandle target) const override;

	rendering::ShaderHandle compile(const rendering::ShaderSource& src) override;
	void destroyShader(rendering::ShaderHandle& shader) override;
	void invalidateShader(const std::string& name) override;
	std::string lastShaderError(const std::string& name) const override;

	bool runPass(rendering::TargetHandle dest, const rendering::PassDesc& pass) override;
	bool runGeometryPass(rendering::TargetHandle dest,
						 const rendering::GeometryPassDesc& pass) override;
	bool runExternalPass(rendering::TargetHandle dest, const float clearRgba[4],
						 const std::function<bool()>& draw) override;
	bool blitToScreen(rendering::TextureHandle tex, rendering::TextureYOrigin yOrigin) override;
	bool downloadTarget(rendering::TargetHandle target,
						std::vector<uint8_t>& rgbaOut) const override;
	bool downloadTexture(rendering::TextureHandle tex, int w, int h,
						 std::vector<uint8_t>& rgbaOut) const override;
	unsigned nativeTextureId(rendering::TextureHandle tex) const override;
	bool runLegacyPass(rendering::TargetHandle dest, const rendering::ShaderSource& shader,
					   rendering::TextureHandle src, rendering::TextureHandle overlay,
					   rendering::TextureHandle mask,
					   const std::function<void(unsigned program)>& setUniforms) override;

	void shutdown();

  private:
	struct TexRec {
		unsigned gl = 0;
		int w = 0;
		int h = 0;
		rendering::PixelFormat fmt = rendering::PixelFormat::Rgba8;
		bool swizzleBgra = false; ///< GLES2 zero-copy BGRA: raw bytes uploaded as GL_RGBA
	};
	struct TargetRec {
		unsigned fbo = 0;
		rendering::TextureHandle color{};
		int w = 0;
		int h = 0;
		rendering::PixelFormat fmt = rendering::PixelFormat::Rgba8;
		rendering::TexFilter filter = rendering::TexFilter::Linear;
	};
	struct ShaderRec {
		unsigned prog = 0;
		std::string name;
	};
	struct ProgramEntry {
		unsigned prog = 0;
		bool dirty = false;
		std::string lastError;
	};
	/**
	 * @brief Four-slot pixel-upload ring; storage is allocated once per size/format.
	 * @details Avoids per-frame `glTexImage2D` orphaning on long-running Pi installs.
	 */
	struct StageRing {
		static constexpr int kCount = 4;
		unsigned tex[kCount] = {};
		unsigned retired[kCount] = {};
		int w = 0;
		int h = 0;
		unsigned internal = 0;
		unsigned format = 0;
		int slot = 0;
	};

	uint64_t nextId();
	bool ensureQuad();
	bool ensureBlitProg();
	bool ensureAuxFbo();
	void releaseStage(StageRing& ring, bool glAlive);
	unsigned uploadStage(StageRing& ring, int w, int h, unsigned internal, unsigned format,
						 unsigned type, const void* data, int align, int filter);
	bool unpackIntoTexture(TexRec& dst, const void* data, int w, int h, rendering::PixelFormat fmt,
						   rendering::TexFilter filter);
	unsigned glTex(rendering::TextureHandle h) const;
	void applyParams(unsigned prog, const rendering::ParamBuf& params);
	void bindFullscreenSrc(unsigned prog, unsigned srcTex);
	void drawQuad();
	bool bindTarget(rendering::TargetHandle dest);
	unsigned resolveProgram(const rendering::ShaderSource& src);
	rendering::ShaderLibrary& shaders();
	const std::string& defaultQuadVert();

	mutable std::recursive_mutex m_mu;
	uint64_t m_next = 1;
	rendering::ShaderLibrary m_fallbackShaders;
	std::string m_defaultVertEs;
	std::string m_defaultVertGl;
	std::unordered_map<uint64_t, TexRec> m_textures;
	std::unordered_map<uint64_t, TargetRec> m_targets;
	std::unordered_map<uint64_t, ShaderRec> m_shaders;
	std::unordered_map<std::string, ProgramEntry> m_programCache;

	StageRing m_stage;
	StageRing m_stageUv;

	unsigned m_vao = 0;
	unsigned m_vbo = 0;
	unsigned m_geoVao = 0; ///< Core-profile VAO for `runGeometryPass` (separate from blit quad)
	unsigned m_blitProg = 0;
	unsigned m_auxFbo = 0;
	bool m_quadReady = false;
	mutable int m_floatTargetsProbe = -1;
};

} // namespace gl
} // namespace rig
