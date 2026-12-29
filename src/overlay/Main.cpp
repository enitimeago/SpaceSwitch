// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#ifdef _WIN32
#include <Windows.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <direct.h>
#ifdef _WIN32
#include <TlHelp32.h>
#endif

#include <string>
#include <thread>
#include <chrono>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <functional>
#include <filesystem>
#include <optional>

#include <picojson.h>

#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_vulkan.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_vulkan.h>

#include <openvr.h>

#include "VulkanRenderer.h"
#include "VulkanUtils.h"

#include "ImGuiWindow.h"

#include "VrOverlay.h"
#include "VrUtils.h"

#include "imgui_impl_openvr.h"

#include "Calibration.h"
#include "IPCClient.h"
#include "Configuration.h"
#include "UserInterface.h"
#include "Theme.h"
#include "Sound.h"
#include "Lighthouse.h"
#include "RedrawSchedule.h"
#include "UiStats.h"
#include "Brand.h"

static bool g_desktopPreview = false;
static bool g_desktopForced = false;
static bool g_handoverLaunch = false;
static bool g_handoverToVrInstance = false;
static bool g_shutdownScreen = false;
static bool g_exitStandbyDone = false;
static uint64_t g_shutdownStart = 0;
static uint64_t g_shutdownBudgetMs = 0;
static bool g_ticking = true;
static bool g_dashboardActive = false;
static bool g_uiStatsRequested = false; // -uistats
static std::optional<UiStats> g_uiStats;
static RedrawSchedule g_redraw;

static void MarkExiting();

static lighthouse::Power ExitPowerMode()
{
    return CalCtx.dynamicPowerMode == 1 ? lighthouse::Power::Sleep : lighthouse::Power::Standby;
}

static void BeginClose()
{
    if (g_shutdownScreen)
        return;
#ifdef _WIN32
    MarkExiting();
#endif
    size_t stationCount = lighthouse::Stations().size();
    if (!g_desktopForced && !g_handoverToVrInstance && CalCtx.basestationManagement && CalCtx.dynamicBasestationPower && stationCount > 0
        && lighthouse::AutomaticPowerAllowed())
    {
        lighthouse::Note("close requested (X), showing power-down screen");
        g_shutdownScreen = true;
        g_shutdownStart = SDL_GetTicks();
        g_shutdownBudgetMs = (uint64_t)stationCount * 8000 + 5000;
        lighthouse::BeginPowerDownAll(ExitPowerMode());
    }
    else
    {
        lighthouse::Note("close requested (X), shutting down");
        g_ticking = false;
    }
}
#ifdef _WIN32
static HANDLE g_showWindowEvent = NULL;
static HANDLE g_uiStatsEvent = NULL;
static HANDLE g_instanceMutex = NULL;
static HANDLE g_handoverEvent = NULL;
static HANDLE g_desktopMarker = NULL;
static HANDLE g_exitingMarker = NULL;

static bool NamedEventExists(const char* name)
{
    HANDLE h = OpenEventA(SYNCHRONIZE, FALSE, name);
    if (!h)
        return false;
    CloseHandle(h);
    return true;
}

static void SignalNamedEvent(const char* name)
{
    HANDLE h = OpenEventA(EVENT_MODIFY_STATE, FALSE, name);
    if (!h)
        return;
    SetEvent(h);
    CloseHandle(h);
}

static void MarkExiting()
{
    if (!g_exitingMarker)
        g_exitingMarker = CreateEventA(NULL, TRUE, TRUE, BRAND_OBJECT_PREFIX "Exiting");
}

static bool ProcessRunning(const char* exe)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return false;
    PROCESSENTRY32 entry = {};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32First(snap, &entry))
    {
        do
        {
            if (_stricmp(entry.szExeFile, exe) == 0)
            {
                found = true;
                break;
            }
        } while (Process32Next(snap, &entry));
    }
    CloseHandle(snap);
    return found;
}

static bool SteamVRProcessRunning()
{
    return ProcessRunning("vrserver.exe");
}

// For a launch with -uistats while the app runs: has the running instance switch its statistics on or off, and
// returns whether there was one that can. Restarting the app for them would change what they measure, and could
// put the base stations to sleep.
static bool ToggleRunningUiStats()
{
    if (!g_uiStatsRequested || g_handoverLaunch || NamedEventExists(BRAND_OBJECT_PREFIX "Exiting")
        || !NamedEventExists(BRAND_OBJECT_PREFIX "UiStats"))
        return false;
    lighthouse::Note("second launch with -uistats: switching UI statistics on or off in the running instance");
    SignalNamedEvent(BRAND_OBJECT_PREFIX "UiStats");
    return true;
}

static bool AcquireInstance()
{
    HANDLE mutex = CreateMutexA(NULL, FALSE, BRAND_OBJECT_PREFIX "SingleInstance");
    if (!mutex)
        return true;

    DWORD w = WaitForSingleObject(mutex, 0);
    bool owner = w == WAIT_OBJECT_0 || w == WAIT_ABANDONED;
    if (!owner)
    {
        bool desktopRunning = NamedEventExists(BRAND_OBJECT_PREFIX "DesktopInstance");
        bool exiting = NamedEventExists(BRAND_OBJECT_PREFIX "Exiting");
        bool takeOver = (!g_desktopPreview && desktopRunning) || g_handoverLaunch || exiting;
        if (takeOver)
        {
            if (!g_desktopPreview && desktopRunning)
            {
                lighthouse::Note("steamvr instance: asking the desktop instance to hand over");
                SignalNamedEvent(BRAND_OBJECT_PREFIX "Handover");
            }
            for (int i = 0; i < 240 && !owner; i++)
            {
                w = WaitForSingleObject(mutex, 250);
                owner = w == WAIT_OBJECT_0 || w == WAIT_ABANDONED;
                if (!owner && !NamedEventExists(BRAND_OBJECT_PREFIX "DesktopInstance") && !NamedEventExists(BRAND_OBJECT_PREFIX "Exiting"))
                    break;
            }
        }
    }

    if (!owner)
    {
        lighthouse::Note("second launch: another instance is running, bringing it to front");
        SignalNamedEvent(BRAND_OBJECT_PREFIX "ShowWindow");
        CloseHandle(mutex);
        return false;
    }

    g_instanceMutex = mutex;
    g_showWindowEvent = CreateEventA(NULL, FALSE, FALSE, BRAND_OBJECT_PREFIX "ShowWindow");
    g_uiStatsEvent = CreateEventA(NULL, FALSE, FALSE, BRAND_OBJECT_PREFIX "UiStats");
    if (g_desktopPreview)
    {
        g_desktopMarker = CreateEventA(NULL, TRUE, TRUE, BRAND_OBJECT_PREFIX "DesktopInstance");
        g_handoverEvent = CreateEventA(NULL, FALSE, FALSE, BRAND_OBJECT_PREFIX "Handover");
    }
    return true;
}

