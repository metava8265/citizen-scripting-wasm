local component = dofile("component.lua")

newoption {
        trigger = "install",
        value = "PATH",
        description = "Install libwasm.so and game/ into PATH after each build, e.g. build/server/etc/webassembly",
}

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
        prebuildcommands {
                '{RMDIR} "%{cfg.buildtarget.directory}/game"',
                '{MKDIR} "%{cfg.buildtarget.directory}/game/cpp"',
                '{MKDIR} "%{cfg.buildtarget.directory}/game/blood"',
                'cp "%{wks.location}"/../engine/*.h "%{cfg.buildtarget.directory}/game/cpp/"',
                'cp "%{wks.location}"/../engine/*.blood "%{cfg.buildtarget.directory}/game/blood/"',
        }
        local install = _OPTIONS["install"]
        if install then
                install = path.getabsolute((install:gsub("^~", os.getenv("HOME") or "~")))
                prebuildcommands {
                        ('mkdir -p "%s"'):format(install),
                        ('rm -rf "%s/game.new" && cp -r "%%{cfg.buildtarget.directory}/game" "%s/game.new" && rm -rf "%s/game" && mv "%s/game.new" "%s/game"'):format(install, install, install, install, install),
                }
                postbuildcommands {
                        ('cp "%%{cfg.buildtarget.abspath}" "%s/libwasm.so.new" && mv -f "%s/libwasm.so.new" "%s/libwasm.so"'):format(install, install, install),
                }
        end
