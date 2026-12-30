#include "../src/runtime/shadertoy_runtime.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../src/third_party/stb_image_write.h"

#include <cstdio>
#include <cstdlib>
#include <string>

static void log_msg(void *, const char *msg)
{
	std::printf("%s\n", msg);
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		std::fprintf(stderr, "usage: shadertoy-preview <shader-folder> <out.png> [width] [height] [frames]\n");
		return 2;
	}

	const char *folder = argv[1];
	const char *out = argv[2];
	int width = argc > 3 ? std::atoi(argv[3]) : 640;
	int height = argc > 4 ? std::atoi(argv[4]) : 360;
	int frames = argc > 5 ? std::atoi(argv[5]) : 8;

	ShadertoyRuntime runtime;
	runtime.set_logger({log_msg, nullptr});

	std::string error;
	if (!runtime.load_folder(folder, width, height, error)) {
		std::fprintf(stderr, "load failed: %s\n", error.c_str());
		return 1;
	}

	for (int i = 0; i < frames; ++i) {
		if (!runtime.render(1.f / 60.f, error)) {
			std::fprintf(stderr, "render failed at frame %d: %s\n", i, error.c_str());
			return 1;
		}
	}

	const auto &rgba = runtime.rgba();
	if (rgba.empty() || !stbi_write_png(out, width, height, 4, rgba.data(), width * 4)) {
		std::fprintf(stderr, "failed to write %s\n", out);
		return 1;
	}

	std::printf("wrote %s (%dx%d, %d frames, shader '%s')\n", out, width, height, frames,
		    runtime.shader_name().c_str());
	return 0;
}
