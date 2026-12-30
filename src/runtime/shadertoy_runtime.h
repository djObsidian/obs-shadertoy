#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct ShadertoyLog {
	void (*fn)(void *user, const char *msg) = nullptr;
	void *user = nullptr;
};

class ShadertoyRuntime {
public:
	ShadertoyRuntime();
	~ShadertoyRuntime();

	ShadertoyRuntime(const ShadertoyRuntime &) = delete;
	ShadertoyRuntime &operator=(const ShadertoyRuntime &) = delete;

	void set_logger(ShadertoyLog log);

	bool init_gl(std::string &error);
	void shutdown();

	bool load_folder(const std::string &folder, int width, int height, std::string &error);
	void unload_shader();

	bool resize(int width, int height, std::string &error);
	bool render(float time_delta, std::string &error);

	bool enable_gpu_share(std::string &error);
	bool gpu_share_ready() const;
	uint32_t gpu_share_handle() const;
	uint32_t gpu_share_generation() const;

	const std::vector<uint8_t> &rgba();
	int width() const;
	int height() const;
	int frame() const;
	const std::string &shader_name() const;
	bool loaded() const;

private:
	struct Impl;
	Impl *impl_;
};
