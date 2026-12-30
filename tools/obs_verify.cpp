#include <obs.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../src/third_party/stb_image_write.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

struct Capture {
	std::mutex mutex;
	std::vector<uint8_t> rgba;
	uint32_t width = 0;
	uint32_t height = 0;
	std::atomic<int> frames{0};
};

static Capture g_cap;

static void on_frame(void *, video_data *frame)
{
	if (!frame || !frame->data[0])
		return;
	std::lock_guard<std::mutex> lock(g_cap.mutex);
	g_cap.width = 640;
	g_cap.height = 360;
	g_cap.rgba.resize(640 * 360 * 4);
	for (uint32_t y = 0; y < 360; ++y) {
		const uint8_t *src = frame->data[0] + y * frame->linesize[0];
		uint8_t *dst = g_cap.rgba.data() + y * 640 * 4;
		for (uint32_t x = 0; x < 640; ++x) {
			dst[x * 4 + 0] = src[x * 4 + 2];
			dst[x * 4 + 1] = src[x * 4 + 1];
			dst[x * 4 + 2] = src[x * 4 + 0];
			dst[x * 4 + 3] = src[x * 4 + 3];
		}
	}
	g_cap.frames.fetch_add(1);
}

static bool save_png(const char *path)
{
	std::lock_guard<std::mutex> lock(g_cap.mutex);
	if (g_cap.rgba.empty())
		return false;
	return stbi_write_png(path, static_cast<int>(g_cap.width), static_cast<int>(g_cap.height), 4, g_cap.rgba.data(),
			      static_cast<int>(g_cap.width * 4)) != 0;
}

static bool wait_frames(int min_frames, int timeout_ms)
{
	int start = g_cap.frames.load();
	int waited = 0;
	while (g_cap.frames.load() - start < min_frames && waited < timeout_ms) {
		Sleep(50);
		waited += 50;
	}
	return g_cap.frames.load() - start >= min_frames;
}

int main(int argc, char **argv)
{
	const char *tree_png = argc > 1 ? argv[1] : "obs_tree.png";
	const char *hello_png = argc > 2 ? argv[2] : "obs_hello.png";
	const char *first_shader = argc > 3 ? argv[3]
					    : "C:/ProgramData/obs-studio/plugins/obs-shadertoy/data/shaders/christmas-tree";

	SetDllDirectoryW(L"C:\\Program Files\\obs-studio\\bin\\64bit");
	SetCurrentDirectoryW(L"C:\\Program Files\\obs-studio\\bin\\64bit");

	if (!obs_startup("en-US", "C:/Program Files/obs-studio/data/obs-studio/locale", nullptr)) {
		std::fprintf(stderr, "obs_startup failed\n");
		return 1;
	}

	obs_video_info ovi = {};
	ovi.graphics_module = "libobs-d3d11";
	ovi.fps_num = 30;
	ovi.fps_den = 1;
	ovi.base_width = 640;
	ovi.base_height = 360;
	ovi.output_width = 640;
	ovi.output_height = 360;
	ovi.output_format = VIDEO_FORMAT_BGRA;
	ovi.adapter = 0;
	ovi.gpu_conversion = true;
	ovi.colorspace = VIDEO_CS_SRGB;
	ovi.range = VIDEO_RANGE_FULL;
	ovi.scale_type = OBS_SCALE_BICUBIC;
	if (obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS) {
		std::fprintf(stderr, "obs_reset_video failed\n");
		obs_shutdown();
		return 1;
	}

	obs_audio_info ai = {};
	ai.samples_per_sec = 48000;
	ai.speakers = SPEAKERS_STEREO;
	obs_reset_audio(&ai);

	obs_module_t *module = nullptr;
	int open_rc = obs_open_module(&module, "C:/ProgramData/obs-studio/plugins/obs-shadertoy/obs-shadertoy.dll",
				      "C:/ProgramData/obs-studio/plugins/obs-shadertoy/data");
	if (open_rc != MODULE_SUCCESS || !obs_init_module(module)) {
		std::fprintf(stderr, "failed to load obs-shadertoy module (%d)\n", open_rc);
		obs_shutdown();
		return 1;
	}
	std::printf("loaded module obs-shadertoy\n");

	obs_data_t *settings = obs_data_create();
	obs_data_set_string(settings, "shader_path", first_shader);
	obs_data_set_int(settings, "width", 640);
	obs_data_set_int(settings, "height", 360);
	obs_source_t *source = obs_source_create("shadertoy_source", "Shadertoy", settings, nullptr);
	obs_data_release(settings);
	if (!source) {
		std::fprintf(stderr, "failed to create shadertoy_source\n");
		obs_shutdown();
		return 1;
	}

	obs_set_output_source(0, source);

	video_scale_info conversion = {};
	conversion.format = VIDEO_FORMAT_BGRA;
	conversion.width = 640;
	conversion.height = 360;
	conversion.range = VIDEO_RANGE_FULL;
	conversion.colorspace = VIDEO_CS_SRGB;
	obs_add_raw_video_callback(&conversion, on_frame, nullptr);

	if (!wait_frames(argc > 3 ? 8 : 90, 15000)) {
		std::fprintf(stderr, "timed out waiting for tree frames (%d)\n", g_cap.frames.load());
		obs_shutdown();
		return 1;
	}
	if (!save_png(tree_png)) {
		std::fprintf(stderr, "failed to save %s\n", tree_png);
		obs_shutdown();
		return 1;
	}
	std::printf("saved %s after %d frames\n", tree_png, g_cap.frames.load());

	obs_data_t *hello = obs_data_create();
	obs_data_set_string(hello, "shader_path", "C:/ProgramData/obs-studio/plugins/obs-shadertoy/data/shaders/hello");
	obs_data_set_int(hello, "width", 640);
	obs_data_set_int(hello, "height", 360);
	obs_source_update(source, hello);
	obs_data_release(hello);

	int before = g_cap.frames.load();
	if (!wait_frames(20, 8000)) {
		std::fprintf(stderr, "timed out waiting for hello frames\n");
		obs_shutdown();
		return 1;
	}
	(void)before;
	if (!save_png(hello_png)) {
		std::fprintf(stderr, "failed to save %s\n", hello_png);
		obs_shutdown();
		return 1;
	}
	std::printf("saved %s after reload, frames=%d\n", hello_png, g_cap.frames.load());

	obs_remove_raw_video_callback(on_frame, nullptr);
	obs_set_output_source(0, nullptr);
	obs_source_release(source);
	obs_shutdown();
	return 0;
}
