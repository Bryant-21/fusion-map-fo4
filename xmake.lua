
includes("lib/commonlibf4")
fusionframework_dir = os.getenv("FUSIONFRAMEWORK_DIR") or "extern/fusion-framework-fo4"
includes(path.join(fusionframework_dir, "xmake.lua"))

set_project("FusionMap")
set_version("4.1.0")
set_languages("c++23")
set_encodings("utf-8")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

add_requires("nlohmann_json")
add_requires("spdlog v1.16.0", { configs = { header_only = false, wchar = true, std_format = true } })
add_requires("zlib")

rule("fsm_world_render")
    on_config(function (target)
        target:data_set("fsm_world_render", function ()
            local framework = path.absolute(os.getenv("FUSIONFRAMEWORK_DIR") or "extern/fusion-framework-fo4", os.projectdir())
            local workspace = path.join(framework, "../..")
            os.execv("cargo", {"build", "--release", "-p", "fsm_world_render", "--manifest-path", path.join(workspace, "Cargo.toml")})
            local built = path.join(os.getenv("CARGO_TARGET_DIR") or path.join(workspace, "target"), "release/fsm_world_render.dll")
            os.cp(built, path.join(os.projectdir(), "assets/fsm_world_render.dll"))
        end)
    end)
    before_build(function (target) target:data("fsm_world_render")() end)
    after_install(function (target)
        target:data("fsm_world_render")()
        os.cp(path.join(os.projectdir(), "assets/fsm_world_render.dll"),
            path.join(target:installdir(), "F4SE/Plugins/FusionMap/fsm_world_render.dll"))
    end)
rule_end()

target("FusionMap")
    add_rules("commonlibf4.plugin", {
        name = "FusionMap",
        author = "B21",
        description = "Standalone full-screen world-map engine (data-driven map packs)"
    })
    set_basename("FusionMap")
    add_rules("fsm_world_render")
    set_installdir("$(projectdir)")
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_rules("utils.bin2c", { extensions = { ".toml" } })
    add_files("FusionMap.toml")
    add_includedirs("src")
    add_includedirs("include")
    fusionframework_use()
    fusionui_use()
    add_packages("nlohmann_json", "spdlog", "zlib")
    add_syslinks("gdi32", "advapi32")
    add_defines("COMMONLIB_RUNTIMECOUNT=3")
    add_shflags("/PDBALTPATH:FusionMap.pdb", { force = true })
    add_shflags("/PDBSTRIPPED:$(builddir)/FusionMap.stripped.pdb", { force = true })
    set_pcxxheader("src/pch.h")
    add_installfiles("FusionMap.toml", { prefixdir = "F4SE/Plugins" })
    add_installfiles("assets/(maps/**)", { prefixdir = "F4SE/Plugins/FusionMap" })
    add_installfiles("assets/translations/FusionMap_*.txt", { prefixdir = "F4SE/Plugins" })

