"""Repository rules for SDKs installed on the machine rather than vendored.

These are deliberately not hermetic: CMake finds the same things the same way
(find_package(Vulkan) reads %VULKAN_SDK%; the rc compiler comes from the Windows SDK).
"""

def _vulkan_sdk_impl(rctx):
    sdk = rctx.os.environ.get("VULKAN_SDK", "")
    if not sdk:
        candidates = sorted(rctx.path("C:/VulkanSDK").readdir()) if rctx.path("C:/VulkanSDK").exists else []
        if candidates:
            sdk = str(candidates[-1])
    if not sdk or not rctx.path(sdk + "/Include/vulkan/vulkan.h").exists:
        fail("Vulkan SDK not found. Set VULKAN_SDK or install it: winget install KhronosGroup.VulkanSDK")
    rctx.symlink(sdk + "/Include", "Include")
    rctx.symlink(sdk + "/Lib/vulkan-1.lib", "vulkan-1.lib")
    rctx.file("BUILD.bazel", """\
load("@rules_cc//cc:defs.bzl", "cc_import", "cc_library")

package(default_visibility = ["//visibility:public"])

cc_import(
    name = "vulkan_lib",
    interface_library = "vulkan-1.lib",
    system_provided = True,
)

cc_library(
    name = "vulkan",
    hdrs = glob(["Include/vulkan/**", "Include/vk_video/**"]),
    includes = ["Include"],
    deps = [":vulkan_lib"],
)
""")

vulkan_sdk = repository_rule(
    implementation = _vulkan_sdk_impl,
    environ = ["VULKAN_SDK"],
    local = True,
)

def _windows_sdk_impl(rctx):
    root = rctx.path("C:/Program Files (x86)/Windows Kits/10/bin")
    rc = None
    if root.exists:
        for ver in sorted([d.basename for d in root.readdir() if d.basename.startswith("10.")], reverse = True):
            candidate = root.get_child(ver).get_child("x64").get_child("rc.exe")
            if candidate.exists:
                rc = candidate
                break
    if not rc:
        fail("rc.exe not found under %s; install a Windows 10/11 SDK with Visual Studio." % root)
    rctx.symlink(rc, "rc.exe")
    # rc.exe loads rcdll.dll from its own directory.
    rctx.symlink(rc.dirname.get_child("rcdll.dll"), "rcdll.dll")
    rctx.file("BUILD.bazel", """\
package(default_visibility = ["//visibility:public"])

filegroup(
    name = "rc",
    srcs = ["rc.exe"],
    data = ["rcdll.dll"],
)
""")

windows_sdk = repository_rule(
    implementation = _windows_sdk_impl,
    local = True,
)
