#include "GlGpuBackend.h"

#include "rendering/U_gladGlfw.h"

#include <algorithm>
#include <cstring>
#include <spdlog/spdlog.h>
#include <vector>

namespace rig {
namespace gl {
namespace {

bool isGles() {
#if defined(RIGKIT_GLES)
	return true;
#else
	return false;
#endif
}

bool needsShaderUnpack(rendering::PixelFormat fmt) {
	return fmt == rendering::PixelFormat::Yuy2 || fmt == rendering::PixelFormat::Nv12 ||
		   fmt == rendering::PixelFormat::Depth16;
}

bool compileShader(unsigned type, const char* src, unsigned& out, std::string* errOut = nullptr) {
	out = glCreateShader(type);
	glShaderSource(out, 1, &src, nullptr);
	glCompileShader(out);
	GLint ok = 0;
	glGetShaderiv(out, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[1024];
		glGetShaderInfoLog(out, sizeof(log), nullptr, log);
		spdlog::error("[rigGL] shader compile: {}", log);
		if (errOut) {
			*errOut = log;
		}
		glDeleteShader(out);
		out = 0;
		return false;
	}
	return true;
}

unsigned linkProgram(const char* vert, const char* frag, bool /*gles*/,
					 std::string* errOut = nullptr) {
	unsigned vs = 0, fs = 0;
	if (!compileShader(GL_VERTEX_SHADER, vert, vs, errOut) ||
		!compileShader(GL_FRAGMENT_SHADER, frag, fs, errOut)) {
		if (vs) {
			glDeleteShader(vs);
		}
		if (fs) {
			glDeleteShader(fs);
		}
		return 0;
	}
	unsigned prog = glCreateProgram();
	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	// Bind before link on both GLES and desktop core - locations are not ordinal by default.
	glBindAttribLocation(prog, 0, "aPos");
	glBindAttribLocation(prog, 1, "aUv");
	glLinkProgram(prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	GLint ok = 0;
	glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[1024];
		glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
		spdlog::error("[rigGL] link: {}", log);
		if (errOut) {
			*errOut = log;
		}
		glDeleteProgram(prog);
		return 0;
	}
	return prog;
}

unsigned linkProgramAttribs(const char* vert, const char* frag,
							const rendering::VertexAttrib* attribs, int attribCount,
							std::string* errOut = nullptr) {
	unsigned vs = 0, fs = 0;
	if (!compileShader(GL_VERTEX_SHADER, vert, vs, errOut) ||
		!compileShader(GL_FRAGMENT_SHADER, frag, fs, errOut)) {
		if (vs) {
			glDeleteShader(vs);
		}
		if (fs) {
			glDeleteShader(fs);
		}
		return 0;
	}
	unsigned prog = glCreateProgram();
	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	for (int i = 0; i < attribCount; ++i) {
		if (attribs[i].name) {
			glBindAttribLocation(prog, static_cast<unsigned>(i), attribs[i].name);
		}
	}
	glLinkProgram(prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	GLint ok = 0;
	glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[1024];
		glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
		spdlog::error("[rigGL] geometry link: {}", log);
		if (errOut) {
			*errOut = log;
		}
		glDeleteProgram(prog);
		return 0;
	}
	return prog;
}

GLenum glMinFilter(rendering::TexFilter f) {
	return f == rendering::TexFilter::Nearest ? GL_NEAREST : GL_LINEAR;
}

bool mapFormat(rendering::PixelFormat fmt, GLint& internal, GLenum& format, GLenum& type,
			   int& align, bool& swizzleBgra) {
	swizzleBgra = false;
	type = GL_UNSIGNED_BYTE;
	align = 1;
	switch (fmt) {
	case rendering::PixelFormat::Rgba8:
	case rendering::PixelFormat::Yuy2:
	case rendering::PixelFormat::Nv12:
	case rendering::PixelFormat::Depth16:
		// Packed / planar video formats unpack into RGBA8 storage.
		internal = GL_RGBA;
		format = GL_RGBA;
		return true;
	case rendering::PixelFormat::Bgra8:
#if defined(RIGKIT_GLES)
		// Zero-copy on GLES2: upload raw BGRA bytes as GL_RGBA and swizzle in blit shader.
		internal = GL_RGBA;
		format = GL_RGBA;
		swizzleBgra = true;
#else
		internal = GL_RGBA;
		format = GL_BGRA;
#endif
		return true;
	case rendering::PixelFormat::Rgb8:
		internal = GL_RGB;
		format = GL_RGB;
		return true;
	case rendering::PixelFormat::Bgr8:
#if defined(RIGKIT_GLES)
		return false;
#else
		internal = GL_RGB;
		format = GL_BGR;
		return true;
#endif
	case rendering::PixelFormat::Gray8:
#if defined(GL_R8) && !defined(RIGKIT_GLES)
		internal = GL_R8;
		format = GL_RED;
#else
		internal = GL_LUMINANCE;
		format = GL_LUMINANCE;
#endif
		return true;
	case rendering::PixelFormat::Rgba16f:
		type = GL_FLOAT;
		align = 4;
		format = GL_RGBA;
#if defined(RIGKIT_GLES)
		internal = GL_RGBA;
#else
		internal = GL_RGBA16F;
#endif
		return true;
	case rendering::PixelFormat::Rgba32f:
		type = GL_FLOAT;
		align = 4;
		format = GL_RGBA;
#if defined(RIGKIT_GLES)
		internal = GL_RGBA;
#else
		internal = GL_RGBA32F;
#endif
		return true;
	default:
		return false;
	}
}

void uploadRows(GLenum target, int x, int y, int rw, int rh, int fullW, GLenum format, GLenum type,
				const uint8_t* data, int bpp) {
	// Pi GLES2: no GL_UNPACK_ROW_LENGTH - upload row by row when a sub-rect is used.
	if (rw == fullW) {
		glTexSubImage2D(
			target, 0, x, y, rw, rh, format, type,
			data + static_cast<size_t>(y) * static_cast<size_t>(fullW) * static_cast<size_t>(bpp) +
				static_cast<size_t>(x) * bpp);
		return;
	}
	for (int row = 0; row < rh; ++row) {
		const uint8_t* src = data +
							 static_cast<size_t>(y + row) * static_cast<size_t>(fullW) * bpp +
							 static_cast<size_t>(x) * bpp;
		glTexSubImage2D(target, 0, x, y + row, rw, 1, format, type, src);
	}
}

} // namespace

GlGpuBackend::~GlGpuBackend() {
	shutdown();
}

void GlGpuBackend::releaseStage(StageRing& ring, bool glAlive) {
	for (int i = 0; i < StageRing::kCount; ++i) {
		if (glAlive && ring.tex[i]) {
			glDeleteTextures(1, &ring.tex[i]);
		}
		if (glAlive && ring.retired[i]) {
			glDeleteTextures(1, &ring.retired[i]);
		}
		ring.tex[i] = 0;
		ring.retired[i] = 0;
	}
	ring.w = 0;
	ring.h = 0;
	ring.internal = 0;
	ring.format = 0;
	ring.slot = 0;
}

unsigned GlGpuBackend::uploadStage(StageRing& ring, int w, int h, unsigned internal,
								   unsigned format, unsigned type, const void* data, int align,
								   int filter) {
	if (!data || w <= 0 || h <= 0 || !ready()) {
		return 0;
	}
	const bool same = ring.tex[0] != 0 && ring.w == w && ring.h == h && ring.internal == internal &&
					  ring.format == format;
	if (!same) {
		for (int i = 0; i < StageRing::kCount; ++i) {
			if (ring.retired[i]) {
				glDeleteTextures(1, &ring.retired[i]);
			}
			ring.retired[i] = ring.tex[i];
			ring.tex[i] = 0;
		}
		ring.w = w;
		ring.h = h;
		ring.internal = internal;
		ring.format = format;
		for (int i = 0; i < StageRing::kCount; ++i) {
			glGenTextures(1, &ring.tex[i]);
			if (!ring.tex[i]) {
				releaseStage(ring, true);
				return 0;
			}
			glBindTexture(GL_TEXTURE_2D, ring.tex[i]);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internal), w, h, 0, format, type,
						 nullptr);
		}
		ring.slot = 0;
	} else {
		for (unsigned& old : ring.retired) {
			if (old) {
				glDeleteTextures(1, &old);
				old = 0;
			}
		}
		ring.slot = (ring.slot + 1) % StageRing::kCount;
	}
	const unsigned tex = ring.tex[ring.slot];
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	glPixelStorei(GL_UNPACK_ALIGNMENT, align);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, format, type, data);
	glBindTexture(GL_TEXTURE_2D, 0);
	return tex;
}

