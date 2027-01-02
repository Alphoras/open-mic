// ViceHook discovers plugins beside ViceHook.dll. The bundled pose plugin
// locates its clips two levels up from its own file, in scripts/vi_emotes.
// Forward its VISE entry points so it stays in the original plugins folder.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vise.h>
#include <filesystem>
#include <bit>

namespace {
HMODULE pose;
vise_plugin_shutdown_fn shutdownPose;
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    if (!host || !info) return VISE_ERR_INVALID_ARG;
    if (pose || GetModuleHandleW(L"vi-emotes-pose.asi")) {
        constexpr char message[] = "Open Mic: pose plugin already loaded. Restart the game after a plugin reload.";
        if (host->log) host->log(host->ctx, VISE_LOG_WARN, {message, sizeof(message) - 1});
        return VISE_ERR_ALREADY_REGISTERED;
    }

    HMODULE self{};
    wchar_t path[1024]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&pose), &self)) return VISE_ERR_UNAVAILABLE;
    const auto length = GetModuleFileNameW(self, path, 1024);
    if (!length || length >= 1024) return VISE_ERR_UNAVAILABLE;
    const auto file = std::filesystem::path(path).parent_path() / "plugins" / "vi-emotes-pose.asi";
    pose = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!pose) return VISE_ERR_NOT_FOUND;
    const auto init = std::bit_cast<vise_plugin_entry_fn>(GetProcAddress(pose, "vise_plugin_init"));
    shutdownPose = std::bit_cast<vise_plugin_shutdown_fn>(GetProcAddress(pose, "vise_plugin_shutdown"));
    const auto result = init && shutdownPose ? init(host, info) : VISE_ERR_ABI_MISMATCH;
    if (result != VISE_OK) {
        FreeLibrary(pose);
        pose = nullptr;
        shutdownPose = nullptr;
    }
    return result;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (!pose) return;
    shutdownPose(host);
    // ViceHook drops the wrapper's hooks *after* this callback. A game thread
    // can still be in the pose DLL. Keep this one reference until process exit.
    // The duplicate check in init also prevents re-entering a stopped plugin.
    pose = nullptr;
    shutdownPose = nullptr;
}
