#include "shadertoy_runtime.h"
#include "gl_api.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#include "../third_party/stb_image.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#endif

namespace fs = std::filesystem;

namespace {

constexpr int kCubeSize = 1024;

enum class Filter { Nearest, Linear, Mipmap };
enum class Wrap { Clamp, Repeat };
enum class ChannelKind { None, Texture, CubemapFile, Buffer, CubemapPass };
enum class PassKind { Buffer, Cubemap, Image };

struct Json {
	enum Type { NUL, BOOL, NUM, STR, ARR, OBJ } type = NUL;
	bool b = false;
	double n = 0;
	std::string s;
	std::vector<Json> a;
	std::vector<std::pair<std::string, Json>> o;

	const Json *get(const char *key) const
	{
		if (type != OBJ)
			return nullptr;
		for (const auto &kv : o) {
			if (kv.first == key)
				return &kv.second;
		}
		return nullptr;
	}

	std::string as_string(const std::string &fallback = {}) const
	{
		if (type == STR)
			return s;
		if (type == NUM) {
			std::ostringstream os;
			os << n;
			return os.str();
		}
		if (type == BOOL)
			return b ? "true" : "false";
		return fallback;
	}

	bool as_bool(bool fallback = false) const
	{
		if (type == BOOL)
			return b;
		if (type == STR)
			return s == "true" || s == "1";
		if (type == NUM)
			return n != 0;
		return fallback;
	}
};

struct JsonParser {
	const char *p;
	const char *end;
	std::string error;

	void skip()
	{
		while (p < end && std::isspace(static_cast<unsigned char>(*p)))
			++p;
	}

	bool parse(Json &out)
	{
		skip();
		if (p >= end) {
			error = "пустой JSON";
			return false;
		}
		if (!parse_value(out))
			return false;
		skip();
		return true;
	}

	bool parse_value(Json &out)
	{
		skip();
		if (p >= end) {
			error = "неожиданный конец JSON";
			return false;
		}
		char c = *p;
		if (c == '{')
			return parse_object(out);
		if (c == '[')
			return parse_array(out);
		if (c == '"')
			return parse_string(out);
		if (c == 't' || c == 'f')
			return parse_bool(out);
		if (c == 'n')
			return parse_null(out);
		return parse_number(out);
	}

	bool parse_object(Json &out)
	{
		out = {};
		out.type = Json::OBJ;
		++p;
		skip();
		if (p < end && *p == '}') {
			++p;
			return true;
		}
		while (p < end) {
			skip();
			Json key;
			if (!parse_string(key))
				return false;
			skip();
			if (p >= end || *p != ':') {
				error = "ожидался ':'";
				return false;
			}
			++p;
			Json val;
			if (!parse_value(val))
				return false;
			out.o.emplace_back(key.s, std::move(val));
			skip();
			if (p < end && *p == ',') {
				++p;
				continue;
			}
			if (p < end && *p == '}') {
				++p;
				return true;
			}
			error = "ожидался '}'";
			return false;
		}
		error = "незакрытый объект";
		return false;
	}

	bool parse_array(Json &out)
	{
		out = {};
		out.type = Json::ARR;
		++p;
		skip();
		if (p < end && *p == ']') {
			++p;
			return true;
		}
		while (p < end) {
			skip();
			Json val;
			if (!parse_value(val))
				return false;
			out.a.push_back(std::move(val));
			skip();
			if (p < end && *p == ',') {
				++p;
				continue;
			}
			if (p < end && *p == ']') {
				++p;
				return true;
			}
			error = "ожидался ']'";
			return false;
		}
		error = "незакрытый массив";
		return false;
	}

	bool parse_string(Json &out)
	{
		out = {};
		out.type = Json::STR;
		if (p >= end || *p != '"') {
			error = "ожидалась строка";
			return false;
		}
		++p;
		while (p < end) {
			char c = *p++;
			if (c == '"')
				return true;
			if (c == '\\') {
				if (p >= end) {
					error = "оборванная escape-последовательность";
					return false;
				}
				char e = *p++;
				switch (e) {
				case '"':
				case '\\':
				case '/':
					out.s.push_back(e);
					break;
				case 'b':
					out.s.push_back('\b');
					break;
				case 'f':
					out.s.push_back('\f');
					break;
				case 'n':
					out.s.push_back('\n');
					break;
				case 'r':
					out.s.push_back('\r');
					break;
				case 't':
					out.s.push_back('\t');
					break;
				case 'u': {
					if (end - p < 4) {
						error = "плохой \\u";
						return false;
					}
					unsigned code = 0;
					for (int i = 0; i < 4; ++i) {
						char h = *p++;
						code <<= 4;
						if (h >= '0' && h <= '9')
							code |= h - '0';
						else if (h >= 'a' && h <= 'f')
							code |= h - 'a' + 10;
						else if (h >= 'A' && h <= 'F')
							code |= h - 'A' + 10;
						else {
							error = "плохой \\u";
							return false;
						}
					}
					if (code < 0x80) {
						out.s.push_back(static_cast<char>(code));
					} else if (code < 0x800) {
						out.s.push_back(static_cast<char>(0xC0 | (code >> 6)));
						out.s.push_back(static_cast<char>(0x80 | (code & 0x3F)));
					} else {
						out.s.push_back(static_cast<char>(0xE0 | (code >> 12)));
						out.s.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
						out.s.push_back(static_cast<char>(0x80 | (code & 0x3F)));
					}
					break;
				}
				default:
					error = "неизвестная escape-последовательность";
					return false;
				}
			} else {
				out.s.push_back(c);
			}
		}
		error = "незакрытая строка";
		return false;
	}

	bool parse_bool(Json &out)
	{
		out = {};
		out.type = Json::BOOL;
		if (end - p >= 4 && std::strncmp(p, "true", 4) == 0) {
			out.b = true;
			p += 4;
			return true;
		}
		if (end - p >= 5 && std::strncmp(p, "false", 5) == 0) {
			out.b = false;
			p += 5;
			return true;
		}
		error = "плохое булево значение";
		return false;
	}

	bool parse_null(Json &out)
	{
		out = {};
		out.type = Json::NUL;
		if (end - p >= 4 && std::strncmp(p, "null", 4) == 0) {
			p += 4;
			return true;
		}
		error = "плохой null";
		return false;
	}