void GlGpuBackend::shutdown() {
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	const bool glAlive = ready();
	releaseStage(m_stage, glAlive);
	releaseStage(m_stageUv, glAlive);
	if (glAlive) {
		for (auto& kv : m_programCache) {
			if (kv.second.prog) {
				glDeleteProgram(kv.second.prog);
			}
		}
		for (auto& kv : m_targets) {
			if (kv.second.fbo) {
				glDeleteFramebuffers(1, &kv.second.fbo);
			}
		}
		for (auto& kv : m_textures) {
			if (kv.second.gl) {
				glDeleteTextures(1, &kv.second.gl);
			}
		}
		if (m_blitProg) {
			glDeleteProgram(m_blitProg);
		}
		if (m_vbo) {
			glDeleteBuffers(1, &m_vbo);
		}
		if (m_vao) {
			glDeleteVertexArrays(1, &m_vao);
		}
		if (m_geoVao) {
			glDeleteVertexArrays(1, &m_geoVao);
		}
		if (m_auxFbo) {
			glDeleteFramebuffers(1, &m_auxFbo);
		}
	}
	m_shaders.clear();
	m_programCache.clear();
	m_targets.clear();
	m_textures.clear();
	m_blitProg = 0;
	m_vbo = 0;
	m_vao = 0;
	m_geoVao = 0;
	m_auxFbo = 0;
	m_quadReady = false;
	m_floatTargetsProbe = -1;
}

