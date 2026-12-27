// SPDX-License-Identifier: GPL-3.0-only
#include "graphics_device.hpp"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#elif defined(__linux__)
#include <unistd.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#endif
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <stdexcept>

namespace cue {

bool valid_gpu_id(std::string_view value)
{
    if (value == "auto") return true;
    return value.size() > 4 && value.size() <= 100 && value.starts_with("gpu-") &&
        value.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") == std::string_view::npos;
}

GpuChoice choose_gpu(std::span<const GraphicsDevice> devices, std::string_view preference)
{
    if (preference == "auto") return {};
    int recommended = 0;
    for (int i = 0; i < int(devices.size()); ++i) {
        if (devices[i].id == preference) return {i+1};
        if (!recommended && devices[i].performance) recommended = i+1;
    }
    const bool missing = !preference.empty();
    // Never choose a different adapter just because its enumeration index changed.
    if (missing) return {0, true, true};
    if (devices.size() < 2) return {};
    return {recommended, true};
}

namespace {
std::optional<GraphicsDevice::Output> selected_output;

std::string normalized(std::string_view text)
{
    std::string result;
    for (unsigned char c : text)
        if (c < 128 && std::isalnum(c)) result += char(std::tolower(c));
    return result;
}

#ifdef _WIN32
using Microsoft::WRL::ComPtr;

std::vector<GraphicsDevice> windows_devices()
{
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) return {};
    ComPtr<IDXGIFactory6> ranked;
    factory.As(&ranked);
    ComPtr<IDXGIAdapter1> efficient;
    DXGI_ADAPTER_DESC1 low{};
    const bool have_low = ranked && SUCCEEDED(ranked->EnumAdapterByGpuPreference(
        0, DXGI_GPU_PREFERENCE_MINIMUM_POWER, IID_PPV_ARGS(efficient.GetAddressOf()))) &&
        SUCCEEDED(efficient->GetDesc1(&low));
    std::vector<GraphicsDevice> list;
    for (UINT n = 0;; ++n) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT result = ranked
            ? ranked->EnumAdapterByGpuPreference(n, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                 IID_PPV_ARGS(adapter.GetAddressOf()))
            : factory->EnumAdapters1(n, adapter.GetAddressOf());
        if (FAILED(result)) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) ||
            (desc.Flags & (DXGI_ADAPTER_FLAG_SOFTWARE | DXGI_ADAPTER_FLAG_REMOTE))) continue;
        char name[512]{};
        if (!WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr)) continue;
        // A DXGI LUID can change after reboot. Use the board identity, and
        // collapse identical boards as the hybrid hint cannot distinguish them.
        const auto id = "gpu-" + std::to_string(desc.VendorId) + "-" + std::to_string(desc.DeviceId)
                      + "-" + std::to_string(desc.SubSysId);
        if (std::ranges::any_of(list, [&](const auto& device) { return device.id == id; })) continue;
        GraphicsDevice gpu{id, name, ranked ? list.empty() : desc.DedicatedVideoMemory > 0};
        gpu.low_power = have_low && desc.AdapterLuid.HighPart == low.AdapterLuid.HighPart &&
                        desc.AdapterLuid.LowPart == low.AdapterLuid.LowPart && !gpu.performance;
        for (UINT out = 0;; ++out) {
            ComPtr<IDXGIOutput> display;
            if (FAILED(adapter->EnumOutputs(out, display.GetAddressOf()))) break;
            DXGI_OUTPUT_DESC info{};
            if (SUCCEEDED(display->GetDesc(&info)) && info.AttachedToDesktop) {
                const auto& r = info.DesktopCoordinates;
                gpu.output = GraphicsDevice::Output{int((r.left+r.right)/2), int((r.top+r.bottom)/2)};
                break;
            }
        }
        list.push_back(gpu);
    }
    return list;
}
#elif defined(__linux__)
namespace fs = std::filesystem;

// Accept only the selectors understood by our GL backend. Never execute
// shell code or replay arbitrary environment assignments from a profile.
void add_prime(std::vector<GraphicsDevice>& devices, std::string name, std::string prime, bool discrete,
               bool integrated)
{
    if (name.empty() || (prime != "nvidia" && !prime.starts_with("pci-"))) return;
    if (prime.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos) return;
    const auto left = name.rfind('['), right = name.rfind(']');
    if (left != std::string::npos && right != std::string::npos && right > left+1) {
        const auto vendor = name.substr(0, name.find(' '));
        name = name.substr(left+1, right-left-1);
        if (!name.starts_with(vendor)) name = vendor + " " + name;
    }
    std::erase_if(name, [](unsigned char ch) { return ch < 32 || ch >= 127; });
    const auto id = "gpu-" + prime + "-" + normalized(name).substr(0, 60);
    if (!valid_gpu_id(id) || std::ranges::any_of(devices, [&](const auto& d) { return d.prime == prime; })) return;
    devices.push_back({id, name, discrete, prime, {}, integrated});
}