	bool parse_number(Json &out)
	{
		out = {};
		out.type = Json::NUM;
		const char *start = p;
		if (p < end && (*p == '-' || *p == '+'))
			++p;
		while (p < end && std::isdigit(static_cast<unsigned char>(*p)))
			++p;
		if (p < end && *p == '.') {
			++p;
			while (p < end && std::isdigit(static_cast<unsigned char>(*p)))
				++p;
		}
		if (p < end && (*p == 'e' || *p == 'E')) {
			++p;
			if (p < end && (*p == '+' || *p == '-'))
				++p;
			while (p < end && std::isdigit(static_cast<unsigned char>(*p)))
				++p;
		}
		if (start == p) {
			error = "плохое число";
			return false;
		}
		out.n = std::strtod(start, nullptr);
		return true;
	}
};

std::string read_file(const fs::path &path, std::string &error)
{
	std::ifstream in(path, std::ios::binary);
	if (!in) {
		error = "не удалось открыть " + path.u8string();
		return {};
	}
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

std::vector<uint8_t> read_bytes(const fs::path &path, std::string &error)
{
	std::ifstream in(path, std::ios::binary);
	if (!in) {
		error = "не удалось открыть " + path.u8string();
		return {};
	}
	in.seekg(0, std::ios::end);
	std::streamoff size = in.tellg();
	in.seekg(0, std::ios::beg);
	std::vector<uint8_t> data(static_cast<size_t>(std::max<std::streamoff>(size, 0)));
	if (!data.empty())
		in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(data.size()));
	return data;
}

fs::path u8path(const std::string &s)
{
#ifdef _WIN32
	if (s.empty())
		return {};
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
	std::wstring w(n ? n - 1 : 0, L'\0');
	if (n > 1)
		MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
	return fs::path(w);
#else
	return fs::path(s);
#endif
}

std::string lower_copy(std::string s)
{
	for (char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

bool looks_like_file(const std::string &s)
{
	auto l = lower_copy(s);
	return l.size() > 4 && (l.rfind(".glsl") == l.size() - 5 || l.rfind(".txt") == l.size() - 4 ||
				l.rfind(".fs") == l.size() - 3);
}

Filter parse_filter(const std::string &s)
{
	auto l = lower_copy(s);
	if (l == "nearest")
		return Filter::Nearest;
	if (l == "linear")
		return Filter::Linear;
	return Filter::Mipmap;
}

Wrap parse_wrap(const std::string &s)
{
	auto l = lower_copy(s);
	if (l == "repeat")
		return Wrap::Repeat;
	return Wrap::Clamp;
}

struct ChannelDesc {
	ChannelKind kind = ChannelKind::None;
	std::string source;
	std::vector<std::string> files;
	Filter filter = Filter::Mipmap;
	Wrap wrap = Wrap::Clamp;
	bool vflip = true;
};

struct PassDesc {
	PassKind kind = PassKind::Image;
	std::string name;
	std::string code;
	ChannelDesc channels[4];
};

struct ShaderDesc {
	std::string name;
	std::string common;
	std::vector<PassDesc> passes;
};

struct GpuTex {
	GLuint id = 0;
	GLenum target = GL_TEXTURE_2D;
	int w = 0;
	int h = 0;
	int d = 1;
	bool cube = false;
};

struct PassGpu {
	PassDesc desc;
	GLuint program = 0;
	GpuTex tex[2];
	int front = 0;
	bool rendered_this_frame = false;
	int face_uniform = -1;
	GLint loc_resolution = -1;
	GLint loc_time = -1;
	GLint loc_timedelta = -1;
	GLint loc_framerate = -1;
	GLint loc_frame = -1;
	GLint loc_channel_time = -1;
	GLint loc_channel_res = -1;
	GLint loc_mouse = -1;
	GLint loc_date = -1;
	GLint loc_samplerate = -1;
	GLint loc_channel[4] = {-1, -1, -1, -1};
	GLint loc_face = -1;
};

const char *kVertexShader = R"(#version 300 es
void main() {
	vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

std::string channel_decl(int index, bool cube)
{
	std::ostringstream os;
	os << "uniform " << (cube ? "samplerCube" : "sampler2D") << " iChannel" << index << ";\n";
	return os.str();
}

} // namespace

struct ShadertoyRuntime::Impl {
	ShadertoyLog log{};
	bool gl_ready = false;
	bool loaded = false;
	int width = 0;
	int height = 0;
	int frame = 0;
	float time = 0.f;
	float time_delta = 0.f;
	float frame_rate = 60.f;
	float fps_accum = 0.f;
	int fps_frames = 0;
	std::string shader_name;
	std::string empty_name;
	fs::path folder;
	std::vector<uint8_t> rgba;
	bool rgba_dirty = true;

	EGLDisplay display = EGL_NO_DISPLAY;
	EGLConfig config = nullptr;
	EGLContext context = EGL_NO_CONTEXT;
	EGLSurface surface = EGL_NO_SURFACE;

	GLuint vao = 0;
	GLuint vs = 0;
	GLuint fbo = 0;
	GLuint image_fbo = 0;
	GpuTex image_color;
	GpuTex dummy2d;
	GpuTex dummycube;
	std::vector<PassGpu> passes;
	std::unordered_map<std::string, GpuTex> file_tex;
	int image_index = -1;
	bool float_targets = false;

	bool gpu_share_wanted = false;
	bool gpu_share_ready = false;
	std::atomic<uint32_t> share_generation{0};
	std::atomic<uint32_t> share_handle{0};
	std::atomic<int> share_front{-1};
	int share_back = 0;
#ifdef _WIN32
	ID3D11Device *d3d_device = nullptr;
	struct ShareTarget {
		ID3D11Texture2D *texture = nullptr;
		IDXGIKeyedMutex *mutex = nullptr;
		EGLImageKHR image = EGL_NO_IMAGE_KHR;
		EGLSurface surface = EGL_NO_SURFACE;
		GLuint gl_tex = 0;
		uint32_t handle = 0;
		bool producer_locked = false;
	};
	ShareTarget share[2];
#endif

	void emit(const std::string &msg) const
	{
		if (log.fn)
			log.fn(log.user, msg.c_str());
	}

	bool make_current(std::string &error)
	{
		if (!gl_ready) {
			error = "GL контекст не создан";
			return false;
		}
		if (!gl().eglMakeCurrent(display, surface, surface, context)) {
			error = "eglMakeCurrent не удался";
			return false;
		}
		return true;
	}

	void destroy_tex(GpuTex &t)
	{
		if (t.id) {
			gl().glDeleteTextures(1, &t.id);
			t = {};
		}
	}

#ifdef _WIN32
	void destroy_share_targets()
	{
		for (auto &target : share) {
			if (target.producer_locked && target.mutex) {
				target.mutex->ReleaseSync(0);
				target.producer_locked = false;
			}
			if (target.gl_tex) {
				gl().glDeleteTextures(1, &target.gl_tex);
				target.gl_tex = 0;
			}
			if (target.image != EGL_NO_IMAGE_KHR && gl().eglDestroyImageKHR) {
				gl().eglDestroyImageKHR(display, target.image);
				target.image = EGL_NO_IMAGE_KHR;
			}
			if (target.surface != EGL_NO_SURFACE) {
				gl().eglDestroySurface(display, target.surface);
				target.surface = EGL_NO_SURFACE;
			}
			if (target.mutex) {
				target.mutex->Release();
				target.mutex = nullptr;
			}
			if (target.texture) {
				target.texture->Release();
				target.texture = nullptr;
			}
			target.handle = 0;
		}
		gpu_share_ready = false;
		share_front.store(-1);
		share_handle.store(0);
		share_back = 0;
		share_generation.fetch_add(1);
	}

	bool query_d3d_device(std::string &error)
	{
		if (d3d_device)
			return true;
		auto &api = gl();
		if (!api.eglQueryDisplayAttribEXT || !api.eglQueryDeviceAttribEXT) {
			error = "ANGLE не умеет отдавать D3D11 device";
			return false;
		}
		const bool image_ok = api.eglCreateImageKHR && api.eglDestroyImageKHR && api.glEGLImageTargetTexture2DOES;
		const bool pbuffer_ok = api.eglCreatePbufferFromClientBuffer != nullptr;
		if (!image_ok && !pbuffer_ok) {
			error = "ANGLE не поддерживает импорт D3D11 текстур";
			return false;
		}
		EGLAttrib device_attr = 0;
		if (!api.eglQueryDisplayAttribEXT(display, EGL_DEVICE_EXT, &device_attr) || !device_attr) {
			error = "eglQueryDisplayAttribEXT не вернул EGL device";
			return false;
		}
		EGLAttrib d3d_attr = 0;
		if (!api.eglQueryDeviceAttribEXT(reinterpret_cast<EGLDeviceEXT>(device_attr), EGL_D3D11_DEVICE_ANGLE,
						 &d3d_attr) ||
		    !d3d_attr) {
			error = "eglQueryDeviceAttribEXT не вернул D3D11 device";
			return false;
		}
		d3d_device = reinterpret_cast<ID3D11Device *>(d3d_attr);
		return true;
	}

	bool create_share_target(ShareTarget &target, std::string &error)
	{
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = static_cast<UINT>(width);
		desc.Height = static_cast<UINT>(height);
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

		HRESULT hr = d3d_device->CreateTexture2D(&desc, nullptr, &target.texture);
		if (FAILED(hr) || !target.texture) {
			error = "CreateTexture2D для shared кадра не удался";
			return false;
		}

		IDXGIResource *dxgi = nullptr;
		hr = target.texture->QueryInterface(__uuidof(IDXGIResource), reinterpret_cast<void **>(&dxgi));
		if (FAILED(hr) || !dxgi) {
			error = "IDXGIResource недоступен у shared текстуры";
			return false;
		}
		HANDLE shared = nullptr;
		hr = dxgi->GetSharedHandle(&shared);
		dxgi->Release();
		if (FAILED(hr) || !shared) {
			error = "GetSharedHandle не удался";
			return false;
		}
		target.handle = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(shared));

		hr = target.texture->QueryInterface(__uuidof(IDXGIKeyedMutex), reinterpret_cast<void **>(&target.mutex));
		if (FAILED(hr) || !target.mutex) {
			error = "IDXGIKeyedMutex недоступен у shared текстуры";
			return false;
		}

		if (gl().eglCreateImageKHR && gl().glEGLImageTargetTexture2DOES) {
			EGLint img_attr[] = {EGL_TEXTURE_INTERNAL_FORMAT_ANGLE, GL_RGBA, EGL_NONE};
			target.image = gl().eglCreateImageKHR(display, EGL_NO_CONTEXT, EGL_D3D11_TEXTURE_ANGLE,
							      reinterpret_cast<EGLClientBuffer>(target.texture), img_attr);
			if (target.image == EGL_NO_IMAGE_KHR) {
				EGLint img_attr2[] = {EGL_NONE};
				target.image = gl().eglCreateImageKHR(display, EGL_NO_CONTEXT, EGL_D3D11_TEXTURE_ANGLE,
								      reinterpret_cast<EGLClientBuffer>(target.texture),
								      img_attr2);
			}
			if (target.image != EGL_NO_IMAGE_KHR) {
				gl().glGenTextures(1, &target.gl_tex);
				gl().glBindTexture(GL_TEXTURE_2D, target.gl_tex);
				gl().glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, target.image);
				gl().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				gl().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				gl().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				gl().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				if (gl().glGetError() == GL_NO_ERROR)
					return true;
				gl().glDeleteTextures(1, &target.gl_tex);
				target.gl_tex = 0;
				gl().eglDestroyImageKHR(display, target.image);
				target.image = EGL_NO_IMAGE_KHR;
			}
		}

		if (!gl().eglCreatePbufferFromClientBuffer) {
			char buf[128];
			std::snprintf(buf, sizeof(buf), "импорт D3D11 текстуры не удался, EGL error 0x%04x",
				      gl().eglGetError());
			error = buf;
			return false;
		}

		target.surface = gl().eglCreatePbufferFromClientBuffer(
			display, EGL_D3D_TEXTURE_ANGLE, reinterpret_cast<EGLClientBuffer>(target.texture), config, nullptr);
		if (target.surface == EGL_NO_SURFACE) {
			char buf[128];
			std::snprintf(buf, sizeof(buf), "eglCreatePbufferFromClientBuffer не удался, EGL error 0x%04x",
				      gl().eglGetError());
			error = buf;
			return false;
		}
		return true;
	}

	bool alloc_share_targets(std::string &error)
	{
		destroy_share_targets();
		if (!query_d3d_device(error))
			return false;
		for (auto &target : share) {
			if (!create_share_target(target, error)) {
				destroy_share_targets();
				return false;
			}
		}
		gpu_share_ready = true;
		share_front.store(-1);
		share_handle.store(0);
		share_back = 0;
		emit("GPU share: кадр остаётся на D3D11 текстуре");
		return true;
	}

	bool acquire_producer(ShareTarget &target, std::string &error)
	{
		if (!target.mutex) {
			error = "нет keyed mutex у shared кадра";
			return false;
		}
		HRESULT hr = target.mutex->AcquireSync(0, 0);
		if (hr != S_OK)
			hr = target.mutex->AcquireSync(1, 0);
		if (hr != S_OK)
			hr = target.mutex->AcquireSync(0, 50);
		if (hr != S_OK) {
			error = "не удалось захватить shared кадр для рендера";
			return false;
		}
		target.producer_locked = true;
		return true;
	}

	void release_producer(ShareTarget &target, UINT64 key)
	{
		if (!target.producer_locked || !target.mutex)
			return;
		if (gl().glFlush)
			gl().glFlush();
		gl().glFinish();
		target.mutex->ReleaseSync(key);
		target.producer_locked = false;
	}

	bool bind_image_target(std::string &error)
	{
		ShareTarget &target = share[share_back];
		if (target.surface != EGL_NO_SURFACE) {
			if (!gl().eglMakeCurrent(display, target.surface, target.surface, context)) {
				error = "eglMakeCurrent на shared pbuffer не удался";
				return false;
			}
			gl().glBindFramebuffer(GL_FRAMEBUFFER, 0);
			return true;
		}
		gl().glBindFramebuffer(GL_FRAMEBUFFER, image_fbo);
		gl().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.gl_tex, 0);
		return check_fbo(error);
	}
#endif