bool GlGpuBackend::ready() const {
	return glfwGetCurrentContext() != nullptr;
}

bool GlGpuBackend::supportsFloatTargets() const {
	if (!ready()) {
		return false;
	}
	if (m_floatTargetsProbe >= 0) {
		return m_floatTargetsProbe == 1;
	}
	GLint vtf = 0;
	glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &vtf);
	if (vtf < 2) {
		m_floatTargetsProbe = 0;
		return false;
	}
	GLint prevFbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
	GLuint tex = 0;
	GLuint fbo = 0;
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
#if defined(RIGKIT_GLES)
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_FLOAT, nullptr);
#else
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 1, 1, 0, GL_RGBA, GL_FLOAT, nullptr);
#endif
	const GLenum texErr = glGetError();
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
	const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
	glDeleteFramebuffers(1, &fbo);
	glDeleteTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, 0);
	m_floatTargetsProbe = (texErr == GL_NO_ERROR && status == GL_FRAMEBUFFER_COMPLETE) ? 1 : 0;
	return m_floatTargetsProbe == 1;
}

uint64_t GlGpuBackend::nextId() {
	return m_next++;
}

unsigned GlGpuBackend::glTex(rendering::TextureHandle h) const {
	auto it = m_textures.find(h.id);
	return it == m_textures.end() ? 0 : it->second.gl;
}

bool GlGpuBackend::ensureQuad() {
	if (m_quadReady) {
		return true;
	}
	const float verts[] = {
		-1.f, -1.f, 0.f, 0.f, 1.f, -1.f, 1.f, 0.f, -1.f, 1.f, 0.f, 1.f, 1.f, 1.f, 1.f, 1.f,
	};
	glGenVertexArrays(1, &m_vao);
	glGenBuffers(1, &m_vbo);
	glBindVertexArray(m_vao);
	glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
	glBindVertexArray(0);
	m_quadReady = true;
	return true;
}

rendering::ShaderLibrary& GlGpuBackend::shaders() {
	if (auto* lib = rendering::shaderLibrary()) {
		return *lib;
	}
	return m_fallbackShaders;
}

const std::string& GlGpuBackend::defaultQuadVert() {
	if (m_defaultVertEs.empty() || m_defaultVertGl.empty()) {
		const std::string body = shaders().loadRawFile("rigGL/fullscreen.vert.glsl", true);
		if (!body.empty()) {
			rendering::ShaderLoadOptions opts;
			opts.prelude = rendering::ShaderPrelude::Raw;
			const rendering::ShaderSource s = rendering::ShaderLibrary::fromCode(
				"rigGL/fullscreen", "", rendering::ShaderDialect::Portable, opts, body);
			m_defaultVertEs = s.vertEs100;
			m_defaultVertGl = s.vertGl330;
		}
	}
	return isGles() ? m_defaultVertEs : m_defaultVertGl;
}

bool GlGpuBackend::ensureBlitProg() {
	if (m_blitProg) {
		return true;
	}
	const rendering::ShaderSource blit = shaders().loadPass("rigGL/blit");
	const std::string& vert = defaultQuadVert();
	const std::string& frag = isGles() ? blit.fragEs100 : blit.fragGl330;
	if (vert.empty() || frag.empty()) {
		spdlog::error("[rigGL] missing rigGL/fullscreen.vert.glsl or rigGL/blit.frag.glsl");
		return false;
	}
	m_blitProg = linkProgram(vert.c_str(), frag.c_str(), isGles());
	return m_blitProg != 0;
}

bool GlGpuBackend::ensureAuxFbo() {
	if (m_auxFbo) {
		return true;
	}
	glGenFramebuffers(1, &m_auxFbo);
	return m_auxFbo != 0;
}

void GlGpuBackend::drawQuad() {
	ensureQuad();
	glBindVertexArray(m_vao);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindVertexArray(0);
}

