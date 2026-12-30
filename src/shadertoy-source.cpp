#include "shadertoy-source.hpp"
#include "runtime/shadertoy_runtime.h"

#include <obs-module.h>
#include <graphics/graphics.h>
#include <plugin-support.h>

#include <mutex>
#include <string>
#include <vector>

struct shadertoy_source {
	obs_source_t *source = nullptr;
	ShadertoyRuntime runtime;
	std::mutex mutex;

	std::string folder;
	int width = 1280;
	int height = 720;
	bool reload = false;
	bool loaded = false;
	bool gpu_share_tried = false;
	std::string status = "Шейдер не загружен";

	std::vector<uint8_t> frame;
	std::vector<uint8_t> bgra;

	gs_texture_t *gpu_tex = nullptr;
	uint32_t gpu_handle = 0;
	uint32_t gpu_generation = 0;
	bool gpu_acquired = false;

	gs_texture_t *cpu_tex = nullptr;
	int cpu_tex_w = 0;
	int cpu_tex_h = 0;
};

static void runtime_log(void *, const char *msg)
{
	obs_log(LOG_INFO, "%s", msg);
}

static std::string default_shader_folder()
{
	char *path = obs_module_file("shaders/christmas-tree");
	std::string result = path ? path : "";
	bfree(path);
	return result;
}

static void destroy_graphics_textures(shadertoy_source *ctx)
{
	if (ctx->gpu_acquired && ctx->gpu_tex) {
		gs_texture_release_sync(ctx->gpu_tex, 0);
		ctx->gpu_acquired = false;
	}
	if (ctx->gpu_tex) {
		gs_texture_destroy(ctx->gpu_tex);
		ctx->gpu_tex = nullptr;
	}
	ctx->gpu_handle = 0;
	if (ctx->cpu_tex) {
		gs_texture_destroy(ctx->cpu_tex);
		ctx->cpu_tex = nullptr;
	}
	ctx->cpu_tex_w = 0;
	ctx->cpu_tex_h = 0;
}

static bool ensure_loaded(shadertoy_source *ctx)
{
	if (ctx->loaded && !ctx->reload)
		return true;

	std::string error;
	ctx->runtime.set_logger({runtime_log, nullptr});
	std::string folder = ctx->folder.empty() ? default_shader_folder() : ctx->folder;
	if (folder.empty()) {
		ctx->status = "Укажите папку шейдера";
		ctx->loaded = false;
		return false;
	}

	if (!ctx->gpu_share_tried) {
		ctx->gpu_share_tried = true;
		if (!ctx->runtime.enable_gpu_share(error))
			obs_log(LOG_WARNING, "Shadertoy GPU share unavailable: %s", error.c_str());
	}

	if (!ctx->runtime.load_folder(folder, ctx->width, ctx->height, error)) {
		ctx->status = error.empty() ? "Ошибка загрузки шейдера" : error;
		obs_log(LOG_ERROR, "Shadertoy load failed: %s", ctx->status.c_str());
		ctx->loaded = false;
		ctx->reload = false;
		return false;
	}

	ctx->status = "OK: " + ctx->runtime.shader_name();
	ctx->loaded = true;
	ctx->reload = false;
	return true;
}

static const char *shadertoy_get_name(void *)
{
	return obs_module_text("Shadertoy");
}

static void shadertoy_update(void *data, obs_data_t *settings)
{
	auto *ctx = static_cast<shadertoy_source *>(data);
	std::lock_guard<std::mutex> lock(ctx->mutex);

	const char *folder = obs_data_get_string(settings, "shader_path");
	int width = static_cast<int>(obs_data_get_int(settings, "width"));
	int height = static_cast<int>(obs_data_get_int(settings, "height"));
	width = width < 16 ? 16 : width;
	height = height < 16 ? 16 : height;

	bool path_changed = ctx->folder != (folder ? folder : "");
	bool size_changed = ctx->width != width || ctx->height != height;
	ctx->folder = folder ? folder : "";
	ctx->width = width;
	ctx->height = height;
	if (path_changed || size_changed)
		ctx->reload = true;
}

