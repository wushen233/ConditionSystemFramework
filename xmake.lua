if os.getenv("CSF_RELEASE_ROOT") then
    add_cxflags("/d1trimfile:" .. path.translate(os.getenv("CSF_RELEASE_ROOT")) .. "\\", {force = true})
end
set_xmakever("3.0.0")
set_project("ConditionSystemFramework")
set_languages("c++23")
set_warnings("allextra")
set_encodings("utf-8")
add_rules("mode.debug", "mode.releasedbg")
set_policy("package.requires_lock", true)

local project_dir = os.scriptdir()
local fo4_workspace_root = project_dir
local commonlibf4_path = os.getenv("COMMONLIBF4_DIR")
if not commonlibf4_path or not os.isdir(commonlibf4_path) then
    raise("The project CommonLibF4 profile could not be resolved")
end
includes(commonlibf4_path)
local fusion_hud_root = os.getenv("FUSIONHUD_DIR")
if not fusion_hud_root or fusion_hud_root == "" then
    fusion_hud_root = path.join(fo4_workspace_root, "projects", "fusion-hud-fo4")
end
local fusion_hud_include = path.join(path.absolute(fusion_hud_root, project_dir), "include")
if not os.isfile(path.join(fusion_hud_include, "fusionhud", "Provider.h")) then
    raise("Fusion HUD provider headers not found. Set FUSIONHUD_DIR to the Fusion HUD checkout.")
end
local fusion_framework_root = os.getenv("FUSIONFRAMEWORK_DIR")
if not fusion_framework_root or fusion_framework_root == "" then
    fusion_framework_root = path.join(fo4_workspace_root, "projects", "FusionFramework")
end
fusion_framework_root = path.absolute(fusion_framework_root, project_dir)
local fusion_framework_libdir = os.getenv("FUSIONFRAMEWORK_LIBDIR")
if not fusion_framework_libdir or fusion_framework_libdir == "" then
    fusion_framework_libdir = path.join(fusion_framework_root, "build", "windows", "x64", "releasedbg")
end
fusion_framework_libdir = path.absolute(fusion_framework_libdir, project_dir)
if not os.isfile(path.join(fusion_framework_root, "src", "consumer", "Require.cpp")) or
   not os.isfile(path.join(fusion_framework_libdir, "FusionFramework.lib")) then
    raise("Fusion Framework SDK or import library missing; set FUSIONFRAMEWORK_DIR and FUSIONFRAMEWORK_LIBDIR.")
end
add_requires("nlohmann_json v3.12.0")
add_requires("tinyxml2 11.0.0")
add_requires("imgui v1.92.7", { configs = { dx11 = true } })
add_requires("toml11 v4.4.0")
add_requires("microsoft-detours 2023.6.8")
add_requires("minhook v1.3.4")

local plugin_name = "ConditionSystemFramework"
local plugin_version = "2.0.0"
local plugin_version_major, plugin_version_minor, plugin_version_patch = plugin_version:match("^(%d+)%.(%d+)%.(%d+)$")

target(plugin_name)
    set_group("Projects")
    if os.getenv("CSF_RELEASE_ROOT") then
        add_cxxflags("/d1trimfile:" .. path.translate(project_dir) .. "\\", {force = true})
    end
    add_shflags("/PDBALTPATH:ConditionSystemFramework.pdb", {force = true})
    set_version(plugin_version)
    -- 使用基础插件规则，由 main.cpp 手动控制版本声明
    add_rules("commonlibf4.plugin", {
        name = plugin_name,
        author = "h_wushen",
        description = "Native durability and repair framework for Fallout 4",
        version = plugin_version
    })

    if os.getenv("FO4_BUILD_NO_PROJECT_STAGE") == "1" then
        set_values("commonlib.plugin.install", false)
    end

    add_deps("commonlibf4")
    add_packages("nlohmann_json", "tinyxml2", "toml11", "microsoft-detours")
    add_packages("imgui", { links = {} })
    add_packages("minhook")
    on_load(function (target)
        local include_packages = { "nlohmann_json", "tinyxml2", "minhook", "microsoft-detours" }
        for _, name in ipairs(include_packages) do
            local package = target:pkg(name)
            if package then
                target:add("includedirs", path.join(package:installdir(), "include"))
            end
        end
        local imgui = target:pkg("imgui")
        if imgui then
            local include_root = path.join(imgui:installdir(), "include")
            target:add("includedirs", include_root)
            target:add("includedirs", path.join(include_root, "backends"))
        end
    end)
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_files(path.join(fusion_framework_root, "src", "consumer", "Require.cpp"))
    add_files(path.join(fusion_framework_root, "src", "consumer", "Task.cpp"))
    add_includedirs("src", fusion_hud_include, path.join(fusion_framework_root, "ui", "src"), path.join(fusion_framework_root, "include"))
    add_shflags(path.join(fusion_framework_libdir, "FusionFramework.lib"), { force = true })
    add_shflags("/DELAYLOAD:FusionFramework.dll", { force = true })
    add_syslinks("delayimp")
    set_pcxxheader("src/pch.h")
    set_encodings("utf-8")
    add_cxxflags("/utf-8", { force = true, tools = { "msvc", "clang-cl" } })

    add_defines(
        'PLUGIN_NAME="' .. plugin_name .. '"',
        "PLUGIN_VERSION_MAJOR=" .. plugin_version_major,
        "PLUGIN_VERSION_MINOR=" .. plugin_version_minor,
        "PLUGIN_VERSION_PATCH=" .. plugin_version_patch
    )

    on_config(function (target)
        if os.getenv("XSE_FO4_GAME_PATH") then
            target:set("installdir", path.join(os.getenv("XSE_FO4_GAME_PATH"), "Data"))
        end
        target:add("installfiles", target:targetfile(), { prefixdir = "F4SE/Plugins" })
        target:add("installfiles", target:symbolfile(), { prefixdir = "F4SE/Plugins" })
    end)

target("ConditionRegression")
    set_kind("binary")
    set_default(false)
    add_files("tests/ConditionRegression.cpp", "src/WeaponFaultController.cpp")
    add_defines("CSF_FAULT_CONTROLLER_REGRESSION")
    add_includedirs("src")