bool GlGpuBackend::unpackIntoTexture(TexRec& dst, const void* data, int w, int h,
									 rendering::PixelFormat fmt, rendering::TexFilter filter) {
	if (!ready() || !data || w <= 0 || h <= 0 || !ensureAuxFbo()) {
		return false;
	}
	if (dst.w != w || dst.h != h) {
		glBindTexture(GL_TEXTURE_2D, dst.gl);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		glBindTexture(GL_TEXTURE_2D, 0);
		dst.w = w;
		dst.h = h;
	}
	glBindTexture(GL_TEXTURE_2D, dst.gl);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, glMinFilter(filter));
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, glMinFilter(filter));
	glBindTexture(GL_TEXTURE_2D, 0);

	rendering::ShaderSource src;
	unsigned tex0 = 0;
	unsigned tex1 = 0;
	if (fmt == rendering::PixelFormat::Yuy2) {
		if (w < 2 || (w & 1)) {
			return false;
		}
		src = shaders().loadPass("rigGL/unpack_yuy2");
		tex0 =
			uploadStage(m_stage, w / 2, h, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, data, 1, GL_NEAREST);
		if (!tex0) {
			return false;
		}
	} else if (fmt == rendering::PixelFormat::Nv12) {
		if (w < 2 || (w & 1) || h < 2 || (h & 1)) {
			return false;
		}
		src = shaders().loadPass("rigGL/unpack_nv12");
		const auto* bytes = static_cast<const uint8_t*>(data);
#if defined(RIGKIT_GLES)
		tex0 = uploadStage(m_stage, w, h, GL_LUMINANCE, GL_LUMINANCE, GL_UNSIGNED_BYTE, bytes, 1,
						   GL_LINEAR);
		tex1 = uploadStage(m_stageUv, w / 2, h / 2, GL_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA,
						   GL_UNSIGNED_BYTE,
						   bytes + static_cast<size_t>(w) * static_cast<size_t>(h), 1, GL_LINEAR);
#else
		tex0 = uploadStage(m_stage, w, h, GL_R8, GL_RED, GL_UNSIGNED_BYTE, bytes, 1, GL_LINEAR);
		tex1 = uploadStage(m_stageUv, w / 2, h / 2, GL_RG8, GL_RG, GL_UNSIGNED_BYTE,
						   bytes + static_cast<size_t>(w) * static_cast<size_t>(h), 1, GL_LINEAR);
#endif
		if (!tex0 || !tex1) {
			return false;
		}
	} else if (fmt == rendering::PixelFormat::Depth16) {
		src = shaders().loadPass("rigGL/unpack_depth16");
#if defined(RIGKIT_GLES)
		tex0 = uploadStage(m_stage, w, h, GL_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE,
						   data, 2, GL_NEAREST);
#else
		tex0 = uploadStage(m_stage, w, h, GL_RG8, GL_RG, GL_UNSIGNED_BYTE, data, 2, GL_NEAREST);
#endif
		if (!tex0) {
			return false;
		}
	} else {
		return false;
	}

	const unsigned prog = resolveProgram(src);
	if (!prog) {
		return false;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, m_auxFbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst.gl, 0);
	glViewport(0, 0, w, h);
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	glUseProgram(prog);
	if (fmt == rendering::PixelFormat::Nv12) {
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tex0);
		if (const int loc = glGetUniformLocation(prog, "uY"); loc >= 0) {
			glUniform1i(loc, 0);
		}
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, tex1);
		if (const int loc = glGetUniformLocation(prog, "uUv"); loc >= 0) {
			glUniform1i(loc, 1);
		}
	} else {
		bindFullscreenSrc(prog, tex0);
		if (fmt == rendering::PixelFormat::Yuy2) {
			if (const int loc = glGetUniformLocation(prog, "uWidth"); loc >= 0) {
				glUniform1f(loc, static_cast<float>(w));
			}
		} else if (fmt == rendering::PixelFormat::Depth16) {
			if (const int loc = glGetUniformLocation(prog, "uNear"); loc >= 0) {
				glUniform1f(loc, 300.f);
			}
			if (const int loc = glGetUniformLocation(prog, "uFar"); loc >= 0) {
				glUniform1f(loc, 4000.f);
			}
		}
	}
	drawQuad();
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUseProgram(0);
	glActiveTexture(GL_TEXTURE0);
	dst.fmt = rendering::PixelFormat::Rgba8;
	dst.swizzleBgra = false;
	return true;
}

rendering::TextureHandle GlGpuBackend::createTexture(int w, int h, rendering::PixelFormat fmt,
													 rendering::TexFilter filter) {
	if (!ready() || w <= 0 || h <= 0) {
		return {};
	}
	GLint internal = GL_RGBA;
	GLenum format = GL_RGBA;
	GLenum type = GL_UNSIGNED_BYTE;
	int align = 1;
	bool swizzle = false;
	if (!mapFormat(fmt, internal, format, type, align, swizzle)) {
		return {};
	}
	GLuint tex = 0;
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, glMinFilter(filter));
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, glMinFilter(filter));
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glPixelStorei(GL_UNPACK_ALIGNMENT, align);
	glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, type, nullptr);
	glBindTexture(GL_TEXTURE_2D, 0);

	std::lock_guard<std::recursive_mutex> lock(m_mu);
	rendering::TextureHandle handle;
	handle.id = nextId();
	m_textures[handle.id] = TexRec{tex, w, h, fmt, swizzle};
	return handle;
}