static void *shadertoy_create(obs_data_t *settings, obs_source_t *source)
{
	auto *ctx = new shadertoy_source();
	ctx->source = source;
	ctx->runtime.set_logger({runtime_log, nullptr});
	shadertoy_update(ctx, settings);
	ctx->reload = true;
	return ctx;
}

static void shadertoy_destroy(void *data)
{
	auto *ctx = static_cast<shadertoy_source *>(data);
	obs_enter_graphics();
	destroy_graphics_textures(ctx);
	obs_leave_graphics();
	ctx->runtime.shutdown();
	delete ctx;
}

static uint32_t shadertoy_width(void *data)
{
	return static_cast<uint32_t>(static_cast<shadertoy_source *>(data)->width);
}

static uint32_t shadertoy_height(void *data)
{
	return static_cast<uint32_t>(static_cast<shadertoy_source *>(data)->height);
}

static void shadertoy_defaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "shader_path", default_shader_folder().c_str());
	obs_data_set_default_int(settings, "width", 1280);
	obs_data_set_default_int(settings, "height", 720);
	obs_data_set_default_string(settings, "status", "");
}

static bool reload_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	auto *ctx = static_cast<shadertoy_source *>(data);
	if (!ctx)
		return false;
	std::lock_guard<std::mutex> lock(ctx->mutex);
	ctx->reload = true;
	return true;
}

static obs_properties_t *shadertoy_properties(void *data)
{
	auto *ctx = static_cast<shadertoy_source *>(data);
	obs_properties_t *props = obs_properties_create();
	obs_properties_add_path(props, "shader_path", obs_module_text("ShaderFolder"), OBS_PATH_DIRECTORY, nullptr,
				nullptr);
	obs_properties_add_int(props, "width", obs_module_text("Width"), 16, 3840, 1);
	obs_properties_add_int(props, "height", obs_module_text("Height"), 16, 2160, 1);
	obs_properties_add_button2(props, "reload", obs_module_text("Reload"), reload_clicked, data);
	obs_property_t *status = obs_properties_add_text(props, "status", obs_module_text("Status"), OBS_TEXT_MULTILINE);
	obs_property_set_enabled(status, false);
	if (ctx) {
		std::lock_guard<std::mutex> lock(ctx->mutex);
		obs_data_t *settings = obs_source_get_settings(ctx->source);
		obs_data_set_string(settings, "status", ctx->status.c_str());
		obs_data_release(settings);
	}
	return props;
}

static void shadertoy_tick(void *data, float seconds)
{
	auto *ctx = static_cast<shadertoy_source *>(data);
	ctx->mutex.lock();
	if (!ensure_loaded(ctx)) {
		ctx->mutex.unlock();
		return;
	}

	std::string error;
	if (ctx->runtime.width() != ctx->width || ctx->runtime.height() != ctx->height) {
		ctx->mutex.unlock();
		obs_enter_graphics();
		destroy_graphics_textures(ctx);
		obs_leave_graphics();
		ctx->mutex.lock();
		if (!ctx->runtime.resize(ctx->width, ctx->height, error)) {
			ctx->status = error;
			ctx->loaded = false;
			ctx->mutex.unlock();
			return;
		}
	}
	ctx->mutex.unlock();

	if (!ctx->runtime.render(seconds > 0.f ? seconds : 1.f / 60.f, error)) {
		ctx->mutex.lock();
		ctx->status = error;
		obs_log(LOG_ERROR, "Shadertoy render failed: %s", error.c_str());
		ctx->loaded = false;
		ctx->mutex.unlock();
		return;
	}

	ctx->mutex.lock();
	if (ctx->runtime.gpu_share_ready()) {
		ctx->mutex.unlock();
		return;
	}

	ctx->frame = ctx->runtime.rgba();
	if (ctx->frame.empty()) {
		ctx->mutex.unlock();
		return;
	}

	ctx->bgra.resize(ctx->frame.size());
	for (size_t i = 0; i + 3 < ctx->frame.size(); i += 4) {
		ctx->bgra[i + 0] = ctx->frame[i + 2];
		ctx->bgra[i + 1] = ctx->frame[i + 1];
		ctx->bgra[i + 2] = ctx->frame[i + 0];
		ctx->bgra[i + 3] = ctx->frame[i + 3];
	}
	ctx->mutex.unlock();
}