std::vector<GraphicsDevice> switcheroo_devices()
{
    if (access("/usr/bin/switcherooctl", X_OK)) return {};
    const char* args[]{"/usr/bin/env", "LC_ALL=C", "PYTHONDONTWRITEBYTECODE=1",
                       "/usr/bin/switcherooctl", "list", nullptr};
    std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> process(
        SDL_CreateProcess(args, true), SDL_DestroyProcess);
    if (!process) return {};
    // A missing system bus must not block startup.
    const auto until = SDL_GetTicks() + 1200;
    int status = -1;
    while (!SDL_WaitProcess(process.get(), false, &status)) {
        if (SDL_GetTicks() >= until) {
            SDL_KillProcess(process.get(), true);
            return {};
        }
        SDL_Delay(5);
    }
    if (status != 0) return {};
    std::unique_ptr<void, decltype(&SDL_free)> output(SDL_ReadProcess(process.get(), nullptr, nullptr), SDL_free);
    if (!output) return {};
    std::istringstream lines(static_cast<const char*>(output.get()));
    std::vector<GraphicsDevice> devices;
    std::string line, name, prime;
    bool discrete = false, integrated = false;
    while (std::getline(lines, line)) {
        std::istringstream fields(line);
        std::string label, value;
        fields >> label;
        if (label == "Device:") {
            add_prime(devices, name, prime, discrete, integrated);
            name.clear();
            prime.clear();
            discrete = integrated = false;
        } else if (label == "Name:") std::getline(fields >> std::ws, name);
        else if (label == "Discrete:") {
            fields >> value;
            discrete = value == "yes";
            integrated = value == "no";
        } else if (label == "Environment:") {
            while (fields >> value) {
                if (value == "__NV_PRIME_RENDER_OFFLOAD=1") prime = "nvidia";
                if (value.starts_with("DRI_PRIME=pci-")) prime = value.substr(10);
            }
        }
    }
    add_prime(devices, name, prime, discrete, integrated);
    return devices;
}

std::string read_one(const fs::path& file)
{
    std::string result;
    std::ifstream(file) >> result;
    return result;
}

// Standalone desktops and minimal distributions may have no switcheroo service.
std::vector<GraphicsDevice> drm_devices()
{
    std::vector<GraphicsDevice> devices;
    std::error_code ec;
    for (fs::directory_iterator it("/sys/class/drm", ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->path().filename().string().starts_with("renderD")) continue;
        const auto root = it->path() / "device";
        auto slot = fs::read_symlink(root, ec).filename().string();
        if (ec || slot.size() != 12 || slot[4] != ':' || slot[7] != ':' || slot[10] != '.') continue;
        auto vendor = read_one(root / "vendor"), model = read_one(root / "device");
        if (vendor.size() != 6 || model.size() != 6) continue;
        const auto driver = fs::read_symlink(root / "driver", ec).filename().string();
        if (ec) continue;
        std::string name = vendor == "0x10de" ? "NVIDIA" : vendor == "0x8086" ? "Intel" :
                           vendor == "0x1002" ? "AMD" : vendor;
        std::ifstream ids("/usr/share/hwdata/pci.ids");
        if (!ids) ids.open("/usr/share/misc/pci.ids");
        bool active = false;
        std::string line, product = model;
        while (std::getline(ids, line)) {
            if (line.empty() || line[0] == '#') continue;
            if (line[0] != '\t') {
                if (active) break;
                active = line.starts_with(vendor.substr(2) + "  ");
            } else if (active && line.starts_with("\t" + model.substr(2) + "  ")) {
                product = line.substr(7);
                break;
            }
        }
        for (auto& ch : slot) if (ch == ':' || ch == '.') ch = '_';
        add_prime(devices, name + " " + product, driver == "nvidia" ? "nvidia" : "pci-" + slot,
                  driver == "nvidia" || (driver != "i915" && read_one(root / "boot_vga") == "0"),
                  driver == "i915" && read_one(root / "boot_vga") == "1");
    }
    return devices;
}
#endif
} // namespace

