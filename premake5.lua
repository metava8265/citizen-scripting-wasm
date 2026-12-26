local component = dofile("component.lua")

workspace "gtaviscripthook"
        configurations { "Debug", "Release" }
        language "C++"
        cppdialect "C++20"
        cdialect "C23"
        warnings "Off"
        location "build"
        filter "configurations:Debug"
                symbols "On"
                optimize "Off"
        filter "configurations:Release"
                optimize "Speed"
                defines { "NDEBUG" }
        filter {}
        targetdir "build"
        objdir "build/obj/%{prj.name}/%{cfg.buildcfg}"

component.projects()

project "gtaviscripthook"
        kind "SharedLib"
        language "C++"
        cppdialect "C++20"
        toolset "clang"
        files {
                "*.c",
                "*.cpp",
        }
        component.link()
        warnings "Extra"
        buildoptions { "-fms-extensions" }
        defines { "NOMINMAX" }
        linkoptions { "-static" }
        filter "configurations:Release"
                linkoptions { "-s" }
        filter {}
        links { "dxgi", "d3dcompiler" }
        implibdir "build/obj/%{prj.name}/%{cfg.buildcfg}"
        targetname "winmm"