bool GlGpuBackend::uploadTexture(rendering::TextureHandle tex, const void* data, int w, int h,
								 rendering::PixelFormat fmt, rendering::TexFilter filter) {
	if (!tex || !data || w <= 0 || h <= 0 || !ready()) {
		return false;
	}
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	auto it = m_textures.find(tex.id);
	if (it == m_textures.end()) {
		return false;
	}
	if (needsShaderUnpack(fmt)) {
		return unpackIntoTexture(it->second, data, w, h, fmt, filter);
	}
	GLint internal = GL_RGBA;
	GLenum format = GL_RGBA;
	GLenum type = GL_UNSIGNED_BYTE;
	int align = 1;
	bool swizzle = false;
	if (!mapFormat(fmt, internal, format, type, align, swizzle)) {
		return false;
	}
	glBindTexture(GL_TEXTURE_2D, it->second.gl);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, glMinFilter(filter));
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, glMinFilter(filter));
	glPixelStorei(GL_UNPACK_ALIGNMENT, align);
	if (it->second.w != w || it->second.h != h || it->second.fmt != fmt) {
		glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, type, data);
		it->second.w = w;
		it->second.h = h;
	} else {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, format, type, data);
	}
	it->second.fmt = fmt;
	it->second.swizzleBgra = swizzle;
	glBindTexture(GL_TEXTURE_2D, 0);
	return true;
}

bool GlGpuBackend::uploadTextureRect(rendering::TextureHandle tex, const void* data, int w, int h,
									 int x, int y, int rw, int rh, rendering::PixelFormat fmt) {
	if (!tex || !data || w <= 0 || h <= 0 || rw <= 0 || rh <= 0 || !ready()) {
		return false;
	}
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	auto it = m_textures.find(tex.id);
	if (it == m_textures.end() || it->second.w != w || it->second.h != h) {
		return false;
	}
	GLint internal = GL_RGBA;
	GLenum format = GL_RGBA;
	GLenum type = GL_UNSIGNED_BYTE;
	int align = 1;
	bool swizzle = false;
	if (!mapFormat(fmt, internal, format, type, align, swizzle)) {
		return false;
	}
	(void)internal;
	int bpp = 4;
	if (fmt == rendering::PixelFormat::Rgb8 || fmt == rendering::PixelFormat::Bgr8) {
		bpp = 3;
	} else if (fmt == rendering::PixelFormat::Gray8) {
		bpp = 1;
	}
	glBindTexture(GL_TEXTURE_2D, it->second.gl);
	glPixelStorei(GL_UNPACK_ALIGNMENT, align);
	uploadRows(GL_TEXTURE_2D, x, y, rw, rh, w, format, type, static_cast<const uint8_t*>(data),
			   bpp);
	glBindTexture(GL_TEXTURE_2D, 0);
	return true;
}

void GlGpuBackend::destroyTexture(rendering::TextureHandle& tex) {
	if (!tex) {
		return;
	}
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	auto it = m_textures.find(tex.id);
	if (it != m_textures.end()) {
		if (it->second.gl && ready()) {
			glDeleteTextures(1, &it->second.gl);
		}
		m_textures.erase(it);
	}
	tex = {};
}

rendering::TargetHandle GlGpuBackend::createTarget(int w, int h, rendering::PixelFormat fmt,
												   rendering::TexFilter filter) {
	if (!ready() || w <= 0 || h <= 0) {
		return {};
	}
	auto color = createTexture(w, h, fmt, filter);
	if (!color) {
		return {};
	}
	GLint prevFbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
	GLuint fbo = 0;
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, glTex(color), 0);
	const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
	if (status != GL_FRAMEBUFFER_COMPLETE) {
		destroyTexture(color);
		glDeleteFramebuffers(1, &fbo);
		return {};
	}
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	rendering::TargetHandle handle;
	handle.id = nextId();
	m_targets[handle.id] = TargetRec{fbo, color, w, h, fmt, filter};
	return handle;
}

bool GlGpuBackend::resizeTarget(rendering::TargetHandle target, int w, int h) {
	if (!target || w <= 0 || h <= 0 || !ready()) {
		return false;
	}
	TargetRec rec;
	{
		std::lock_guard<std::recursive_mutex> lock(m_mu);
		auto it = m_targets.find(target.id);
		if (it == m_targets.end()) {
			return false;
		}
		if (it->second.w == w && it->second.h == h) {
			return true;
		}
		rec = it->second;
	}
	destroyTexture(rec.color);
	rec.color = createTexture(w, h, rec.fmt, rec.filter);
	if (!rec.color) {
		return false;
	}
	GLint prevFbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
	glBindFramebuffer(GL_FRAMEBUFFER, rec.fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, glTex(rec.color),
						   0);
	glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
	rec.w = w;
	rec.h = h;
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	m_targets[target.id] = rec;
	return true;
}

void GlGpuBackend::destroyTarget(rendering::TargetHandle& target) {
	if (!target) {
		return;
	}
	TargetRec rec;
	{
		std::lock_guard<std::recursive_mutex> lock(m_mu);
		auto it = m_targets.find(target.id);
		if (it == m_targets.end()) {
			target = {};
			return;
		}
		rec = it->second;
		m_targets.erase(it);
	}
	if (rec.fbo && ready()) {
		glDeleteFramebuffers(1, &rec.fbo);
	}
	destroyTexture(rec.color);
	target = {};
}

rendering::TextureHandle GlGpuBackend::targetColor(rendering::TargetHandle target) const {
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	auto it = m_targets.find(target.id);
	if (it == m_targets.end()) {
		return {};
	}
	return it->second.color;
}