static void ReleaseInstance()
{
    if (g_instanceMutex)
    {
        ReleaseMutex(g_instanceMutex);
        CloseHandle(g_instanceMutex);
        g_instanceMutex = NULL;
    }
}

static bool AutoLaunchInitialized()
{
    DWORD value = 0, size = sizeof(value);
    return RegGetValueA(HKEY_CURRENT_USER, BRAND_USER_KEY, "AutoLaunchInitialized", RRF_RT_REG_DWORD, NULL, &value, &size) == ERROR_SUCCESS && value == 1;
}

static void MarkAutoLaunchInitialized()
{
    DWORD value = 1;
    RegSetKeyValueA(HKEY_CURRENT_USER, BRAND_USER_KEY, "AutoLaunchInitialized", REG_DWORD, &value, sizeof(value));
}
#endif

static std::string ExeDirectory()
{
#ifdef _WIN32
    char path[1024] = {};
    GetModuleFileNameA(nullptr, path, sizeof(path));
    std::string s(path);
    size_t slash = s.find_last_of("\\/");
    return slash == std::string::npos ? std::string(".") : s.substr(0, slash);
#else
    return ".";
#endif
}

#ifdef _WIN32
extern "C" __declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
extern "C" __declspec(dllexport) unsigned long AmdPowerXpressRequestHighPerformance = 0x00000001;
#endif

using namespace std::chrono_literals;

static VulkanRenderer* g_vulkanRenderer = new VulkanRenderer();
static ImGuiWindow* g_imGuiWindow = new ImGuiWindow();
static VrOverlay* g_overlay = new VrOverlay();

static vr::VROverlayHandle_t g_notifyOverlayHandle = vr::k_ulOverlayHandleInvalid;

static uint64_t g_last_frame_time = SDL_GetTicksNS();
static float g_hmd_refresh_rate = 90.0f;
static bool g_tracking_lost = false;
static uint64_t g_tracking_lost_time = 0;

#define APP_KEY     BRAND_APP_KEY
#define APP_NAME    BRAND_NAME
#define NOTIFY_KEY  BRAND_NOTIFY_KEY

#define WIN_WIDTH   1080
#define WIN_HEIGHT  700

static auto HandleCommandLine(int argc, char** argv) -> void;

static auto UpdateApplicationRefreshRate() -> void
{
    try {
        auto hmd_properties = VrTrackedDeviceProperties::FromDeviceIndex(vr::k_unTrackedDeviceIndex_Hmd);
        hmd_properties.CheckConnection();
        g_hmd_refresh_rate = hmd_properties.GetFloat(vr::Prop_DisplayFrequency_Float);
    }
    catch (std::exception& ex) {
        printf("%s\n\n", ex.what());
    }
}

static auto ActivateMultipleDrivers() -> void
{
    vr::EVRSettingsError settingsError = vr::VRSettingsError_None;
    bool enabled = vr::VRSettings()->GetBool(vr::k_pch_SteamVR_Section, vr::k_pch_SteamVR_ActivateMultipleDrivers_Bool, &settingsError);

    if (settingsError != vr::VRSettingsError_None) {
        std::string err = "Could not read \"" + std::string(vr::k_pch_SteamVR_ActivateMultipleDrivers_Bool) + "\" setting: "
            + vr::VRSettings()->GetSettingsErrorNameFromEnum(settingsError);
        throw std::runtime_error(err);
    }

    if (!enabled) {
        vr::VRSettings()->SetBool(vr::k_pch_SteamVR_Section, vr::k_pch_SteamVR_ActivateMultipleDrivers_Bool, true, &settingsError);
        if (settingsError != vr::VRSettingsError_None) {
            std::string err = "Could not set \"" + std::string(vr::k_pch_SteamVR_ActivateMultipleDrivers_Bool) + "\" setting: "
                + vr::VRSettings()->GetSettingsErrorNameFromEnum(settingsError);
            throw std::runtime_error(err);
        }
        fprintf(stderr, "Enabled \"%s\" setting\n", vr::k_pch_SteamVR_ActivateMultipleDrivers_Bool);
    }
}

static auto CreateNotificationOverlay() -> void
{
    vr::VROverlay()->CreateOverlay(NOTIFY_KEY, BRAND_NAME " Notification", &g_notifyOverlayHandle);

    vr::HmdMatrix34_t m = {
        1.0f, 0.0f, 0.0f,  0.0f,
        0.0f, 1.0f, 0.0f,  0.0f,
        0.0f, 0.0f, 1.0f, -2.0f
    };

    vr::VROverlay()->SetOverlayTransformTrackedDeviceRelative(g_notifyOverlayHandle, vr::k_unTrackedDeviceIndex_Hmd, &m);
}

// The dashboard icon. SteamVR sometimes doesn't answer this call while it is starting up, and the call then
// fails after blocking for a second. So it comes after the rest of the overlay's setup, and failures are
// retried a few times, but not during a calibration, which would lose a second of samples.
static int g_thumbnailTries = 0;
static uint64_t g_thumbnailRetryAt = 0; // SDL_GetTicks() time, 0 when there is nothing to retry

