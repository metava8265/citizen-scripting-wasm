local component = dofile("component.lua")

workspace "citizen-scripting-wasm"
        configurations { "Debug", "Release" }
        architecture "x86_64"
        language "C++"
        cppdialect "C++23"
        toolset "clang"
        location "build"

project "citizen-scripting-wasm"
        kind "SharedLib"
        targetname "wasm"
        targetprefix "lib"
        targetdir "build/webassembly"
        files {
                "compiler.cpp",
                "IScriptRuntime.cpp",
        }
        includedirs { "." }
        visibility "Hidden"
        pic "On"
        component()
        filter "configurations:Debug"
                symbols "On"
                optimize "Off"
        filter "configurations:Release"
                optimize "On"
        filter {}
        postbuildcommands {
                '{RMDIR} "%{cfg.buildtarget.directory}/engine"',
                '{COPYDIR} "%{wks.location}/../engine" "%{cfg.buildtarget.directory}/engine"',
        }