unsigned GlGpuBackend::resolveProgram(const rendering::ShaderSource& src) {
	const std::string key = src.name.empty() ? src.fragEs100 + "|" + src.fragGl330 : src.name;
	auto it = m_programCache.find(key);
	if (it != m_programCache.end() && !it->second.dirty) {
		return it->second.prog;
	}
	ProgramEntry& entry = m_programCache[key];
	const std::string& defVert = defaultQuadVert();
	const char* vert = isGles() ? (src.vertEs100.empty() ? defVert.c_str() : src.vertEs100.c_str())
								: (src.vertGl330.empty() ? defVert.c_str() : src.vertGl330.c_str());
	const char* frag = isGles() ? src.fragEs100.c_str() : src.fragGl330.c_str();
	if (!vert || !*vert || !frag || !*frag) {
		entry.lastError = "empty vertex or fragment shader source";
		entry.dirty = false;
		return entry.prog;
	}
	std::string err;
	unsigned prog = 0;
	if (!src.attribs.empty()) {
		prog = linkProgramAttribs(vert, frag, src.attribs.data(),
								  static_cast<int>(src.attribs.size()), &err);
	} else {
		prog = linkProgram(vert, frag, isGles(), &err);
	}
	entry.dirty = false;
	if (prog) {
		if (entry.prog && entry.prog != prog && ready()) {
			glDeleteProgram(entry.prog);
		}
		entry.prog = prog;
		entry.lastError.clear();
		return prog;
	}
	entry.lastError = err.empty() ? "shader compile/link failed" : err;
	// Keep last-good program alive on reload failure so live output never flashes black.
	return entry.prog;
}

rendering::ShaderHandle GlGpuBackend::compile(const rendering::ShaderSource& src) {
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	unsigned prog = resolveProgram(src);
	if (!prog) {
		return {};
	}
	rendering::ShaderHandle h;
	h.id = nextId();
	m_shaders[h.id] = ShaderRec{prog, src.name};
	return h;
}

void GlGpuBackend::destroyShader(rendering::ShaderHandle& shader) {
	if (!shader) {
		return;
	}
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	m_shaders.erase(shader.id);
	shader = {};
}

void GlGpuBackend::invalidateShader(const std::string& name) {
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	if (name.empty() || name == "rigGL/fullscreen") {
		m_defaultVertEs.clear();
		m_defaultVertGl.clear();
	}
	if (name.empty() || name == "rigGL/blit") {
		if (m_blitProg && ready()) {
			glDeleteProgram(m_blitProg);
		}
		m_blitProg = 0;
	}
	if (name.empty()) {
		for (auto& kv : m_programCache) {
			kv.second.dirty = true;
		}
		return;
	}
	auto it = m_programCache.find(name);
	if (it != m_programCache.end()) {
		it->second.dirty = true;
	}
}

std::string GlGpuBackend::lastShaderError(const std::string& name) const {
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	auto it = m_programCache.find(name);
	if (it == m_programCache.end()) {
		return {};
	}
	return it->second.lastError;
}

void GlGpuBackend::applyParams(unsigned prog, const rendering::ParamBuf& params) {
	for (const auto& e : params.entries()) {
		const int loc = glGetUniformLocation(prog, e.name.c_str());
		if (loc < 0 && e.kind != rendering::ParamKind::Texture) {
			continue;
		}
		switch (e.kind) {
		case rendering::ParamKind::Float:
			glUniform1f(loc, e.f[0]);
			break;
		case rendering::ParamKind::Int:
			glUniform1i(loc, e.i);
			break;
		case rendering::ParamKind::Vec2:
			glUniform2f(loc, e.f[0], e.f[1]);
			break;
		case rendering::ParamKind::Vec3:
			glUniform3f(loc, e.f[0], e.f[1], e.f[2]);
			break;
		case rendering::ParamKind::Vec4:
			glUniform4f(loc, e.f[0], e.f[1], e.f[2], e.f[3]);
			break;
		case rendering::ParamKind::Mat3:
			glUniformMatrix3fv(loc, 1, GL_FALSE, e.f);
			break;
		case rendering::ParamKind::Mat4:
			glUniformMatrix4fv(loc, 1, GL_FALSE, e.f);
			break;
		case rendering::ParamKind::FloatArray:
			if (e.count > 0 && !e.arr.empty()) {
				glUniform1fv(loc, e.count, e.arr.data());
			}
			break;
		case rendering::ParamKind::Vec2Array:
			if (e.count > 0 && !e.arr.empty()) {
				glUniform2fv(loc, e.count, e.arr.data());
			}
			break;
		case rendering::ParamKind::Vec3Array:
			if (e.count > 0 && !e.arr.empty()) {
				glUniform3fv(loc, e.count, e.arr.data());
			}
			break;
		case rendering::ParamKind::Vec4Array:
			if (e.count > 0 && !e.arr.empty()) {
				glUniform4fv(loc, e.count, e.arr.data());
			}
			break;
		case rendering::ParamKind::Texture: {
			const unsigned t = glTex(e.tex);
			glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(e.slot));
			glBindTexture(GL_TEXTURE_2D, t);
			if (loc >= 0) {
				glUniform1i(loc, e.slot);
			}
			glActiveTexture(GL_TEXTURE0);
			break;
		}
		}
	}
}