static auto SetThumbnail() -> void
{
    constexpr int maxTries = 5;
    constexpr uint64_t retryMs = 5000;

    ++g_thumbnailTries;
    g_thumbnailRetryAt = 0;
    try {
        g_overlay->SetThumbnail(std::string(SDL_GetBasePath()) + "icon.png");
        if (g_thumbnailTries > 1)
            lighthouse::Note(std::format("overlay thumbnail set on try {}", g_thumbnailTries).c_str());
    }
    catch (std::exception& ex) {
        lighthouse::Note(ex.what());
        if (g_thumbnailTries < maxTries)
            g_thumbnailRetryAt = SDL_GetTicks() + retryMs;
        else
            lighthouse::Note("giving up on the overlay thumbnail");
    }
}

static auto ShowNotification(const char* text) -> vr::VRNotificationId
{
    if (g_notifyOverlayHandle == vr::k_ulOverlayHandleInvalid)
        return 0;

    vr::VRNotificationId id = 0;
    vr::VRNotifications()->CreateNotification(
        g_notifyOverlayHandle, 0, vr::EVRNotificationType_Persistent,
        text, vr::EVRNotificationStyle_None, nullptr, &id
    );

    return id;
}

// 0 if unknown.
static uint64_t ProcessCycles()
{
    ULONG64 cycles = 0;
    return QueryProcessCycleTime(GetCurrentProcess(), &cycles) ? cycles : 0;
}

static void SetUiStats(bool on)
{
    if (g_uiStats)
        if (auto line = g_uiStats->Flush(SDL_GetTicksNS(), ProcessCycles()))
            lighthouse::Note(line->c_str());
    lighthouse::Note(on ? "uistats: on" : "uistats: off");
    if (on)
        g_uiStats.emplace();
    else
        g_uiStats.reset();
}

static void UiStatsLoop()
{
    UiStats::State state;
    if (g_imGuiWindow->Shown())
    {
        state.window = g_imGuiWindow->Minimized() ? UiStats::Window::Minimized
            : SDL_GetWindowFlags(g_imGuiWindow->Window()) & SDL_WINDOW_INPUT_FOCUS ? UiStats::Window::Focused
            : UiStats::Window::Visible;
    }
    if (!g_desktopPreview && vr::VROverlay())
    {
        state.dashboard = !vr::VROverlay()->IsDashboardVisible() ? UiStats::Dashboard::Closed
            : vr::VROverlay()->IsActiveDashboardOverlay(g_overlay->Handle()) ? UiStats::Dashboard::OurTab
            : UiStats::Dashboard::OtherTab;
    }
    if (auto line = g_uiStats->Loop(SDL_GetTicksNS(), ProcessCycles(), state))
        lighthouse::Note(line->c_str());
}

// Whether the dashboard is open on our tab.
static bool DashboardActive()
{
    return !g_desktopPreview && vr::VROverlay() && g_overlay->Handle() != vr::k_ulOverlayHandleInvalid
        && vr::VROverlay()->IsActiveDashboardOverlay(g_overlay->Handle());
}

// SteamVR's overlay events that can change what the UI shows. Others come in without the user doing anything.
static bool IsUserInput(uint32_t eventType)
{
    switch (eventType)
    {
        case vr::VREvent_MouseMove:
        case vr::VREvent_MouseButtonDown:
        case vr::VREvent_MouseButtonUp:
        case vr::VREvent_FocusEnter:
        case vr::VREvent_FocusLeave:
        case vr::VREvent_ScrollDiscrete:
        case vr::VREvent_ScrollSmooth:
        case vr::VREvent_KeyboardCharInput:
        case vr::VREvent_KeyboardClosed_Global:
        case vr::VREvent_OverlayShown:
            return true;
        default:
            return false;
    }
}

static void RenderFrame(RedrawSchedule::Reason reason)
{
    const bool dashboardVisible = DashboardActive();

    g_dashboardActive = dashboardVisible;
    const uint64_t build_start = SDL_GetTicksNS();
    g_imGuiWindow->Draw(dashboardVisible, 0.0f);
    const uint64_t build_ns = SDL_GetTicksNS() - build_start;
    ImDrawData* draw_data = ImGui::GetDrawData();

    const uint64_t render_start = SDL_GetTicksNS();
    g_vulkanRenderer->Render(draw_data);
    if (g_uiStats)
    {
        const uint64_t render_ns = SDL_GetTicksNS() - render_start;
        const uint64_t gpu_wait_ns = (std::min)(render_ns, g_vulkanRenderer->GpuWaitNs());
        g_uiStats->Rendered(reason, build_ns, render_ns - gpu_wait_ns, gpu_wait_ns);
    }

    if (dashboardVisible)
    {
        const uint64_t submit_start = SDL_GetTicksNS();
        const bool accepted = g_vulkanRenderer->SubmitOverlay(g_overlay);
        if (g_uiStats)
            g_uiStats->SentToSteamVR(SDL_GetTicksNS() - submit_start, accepted);
    }

    const bool is_minimized = g_imGuiWindow->Shown() && g_imGuiWindow->Minimized();
    g_imGuiWindow->WindowData()->is_minimized = is_minimized;

    if (g_imGuiWindow->Shown() && !is_minimized) {
        if (g_vulkanRenderer->ShouldRebuildSwapchain()) {
            ImGui_ImplVulkan_SetMinImageCount(g_vulkanRenderer->MinimumConcurrentImageCount());
            g_vulkanRenderer->SetupSwapchain(g_imGuiWindow->WindowData(), g_imGuiWindow->Width(), g_imGuiWindow->Height());
        }
        const uint64_t window_start = SDL_GetTicksNS();
        g_vulkanRenderer->BlitToWindow(g_imGuiWindow->WindowData());
        const bool presented = g_vulkanRenderer->Present(g_imGuiWindow->WindowData());
        if (g_uiStats)
            g_uiStats->CopiedToWindow(SDL_GetTicksNS() - window_start, presented);
    }
}