std::vector<GraphicsDevice> graphics_devices()
{
#ifdef _WIN32
    return windows_devices();
#elif defined(__linux__)
    auto devices = switcheroo_devices();
    if (devices.size() < 2) {
        auto drm = drm_devices();
        if (drm.size() > devices.size()) return drm;
    }
    return devices;
#else
    return {};
#endif
}

bool gpu_mismatch(const GraphicsDevice& gpu, std::string_view renderer)
{
    if (renderer.empty()) return false;
    const auto active = normalized(renderer);
    const auto name = normalized(gpu.name);
    if (active.find("llvmpipe") != std::string::npos || active.find("softpipe") != std::string::npos) return true;
    for (std::string_view vendor : {"nvidia", "intel", "amd"}) {
        if (!name.starts_with(vendor)) continue;
        if (active.find(vendor) == std::string::npos &&
            !(vendor == "amd" && active.find("radeon") != std::string::npos)) return true;
    }
    // Driver strings include extra words, e.g. Intel(R), Max-Q or /PCIe/SSE2.
    for (std::string_view series : {"rtx", "gtx", "radeonrx", "uhdgraphics"}) {
        const auto pos = name.find(series);
        if (pos == std::string::npos) continue;
        const auto end = name.find_first_not_of("0123456789", pos + series.size());
        const auto model = name.substr(pos, end-pos);
        if (model.size() > series.size() && active.find(model) == std::string::npos) return true;
    }
    return false;
}

std::optional<GraphicsDevice::Output> graphics_output() { return selected_output; }

std::optional<int> start_on_gpu(const GraphicsDevice& gpu, bool after_picker, int argc, char** argv,
                                const char* video_override)
{
    SDL_Log("Graphics preference: %s (%s)", gpu.name.c_str(), gpu.id.c_str());
    selected_output = gpu.output;
#ifdef _WIN32
    // Optimus and PowerXpress read executable exports at process startup.
    // The ordinary executable leaves the system's low-power path available.
    if (!gpu.performance || GetProcAddress(GetModuleHandleW(nullptr), "NvOptimusEnablement")) return {};
    const auto* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const std::string helper = std::string(base) + "InThe1stDegreeEnhanced-Performance.exe";
    std::vector<const char*> args{helper.c_str()};
    args.insert(args.end(), argv+1, argv+argc);
    args.insert(args.end(), {"--gpu", gpu.id.c_str()});
    if (video_override) args.insert(args.end(), {"--video", video_override});
    args.push_back(nullptr);
    std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> child(SDL_CreateProcess(args.data(), false), SDL_DestroyProcess);
    if (!child) throw std::runtime_error(SDL_GetError());
    int status = 1;
    SDL_WaitProcess(child.get(), true, &status);
    return status;
#elif defined(__linux__)
    // Even a software picker can load a display driver. Start clean once,
    // with an explicit one-session selection to avoid a second prompt.
    if (after_picker) {
        std::vector<char*> args(argv, argv+argc);
        std::string option = "--gpu", id = gpu.id;
        args.insert(args.end(), {option.data(), id.data()});
        std::string video_flag = "--video", video = video_override ? video_override : "";
        if (video_override) args.insert(args.end(), {video_flag.data(), video.data()});
        args.push_back(nullptr);
        execv("/proc/self/exe", args.data());
        throw std::runtime_error("Could not restart with the selected GPU");
    }
    for (const auto* key : {"DRI_PRIME", "__NV_PRIME_RENDER_OFFLOAD", "__GLX_VENDOR_LIBRARY_NAME",
                            "__NV_PRIME_RENDER_OFFLOAD_PROVIDER", "__VK_LAYER_NV_optimus", "VK_LOADER_DRIVERS_SELECT"})
        SDL_unsetenv_unsafe(key);
    if (gpu.prime == "nvidia") {
        SDL_setenv_unsafe("__NV_PRIME_RENDER_OFFLOAD", "1", 1);
        SDL_setenv_unsafe("__GLX_VENDOR_LIBRARY_NAME", "nvidia", 1);
        // Prefer GLX on hybrid desktops, including XWayland. Keep an
        // explicitly configured SDL driver and allow native Wayland fallback.
        if (SDL_getenv("DISPLAY") && !SDL_getenv("SDL_VIDEO_DRIVER"))
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");
    } else {
        SDL_setenv_unsafe("DRI_PRIME", gpu.prime.c_str(), 1);
    }
#endif
    return {};
}

} // namespace cue