void GlGpuBackend::bindFullscreenSrc(unsigned prog, unsigned srcTex) {
	glUseProgram(prog);
	const int loc = glGetUniformLocation(prog, "uTex");
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, srcTex);
	if (loc >= 0) {
		glUniform1i(loc, 0);
	}
}

bool GlGpuBackend::bindTarget(rendering::TargetHandle dest) {
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	auto it = m_targets.find(dest.id);
	if (it == m_targets.end()) {
		return false;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, it->second.fbo);
	glViewport(0, 0, it->second.w, it->second.h);
	return true;
}

bool GlGpuBackend::runPass(rendering::TargetHandle dest, const rendering::PassDesc& pass) {
	if (!dest || !ready()) {
		return false;
	}
	unsigned prog = 0;
	{
		std::lock_guard<std::recursive_mutex> lock(m_mu);
		prog = resolveProgram(pass.shader);
	}
	if (!prog || !bindTarget(dest)) {
		return false;
	}
	bindFullscreenSrc(prog, glTex(pass.src));
	if (pass.overlay) {
		const int loc = glGetUniformLocation(prog, "uOverlay");
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, glTex(pass.overlay));
		if (loc >= 0) {
			glUniform1i(loc, 1);
		}
	}
	if (pass.mask) {
		const int loc = glGetUniformLocation(prog, "uMask");
		glActiveTexture(GL_TEXTURE2);
		glBindTexture(GL_TEXTURE_2D, glTex(pass.mask));
		if (loc >= 0) {
			glUniform1i(loc, 2);
		}
	}
	applyParams(prog, pass.params);
	const GLboolean scissorWas = glIsEnabled(GL_SCISSOR_TEST);
	if (scissorWas) {
		glDisable(GL_SCISSOR_TEST);
	}
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	drawQuad();
	if (scissorWas) {
		glEnable(GL_SCISSOR_TEST);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUseProgram(0);
	return true;
}

bool GlGpuBackend::runGeometryPass(rendering::TargetHandle dest,
								   const rendering::GeometryPassDesc& pass) {
	if (!dest || !ready()) {
		return false;
	}
	unsigned prog = 0;
	{
		std::lock_guard<std::recursive_mutex> lock(m_mu);
		prog = resolveProgram(pass.shader);
	}
	if (!prog || !bindTarget(dest)) {
		return false;
	}
	glClearColor(pass.clearRgba[0], pass.clearRgba[1], pass.clearRgba[2], pass.clearRgba[3]);
	glClear(GL_COLOR_BUFFER_BIT);
	glUseProgram(prog);
	if (pass.sampleTex) {
		bindFullscreenSrc(prog, glTex(pass.sampleTex));
	}
	applyParams(prog, pass.params);
	if (pass.blend == rendering::GeometryBlend::Additive) {
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE);
	} else {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	if (pass.verts && pass.vertexCount > 0 && !pass.shader.attribs.empty()) {
		int stride = 0;
		for (const auto& a : pass.shader.attribs) {
			stride += a.floats;
		}
		// Desktop GL 3.3 core rejects draws with no VAO bound; keep this off the blit quad VAO.
		if (!m_geoVao) {
			glGenVertexArrays(1, &m_geoVao);
		}
		GLuint vbo = 0;
		glGenBuffers(1, &vbo);
		glBindVertexArray(m_geoVao);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
		glBufferData(GL_ARRAY_BUFFER,
					 static_cast<GLsizeiptr>(pass.vertexCount) * stride * sizeof(float), pass.verts,
					 GL_STREAM_DRAW);
		int offset = 0;
		for (size_t i = 0; i < pass.shader.attribs.size(); ++i) {
			glEnableVertexAttribArray(static_cast<GLuint>(i));
			glVertexAttribPointer(
				static_cast<GLuint>(i), pass.shader.attribs[i].floats, GL_FLOAT, GL_FALSE,
				stride * sizeof(float),
				reinterpret_cast<void*>(static_cast<uintptr_t>(offset) * sizeof(float)));
			offset += pass.shader.attribs[i].floats;
		}
		const GLenum mode =
			pass.mode == rendering::GeometryMode::TriangleStrip ? GL_TRIANGLE_STRIP : GL_TRIANGLES;
		glDrawArrays(mode, 0, pass.vertexCount);
		for (size_t i = 0; i < pass.shader.attribs.size(); ++i) {
			glDisableVertexAttribArray(static_cast<GLuint>(i));
		}
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindVertexArray(0);
		glDeleteBuffers(1, &vbo);
	}
	glDisable(GL_BLEND);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUseProgram(0);
	return true;
}