static bool SDLCALL LiveResizeWatch(void*, SDL_Event* event)
{
    if (!g_ticking || !g_imGuiWindow || !g_imGuiWindow->Window())
        return true;
    if (event->window.windowID != SDL_GetWindowID(g_imGuiWindow->Window()))
        return true;

    if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        ImGui_ImplSDL3_ProcessEvent(event);
        g_imGuiWindow->Resize(g_vulkanRenderer, event->window.data1, event->window.data2);
        RenderFrame(RedrawSchedule::Reason::Window);
    }
    else if (event->type == SDL_EVENT_WINDOW_EXPOSED)
    {
        RenderFrame(RedrawSchedule::Reason::Window);
    }
    return true;
}

int main(int argc, char** argv)
{
    HandleCommandLine(argc, argv);

#ifdef _WIN32
    if (ToggleRunningUiStats()) // before connecting to SteamVR, which this launch has no use for
        return EXIT_SUCCESS;
#endif

    vr::EVRInitError startupVrErr = vr::VRInitError_None;
    if (!g_desktopPreview)
    {
        vr::VR_Init(&startupVrErr, vr::VRApplication_Background);
        if (startupVrErr != vr::VRInitError_None)
        {
            vr::VR_Shutdown();
            g_desktopPreview = true;
        }
    }

#ifdef _WIN32
    if (!AcquireInstance())
    {
        if (!g_desktopPreview)
            vr::VR_Shutdown();
        return EXIT_SUCCESS;
    }
#endif
    if (g_desktopPreview)
    {
        char note[160];
        snprintf(note, sizeof note, "started (desktop mode, SteamVR not available: %s)",
            g_desktopForced ? "forced by -ui" : vr::VR_GetVRInitErrorAsSymbol(startupVrErr));
        lighthouse::Note(note);
    }
    else
        lighthouse::Note(g_handoverLaunch ? "started (SteamVR mode, handover from desktop instance)" : "started (SteamVR mode)");

    if (!g_desktopPreview)
    {
        try {
            ActivateMultipleDrivers();
        }
        catch (std::exception& ex) {
            lighthouse::Note(ex.what());
        }

        UpdateApplicationRefreshRate();

        try {
            if (!OpenVRManifestInstalled(APP_KEY))
            {
                OpenVRManifestInstall(ExeDirectory());
                lighthouse::Note("manifest registered with SteamVR on first run");
            }
        }
        catch (std::exception& ex) {
            lighthouse::Note(ex.what());
        }

#ifdef _WIN32
        if (!AutoLaunchInitialized() && OpenVRManifestInstalled(APP_KEY))
        {
            vr::EVRApplicationError autoErr = vr::VRApplications()->SetApplicationAutoLaunch(APP_KEY, true);
            if (autoErr == vr::VRApplicationError_None)
            {
                MarkAutoLaunchInitialized();
                lighthouse::Note("autolaunch with SteamVR enabled");
            }
            else
                lighthouse::Note(vr::VRApplications()->GetApplicationsErrorNameFromEnum(autoErr));
        }
#endif
    }

    try {
        if (!g_desktopPreview)
        {
            g_overlay->Create(vr::VROverlayType_Dashboard, APP_KEY, APP_NAME);

            g_overlay->SetInputMethod(vr::VROverlayInputMethod_Mouse);
            g_overlay->SetWidth(3.0f);

            g_overlay->EnableFlag(vr::VROverlayFlags_SendVRDiscreteScrollEvents);
            g_overlay->EnableFlag(vr::VROverlayFlags_EnableClickStabilization);

            CreateNotificationOverlay();
            SetThumbnail();
        }
    }
    catch (std::exception& ex) {
        lighthouse::Note(ex.what());
    }

    sound::Init();
    lighthouse::Init();
    std::atexit([] { lighthouse::Shutdown(); sound::Shutdown(); });
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
#ifdef _WIN32
        MessageBoxA(NULL, SDL_GetError(), APP_NAME, MB_OK);
#else
        printf("%s\n\n", SDL_GetError());
#endif
        return EXIT_FAILURE;
    }

    g_skipOpenVRVulkanExtensions = g_desktopPreview;
    try {
        g_vulkanRenderer->Initialize();
        g_imGuiWindow->Initialize(g_vulkanRenderer, g_overlay, APP_NAME, WIN_WIDTH, WIN_HEIGHT);
        g_imGuiWindow->Show();
        SDL_AddEventWatch(&LiveResizeWatch, nullptr);
    } catch (std::exception& ex) {
#ifdef _WIN32
        MessageBoxA(NULL, ex.what(), APP_NAME, MB_OK);
#else
        printf("%s\n\n", ex.what());
#endif
        return EXIT_FAILURE;
    }

    if (!g_desktopPreview)
    {
        InitCalibrator();
        // A driver that answered but doesn't match is logged with its reason by UserInterface::BuildStatus.
        if (!DriverConnected() && DriverClient().LastMismatch() == IPCClient::Mismatch::None)
            lighthouse::Note("driver not reachable at startup, will keep retrying");
    }
    try {
        LoadProfile(CalCtx);
    }
    catch (std::exception& ex) {
        lighthouse::Note(ex.what());
    }

    lighthouse::SetManaged(CalCtx.basestationManagement);
    if (!g_desktopForced && CalCtx.basestationManagement && CalCtx.dynamicBasestationPower)
        lighthouse::SetAutoWake(true); // Each wake is checked against lighthouse::AutomaticPowerAllowed().
    lighthouse::EnsureScanning();

    if (g_uiStatsRequested)
        SetUiStats(true);

    SDL_Event event = {};
    vr::VREvent_t vr_event = {};
    vr::VREvent_t sys_event = {};

    while (g_ticking)
    {
        if (g_uiStats)
            UiStatsLoop();
        const uint64_t passStart = SDL_GetTicksNS(); // after UiStatsLoop, so writing the log line isn't counted

        while (SDL_PollEvent(&event))
        {
            g_redraw.Input(SDL_GetTicksNS());
            const bool desktopMouseEvent = event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN
                || event.type == SDL_EVENT_MOUSE_BUTTON_UP || event.type == SDL_EVENT_MOUSE_WHEEL;
            if (!(g_dashboardActive && desktopMouseEvent))
                ImGui_ImplSDL3_ProcessEvent(&event);

            if (event.type == SDL_EVENT_WINDOW_MINIMIZED && event.window.windowID == SDL_GetWindowID(g_imGuiWindow->Window()))
                g_imGuiWindow->SetMinimizedFromEvent(true);
            if (event.type == SDL_EVENT_WINDOW_RESTORED && event.window.windowID == SDL_GetWindowID(g_imGuiWindow->Window()))
                g_imGuiWindow->SetMinimizedFromEvent(false);
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(g_imGuiWindow->Window()))
                BeginClose();
            if (event.type == SDL_EVENT_QUIT)
                BeginClose();
        }

