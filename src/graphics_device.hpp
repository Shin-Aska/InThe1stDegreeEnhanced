// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cue {

struct GraphicsDevice {
    std::string id, name;
    bool performance = false;
    std::string prime{}; // Linux PRIME selector, empty on Windows.
    struct Output { int x, y; };
    std::optional<Output> output{}; // A point on a desktop display driven by this adapter.
    bool low_power = false;
};

std::vector<GraphicsDevice> graphics_devices();
bool valid_gpu_id(std::string_view value);

struct GpuChoice {
    int index = 0; // 0 is system default. Hardware choices start at 1.
    bool prompt = false;
    bool missing = false;
};

GpuChoice choose_gpu(std::span<const GraphicsDevice> devices, std::string_view preference);

// Configure the driver before the player's first graphics context. A fresh
// process is needed after a picker, or to change hybrid driver exports on Windows.
// Returns the child's exit code when it handled the launch.
std::optional<int> start_on_gpu(const GraphicsDevice& gpu, bool after_picker, int argc, char** argv,
                                const char* video_override);
std::optional<GraphicsDevice::Output> graphics_output();
bool gpu_mismatch(const GraphicsDevice& gpu, std::string_view renderer);

} // namespace cue