	bool readback_rgba(std::string &error)
	{
		if (!make_current(error))
			return false;
		if (rgba.size() != static_cast<size_t>(width * height * 4))
			rgba.assign(static_cast<size_t>(width * height * 4), 0);

#ifdef _WIN32
		if (gpu_share_ready) {
			int idx = share_front.load() >= 0 ? share_front.load() : 0;
			ShareTarget &target = share[idx];
			bool locked_here = false;
			if (!target.producer_locked) {
				HRESULT hr = target.mutex->AcquireSync(share_front.load() >= 0 ? 1 : 0, 50);
				if (hr != S_OK) {
					error = "readback: shared кадр занят";
					return false;
				}
				locked_here = true;
			}
			if (target.surface != EGL_NO_SURFACE) {
				if (!gl().eglMakeCurrent(display, target.surface, target.surface, context)) {
					error = "readback: eglMakeCurrent на shared pbuffer не удался";
					if (locked_here)
						target.mutex->ReleaseSync(share_front.load() >= 0 ? 1 : 0);
					return false;
				}
				gl().glBindFramebuffer(GL_FRAMEBUFFER, 0);
			} else {
				gl().glBindFramebuffer(GL_FRAMEBUFFER, image_fbo);
				gl().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.gl_tex,
							    0);
			}
			gl().glPixelStorei(GL_PACK_ALIGNMENT, 1);
			std::vector<uint8_t> raw(rgba.size());
			gl().glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
			for (int y = 0; y < height; ++y) {
				const uint8_t *src = raw.data() + static_cast<size_t>(height - 1 - y) * width * 4;
				uint8_t *dst = rgba.data() + static_cast<size_t>(y) * width * 4;
				std::memcpy(dst, src, static_cast<size_t>(width * 4));
			}
			if (locked_here)
				target.mutex->ReleaseSync(share_front.load() >= 0 ? 1 : 0);
			rgba_dirty = false;
			return true;
		}
#endif