#ifdef _WIN32
        if (g_showWindowEvent && WaitForSingleObject(g_showWindowEvent, 0) == WAIT_OBJECT_0 && !g_shutdownScreen)
            g_imGuiWindow->ShowAndFocus();
        if (g_uiStatsEvent && WaitForSingleObject(g_uiStatsEvent, 0) == WAIT_OBJECT_0)
            SetUiStats(!g_uiStats);
        if (g_handoverEvent && WaitForSingleObject(g_handoverEvent, 0) == WAIT_OBJECT_0 && !g_shutdownScreen)
        {
            lighthouse::Note("handover requested by the SteamVR instance, closing desktop instance");
            MarkExiting();
            g_handoverToVrInstance = true;
            g_ticking = false;
        }
#endif

        g_imGuiWindow->SetClosing(g_shutdownScreen);
        if (g_shutdownScreen)
        {
            if (lighthouse::Idle())
            {
                lighthouse::Note("exit: standby screen finished, closing");
                g_exitStandbyDone = true;
                g_ticking = false;
            }
            else if (SDL_GetTicks() - g_shutdownStart > g_shutdownBudgetMs)
            {
                lighthouse::Note("exit: standby screen timed out, closing anyway");
                g_ticking = false;
            }
        }

#ifdef _WIN32
        if (g_ticking && g_desktopPreview && !g_desktopForced && !g_shutdownScreen)
        {
            static uint64_t lastVrProbe = 0;
            uint64_t nowMs = SDL_GetTicks();
            if (nowMs - lastVrProbe > 5000)
            {
                lastVrProbe = nowMs;
                bool ready = false;
                if (SteamVRProcessRunning())
                {
                    vr::EVRInitError probeErr = vr::VRInitError_None;
                    vr::VR_Init(&probeErr, vr::VRApplication_Background);
                    vr::VR_Shutdown();
                    ready = probeErr == vr::VRInitError_None;
                }
                if (ready)
                {
                    char exe[MAX_PATH] = {};
                    GetModuleFileNameA(nullptr, exe, MAX_PATH);
                    std::string dir = ExeDirectory();
                    char cmd[MAX_PATH + 32];
                    snprintf(cmd, sizeof cmd, "\"%s\" -handover%s", exe, g_uiStats ? " -uistats" : "");
                    MarkExiting();
                    STARTUPINFOA si = { sizeof(si) };
                    PROCESS_INFORMATION pi = {};
                    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, dir.c_str(), &si, &pi))
                    {
                        CloseHandle(pi.hProcess);
                        CloseHandle(pi.hThread);
                        lighthouse::Note("steamvr detected, handing over to a full-mode instance");
                        g_handoverToVrInstance = true;
                        g_ticking = false;
                    }
                    else
                        lighthouse::Note("steamvr detected, but relaunch failed; staying in desktop mode");
                }
            }
        }
