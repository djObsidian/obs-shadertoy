#pragma once

#include <cstdint>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLbyte = signed char;
using GLshort = short;
using GLint = int;
using GLsizei = int;
using GLubyte = unsigned char;
using GLushort = unsigned short;
using GLuint = unsigned int;
using GLfloat = float;
using GLclampf = float;
using GLchar = char;
using GLintptr = intptr_t;
using GLsizeiptr = intptr_t;
using GLvoid = void;

using EGLBoolean = unsigned int;
using EGLint = int;
using EGLDisplay = void *;
using EGLConfig = void *;
using EGLSurface = void *;
using EGLContext = void *;
using EGLNativeDisplayType = void *;
using EGLNativeWindowType = void *;
using EGLNativePixmapType = void *;
using EGLenum = unsigned int;
using EGLAttrib = intptr_t;
using EGLImageKHR = void *;
using EGLClientBuffer = void *;
using EGLDeviceEXT = void *;

#define EGL_FALSE 0
#define EGL_TRUE 1
#define EGL_DEFAULT_DISPLAY ((EGLNativeDisplayType)0)
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_NONE 0x3038
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_ALPHA_SIZE 0x3021
#define EGL_DEPTH_SIZE 0x3025
#define EGL_STENCIL_SIZE 0x3026
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES3_BIT 0x00000040
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_PLATFORM_ANGLE_ANGLE 0x3202
#define EGL_PLATFORM_ANGLE_TYPE_ANGLE 0x3203
#define EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE 0x3208
#define EGL_PLATFORM_ANGLE_TYPE_D3D9_ANGLE 0x3207
#define EGL_EXTENSIONS 0x3055
#define EGL_DEVICE_EXT 0x322C
#define EGL_NO_DEVICE_EXT ((EGLDeviceEXT)0)
#define EGL_NO_IMAGE_KHR ((EGLImageKHR)0)
#define EGL_D3D11_DEVICE_ANGLE 0x33A1
#define EGL_D3D_TEXTURE_ANGLE 0x33A3
#define EGL_D3D11_TEXTURE_ANGLE 0x3484
#define EGL_TEXTURE_INTERNAL_FORMAT_ANGLE 0x345D

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_NONE 0
#define GL_NO_ERROR 0
#define GL_TRIANGLES 0x0004
#define GL_DEPTH_TEST 0x0B71
#define GL_BLEND 0x0BE2
#define GL_CULL_FACE 0x0B44
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE_CUBE_MAP 0x8513
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#define GL_TEXTURE0 0x84C0
#define GL_UNSIGNED_BYTE 0x1401
#define GL_FLOAT 0x1406
#define GL_HALF_FLOAT 0x140B
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_RGBA16F 0x881A
#define GL_RGBA32F 0x8814
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_TEXTURE_WRAP_R 0x8072
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_EXTENSIONS 0x1F03
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_ACTIVE_TEXTURE 0x84E0
#define GL_CURRENT_PROGRAM 0x8B8D
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#define GL_VIEWPORT 0x0BA2
#define GL_SCISSOR_TEST 0x0C11

struct GlApi {
	bool ready = false;