bool GlGpuBackend::runExternalPass(rendering::TargetHandle dest, const float clearRgba[4],
								   const std::function<bool()>& draw) {
	if (!dest || !draw || !ready() || !bindTarget(dest)) {
		return false;
	}
	if (clearRgba) {
		glClearColor(clearRgba[0], clearRgba[1], clearRgba[2], clearRgba[3]);
		glClear(GL_COLOR_BUFFER_BIT);
	}
	const bool ok = draw();
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return ok;
}

bool GlGpuBackend::blitToScreen(rendering::TextureHandle tex, rendering::TextureYOrigin yOrigin) {
	if (!tex || !ready() || !ensureBlitProg()) {
		return false;
	}
	unsigned texId = 0;
	bool swizzleBgra = false;
	{
		std::lock_guard<std::recursive_mutex> lock(m_mu);
		auto it = m_textures.find(tex.id);
		if (it == m_textures.end()) {
			return false;
		}
		texId = it->second.gl;
		swizzleBgra = it->second.swizzleBgra;
	}
	ensureQuad();
	// Do not reuse the leftover FBO viewport from runPass/runGeometryPass - on HiDPI
	// Windows that is design size (e.g. 800x600) while the default FB is larger
	// (e.g. 1000x750), which letterboxes the present into the bottom-left corner.
	int fbw = 0;
	int fbh = 0;
	if (GLFWwindow* win = glfwGetCurrentContext()) {
		glfwGetFramebufferSize(win, &fbw, &fbh);
	}
	if (fbw <= 0 || fbh <= 0) {
		GLint vp[4] = {};
		glGetIntegerv(GL_VIEWPORT, vp);
		fbw = vp[2] > 0 ? vp[2] : 1;
		fbh = vp[3] > 0 ? vp[3] : 1;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, fbw, fbh);
	glUseProgram(m_blitProg);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texId);
	if (const int uTex = glGetUniformLocation(m_blitProg, "uTex"); uTex >= 0) {
		glUniform1i(uTex, 0);
	}
	if (const int uFlip = glGetUniformLocation(m_blitProg, "uFlipY"); uFlip >= 0) {
		glUniform1i(uFlip, yOrigin == rendering::TextureYOrigin::TopLeft ? 1 : 0);
	}
	if (const int uSwizzle = glGetUniformLocation(m_blitProg, "uSwizzleBgra"); uSwizzle >= 0) {
		glUniform1i(uSwizzle, swizzleBgra ? 1 : 0);
	}
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	drawQuad();
	glUseProgram(0);
	return true;
}

bool GlGpuBackend::downloadTarget(rendering::TargetHandle target,
								  std::vector<uint8_t>& rgbaOut) const {
	if (!ready()) {
		return false;
	}
	TargetRec rec;
	{
		std::lock_guard<std::recursive_mutex> lock(m_mu);
		auto it = m_targets.find(target.id);
		if (it == m_targets.end()) {
			return false;
		}
		rec = it->second;
	}
	rgbaOut.resize(static_cast<size_t>(rec.w) * static_cast<size_t>(rec.h) * 4);
	glBindFramebuffer(GL_FRAMEBUFFER, rec.fbo);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, rec.w, rec.h, GL_RGBA, GL_UNSIGNED_BYTE, rgbaOut.data());
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return true;
}

bool GlGpuBackend::downloadTexture(rendering::TextureHandle tex, int w, int h,
								   std::vector<uint8_t>& rgbaOut) const {
	if (!tex || w <= 0 || h <= 0 || !ready()) {
		return false;
	}
	GLuint fbo = 0;
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, glTex(tex), 0);
	rgbaOut.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgbaOut.data());
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glDeleteFramebuffers(1, &fbo);
	return true;
}

unsigned GlGpuBackend::nativeTextureId(rendering::TextureHandle tex) const {
	std::lock_guard<std::recursive_mutex> lock(m_mu);
	return glTex(tex);
}

bool GlGpuBackend::runLegacyPass(rendering::TargetHandle dest,
								 const rendering::ShaderSource& shader,
								 rendering::TextureHandle src, rendering::TextureHandle overlay,
								 rendering::TextureHandle mask,
								 const std::function<void(unsigned program)>& setUniforms) {
	if (!dest || !ready()) {
		return false;
	}
	unsigned prog = 0;
	{
		std::lock_guard<std::recursive_mutex> lock(m_mu);
		prog = resolveProgram(shader);
	}
	if (!prog || !bindTarget(dest)) {
		return false;
	}
	bindFullscreenSrc(prog, glTex(src));
	if (overlay) {
		const int loc = glGetUniformLocation(prog, "uOverlay");
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, glTex(overlay));
		if (loc >= 0) {
			glUniform1i(loc, 1);
		}
	}
	if (mask) {
		const int loc = glGetUniformLocation(prog, "uMask");
		glActiveTexture(GL_TEXTURE2);
		glBindTexture(GL_TEXTURE_2D, glTex(mask));
		if (loc >= 0) {
			glUniform1i(loc, 2);
		}
	}
	if (setUniforms) {
		setUniforms(prog);
	}
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	drawQuad();
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUseProgram(0);
	return true;
}

} // namespace gl
} // namespace rig