#endif

        while (!g_desktopPreview && vr::VRSystem() && vr::VRSystem()->PollNextEvent(&sys_event, sizeof(sys_event)))
        {
            if (sys_event.eventType == vr::VREvent_Quit)
            {
                lighthouse::Note("steamvr is shutting down");
                vr::VRSystem()->AcknowledgeQuit_Exiting();
                ImGui_ImplOpenVR_Detach();
                vr::VR_Shutdown();
                g_desktopPreview = true;
                g_dashboardActive = false;
                BeginClose();
                break;
            }
        }

        while (!g_desktopPreview && g_overlay->Handle() != vr::k_ulOverlayHandleInvalid && vr::VROverlay()->PollNextOverlayEvent(g_overlay->Handle(), &vr_event, sizeof(vr_event)))
        {
            ImGui_ImplOpenVR_ProcessOverlayEvent(vr_event);
            if (IsUserInput(vr_event.eventType))
                g_redraw.Input(SDL_GetTicksNS());

            static int loggedClicks = 0;
            if (vr_event.eventType == vr::VREvent_MouseButtonDown && loggedClicks < 30)
            {
                loggedClicks++;
                char note[160];
                snprintf(note, sizeof note, "overlay click at (%.0f, %.0f), button %u, ui size %.0fx%.0f",
                    vr_event.data.mouse.x, vr_event.data.mouse.y, vr_event.data.mouse.button,
                    ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
                lighthouse::Note(note);
            }

            switch (vr_event.eventType)
            {
                case vr::VREvent_PropertyChanged:
                {
                    // Some drivers such as lighthouse or vrlink are capable of changing
                    // vr::Prop_DisplayFrequency_Float without restarting SteamVR
                    if (vr_event.data.property.prop == vr::Prop_DisplayFrequency_Float) {
                        UpdateApplicationRefreshRate();
                    }
                    break;
                }
                case vr::VREvent_TrackedDeviceUserInteractionStarted:
                {
                    /*
                    auto activityLevel = vr::VRSystem()->GetTrackedDeviceActivityLevel(CalCtx.targetID);
                    if ((activityLevel == vr::k_EDeviceActivityLevel_UserInteraction || activityLevel == vr::k_EDeviceActivityLevel_UserInteraction_Timeout) && g_tracking_lost) {
                        if (SDL_GetTicks() - g_tracking_lost_time >= (30 * 1000)) {
                            CalCtx.Clear();
                            std::thread([]() {
                                std::this_thread::sleep_for(3000ms);
                                CalCtx.notificationId = ShowNotification("Tracking lost - Currently recalibrating, please follow the calibration instructions.\n\nLook left, center, right, center, up, center, down, center - repeated depending on your calibration speed.");
                                StartCalibration();
                            }).detach();
                        }
                        g_tracking_lost = false;
                    }
                    */
                    break;
                }
                case vr::VREvent_TrackedDeviceUserInteractionEnded:
                {
                    /*
                    auto activityLevel = vr::VRSystem()->GetTrackedDeviceActivityLevel(CalCtx.targetID);
                    if (activityLevel == vr::k_EDeviceActivityLevel_Idle && CalCtx.enabled && !g_tracking_lost) {
                        g_tracking_lost = true;
                        g_tracking_lost_time = SDL_GetTicks();
                    }
                    */
                    break;
                }
                case vr::VREvent_Quit:
                {
                    lighthouse::Note("steamvr is shutting down");
                    vr::VRSystem()->AcknowledgeQuit_Exiting();
                    ImGui_ImplOpenVR_Detach();
                    vr::VR_Shutdown();
                    g_desktopPreview = true;
                    g_dashboardActive = false;
                    BeginClose();
                    break;
                }
            }
        }

        if (!g_desktopPreview && g_thumbnailRetryAt != 0 && SDL_GetTicks() >= g_thumbnailRetryAt && CalCtx.state == CalibrationState::None)
            SetThumbnail();

        const double time = static_cast<double>(SDL_GetTicks()) / 1000.0;
        UpdateOpenHouseDetection(time);
        if (!g_desktopPreview)
        {
            const double previousTick = CalCtx.timeLastTick;
            const uint64_t tickStart = SDL_GetTicksNS();
            try {
                CalibrationTick(time);
            }
            catch (std::exception& ex) {
                lighthouse::Note(ex.what());
            }
            if (g_uiStats && CalCtx.timeLastTick != previousTick)
                g_uiStats->CalibrationTicked(tickStart, SDL_GetTicksNS() - tickStart);
        }

        static bool animating = false;
        static uint64_t lastHiddenRun = 0;
        g_dashboardActive = DashboardActive();
        const bool calibrating = CalCtx.state != CalibrationState::None && CalCtx.state != CalibrationState::Editing;
        const RedrawSchedule::Inputs redrawInputs = {
            .windowVisible = g_imGuiWindow->Shown() && !g_imGuiWindow->Minimized(),
            .dashboardVisible = g_dashboardActive,
            .calibrating = calibrating,
            .animating = animating || ImGui::IsAnyMouseDown(),
        };
        const uint64_t passNow = SDL_GetTicksNS();
        const RedrawSchedule::Reason redraw = g_redraw.Next(passNow, redrawInputs);
        const bool drawn = redraw != RedrawSchedule::Reason::None;
        if (drawn)
        {
            RenderFrame(redraw);
            animating = ui::TakeKeepDrawing();
        }
        else if (!redrawInputs.windowVisible && !redrawInputs.dashboardVisible && passNow - lastHiddenRun >= RedrawSchedule::RefreshNs)
        {
            g_imGuiWindow->RunHidden();
            lastHiddenRun = passNow;
        }

        static int loggedUiClicks = 0;
        if (drawn && g_dashboardActive && ImGui::GetIO().MouseClicked[0] && loggedUiClicks < 30)
        {
            loggedUiClicks++;
            char note[128];
            snprintf(note, sizeof note, "ui registered click at (%.0f, %.0f), hovering ui: %d",
                ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y, ImGui::GetIO().WantCaptureMouse ? 1 : 0);
            lighthouse::Note(note);
        }

        if (g_uiStats)
            g_uiStats->PassDone(SDL_GetTicksNS() - passStart);

        // With nothing to draw at the full rate, the loop only has to look for SteamVR's events and keep up
        // CalibrationTick, which outside a calibration mostly works once a second. Windows can stretch the wait to
        // about 31 ms; window events end it early. A calibration keeps the full rate even if nobody sees it, for
        // evenly timed samples.
        if (!calibrating && !RedrawSchedule::FullRate(redraw))
        {
            SDL_WaitEventTimeout(nullptr, 25);
            g_last_frame_time = SDL_GetTicksNS();
            continue;
        }

        const uint64_t target_time_ns = static_cast<uint64_t>(1'000'000'000.0 / g_hmd_refresh_rate);
        uint64_t elapsed_ns = SDL_GetTicksNS() - g_last_frame_time;

        if (elapsed_ns < target_time_ns)
        {
            if (!g_desktopPreview)
                vr::VROverlay()->WaitFrameSync(static_cast<uint32_t>((target_time_ns - elapsed_ns) / 1'000'000));

            elapsed_ns = SDL_GetTicksNS() - g_last_frame_time;
            if (elapsed_ns < target_time_ns)
                SDL_DelayPrecise(target_time_ns - elapsed_ns);
        }

        g_last_frame_time = SDL_GetTicksNS();
    }

    if (g_uiStats)
        SetUiStats(false);

    SaveProfile(CalCtx);

    VkResult vk_result = vkDeviceWaitIdle(g_vulkanRenderer->Device());
    VK_VALIDATE_RESULT(vk_result);

    g_vulkanRenderer->DestroyRenderTarget();
    g_vulkanRenderer->DestroyWindow(g_imGuiWindow->WindowData());
    g_imGuiWindow->Destroy(g_vulkanRenderer);
    g_vulkanRenderer->Destroy();

    ImGui::DestroyContext();

    lighthouse::Note("main loop exited");
#ifdef _WIN32
    MarkExiting();
#endif
    if (!g_exitStandbyDone && !g_desktopForced && !g_handoverToVrInstance && CalCtx.basestationManagement && CalCtx.dynamicBasestationPower
        && lighthouse::AutomaticPowerAllowed())
        lighthouse::PowerDownAllAndWait(ExitPowerMode(), 8000);
    lighthouse::Note("teardown");
    lighthouse::Shutdown();
    sound::Shutdown();
    SDL_Quit();
    if (!g_desktopPreview)
        vr::VR_Shutdown();
#ifdef _WIN32
    ReleaseInstance();
#endif

    return 0;
}

