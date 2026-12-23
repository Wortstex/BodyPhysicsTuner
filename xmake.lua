-- Body Physics Tuner - build script (xmake)
-- CommonLibSSE-NG is cloned into lib/commonlibsse-ng by the GitHub workflow.
set_xmakever("3.0.0")

includes("lib/commonlibsse-ng")

set_project("BodyPhysicsTuner")
set_version("2.13.0")
set_license("MIT")

set_languages("c++23")
set_warnings("allextra")
set_encodings("utf-8")

add_rules("mode.releasedbg")

add_requires("pugixml")

target("BodyPhysicsTuner")
    set_kind("shared")
    add_deps("commonlibsse-ng")
    add_rules("commonlibsse-ng.plugin", {
        name = "BodyPhysicsTuner",
        author = "Body Physics Tuner",
        description = "Live tuning of SMP and CBPC body physics"
    })

    add_packages("pugixml")
    add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX", "BT_USE_SSE_IN_API", "UNICODE", "_UNICODE")

    add_files("src/**.cpp")
    add_headerfiles("src/**.h", "include/**.h")
    add_includedirs("src", "include", "src/ext/bullet")
    set_pcxxheader("src/PCH.h")
