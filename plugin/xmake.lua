-- Build configuration for HeatVisionVR.dll (CommonLibSSE-NG universal SE/AE/VR)
includes("extern/CommonLibSSE-NG")

add_rules("mode.debug", "mode.releasedbg")

add_requires("simpleini")

set_project("HeatVisionVR")
set_version("0.1.0")
set_license("MIT")
set_languages("c++23")
set_warnings("allextra")

target("HeatVisionVR")
    set_symbols("debug")
    add_rules("commonlibsse-ng.plugin", {
        name = "HeatVisionVR",
        author = "GKL07",
        description = "Skyrim VR Heat Vision with Dismembering Framework slicing"
    })

    add_packages("simpleini")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_includedirs("include", "src")
    add_headerfiles("include/**.h", "src/**.h")
    add_files("src/**.cpp")
    set_pcxxheader("include/PCH.h")

    if is_mode("releasedbg") then
        set_optimize("fastest")
        add_cxxflags("/Zo", "/Oy-", { force = true })
        add_ldflags("/DEBUG:FULL", "/OPT:REF", "/OPT:ICF", { force = true })
    end
target_end()