static std::string SteamVRConfigDir()
{
    const char* localAppData = getenv("LOCALAPPDATA");
    if (!localAppData)
        return {};
    std::ifstream in(std::string(localAppData) + "\\openvr\\openvrpaths.vrpath");
    if (!in)
        return {};
    std::stringstream buf;
    buf << in.rdbuf();
    picojson::value root;
    if (!picojson::parse(root, buf.str()).empty() || !root.is<picojson::object>())
        return {};
    const auto& obj = root.get<picojson::object>();
    auto it = obj.find("config");
    if (it == obj.end() || !it->second.is<picojson::array>() || it->second.get<picojson::array>().empty())
        return {};
    const auto& first = it->second.get<picojson::array>()[0];
    return first.is<std::string>() ? first.get<std::string>() : std::string();
}

static bool EditJsonFile(const std::string& path, const std::function<void(picojson::object&)>& edit)
{
    picojson::value root = picojson::value(picojson::object());
    {
        std::ifstream in(path);
        if (in)
        {
            std::stringstream buf;
            buf << in.rdbuf();
            std::string text = buf.str();
            if (!text.empty())
            {
                picojson::value parsed;
                if (!picojson::parse(parsed, text).empty() || !parsed.is<picojson::object>())
                    return false;
                root = parsed;
            }
        }
    }
    edit(root.get<picojson::object>());
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << root.serialize(true);
    return (bool)out;
}

// Same file, or the same path once made absolute and normalised (compared case-insensitively), so a
// path still matches while its file is missing.
static bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    std::error_code ec;
    if (std::filesystem::equivalent(a, b, ec))
        return true;
    auto normal = [](const std::filesystem::path& p) {
        std::error_code e;
        auto full = std::filesystem::absolute(p, e);
        return (e ? p : full).lexically_normal().make_preferred().wstring();
    };
    return _wcsicmp(normal(a).c_str(), normal(b).c_str()) == 0;
}

// Whether a manifest_paths entry in appconfig.json is SpaceSwitch's: this install's manifest (even while
// its file is missing), or a readable manifest that declares our app key, such as one left by an install
// in another folder. Nothing else is ours to remove, upstream SpaceSync's entry included; an unreadable
// entry elsewhere (a missing file, an unplugged drive) is left alone.
static bool IsOwnManifest(const std::string& entry, const std::string& ours)
{
    const std::filesystem::path path(reinterpret_cast<const char8_t*>(entry.c_str())); // appconfig.json is UTF-8
    if (SamePath(path, std::filesystem::path(ours)))
        return true;

    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::stringstream buf;
    buf << in.rdbuf();
    picojson::value root;
    if (!picojson::parse(root, buf.str()).empty() || !root.is<picojson::object>())
        return false;
    const auto& obj = root.get<picojson::object>();
    auto apps = obj.find("applications");
    if (apps == obj.end() || !apps->second.is<picojson::array>())
        return false;
    for (const auto& app : apps->second.get<picojson::array>())
    {
        if (!app.is<picojson::object>())
            continue;
        const auto& fields = app.get<picojson::object>();
        auto key = fields.find("app_key");
        if (key != fields.end() && key->second.is<std::string>() && _stricmp(key->second.get<std::string>().c_str(), APP_KEY) == 0)
            return true;
    }
    return false;
}

static int WriteManifestRegistration(bool install)
{
    std::string config = SteamVRConfigDir();
    if (config.empty())
    {
        fprintf(stderr, "SteamVR config directory not found\n");
        return -2;
    }

    std::string manifest = ExeDirectory() + "\\manifest.vrmanifest";
    bool ok = EditJsonFile(config + "\\appconfig.json", [&](picojson::object& obj) {
        picojson::array paths;
        auto it = obj.find("manifest_paths");
        if (it != obj.end() && it->second.is<picojson::array>())
            for (const auto& v : it->second.get<picojson::array>())
                if (!v.is<std::string>() || !IsOwnManifest(v.get<std::string>(), manifest))
                    paths.push_back(v);
        if (install)
            paths.push_back(picojson::value(manifest));
        obj["manifest_paths"] = picojson::value(paths);
    });
    if (!ok)
    {
        fprintf(stderr, "Could not update appconfig.json\n");
        return -3;
    }

    if (install)
    {
        std::string dir = config + "\\vrappconfig";
        CreateDirectoryA(dir.c_str(), NULL);
        ok = EditJsonFile(dir + "\\" + APP_KEY + ".vrappconfig", [](picojson::object& obj) {
            obj["autolaunch"] = picojson::value(true);
            if (obj.find("last_launch_time") == obj.end())
                obj["last_launch_time"] = picojson::value(std::string("0"));
        });
        if (!ok)
        {
            fprintf(stderr, "Could not enable autolaunch\n");
            return -4;
        }
    }
    return 0;
}