		gl().glBindFramebuffer(GL_FRAMEBUFFER, image_fbo);
		gl().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image_color.id, 0);
		gl().glPixelStorei(GL_PACK_ALIGNMENT, 1);
		std::vector<uint8_t> raw(rgba.size());
		gl().glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
		for (int y = 0; y < height; ++y) {
			const uint8_t *src = raw.data() + static_cast<size_t>(height - 1 - y) * width * 4;
			uint8_t *dst = rgba.data() + static_cast<size_t>(y) * width * 4;
			std::memcpy(dst, src, static_cast<size_t>(width * 4));
		}
		rgba_dirty = false;
		return true;
	}

	void apply_sampler(const GpuTex &t, Filter filter, Wrap wrap)
	{
		GLint mag = (filter == Filter::Nearest) ? GL_NEAREST : GL_LINEAR;
		GLint min = GL_LINEAR;
		if (filter == Filter::Nearest)
			min = GL_NEAREST;
		else if (filter == Filter::Mipmap)
			min = GL_LINEAR_MIPMAP_LINEAR;
		GLint w = (wrap == Wrap::Repeat) ? GL_REPEAT : GL_CLAMP_TO_EDGE;
		gl().glBindTexture(t.target, t.id);
		gl().glTexParameteri(t.target, GL_TEXTURE_MIN_FILTER, min);
		gl().glTexParameteri(t.target, GL_TEXTURE_MAG_FILTER, mag);
		gl().glTexParameteri(t.target, GL_TEXTURE_WRAP_S, w);
		gl().glTexParameteri(t.target, GL_TEXTURE_WRAP_T, w);
		if (t.cube)
			gl().glTexParameteri(t.target, GL_TEXTURE_WRAP_R, w);
	}

	bool create_color_tex(GpuTex &t, int w, int h, bool cube, bool mip, std::string &error)
	{
		destroy_tex(t);
		t.cube = cube;
		t.target = cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
		t.w = w;
		t.h = h;
		t.d = cube ? w : 1;
		gl().glGenTextures(1, &t.id);
		gl().glBindTexture(t.target, t.id);
		GLint internal = float_targets ? GL_RGBA16F : GL_RGBA8;
		GLenum type = float_targets ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;
		int faces = cube ? 6 : 1;
		for (int i = 0; i < faces; ++i) {
			GLenum target = cube ? (GL_TEXTURE_CUBE_MAP_POSITIVE_X + i) : GL_TEXTURE_2D;
			gl().glTexImage2D(target, 0, internal, w, h, 0, GL_RGBA, type, nullptr);
		}
		apply_sampler(t, mip ? Filter::Mipmap : Filter::Linear, Wrap::Clamp);
		if (mip)
			gl().glGenerateMipmap(t.target);
		GLenum status_target_unused = 0;
		(void)status_target_unused;
		if (!t.id) {
			error = "не удалось создать текстуру";
			return false;
		}
		return true;
	}

	bool check_fbo(std::string &error)
	{
		GLenum st = gl().glCheckFramebufferStatus(GL_FRAMEBUFFER);
		if (st != GL_FRAMEBUFFER_COMPLETE) {
			char buf[128];
			std::snprintf(buf, sizeof(buf), "FBO incomplete: 0x%04x", st);
			error = buf;
			return false;
		}
		return true;
	}

	bool compile_shader(GLenum type, const std::string &src, GLuint &out, std::string &error)
	{
		out = gl().glCreateShader(type);
		const char *cs = src.c_str();
		gl().glShaderSource(out, 1, &cs, nullptr);
		gl().glCompileShader(out);
		GLint ok = 0;
		gl().glGetShaderiv(out, GL_COMPILE_STATUS, &ok);
		if (!ok) {
			GLint len = 0;
			gl().glGetShaderiv(out, GL_INFO_LOG_LENGTH, &len);
			std::string log(std::max(len, 1), '\0');
			gl().glGetShaderInfoLog(out, len, nullptr, log.data());
			error = log;
			gl().glDeleteShader(out);
			out = 0;
			return false;
		}
		return true;
	}

	std::string wrap_fragment(const PassDesc &pass, const std::string &common)
	{
		std::ostringstream os;
		os << "#version 300 es\n"
		   << "precision highp float;\n"
		   << "precision highp int;\n"
		   << "precision highp sampler2D;\n"
		   << "precision highp samplerCube;\n"
		   << "#define texture2D texture\n"
		   << "#define textureCube texture\n"
		   << "uniform vec3 iResolution;\n"
		   << "uniform float iTime;\n"
		   << "uniform float iTimeDelta;\n"
		   << "uniform float iFrameRate;\n"
		   << "uniform int iFrame;\n"
		   << "uniform float iChannelTime[4];\n"
		   << "uniform vec3 iChannelResolution[4];\n"
		   << "uniform vec4 iMouse;\n"
		   << "uniform vec4 iDate;\n"
		   << "uniform float iSampleRate;\n";
		for (int i = 0; i < 4; ++i) {
			bool cube = pass.channels[i].kind == ChannelKind::CubemapFile ||
				    pass.channels[i].kind == ChannelKind::CubemapPass;
			os << channel_decl(i, cube);
		}
		if (pass.kind == PassKind::Cubemap)
			os << "uniform int iFace;\n";
		os << "out vec4 outColor;\n";
		if (!common.empty()) {
			os << "#line 1\n" << common << "\n";
		}
		os << "#line 1\n" << pass.code << "\n";
		if (pass.kind == PassKind::Cubemap) {
			os << R"(
void main() {
	vec2 uv = (gl_FragCoord.xy / iResolution.xy) * 2.0 - 1.0;
	vec3 dir;
	if (iFace == 0) dir = vec3(1.0, -uv.y, -uv.x);
	else if (iFace == 1) dir = vec3(-1.0, -uv.y, uv.x);
	else if (iFace == 2) dir = vec3(uv.x, 1.0, uv.y);
	else if (iFace == 3) dir = vec3(uv.x, -1.0, -uv.y);
	else if (iFace == 4) dir = vec3(uv.x, -uv.y, 1.0);
	else dir = vec3(-uv.x, -uv.y, -1.0);
	vec4 col = vec4(0.0);
	mainCubemap(col, gl_FragCoord.xy, vec3(0.0), normalize(dir));
	outColor = col;
}
)";
		} else {
			os << R"(
void main() {
	vec4 col = vec4(0.0);
	mainImage(col, gl_FragCoord.xy);
	outColor = col;
}
)";
		}
		return os.str();
	}

	bool link_pass(PassGpu &pass, const std::string &common, std::string &error)
	{
		GLuint fs = 0;
		std::string src = wrap_fragment(pass.desc, common);
		if (!compile_shader(GL_FRAGMENT_SHADER, src, fs, error)) {
			error = pass.desc.name + ": " + error;
			return false;
		}
		pass.program = gl().glCreateProgram();
		gl().glAttachShader(pass.program, vs);
		gl().glAttachShader(pass.program, fs);
		gl().glLinkProgram(pass.program);
		gl().glDeleteShader(fs);
		GLint ok = 0;
		gl().glGetProgramiv(pass.program, GL_LINK_STATUS, &ok);
		if (!ok) {
			GLint len = 0;
			gl().glGetProgramiv(pass.program, GL_INFO_LOG_LENGTH, &len);
			std::string log(std::max(len, 1), '\0');
			gl().glGetProgramInfoLog(pass.program, len, nullptr, log.data());
			error = pass.desc.name + " link: " + log;
			return false;
		}
		pass.loc_resolution = gl().glGetUniformLocation(pass.program, "iResolution");
		pass.loc_time = gl().glGetUniformLocation(pass.program, "iTime");
		pass.loc_timedelta = gl().glGetUniformLocation(pass.program, "iTimeDelta");
		pass.loc_framerate = gl().glGetUniformLocation(pass.program, "iFrameRate");
		pass.loc_frame = gl().glGetUniformLocation(pass.program, "iFrame");
		pass.loc_channel_time = gl().glGetUniformLocation(pass.program, "iChannelTime");
		pass.loc_channel_res = gl().glGetUniformLocation(pass.program, "iChannelResolution");
		pass.loc_mouse = gl().glGetUniformLocation(pass.program, "iMouse");
		pass.loc_date = gl().glGetUniformLocation(pass.program, "iDate");
		pass.loc_samplerate = gl().glGetUniformLocation(pass.program, "iSampleRate");
		pass.loc_face = gl().glGetUniformLocation(pass.program, "iFace");
		for (int i = 0; i < 4; ++i) {
			char name[16];
			std::snprintf(name, sizeof(name), "iChannel%d", i);
			pass.loc_channel[i] = gl().glGetUniformLocation(pass.program, name);
		}
		return true;
	}

	bool load_image_file(const fs::path &path, bool vflip, int &w, int &h, std::vector<uint8_t> &pixels,
			     std::string &error)
	{
		auto bytes = read_bytes(path, error);
		if (bytes.empty())
			return false;
		stbi_set_flip_vertically_on_load(vflip ? 1 : 0);
		int n = 0;
		unsigned char *data = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 4);
		if (!data) {
			error = std::string("не удалось прочитать изображение ") + path.u8string() + ": " +
				stbi_failure_reason();
			return false;
		}
		pixels.assign(data, data + (w * h * 4));
		stbi_image_free(data);
		return true;
	}

	bool upload_texture2d(const std::string &key, const fs::path &path, Filter filter, Wrap wrap, bool vflip,
			      GpuTex &out, std::string &error)
	{
		auto it = file_tex.find(key);
		if (it != file_tex.end()) {
			out = it->second;
			apply_sampler(out, filter, wrap);
			return true;
		}
		int w = 0, h = 0;
		std::vector<uint8_t> pixels;
		if (!load_image_file(path, vflip, w, h, pixels, error))
			return false;
		GpuTex t;
		t.cube = false;
		t.target = GL_TEXTURE_2D;
		t.w = w;
		t.h = h;
		gl().glGenTextures(1, &t.id);
		gl().glBindTexture(GL_TEXTURE_2D, t.id);
		gl().glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		gl().glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
		apply_sampler(t, filter, wrap);
		if (filter == Filter::Mipmap)
			gl().glGenerateMipmap(GL_TEXTURE_2D);
		file_tex[key] = t;
		out = t;
		return true;
	}

	bool upload_cubemap(const std::string &key, const std::vector<fs::path> &faces, Filter filter, Wrap wrap,
			    bool vflip, GpuTex &out, std::string &error)
	{
		auto it = file_tex.find(key);
		if (it != file_tex.end()) {
			out = it->second;
			apply_sampler(out, filter, wrap);
			return true;
		}
		if (faces.size() != 6) {
			error = "для cubemap нужно 6 граней";
			return false;
		}
		GpuTex t;
		t.cube = true;
		t.target = GL_TEXTURE_CUBE_MAP;
		gl().glGenTextures(1, &t.id);
		gl().glBindTexture(GL_TEXTURE_CUBE_MAP, t.id);
		gl().glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		int cw = 0, ch = 0;
		for (int i = 0; i < 6; ++i) {
			int w = 0, h = 0;
			std::vector<uint8_t> pixels;
			if (!load_image_file(faces[i], vflip, w, h, pixels, error))
				return false;
			if (i == 0) {
				cw = w;
				ch = h;
			}
			gl().glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGBA8, w, h, 0, GL_RGBA,
					  GL_UNSIGNED_BYTE, pixels.data());
		}
		t.w = cw;
		t.h = ch;
		t.d = cw;
		apply_sampler(t, filter, wrap);
		if (filter == Filter::Mipmap)
			gl().glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
		file_tex[key] = t;
		out = t;
		return true;
	}

	PassGpu *find_pass(const std::string &name)
	{
		auto want = lower_copy(name);
		for (auto &p : passes) {
			if (lower_copy(p.desc.name) == want)
				return &p;
		}
		if (want == "cube a" || want == "cubemap" || want == "cube") {
			for (auto &p : passes) {
				if (p.desc.kind == PassKind::Cubemap)
					return &p;
			}
		}
		return nullptr;
	}

	bool resolve_channel_files(ChannelDesc &ch, std::string &error)
	{
		if (ch.kind != ChannelKind::Texture && ch.kind != ChannelKind::CubemapFile)
			return true;
		if (ch.kind == ChannelKind::Texture) {
			if (ch.files.empty() && !ch.source.empty())
				ch.files.push_back(ch.source);
			if (ch.files.empty()) {
				error = "у текстурного канала нет файла";
				return false;
			}
			return true;
		}
		if (ch.files.size() == 6)
			return true;
		if (ch.files.size() == 1)
			ch.source = ch.files[0];
		if (ch.source.empty()) {
			error = "у cubemap канала нет пути";
			return false;
		}
		fs::path base = folder / u8path(ch.source);
		std::string stem = base.u8string();
		std::string ext = base.extension().u8string();
		if (ext.empty())
			ext = ".png";
		std::string prefix = stem;
		if (!base.extension().empty())
			prefix = stem.substr(0, stem.size() - ext.size());
		ch.files.clear();
		const char *exts[] = {ext.c_str(), ".png", ".jpg", ".jpeg"};
		for (int i = 0; i < 6; ++i) {
			bool found = false;
			for (const char *e : exts) {
				fs::path candidate = u8path(prefix + "_" + std::to_string(i) + e);
				if (i == 0 && fs::exists(u8path(prefix + e)))
					candidate = u8path(prefix + e);
				if (i == 0) {
					fs::path face0a = u8path(prefix + "_0" + e);
					fs::path face0b = u8path(prefix + e);
					if (fs::exists(face0a)) {
						ch.files.push_back(face0a.u8string());
						found = true;
						break;
					}
					if (fs::exists(face0b)) {
						ch.files.push_back(face0b.u8string());
						found = true;
						break;
					}
				} else if (fs::exists(candidate)) {
					ch.files.push_back(candidate.u8string());
					found = true;
					break;
				}
			}
			if (!found) {
				error = "не найдена грань cubemap " + std::to_string(i) + " для " + ch.source;
				return false;
			}
		}
		return true;
	}

	bool parse_channel_obj(const Json &obj, ChannelDesc &ch, std::string &error)
	{
		std::string type = "texture";
		if (const Json *t = obj.get("type"))
			type = t->as_string("texture");
		else if (const Json *t = obj.get("ctype"))
			type = t->as_string("texture");
		type = lower_copy(type);

		if (const Json *f = obj.get("filter"))
			ch.filter = parse_filter(f->as_string("mipmap"));
		if (const Json *w = obj.get("wrap"))
			ch.wrap = parse_wrap(w->as_string("clamp"));
		if (const Json *v = obj.get("vflip"))
			ch.vflip = v->as_bool(true);
		if (const Json *s = obj.get("sampler")) {
			if (const Json *f = s->get("filter"))
				ch.filter = parse_filter(f->as_string("mipmap"));
			if (const Json *w = s->get("wrap"))
				ch.wrap = parse_wrap(w->as_string("clamp"));
			if (const Json *v = s->get("vflip"))
				ch.vflip = v->as_bool(true);
		}

		if (const Json *src = obj.get("source"))
			ch.source = src->as_string();
		if (ch.source.empty()) {
			if (const Json *src = obj.get("src")) {
				if (src->type == Json::STR)
					ch.source = src->s;
				else if (src->type == Json::ARR) {
					for (const auto &item : src->a)
						ch.files.push_back(item.as_string());
				}
			}
		}

		if (type == "texture" || type == "tex" || type == "2d")
			ch.kind = ChannelKind::Texture;
		else if (type == "cubemap" || type == "cube") {
			if (!ch.source.empty() && find_pass_name_later(ch.source))
				ch.kind = ChannelKind::CubemapPass;
			else if (lower_copy(ch.source) == "cube a" || lower_copy(ch.source) == "cubemap")
				ch.kind = ChannelKind::CubemapPass;
			else
				ch.kind = ChannelKind::CubemapFile;
		} else if (type == "buffer" || type == "buf")
			ch.kind = ChannelKind::Buffer;
		else if (type == "cubepass" || type == "cubemap-pass")
			ch.kind = ChannelKind::CubemapPass;
		else {
			error = "неизвестный тип канала: " + type;
			return false;
		}

		if ((ch.kind == ChannelKind::Buffer || ch.kind == ChannelKind::CubemapPass) && ch.source.empty()) {
			error = "каналу буфера нужно имя source";
			return false;
		}
		return true;
	}

	bool find_pass_name_later(const std::string &) { return false; }

	bool load_code_field(const Json &pass, const fs::path &folder_path, std::string &code, std::string &error)
	{
		const Json *c = pass.get("code");
		if (!c) {
			error = "у прохода нет code";
			return false;
		}
		std::string value = c->as_string();
		if (looks_like_file(value) || (!value.empty() && value.find('\n') == std::string::npos &&
					       fs::exists(folder_path / u8path(value)))) {
			code = read_file(folder_path / u8path(value), error);
			return !code.empty() || error.empty();
		}
		code = value;
		return true;
	}

	bool parse_shader_json(const std::string &text, ShaderDesc &desc, std::string &error)
	{
		Json root;
		JsonParser parser{text.c_str(), text.c_str() + text.size(), {}};
		if (!parser.parse(root) || root.type != Json::OBJ) {
			int offset = static_cast<int>(parser.p - text.c_str());
			error = "shader.json: " + parser.error + " at " + std::to_string(offset);
			return false;
		}

		if (const Json *n = root.get("name"))
			desc.name = n->as_string();
		if (const Json *info = root.get("info")) {
			if (const Json *n = info->get("name"))
				desc.name = n->as_string();
		}

		if (const Json *common = root.get("common")) {
			std::string value = common->as_string();
			if (!value.empty()) {
				if (looks_like_file(value) || fs::exists(folder / u8path(value)))
					desc.common = read_file(folder / u8path(value), error);
				else
					desc.common = value;
				if (!error.empty() && desc.common.empty())
					return false;
			}
		}

		const Json *passes_json = root.get("passes");
		const Json *renderpass = root.get("renderpass");
		const Json *list = passes_json ? passes_json : renderpass;
		if (!list || list->type != Json::ARR) {
			error = "shader.json: нужен массив passes или renderpass";
			return false;
		}

		for (const Json &pj : list->a) {
			if (pj.type != Json::OBJ)
				continue;
			std::string type = "image";
			if (const Json *t = pj.get("type"))
				type = lower_copy(t->as_string("image"));
			if (type == "common") {
				if (desc.common.empty()) {
					if (!load_code_field(pj, folder, desc.common, error))
						return false;
				}
				continue;
			}
			if (type == "sound")
				continue;

			PassDesc pass;
			if (type == "image")
				pass.kind = PassKind::Image;
			else if (type == "cubemap" || type == "cube")
				pass.kind = PassKind::Cubemap;
			else
				pass.kind = PassKind::Buffer;

			if (const Json *n = pj.get("name"))
				pass.name = n->as_string();
			if (pass.name.empty()) {
				if (pass.kind == PassKind::Image)
					pass.name = "Image";
				else if (pass.kind == PassKind::Cubemap)
					pass.name = "Cube A";
				else
					pass.name = "Buffer A";
			}
			if (!load_code_field(pj, folder, pass.code, error))
				return false;

			if (const Json *channels = pj.get("channels")) {
				if (channels->type == Json::ARR) {
					int i = 0;
					for (const Json &cj : channels->a) {
						if (i >= 4)
							break;
						if (cj.type == Json::OBJ) {
							if (!parse_channel_obj(cj, pass.channels[i], error))
								return false;
						}
						++i;
					}
				} else if (channels->type == Json::OBJ) {
					for (int i = 0; i < 4; ++i) {
						char key[16];
						std::snprintf(key, sizeof(key), "iChannel%d", i);
						if (const Json *cj = channels->get(key)) {
							if (!parse_channel_obj(*cj, pass.channels[i], error))
								return false;
						}
					}
				}
			}
			if (const Json *inputs = pj.get("inputs")) {
				if (inputs->type == Json::ARR) {
					for (const Json &cj : inputs->a) {
						int ch = 0;
						if (const Json *c = cj.get("channel"))
							ch = static_cast<int>(c->n);
						if (ch < 0 || ch > 3)
							continue;
						if (!parse_channel_obj(cj, pass.channels[ch], error))
							return false;
						if (pass.channels[ch].kind == ChannelKind::Buffer ||
						    pass.channels[ch].kind == ChannelKind::CubemapFile) {
							// Shadertoy buffer inputs often have src preview paths; prefer name/id if present.
						}
						if (const Json *id = cj.get("id")) {
							(void)id;
						}
					}
				}
			}
			desc.passes.push_back(std::move(pass));
		}

		if (desc.passes.empty()) {
			error = "в shader.json нет проходов";
			return false;
		}
		return true;
	}

	int pass_order(const PassGpu &p) const
	{
		if (p.desc.kind == PassKind::Image)
			return 100;
		if (p.desc.kind == PassKind::Cubemap)
			return 50;
		auto n = lower_copy(p.desc.name);
		if (n.find('a') != std::string::npos)
			return 10;
		if (n.find('b') != std::string::npos)
			return 20;
		if (n.find('c') != std::string::npos)
			return 30;
		if (n.find('d') != std::string::npos)
			return 40;
		return 15;
	}

	bool create_dummy(std::string &error)
	{
		uint8_t black[4] = {0, 0, 0, 255};
		destroy_tex(dummy2d);
		dummy2d.target = GL_TEXTURE_2D;
		dummy2d.w = dummy2d.h = 1;
		gl().glGenTextures(1, &dummy2d.id);
		gl().glBindTexture(GL_TEXTURE_2D, dummy2d.id);
		gl().glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
		apply_sampler(dummy2d, Filter::Nearest, Wrap::Clamp);

		destroy_tex(dummycube);
		dummycube.cube = true;
		dummycube.target = GL_TEXTURE_CUBE_MAP;
		dummycube.w = dummycube.h = dummycube.d = 1;
		gl().glGenTextures(1, &dummycube.id);
		gl().glBindTexture(GL_TEXTURE_CUBE_MAP, dummycube.id);
		for (int i = 0; i < 6; ++i)
			gl().glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGBA8, 1, 1, 0, GL_RGBA,
					  GL_UNSIGNED_BYTE, black);
		apply_sampler(dummycube, Filter::Nearest, Wrap::Clamp);
		(void)error;
		return true;
	}

	bool alloc_pass_targets(std::string &error)
	{
		for (auto &pass : passes) {
			if (pass.desc.kind == PassKind::Image)
				continue;
			int w = (pass.desc.kind == PassKind::Cubemap) ? kCubeSize : width;
			int h = (pass.desc.kind == PassKind::Cubemap) ? kCubeSize : height;
			bool cube = pass.desc.kind == PassKind::Cubemap;
			if (!create_color_tex(pass.tex[0], w, h, cube, true, error))
				return false;
			if (!create_color_tex(pass.tex[1], w, h, cube, true, error))
				return false;
			pass.front = 0;
		}
		destroy_tex(image_color);
#ifdef _WIN32
		destroy_share_targets();
		if (gpu_share_wanted) {
			std::string share_error;
			if (!alloc_share_targets(share_error)) {
				emit("GPU share недоступен: " + share_error);
				gpu_share_wanted = false;
			}
		}
#endif
		if (!gpu_share_ready) {
			image_color.cube = false;
			image_color.target = GL_TEXTURE_2D;
			image_color.w = width;
			image_color.h = height;
			gl().glGenTextures(1, &image_color.id);
			gl().glBindTexture(GL_TEXTURE_2D, image_color.id);
			gl().glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
			apply_sampler(image_color, Filter::Linear, Wrap::Clamp);
		}

#ifdef _WIN32
		if (gpu_share_ready && share[0].surface != EGL_NO_SURFACE) {
			if (!gl().eglMakeCurrent(display, share[0].surface, share[0].surface, context)) {
				error = "eglMakeCurrent на shared pbuffer не удался";
				return false;
			}
		} else
#endif
		{
			gl().glBindFramebuffer(GL_FRAMEBUFFER, image_fbo);
			GLuint image_tex = image_color.id;
#ifdef _WIN32
			if (gpu_share_ready)
				image_tex = share[0].gl_tex;
#endif
			gl().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image_tex, 0);
			if (!check_fbo(error)) {
				// Retry buffer targets as RGBA8 if float FBO failed earlier; image is already RGBA8.
				return false;
			}
		}
		rgba.assign(static_cast<size_t>(width * height * 4), 0);
		rgba_dirty = true;
		return true;
	}

	void set_common_uniforms(PassGpu &pass, int w, int h)
	{
		if (pass.loc_resolution >= 0)
			gl().glUniform3f(pass.loc_resolution, static_cast<float>(w), static_cast<float>(h), 1.f);
		if (pass.loc_time >= 0)
			gl().glUniform1f(pass.loc_time, time);
		if (pass.loc_timedelta >= 0)
			gl().glUniform1f(pass.loc_timedelta, time_delta);
		if (pass.loc_framerate >= 0)
			gl().glUniform1f(pass.loc_framerate, frame_rate);
		if (pass.loc_frame >= 0)
			gl().glUniform1i(pass.loc_frame, frame);
		if (pass.loc_mouse >= 0)
			gl().glUniform4f(pass.loc_mouse, 0.f, 0.f, 0.f, 0.f);
		if (pass.loc_samplerate >= 0)
			gl().glUniform1f(pass.loc_samplerate, 44100.f);

		std::time_t now = std::time(nullptr);
		std::tm local{};
#ifdef _WIN32
		localtime_s(&local, &now);
#else
		local = *std::localtime(&now);
#endif
		float seconds = static_cast<float>(local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec);
		if (pass.loc_date >= 0)
			gl().glUniform4f(pass.loc_date, static_cast<float>(local.tm_year + 1900),
					 static_cast<float>(local.tm_mon + 1), static_cast<float>(local.tm_mday), seconds);

		float channel_time[4] = {time, time, time, time};
		float channel_res[12] = {};
		for (int i = 0; i < 4; ++i) {
			GpuTex t = sample_texture(pass, i);
			channel_res[i * 3 + 0] = static_cast<float>(t.w);
			channel_res[i * 3 + 1] = static_cast<float>(t.h);
			channel_res[i * 3 + 2] = static_cast<float>(t.d);
		}
		if (pass.loc_channel_time >= 0)
			gl().glUniform1fv(pass.loc_channel_time, 4, channel_time);
		if (pass.loc_channel_res >= 0)
			gl().glUniform3fv(pass.loc_channel_res, 4, channel_res);
	}

	GpuTex sample_texture(PassGpu &pass, int index)
	{
		const ChannelDesc &ch = pass.desc.channels[index];
		if (ch.kind == ChannelKind::None)
			return dummy2d;
		if (ch.kind == ChannelKind::Texture || ch.kind == ChannelKind::CubemapFile) {
			std::string key = ch.kind == ChannelKind::Texture ? ch.files.front() : ch.source + "|cube";
			if (ch.kind == ChannelKind::CubemapFile && key == "|cube" && !ch.files.empty())
				key = ch.files.front() + "|cube";
			auto it = file_tex.find(key);
			if (it != file_tex.end())
				return it->second;
			return ch.kind == ChannelKind::CubemapFile ? dummycube : dummy2d;
		}
		PassGpu *src = find_pass(ch.source);
		if (!src)
			return ch.kind == ChannelKind::CubemapPass ? dummycube : dummy2d;
		int idx = src->front;
		// Self-feedback and not-yet-rendered passes read the previous frame.
		if (src == &pass || !src->rendered_this_frame)
			idx = src->front;
		else
			idx = 1 - src->front; // just written back buffer before swap; after swap front is latest
		// After a pass finishes we swap, so front is always the latest completed output.
		// During the same frame, a later pass should see that latest front.
		// Self-read must see the previous front, which is still front until we swap.
		if (src == &pass)
			idx = src->front;
		else
			idx = src->front;
		return src->tex[idx];
	}

	void bind_channels(PassGpu &pass)
	{
		for (int i = 0; i < 4; ++i) {
			GpuTex t = sample_texture(pass, i);
			const ChannelDesc &ch = pass.desc.channels[i];
			if (ch.kind != ChannelKind::None)
				apply_sampler(t, ch.filter, ch.wrap);
			gl().glActiveTexture(GL_TEXTURE0 + i);
			gl().glBindTexture(t.target, t.id);
			if (pass.loc_channel[i] >= 0)
				gl().glUniform1i(pass.loc_channel[i], i);
		}
	}

	bool draw_pass(PassGpu &pass, std::string &error)
	{
		gl().glUseProgram(pass.program);
		gl().glBindVertexArray(vao);
		gl().glDisable(GL_DEPTH_TEST);
		gl().glDisable(GL_BLEND);
		gl().glDisable(GL_CULL_FACE);

		if (pass.desc.kind == PassKind::Cubemap) {
			int back = 1 - pass.front;
			for (int face = 0; face < 6; ++face) {
				gl().glBindFramebuffer(GL_FRAMEBUFFER, fbo);
				gl().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
							    GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, pass.tex[back].id, 0);
				if (!check_fbo(error))
					return false;
				gl().glViewport(0, 0, kCubeSize, kCubeSize);
				set_common_uniforms(pass, kCubeSize, kCubeSize);
				bind_channels(pass);
				if (pass.loc_face >= 0)
					gl().glUniform1i(pass.loc_face, face);
				gl().glDrawArrays(GL_TRIANGLES, 0, 3);
			}
			gl().glBindTexture(GL_TEXTURE_CUBE_MAP, pass.tex[back].id);
			gl().glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
			pass.front = back;
		} else if (pass.desc.kind == PassKind::Buffer) {
			int back = 1 - pass.front;
			gl().glBindFramebuffer(GL_FRAMEBUFFER, fbo);
			gl().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pass.tex[back].id,
						    0);
			if (!check_fbo(error))
				return false;
			gl().glViewport(0, 0, width, height);
			set_common_uniforms(pass, width, height);
			bind_channels(pass);
			gl().glDrawArrays(GL_TRIANGLES, 0, 3);
			gl().glBindTexture(GL_TEXTURE_2D, pass.tex[back].id);
			gl().glGenerateMipmap(GL_TEXTURE_2D);
			pass.front = back;
		} else {
#ifdef _WIN32
			if (gpu_share_ready) {
				if (!acquire_producer(share[share_back], error))
					return false;
				if (!bind_image_target(error)) {
					release_producer(share[share_back], 0);
					return false;
				}
			} else
#endif
			{
				gl().glBindFramebuffer(GL_FRAMEBUFFER, image_fbo);
				gl().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
							    image_color.id, 0);
			}
			gl().glViewport(0, 0, width, height);
			set_common_uniforms(pass, width, height);
			bind_channels(pass);
			gl().glDrawArrays(GL_TRIANGLES, 0, 3);
		}
		pass.rendered_this_frame = true;
		return true;
	}

	void destroy_shader()
	{
		if (!gl_ready)
			return;
		std::string ignore;
		make_current(ignore);
		for (auto &pass : passes) {
			if (pass.program)
				gl().glDeleteProgram(pass.program);
			destroy_tex(pass.tex[0]);
			destroy_tex(pass.tex[1]);
		}
		passes.clear();
		for (auto &kv : file_tex)
			destroy_tex(kv.second);
		file_tex.clear();
		destroy_tex(image_color);
#ifdef _WIN32
		destroy_share_targets();
#endif
		loaded = false;
		frame = 0;
		time = 0.f;
		image_index = -1;
	}
};

