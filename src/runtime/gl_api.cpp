#include "gl_api.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

static GlApi g_api;
static HMODULE g_egl = nullptr;
static HMODULE g_gles = nullptr;

GlApi &gl()
{
	return g_api;
}

static void set_error(char *error, int error_size, const char *msg)
{
	if (!error || error_size <= 0)
		return;
	std::snprintf(error, error_size, "%s", msg);
}

#ifdef _WIN32
static std::wstring utf8_to_wide(const char *s)
{
	if (!s || !*s)
		return {};
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
	std::wstring w(n ? n - 1 : 0, L'\0');
	if (n > 1)
		MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
	return w;
}

static HMODULE load_dll_from(const std::wstring &dir, const wchar_t *name)
{
	std::wstring path = dir;
	if (!path.empty() && path.back() != L'\\' && path.back() != L'/')
		path.push_back(L'\\');
	path += name;
	return LoadLibraryW(path.c_str());
}

static std::wstring module_dir(HMODULE mod)
{
	wchar_t buf[MAX_PATH];
	DWORD n = GetModuleFileNameW(mod, buf, MAX_PATH);
	if (!n)
		return {};
	std::wstring path(buf, n);
	size_t slash = path.find_last_of(L"\\/");
	if (slash == std::wstring::npos)
		return {};
	return path.substr(0, slash);
}

static bool try_load_pair(const std::wstring &dir)
{
	HMODULE egl = dir.empty() ? LoadLibraryW(L"libEGL.dll") : load_dll_from(dir, L"libEGL.dll");
	HMODULE gles = dir.empty() ? LoadLibraryW(L"libGLESv2.dll") : load_dll_from(dir, L"libGLESv2.dll");
	if (!egl || !gles) {
		if (egl)
			FreeLibrary(egl);
		if (gles)
			FreeLibrary(gles);
		return false;
	}
	g_egl = egl;
	g_gles = gles;
	return true;
}
#endif

static void *egl_sym(const char *name)
{
	void *p = nullptr;
#ifdef _WIN32
	if (g_egl)
		p = reinterpret_cast<void *>(GetProcAddress(g_egl, name));
#endif
	if (!p && g_api.eglGetProcAddress)
		p = g_api.eglGetProcAddress(name);
	return p;
}

static void *gl_sym(const char *name)
{
	void *p = nullptr;
#ifdef _WIN32
	if (g_gles)
		p = reinterpret_cast<void *>(GetProcAddress(g_gles, name));
#endif
	if (!p && g_api.eglGetProcAddress)
		p = g_api.eglGetProcAddress(name);
	return p;
}

template<typename T> static bool load_egl(T &fn, const char *name)
{
	fn = reinterpret_cast<T>(egl_sym(name));
	return fn != nullptr;
}

template<typename T> static bool load_gl(T &fn, const char *name)
{
	fn = reinterpret_cast<T>(gl_sym(name));
	return fn != nullptr;
}

bool gl_load(char *error, int error_size)
{
	if (g_api.ready)
		return true;

#ifdef _WIN32
	std::vector<std::wstring> dirs;
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			   reinterpret_cast<LPCWSTR>(&gl_load), &self);
	if (self)
		dirs.push_back(module_dir(self));

	wchar_t exe[MAX_PATH];
	if (GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
		std::wstring exe_dir = module_dir(GetModuleHandleW(nullptr));
		dirs.push_back(exe_dir);
		// OBS layout: <root>/bin/64bit/obs64.exe and <root>/core/obs-browser
		dirs.push_back(exe_dir + L"\\..\\..\\core\\obs-browser");
		dirs.push_back(exe_dir + L"\\core\\obs-browser");
	}
	dirs.push_back(L"C:\\Program Files\\obs-studio\\core\\obs-browser");
	dirs.push_back(L"");

	bool loaded = false;
	for (const auto &dir : dirs) {
		if (try_load_pair(dir)) {
			loaded = true;
			break;
		}
	}
	if (!loaded) {
		set_error(error, error_size, "Не удалось загрузить ANGLE (libEGL.dll / libGLESv2.dll)");
		return false;
	}
#else
	set_error(error, error_size, "ANGLE loader is implemented for Windows");
	return false;