	EGLDisplay (*eglGetDisplay)(EGLNativeDisplayType) = nullptr;
	EGLDisplay (*eglGetPlatformDisplayEXT)(EGLenum, void *, const EGLint *) = nullptr;
	EGLBoolean (*eglInitialize)(EGLDisplay, EGLint *, EGLint *) = nullptr;
	EGLBoolean (*eglTerminate)(EGLDisplay) = nullptr;
	EGLBoolean (*eglBindAPI)(EGLenum) = nullptr;
	EGLBoolean (*eglChooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = nullptr;
	EGLContext (*eglCreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) = nullptr;
	EGLSurface (*eglCreatePbufferSurface)(EGLDisplay, EGLConfig, const EGLint *) = nullptr;
	EGLBoolean (*eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
	EGLBoolean (*eglDestroyContext)(EGLDisplay, EGLContext) = nullptr;
	EGLBoolean (*eglDestroySurface)(EGLDisplay, EGLSurface) = nullptr;
	EGLint (*eglGetError)() = nullptr;
	void *(*eglGetProcAddress)(const char *) = nullptr;
	const char *(*eglQueryString)(EGLDisplay, EGLint) = nullptr;
	EGLBoolean (*eglQueryDisplayAttribEXT)(EGLDisplay, EGLint, EGLAttrib *) = nullptr;
	EGLBoolean (*eglQueryDeviceAttribEXT)(EGLDeviceEXT, EGLint, EGLAttrib *) = nullptr;
	EGLImageKHR (*eglCreateImageKHR)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *) = nullptr;
	EGLBoolean (*eglDestroyImageKHR)(EGLDisplay, EGLImageKHR) = nullptr;
	EGLSurface (*eglCreatePbufferFromClientBuffer)(EGLDisplay, EGLenum, EGLClientBuffer, EGLConfig,
						       const EGLint *) = nullptr;

	const GLubyte *(*glGetString)(GLenum) = nullptr;
	GLenum (*glGetError)() = nullptr;
	void (*glGetIntegerv)(GLenum, GLint *) = nullptr;
	GLuint (*glCreateShader)(GLenum) = nullptr;
	void (*glShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *) = nullptr;
	void (*glCompileShader)(GLuint) = nullptr;
	void (*glGetShaderiv)(GLuint, GLenum, GLint *) = nullptr;
	void (*glGetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *) = nullptr;
	void (*glDeleteShader)(GLuint) = nullptr;
	GLuint (*glCreateProgram)() = nullptr;
	void (*glAttachShader)(GLuint, GLuint) = nullptr;
	void (*glLinkProgram)(GLuint) = nullptr;
	void (*glGetProgramiv)(GLuint, GLenum, GLint *) = nullptr;
	void (*glGetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *) = nullptr;
	void (*glDeleteProgram)(GLuint) = nullptr;
	void (*glUseProgram)(GLuint) = nullptr;
	GLint (*glGetUniformLocation)(GLuint, const GLchar *) = nullptr;
	void (*glUniform1i)(GLint, GLint) = nullptr;
	void (*glUniform1f)(GLint, GLfloat) = nullptr;
	void (*glUniform3f)(GLint, GLfloat, GLfloat, GLfloat) = nullptr;
	void (*glUniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
	void (*glUniform1fv)(GLint, GLsizei, const GLfloat *) = nullptr;
	void (*glUniform3fv)(GLint, GLsizei, const GLfloat *) = nullptr;
	void (*glGenTextures)(GLsizei, GLuint *) = nullptr;
	void (*glDeleteTextures)(GLsizei, const GLuint *) = nullptr;
	void (*glBindTexture)(GLenum, GLuint) = nullptr;
	void (*glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) = nullptr;
	void (*glTexParameteri)(GLenum, GLenum, GLint) = nullptr;
	void (*glGenerateMipmap)(GLenum) = nullptr;
	void (*glGenFramebuffers)(GLsizei, GLuint *) = nullptr;
	void (*glDeleteFramebuffers)(GLsizei, const GLuint *) = nullptr;
	void (*glBindFramebuffer)(GLenum, GLuint) = nullptr;
	void (*glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
	GLenum (*glCheckFramebufferStatus)(GLenum) = nullptr;
	void (*glViewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
	void (*glClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
	void (*glClear)(GLbitfield) = nullptr;
	void (*glDrawArrays)(GLenum, GLint, GLsizei) = nullptr;
	void (*glGenVertexArrays)(GLsizei, GLuint *) = nullptr;
	void (*glBindVertexArray)(GLuint) = nullptr;
	void (*glDeleteVertexArrays)(GLsizei, const GLuint *) = nullptr;
	void (*glReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) = nullptr;
	void (*glPixelStorei)(GLenum, GLint) = nullptr;
	void (*glActiveTexture)(GLenum) = nullptr;
	void (*glDisable)(GLenum) = nullptr;
	void (*glEnable)(GLenum) = nullptr;
	void (*glFinish)() = nullptr;
	void (*glFlush)() = nullptr;
	void (*glEGLImageTargetTexture2DOES)(GLenum, EGLImageKHR) = nullptr;
};

GlApi &gl();
bool gl_load(char *error, int error_size);
void gl_unload();
