# Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md
cmake_minimum_required(VERSION 3.20)

if (POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_SOURCE_DIR}/cmake/Modules/")

project(SpaceSync)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The Vulkan validation layer adds extra reporting that also surfaces validation    
# issues originating from external sources (e.g. SteamVR). Defaults on.
option(ENABLE_VULKAN_VALIDATION "Enable Vulkan validation layers" OFF)

set(OpenVR_ROOT ${CMAKE_SOURCE_DIR}/3rdparty/OpenVR)

find_package(OpenVR REQUIRED)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Include rest of the CMake bindings
add_subdirectory(3rdparty)

# QuestLHSync engine and upstream link-check tools.
set(QLHS_ROOT "${CMAKE_SOURCE_DIR}/3rdparty/QuestLHSync")
add_library(questlhsync_engine STATIC
    "${QLHS_ROOT}/src/driver/driver_main.cpp"
    "${QLHS_ROOT}/src/driver/sync.cpp"
    "${QLHS_ROOT}/src/driver/net.cpp"
    "${QLHS_ROOT}/src/driver/gravity.cpp"
    "${QLHS_ROOT}/src/driver/relations.cpp"
)
set_target_properties(questlhsync_engine PROPERTIES CXX_STANDARD 17)
target_compile_definitions(questlhsync_engine PRIVATE QLHS_EMBEDDED)
target_include_directories(questlhsync_engine PRIVATE "${CMAKE_SOURCE_DIR}/include/driver")
target_compile_definitions(questlhsync_engine PUBLIC
    NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(questlhsync_engine PUBLIC
    OpenVR::Driver MinHook ws2_32 iphlpapi shell32 ole32 setupapi hid)

foreach(tool replay nettest)
    add_executable(qlhs_${tool} "${QLHS_ROOT}/src/tools/${tool}.cpp")
    set_target_properties(qlhs_${tool} PROPERTIES CXX_STANDARD 17)
    target_link_libraries(qlhs_${tool} PRIVATE questlhsync_engine)
endforeach()
if(MSVC)
    target_compile_options(qlhs_nettest PRIVATE /utf-8)
endif()

message(STATUS "ENABLE_VULKAN_VALIDATION = ${ENABLE_VULKAN_VALIDATION}")

add_executable(SpaceSync
    "src/overlay/Main.cpp"
    "src/overlay/VulkanRenderer.cpp"
    "src/overlay/ImGuiWindow.cpp"
    "src/overlay/Calibration.cpp"
    "src/overlay/CalibrationSolver.cpp"
    "src/overlay/CalibrationRecording.cpp"
    "src/overlay/Configuration.cpp"
    "src/overlay/ProfileStore.cpp"
    "src/overlay/IPCClient.cpp"
    "src/overlay/UserInterface.cpp"
    "src/overlay/Theme.cpp"
    "src/overlay/TrackingPreview.cpp"
    "src/overlay/Lighthouse.cpp"
    "src/overlay/Localization.cpp"
    "src/overlay/Sound.cpp"
    "src/overlay/EmbeddedFiles.cpp"
)

target_compile_features(SpaceSync PUBLIC cxx_std_20)

target_include_directories(SpaceSync
    PRIVATE
        "${CMAKE_SOURCE_DIR}/include/overlay"
        "${CMAKE_SOURCE_DIR}/include/shared"
)

target_compile_definitions(SpaceSync
    PRIVATE
        _HAS_DEPRECATED_NEGATORS=1
        _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS
)

if (ENABLE_VULKAN_VALIDATION)
    target_compile_definitions(SpaceSync PRIVATE ENABLE_VULKAN_VALIDATION)
endif()

if (MSVC)
    target_compile_options(SpaceSync PRIVATE /bigobj)
endif()

# Windows executable icon
if (WIN32)
    target_sources(SpaceSync PRIVATE "resources/winicon.rc")
endif()


target_link_libraries(SpaceSync
    PRIVATE
        OpenVR::API
        ImGui
        Eigen
        PicoJSON
        winmm
        windowsapp
)

if (WIN32)
    set_target_properties(SpaceSync PROPERTIES WIN32_EXECUTABLE TRUE OUTPUT_NAME SpaceSwitch)
    target_link_options(SpaceSync PRIVATE "/ENTRY:mainCRTStartup")
    target_compile_options(SpaceSync PRIVATE "/utf-8")
endif()

add_library(driver_spacesync SHARED
    "src/driver/QuestLHSyncEmbedded.cpp"
    "src/driver/Main.cpp"
    "src/driver/ServerTrackedDeviceProvider.cpp"
    "src/driver/IPCServer.cpp"
    "src/driver/InterfaceHookInjector.cpp"
    "src/driver/Hooking.cpp"
    "src/driver/Logging.cpp"
    "src/driver/KalmanFilter.cpp"
)

target_compile_features(driver_spacesync PRIVATE cxx_std_20)

target_include_directories(driver_spacesync PRIVATE
    "${QLHS_ROOT}/src/driver"
    "${CMAKE_SOURCE_DIR}/include/driver"
    "${CMAKE_SOURCE_DIR}/include/shared"
)

target_link_libraries(driver_spacesync PRIVATE
    OpenVR::Driver
    MinHook
    questlhsync_engine
)

set_property(TARGET driver_spacesync PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
# Output names follow include/shared/Brand.h; target names stay upstream's to keep merges small.
set_target_properties(driver_spacesync PROPERTIES PREFIX "" OUTPUT_NAME driver_spaceswitch)

add_executable(qlhs_ownership_test tests/AlignmentOwnershipTest.cpp)
target_include_directories(qlhs_ownership_test PRIVATE include/driver)
target_link_libraries(qlhs_ownership_test PRIVATE OpenVR::Driver)

add_executable(qlhs_installation_test tests/QuestLHSyncInstallationTest.cpp)
target_include_directories(qlhs_installation_test PRIVATE include/driver "${QLHS_ROOT}/src/driver")
target_link_libraries(qlhs_installation_test PRIVATE OpenVR::Driver)

add_executable(qlhs_lifetime_test tests/HookLifetimeTest.cpp src/driver/Logging.cpp)
target_include_directories(qlhs_lifetime_test PRIVATE include/driver include/shared)
target_link_libraries(qlhs_lifetime_test PRIVATE MinHook)
add_executable(qlhs_load_fence_test tests/ExternalLoadFenceTest.cpp)
target_include_directories(qlhs_load_fence_test PRIVATE include/driver)

add_library(qlhs_standalone_fixture SHARED tests/StandaloneDllFixture.cpp)
set_target_properties(qlhs_standalone_fixture PROPERTIES PREFIX "" OUTPUT_NAME driver_questlhsync
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-fixtures")
# The same fixture named like upstream SpaceSync's driver: qlhs_dll_watch_test <questlhsync dll> <spacesync dll>
add_library(qlhs_upstream_fixture SHARED tests/StandaloneDllFixture.cpp)
set_target_properties(qlhs_upstream_fixture PROPERTIES PREFIX "" OUTPUT_NAME driver_spacesync
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-fixtures")
add_executable(qlhs_dll_watch_test tests/StandaloneDllWatchTest.cpp)
target_include_directories(qlhs_dll_watch_test PRIVATE include/driver include/shared)
add_dependencies(qlhs_dll_watch_test qlhs_standalone_fixture qlhs_upstream_fixture)

add_executable(qlhs_lockfile_test tests/LockFileLocationTest.cpp)
target_include_directories(qlhs_lockfile_test PRIVATE include/driver include/shared)
target_compile_features(qlhs_lockfile_test PRIVATE cxx_std_20)

add_executable(qlhs_policy_test tests/AlignmentPolicyTest.cpp)
target_include_directories(qlhs_policy_test PRIVATE include/driver include/shared)

add_executable(ipc_handshake_test tests/IPCHandshakeTest.cpp src/overlay/IPCClient.cpp)
target_include_directories(ipc_handshake_test PRIVATE include/overlay include/shared)
target_link_libraries(ipc_handshake_test PRIVATE OpenVR::Driver)

add_executable(qlhs_camera_status_test tests/CameraStatusTest.cpp)
target_include_directories(qlhs_camera_status_test PRIVATE include/overlay)

# Includes the provider's source, to replace its clock and folders.
add_executable(driver_pose_path_test tests/DriverPosePathTest.cpp src/driver/KalmanFilter.cpp)
target_compile_features(driver_pose_path_test PRIVATE cxx_std_20)
target_include_directories(driver_pose_path_test PRIVATE . include/driver include/shared)
target_link_libraries(driver_pose_path_test PRIVATE OpenVR::Driver Eigen)
target_compile_definitions(driver_pose_path_test PRIVATE _HAS_DEPRECATED_NEGATORS=1 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)

# Includes the provider's and the pipe server's source, to run the server on a pipe of its own.
add_executable(driver_ipc_test tests/DriverIPCTest.cpp src/driver/KalmanFilter.cpp)
target_compile_features(driver_ipc_test PRIVATE cxx_std_20)
target_include_directories(driver_ipc_test PRIVATE . include/driver include/shared)
target_link_libraries(driver_ipc_test PRIVATE OpenVR::Driver Eigen)
target_compile_definitions(driver_ipc_test PRIVATE _HAS_DEPRECATED_NEGATORS=1 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)

add_executable(driver_math_test tests/DriverMathTest.cpp src/driver/KalmanFilter.cpp)
target_compile_features(driver_math_test PRIVATE cxx_std_20)
target_include_directories(driver_math_test PRIVATE include/driver include/shared)
target_link_libraries(driver_math_test PRIVATE OpenVR::Driver)

add_executable(calibration_solver_test tests/CalibrationSolverTest.cpp src/overlay/CalibrationSolver.cpp)
target_include_directories(calibration_solver_test PRIVATE include/overlay)
target_link_libraries(calibration_solver_test PRIVATE Eigen)
target_compile_definitions(calibration_solver_test PRIVATE _HAS_DEPRECATED_NEGATORS=1 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)

add_executable(calibration_recording_test tests/CalibrationRecordingTest.cpp src/overlay/CalibrationRecording.cpp)
target_compile_features(calibration_recording_test PRIVATE cxx_std_20)
target_include_directories(calibration_recording_test PRIVATE include/overlay)
target_link_libraries(calibration_recording_test PRIVATE Eigen)
target_compile_definitions(calibration_recording_test PRIVATE _HAS_DEPRECATED_NEGATORS=1 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)

# profile_import_test <tests/profiles>
add_executable(profile_import_test tests/ProfileImportTest.cpp src/overlay/ProfileStore.cpp)
target_compile_features(profile_import_test PRIVATE cxx_std_20)
target_include_directories(profile_import_test PRIVATE include/overlay include/shared)
target_link_libraries(profile_import_test PRIVATE OpenVR::Driver Eigen PicoJSON)
target_compile_definitions(profile_import_test PRIVATE _HAS_DEPRECATED_NEGATORS=1 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)

add_executable(calibration_replay tests/CalibrationReplay.cpp src/overlay/CalibrationRecording.cpp src/overlay/CalibrationSolver.cpp)
target_compile_features(calibration_replay PRIVATE cxx_std_20)
target_include_directories(calibration_replay PRIVATE include/overlay)
target_link_libraries(calibration_replay PRIVATE Eigen)
target_compile_definitions(calibration_replay PRIVATE _HAS_DEPRECATED_NEGATORS=1 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)