#endif

	g_api.eglGetProcAddress = reinterpret_cast<void *(*)(const char *)>(GetProcAddress(g_egl, "eglGetProcAddress"));

	bool ok = true;
	ok &= load_egl(g_api.eglGetDisplay, "eglGetDisplay");
	load_egl(g_api.eglGetPlatformDisplayEXT, "eglGetPlatformDisplayEXT");
	ok &= load_egl(g_api.eglInitialize, "eglInitialize");
	ok &= load_egl(g_api.eglTerminate, "eglTerminate");
	ok &= load_egl(g_api.eglBindAPI, "eglBindAPI");
	ok &= load_egl(g_api.eglChooseConfig, "eglChooseConfig");
	ok &= load_egl(g_api.eglCreateContext, "eglCreateContext");
	ok &= load_egl(g_api.eglCreatePbufferSurface, "eglCreatePbufferSurface");
	ok &= load_egl(g_api.eglMakeCurrent, "eglMakeCurrent");
	ok &= load_egl(g_api.eglDestroyContext, "eglDestroyContext");
	ok &= load_egl(g_api.eglDestroySurface, "eglDestroySurface");
	ok &= load_egl(g_api.eglGetError, "eglGetError");
	ok &= g_api.eglGetProcAddress != nullptr;
	load_egl(g_api.eglQueryString, "eglQueryString");
	load_egl(g_api.eglQueryDisplayAttribEXT, "eglQueryDisplayAttribEXT");
	load_egl(g_api.eglQueryDeviceAttribEXT, "eglQueryDeviceAttribEXT");
	if (!load_egl(g_api.eglCreateImageKHR, "eglCreateImageKHR"))
		load_egl(g_api.eglCreateImageKHR, "eglCreateImage");
	if (!load_egl(g_api.eglDestroyImageKHR, "eglDestroyImageKHR"))
		load_egl(g_api.eglDestroyImageKHR, "eglDestroyImage");
	load_egl(g_api.eglCreatePbufferFromClientBuffer, "eglCreatePbufferFromClientBuffer");

	ok &= load_gl(g_api.glGetString, "glGetString");
	ok &= load_gl(g_api.glGetError, "glGetError");
	ok &= load_gl(g_api.glGetIntegerv, "glGetIntegerv");
	ok &= load_gl(g_api.glCreateShader, "glCreateShader");
	ok &= load_gl(g_api.glShaderSource, "glShaderSource");
	ok &= load_gl(g_api.glCompileShader, "glCompileShader");
	ok &= load_gl(g_api.glGetShaderiv, "glGetShaderiv");
	ok &= load_gl(g_api.glGetShaderInfoLog, "glGetShaderInfoLog");
	ok &= load_gl(g_api.glDeleteShader, "glDeleteShader");
	ok &= load_gl(g_api.glCreateProgram, "glCreateProgram");
	ok &= load_gl(g_api.glAttachShader, "glAttachShader");
	ok &= load_gl(g_api.glLinkProgram, "glLinkProgram");
	ok &= load_gl(g_api.glGetProgramiv, "glGetProgramiv");
	ok &= load_gl(g_api.glGetProgramInfoLog, "glGetProgramInfoLog");
	ok &= load_gl(g_api.glDeleteProgram, "glDeleteProgram");
	ok &= load_gl(g_api.glUseProgram, "glUseProgram");
	ok &= load_gl(g_api.glGetUniformLocation, "glGetUniformLocation");
	ok &= load_gl(g_api.glUniform1i, "glUniform1i");
	ok &= load_gl(g_api.glUniform1f, "glUniform1f");
	ok &= load_gl(g_api.glUniform3f, "glUniform3f");
	ok &= load_gl(g_api.glUniform4f, "glUniform4f");
	ok &= load_gl(g_api.glUniform1fv, "glUniform1fv");
	ok &= load_gl(g_api.glUniform3fv, "glUniform3fv");
	ok &= load_gl(g_api.glGenTextures, "glGenTextures");
	ok &= load_gl(g_api.glDeleteTextures, "glDeleteTextures");
	ok &= load_gl(g_api.glBindTexture, "glBindTexture");
	ok &= load_gl(g_api.glTexImage2D, "glTexImage2D");
	ok &= load_gl(g_api.glTexParameteri, "glTexParameteri");
	ok &= load_gl(g_api.glGenerateMipmap, "glGenerateMipmap");
	ok &= load_gl(g_api.glGenFramebuffers, "glGenFramebuffers");
	ok &= load_gl(g_api.glDeleteFramebuffers, "glDeleteFramebuffers");
	ok &= load_gl(g_api.glBindFramebuffer, "glBindFramebuffer");
	ok &= load_gl(g_api.glFramebufferTexture2D, "glFramebufferTexture2D");
	ok &= load_gl(g_api.glCheckFramebufferStatus, "glCheckFramebufferStatus");
	ok &= load_gl(g_api.glViewport, "glViewport");
	ok &= load_gl(g_api.glClearColor, "glClearColor");
	ok &= load_gl(g_api.glClear, "glClear");
	ok &= load_gl(g_api.glDrawArrays, "glDrawArrays");
	ok &= load_gl(g_api.glGenVertexArrays, "glGenVertexArrays");
	ok &= load_gl(g_api.glBindVertexArray, "glBindVertexArray");
	ok &= load_gl(g_api.glDeleteVertexArrays, "glDeleteVertexArrays");
	ok &= load_gl(g_api.glReadPixels, "glReadPixels");
	ok &= load_gl(g_api.glPixelStorei, "glPixelStorei");
	ok &= load_gl(g_api.glActiveTexture, "glActiveTexture");
	ok &= load_gl(g_api.glDisable, "glDisable");
	ok &= load_gl(g_api.glEnable, "glEnable");
	ok &= load_gl(g_api.glFinish, "glFinish");
	load_gl(g_api.glFlush, "glFlush");
	load_gl(g_api.glEGLImageTargetTexture2DOES, "glEGLImageTargetTexture2DOES");

	if (!ok) {
		set_error(error, error_size, "В ANGLE не хватает нужных EGL/GLES3 функций");
		gl_unload();
		return false;
	}

	g_api.ready = true;
	return true;
}

void gl_unload()
{
	g_api = GlApi{};
#ifdef _WIN32
	if (g_gles) {
		FreeLibrary(g_gles);
		g_gles = nullptr;
	}
	if (g_egl) {
		FreeLibrary(g_egl);
		g_egl = nullptr;
	}
#endif
}