static bool ensure_gpu_texture(shadertoy_source *ctx, uint32_t handle, uint32_t generation)
{
	if (ctx->gpu_tex && ctx->gpu_handle == handle && ctx->gpu_generation == generation)
		return true;

	if (ctx->gpu_acquired && ctx->gpu_tex) {
		gs_texture_release_sync(ctx->gpu_tex, 0);
		ctx->gpu_acquired = false;
	}
	if (ctx->gpu_tex) {
		gs_texture_destroy(ctx->gpu_tex);
		ctx->gpu_tex = nullptr;
	}

	ctx->gpu_tex = gs_texture_open_shared(handle);
	if (!ctx->gpu_tex) {
		obs_log(LOG_ERROR, "Shadertoy: gs_texture_open_shared failed for handle %u", handle);
		ctx->gpu_handle = 0;
		return false;
	}
	ctx->gpu_handle = handle;
	ctx->gpu_generation = generation;
	return true;
}

static void draw_texture(gs_texture_t *tex, bool flip)
{
	if (!tex)
		return;
	obs_source_draw(tex, 0, 0, 0, 0, flip);
}

static void shadertoy_render(void *data, gs_effect_t *effect)
{
	auto *ctx = static_cast<shadertoy_source *>(data);

	uint32_t handle = 0;
	uint32_t generation = 0;
	bool gpu = false;
	std::vector<uint8_t> cpu;
	int width = 0;
	int height = 0;
	{
		std::lock_guard<std::mutex> lock(ctx->mutex);
		gpu = ctx->runtime.gpu_share_ready();
		handle = ctx->runtime.gpu_share_handle();
		generation = ctx->runtime.gpu_share_generation();
		width = ctx->width;
		height = ctx->height;
		if (!gpu)
			cpu = ctx->bgra;
	}

	if (gpu) {
		if (!handle || !ensure_gpu_texture(ctx, handle, generation))
			return;
		if (gs_texture_acquire_sync(ctx->gpu_tex, 1, 16) != 0)
			return;
		// Shared D3D texture follows the GL framebuffer origin.
		(void)effect;
		draw_texture(ctx->gpu_tex, true);
		gs_texture_release_sync(ctx->gpu_tex, 1);
		return;
	}

	if (cpu.empty())
		return;

	if (!ctx->cpu_tex || ctx->cpu_tex_w != width || ctx->cpu_tex_h != height) {
		if (ctx->cpu_tex)
			gs_texture_destroy(ctx->cpu_tex);
		ctx->cpu_tex = gs_texture_create(static_cast<uint32_t>(width), static_cast<uint32_t>(height), GS_BGRA, 1,
						 nullptr, GS_DYNAMIC);
		ctx->cpu_tex_w = width;
		ctx->cpu_tex_h = height;
	}
	if (!ctx->cpu_tex)
		return;

	gs_texture_set_image(ctx->cpu_tex, cpu.data(), static_cast<uint32_t>(width * 4), false);
	draw_texture(ctx->cpu_tex, false);
}

void register_shadertoy_source()
{
	obs_source_info info = {};
	info.id = "shadertoy_source";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = shadertoy_get_name;
	info.create = shadertoy_create;
	info.destroy = shadertoy_destroy;
	info.update = shadertoy_update;
	info.get_width = shadertoy_width;
	info.get_height = shadertoy_height;
	info.get_defaults = shadertoy_defaults;
	info.get_properties = shadertoy_properties;
	info.video_tick = shadertoy_tick;
	info.video_render = shadertoy_render;
	obs_register_source(&info);
}