ShadertoyRuntime::ShadertoyRuntime() : impl_(new Impl) {}

ShadertoyRuntime::~ShadertoyRuntime()
{
	shutdown();
	delete impl_;
}

void ShadertoyRuntime::set_logger(ShadertoyLog log)
{
	impl_->log = log;
}

bool ShadertoyRuntime::init_gl(std::string &error)
{
	if (impl_->gl_ready)
		return impl_->make_current(error);

	char load_error[256] = {};
	if (!gl_load(load_error, sizeof(load_error))) {
		error = load_error;
		return false;
	}

	auto &api = gl();
	if (api.eglGetPlatformDisplayEXT) {
		EGLint attribs[] = {EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE, EGL_NONE};
		impl_->display = api.eglGetPlatformDisplayEXT(EGL_PLATFORM_ANGLE_ANGLE, EGL_DEFAULT_DISPLAY, attribs);
	}
	if (impl_->display == EGL_NO_DISPLAY)
		impl_->display = api.eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (impl_->display == EGL_NO_DISPLAY) {
		error = "eglGetDisplay не удался";
		return false;
	}
	if (!api.eglInitialize(impl_->display, nullptr, nullptr)) {
		error = "eglInitialize не удался";
		return false;
	}
	api.eglBindAPI(EGL_OPENGL_ES_API);
	EGLint cfg_attr[] = {EGL_RED_SIZE,
			     8,
			     EGL_GREEN_SIZE,
			     8,
			     EGL_BLUE_SIZE,
			     8,
			     EGL_ALPHA_SIZE,
			     8,
			     EGL_DEPTH_SIZE,
			     0,
			     EGL_STENCIL_SIZE,
			     0,
			     EGL_SURFACE_TYPE,
			     EGL_PBUFFER_BIT,
			     EGL_RENDERABLE_TYPE,
			     EGL_OPENGL_ES3_BIT,
			     EGL_NONE};
	EGLint ncfg = 0;
	if (!api.eglChooseConfig(impl_->display, cfg_attr, &impl_->config, 1, &ncfg) || ncfg < 1) {
		error = "eglChooseConfig не нашёл GLES3 конфиг";
		return false;
	}
	EGLint pb_attr[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
	impl_->surface = api.eglCreatePbufferSurface(impl_->display, impl_->config, pb_attr);
	if (impl_->surface == EGL_NO_SURFACE) {
		error = "eglCreatePbufferSurface не удался";
		return false;
	}
	EGLint ctx_attr[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
	impl_->context = api.eglCreateContext(impl_->display, impl_->config, EGL_NO_CONTEXT, ctx_attr);
	if (impl_->context == EGL_NO_CONTEXT) {
		error = "eglCreateContext не удался";
		return false;
	}
	impl_->gl_ready = true;
	if (!impl_->make_current(error))
		return false;

	// GLES3 may return null for GL_EXTENSIONS; try half-float targets and fall back later.
	impl_->float_targets = true;

	if (const char *renderer = reinterpret_cast<const char *>(api.glGetString(GL_RENDERER)))
		impl_->emit(std::string("ANGLE: ") + renderer);

	api.glGenVertexArrays(1, &impl_->vao);
	api.glGenFramebuffers(1, &impl_->fbo);
	api.glGenFramebuffers(1, &impl_->image_fbo);
	if (!impl_->compile_shader(GL_VERTEX_SHADER, kVertexShader, impl_->vs, error))
		return false;
	if (!impl_->create_dummy(error))
		return false;
	return true;
}

void ShadertoyRuntime::shutdown()
{
	if (!impl_)
		return;
	if (impl_->gl_ready) {
		std::string ignore;
		impl_->make_current(ignore);
		impl_->destroy_shader();
		impl_->destroy_tex(impl_->dummy2d);
		impl_->destroy_tex(impl_->dummycube);
		if (impl_->vs)
			gl().glDeleteShader(impl_->vs);
		if (impl_->vao)
			gl().glDeleteVertexArrays(1, &impl_->vao);
		if (impl_->fbo)
			gl().glDeleteFramebuffers(1, &impl_->fbo);
		if (impl_->image_fbo)
			gl().glDeleteFramebuffers(1, &impl_->image_fbo);
#ifdef _WIN32
		impl_->destroy_share_targets();
#endif
		gl().eglMakeCurrent(impl_->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		if (impl_->context != EGL_NO_CONTEXT)
			gl().eglDestroyContext(impl_->display, impl_->context);
		if (impl_->surface != EGL_NO_SURFACE)
			gl().eglDestroySurface(impl_->display, impl_->surface);
		if (impl_->display != EGL_NO_DISPLAY)
			gl().eglTerminate(impl_->display);
	}
	impl_->gl_ready = false;
	impl_->display = EGL_NO_DISPLAY;
	impl_->context = EGL_NO_CONTEXT;
	impl_->surface = EGL_NO_SURFACE;
}

void ShadertoyRuntime::unload_shader()
{
	impl_->destroy_shader();
}

bool ShadertoyRuntime::load_folder(const std::string &folder, int width, int height, std::string &error)
{
	if (!init_gl(error))
		return false;
	if (!impl_->make_current(error))
		return false;

	impl_->destroy_shader();
	impl_->folder = u8path(folder);
	impl_->width = std::max(width, 16);
	impl_->height = std::max(height, 16);

	fs::path json_path = impl_->folder / "shader.json";
	std::string json = read_file(json_path, error);
	if (json.empty())
		return false;

	ShaderDesc desc;
	if (!impl_->parse_shader_json(json, desc, error))
		return false;
	impl_->shader_name = desc.name.empty() ? impl_->folder.filename().u8string() : desc.name;

	// Create pass objects first so channel source names can resolve.
	for (auto &pd : desc.passes) {
		PassGpu gpu;
		gpu.desc = pd;
		impl_->passes.push_back(std::move(gpu));
	}

	for (auto &pass : impl_->passes) {
		for (int i = 0; i < 4; ++i) {
			ChannelDesc &ch = pass.desc.channels[i];
			if (ch.kind == ChannelKind::CubemapFile || ch.kind == ChannelKind::CubemapPass) {
				if (impl_->find_pass(ch.source) &&
				    impl_->find_pass(ch.source)->desc.kind == PassKind::Cubemap)
					ch.kind = ChannelKind::CubemapPass;
			}
			if (ch.kind == ChannelKind::Buffer) {
				if (!impl_->find_pass(ch.source)) {
					error = "не найден буфер " + ch.source;
					return false;
				}
			}
			if (!impl_->resolve_channel_files(ch, error))
				return false;
			if (ch.kind == ChannelKind::Texture) {
				GpuTex t;
				fs::path path = impl_->folder / u8path(ch.files.front());
				if (!impl_->upload_texture2d(ch.files.front(), path, ch.filter, ch.wrap, ch.vflip, t,
							     error))
					return false;
			} else if (ch.kind == ChannelKind::CubemapFile) {
				std::vector<fs::path> faces;
				for (const auto &f : ch.files) {
					fs::path p = u8path(f);
					if (!p.is_absolute())
						p = impl_->folder / p;
					faces.push_back(p);
				}
				GpuTex t;
				std::string key = ch.source.empty() ? ch.files.front() + "|cube" : ch.source + "|cube";
				if (!impl_->upload_cubemap(key, faces, ch.filter, ch.wrap, false, t, error))
					return false;
				ch.source = ch.source.empty() ? ch.files.front() : ch.source;
			}
		}
		if (!impl_->link_pass(pass, desc.common, error))
			return false;
		if (pass.desc.kind == PassKind::Image)
			impl_->image_index = static_cast<int>(&pass - impl_->passes.data());
	}

	if (impl_->image_index < 0) {
		error = "в шейдере нет прохода Image";
		return false;
	}

	std::sort(impl_->passes.begin(), impl_->passes.end(),
		  [&](const PassGpu &a, const PassGpu &b) { return impl_->pass_order(a) < impl_->pass_order(b); });
	for (int i = 0; i < static_cast<int>(impl_->passes.size()); ++i) {
		if (impl_->passes[i].desc.kind == PassKind::Image)
			impl_->image_index = i;
	}

	if (!impl_->alloc_pass_targets(error)) {
		if (impl_->float_targets) {
			impl_->emit("Float FBO не собрался, пробую RGBA8");
			impl_->float_targets = false;
			if (!impl_->alloc_pass_targets(error))
				return false;
		} else {
			return false;
		}
	}

	impl_->loaded = true;
	impl_->frame = 0;
	impl_->time = 0.f;
	impl_->emit("Загружен шейдер: " + impl_->shader_name);
	return true;
}

bool ShadertoyRuntime::resize(int width, int height, std::string &error)
{
	if (!impl_->loaded)
		return true;
	width = std::max(width, 16);
	height = std::max(height, 16);
	if (width == impl_->width && height == impl_->height)
		return true;
	if (!impl_->make_current(error))
		return false;
	impl_->width = width;
	impl_->height = height;
	impl_->frame = 0;
	impl_->time = 0.f;
	return impl_->alloc_pass_targets(error);
}

bool ShadertoyRuntime::render(float time_delta, std::string &error)
{
	if (!impl_->loaded) {
		error = "шейдер не загружен";
		return false;
	}
	if (!impl_->make_current(error))
		return false;

	impl_->time_delta = std::max(time_delta, 0.0001f);
	impl_->time += impl_->time_delta;
	impl_->fps_accum += impl_->time_delta;
	impl_->fps_frames += 1;
	if (impl_->fps_accum >= 0.5f) {
		impl_->frame_rate = static_cast<float>(impl_->fps_frames) / impl_->fps_accum;
		impl_->fps_accum = 0.f;
		impl_->fps_frames = 0;
	}

	for (auto &pass : impl_->passes)
		pass.rendered_this_frame = false;

	for (auto &pass : impl_->passes) {
		if (!impl_->draw_pass(pass, error)) {
#ifdef _WIN32
			if (impl_->gpu_share_ready)
				impl_->release_producer(impl_->share[impl_->share_back], 0);
#endif
			return false;
		}
	}

#ifdef _WIN32
	if (impl_->gpu_share_ready) {
		impl_->release_producer(impl_->share[impl_->share_back], 1);
		std::string ignore;
		impl_->make_current(ignore);
		impl_->share_handle.store(impl_->share[impl_->share_back].handle);
		impl_->share_front.store(impl_->share_back);
		impl_->share_back = 1 - impl_->share_back;
	} else
#endif
	{
		if (gl().glFlush)
			gl().glFlush();
	}

	impl_->rgba_dirty = true;
	impl_->frame += 1;
	return true;
}

bool ShadertoyRuntime::enable_gpu_share(std::string &error)
{
#ifdef _WIN32
	if (!init_gl(error))
		return false;
	if (!impl_->make_current(error))
		return false;
	impl_->gpu_share_wanted = true;
	if (impl_->loaded) {
		if (!impl_->alloc_pass_targets(error)) {
			impl_->gpu_share_wanted = false;
			impl_->gpu_share_ready = false;
			return false;
		}
	} else if (!impl_->query_d3d_device(error)) {
		impl_->gpu_share_wanted = false;
		return false;
	}
	return impl_->gpu_share_ready || !impl_->loaded;
#else
	error = "GPU share доступен только на Windows";
	return false;
#endif
}

bool ShadertoyRuntime::gpu_share_ready() const
{
	return impl_->gpu_share_ready && impl_->share_front.load() >= 0;
}

uint32_t ShadertoyRuntime::gpu_share_handle() const
{
	return impl_->share_handle.load();
}

uint32_t ShadertoyRuntime::gpu_share_generation() const
{
	return impl_->share_generation.load();
}

const std::vector<uint8_t> &ShadertoyRuntime::rgba()
{
	if (impl_->rgba_dirty) {
		std::string error;
		if (!impl_->readback_rgba(error))
			impl_->rgba.clear();
	}
	return impl_->rgba;
}
int ShadertoyRuntime::width() const
{
	return impl_->width;
}
int ShadertoyRuntime::height() const
{
	return impl_->height;
}
int ShadertoyRuntime::frame() const
{
	return impl_->frame;
}
const std::string &ShadertoyRuntime::shader_name() const
{
	return impl_->shader_name;
}
bool ShadertoyRuntime::loaded() const
{
	return impl_->loaded;
}