static int WriteActivateMultipleDrivers()
{
    std::string config = SteamVRConfigDir();
    if (config.empty())
    {
        fprintf(stderr, "SteamVR config directory not found\n");
        return -2;
    }
    bool ok = EditJsonFile(config + "\\steamvr.vrsettings", [](picojson::object& obj) {
        picojson::object section;
        auto it = obj.find("steamvr");
        if (it != obj.end() && it->second.is<picojson::object>())
            section = it->second.get<picojson::object>();
        section["activateMultipleDrivers"] = picojson::value(true);
        obj["steamvr"] = picojson::value(section);
    });
    if (!ok)
    {
        fprintf(stderr, "Could not update steamvr.vrsettings\n");
        return -3;
    }
    return 0;
}

// Diagnostic: whether automatic base station power commands would be sent right now, and if not why.
// Exit code 0 allowed, 1 SpaceSync's overlay runs, 2 SpaceSync's driver is loaded, 3 unknown (blocked).
// Needs no Bluetooth, so the detection can be checked on a PC without an adapter.
static int CheckPowerGuardCommand()
{
    // A GUI-subsystem exe has no console: write to the caller's, unless output is redirected.
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if ((out == NULL || out == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS))
    {
        FILE* ignored = nullptr;
        freopen_s(&ignored, "CONOUT$", "w", stdout);
        printf("\n");
    }

    auto r = lighthouse::CheckPowerGuard();
    printf("vrserver.exe processes found: %d\n", r.vrservers);
    int code = 3;
    switch (r.guard)
    {
    case lighthouse::PowerGuard::Allowed:
        printf("allowed: no SpaceSync overlay running and no SpaceSync driver loaded in vrserver\n");
        code = 0;
        break;
    case lighthouse::PowerGuard::UpstreamOverlay:
        printf("blocked: SpaceSync's overlay (" UPSTREAM_OVERLAY_EXE ") is running\n");
        code = 1;
        break;
    case lighthouse::PowerGuard::UpstreamDriver:
        printf("blocked: SpaceSync's driver (" UPSTREAM_DRIVER_DLL ") is loaded in vrserver\n");
        code = 2;
        break;
    case lighthouse::PowerGuard::Unknown:
        printf("blocked: could not tell (%s failed, error %lu)\n", r.step, r.error);
        break;
    }
    fflush(stdout);
    return code;
}

// For the installer, which can only unregister the standalone QuestLHSync installer's standard
// driver directory: 0 when SteamVR has that directory registered, 1 when it does not, negative
// when the registration cannot be read (the installer then asks anyway). Leftover files of an
// unregistered driver do not count.
static int CheckStandaloneQuestLHSyncRegistered()
{
    const wchar_t* localAppData = _wgetenv(L"LOCALAPPDATA");
    if (!localAppData || !*localAppData)
        return -2;
    std::filesystem::path base(localAppData);
    std::filesystem::path standard = base / L"QuestLHSync" / L"questlhsync";

    // Located the way OpenVR (and so vrpathreg) does: a nonempty VR_PATHREG_OVERRIDE is the file itself.
    const wchar_t* overridePath = _wgetenv(L"VR_PATHREG_OVERRIDE");
    std::filesystem::path registry = overridePath && *overridePath
        ? std::filesystem::path(overridePath)
        : base / L"openvr" / L"openvrpaths.vrpath";
    std::ifstream in(registry, std::ios::binary);
    if (!in)
        return -3;
    std::stringstream buf;
    buf << in.rdbuf();
    picojson::value root;
    if (!picojson::parse(root, buf.str()).empty() || !root.is<picojson::object>())
        return -4;
    const auto& obj = root.get<picojson::object>();
    auto it = obj.find("external_drivers");
    if (it == obj.end() || it->second.is<picojson::null>())
        return 1;
    if (!it->second.is<picojson::array>())
        return -4;

    auto normalised = [](const std::filesystem::path& p) {
        std::wstring s = p.lexically_normal().wstring();
        while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/'))
            s.pop_back();
        std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
        return s;
    };
    const std::wstring wanted = normalised(standard);
    for (const auto& entry : it->second.get<picojson::array>())
    {
        if (!entry.is<std::string>())
            continue;
        std::filesystem::path registered = std::filesystem::u8path(entry.get<std::string>());
        std::error_code ec;
        if (normalised(registered) == wanted || std::filesystem::equivalent(registered, standard, ec))
            return 0;
    }
    return 1;
}

static auto HandleCommandLine(int argc, char** argv) -> void
{
    // -uistats goes with any of the others: log what the main loop costs (UiStats.h).
    std::string arg;
    for (int i = 1; i < argc; ++i)
    {
        if (std::string(argv[i]) == "-uistats")
            g_uiStatsRequested = true;
        else if (arg.empty())
            arg = argv[i];
    }
    if (arg.empty())
        return;

    if (arg == "-ui")
    {
        g_desktopPreview = true;
        g_desktopForced = true;
        return;
    }

    if (arg == "-handover")
    {
        g_handoverLaunch = true;
        return;
    }

    char cwd[1024] = { 0 };
    _getcwd(cwd, sizeof(cwd));

    if (arg == "-openvrpath")
    {
        char runtimePath[1024] = { 0 };
        unsigned int pathLen = 0;
        if (vr::VR_GetRuntimePath(runtimePath, sizeof(runtimePath), &pathLen) && runtimePath[0])
        {
            printf("%s", runtimePath);
            fflush(stdout);
            exit(0);
        }
        fprintf(stderr, "SteamVR runtime path not found\n");
        exit(-2);
    }
    else if (arg == "-installmanifest")
    {
        exit(WriteManifestRegistration(true));
    }
    else if (arg == "-removemanifest")
    {
        exit(WriteManifestRegistration(false));
    }
    else if (arg == "-activatemultipledrivers")
    {
        exit(WriteActivateMultipleDrivers());
    }
    else if (arg == "-standaloneregistered")
    {
        exit(CheckStandaloneQuestLHSyncRegistered());
    }
    else if (arg == "-checkpowerguard")
    {
        exit(CheckPowerGuardCommand());
    }
}
