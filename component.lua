local root = os.getcwd()
local wasmtime = ("%s/build/wasmtime"):format(root)
local V_IMGUI = ("%s/vendor/imgui"):format(root)
local version = "48.0.12"
local archive = ("wasmtime-v%s-x86_64-mingw-c-api"):format(version)
local sha256 = "b98947bde6f66abdfac1290d28bf16cb14b2127a6edd390d3fe1b3a9d141d62c"
local url = ("https://github.com/bytecodealliance/wasmtime/releases/download/v%s/%s.zip"):format(version, archive)

if io.readfile(("%s/VERSION"):format(wasmtime)) ~= ("%s mingw"):format(version) then
        os.mkdir(("%s/build"):format(root))
        local download = ("%s/build/%s.zip"):format(root, archive)
        print(("Fetching wasmtime v%s for MinGW"):format(version))
        local result, code = http.download(url, download)
        if code ~= 200 then
                error(("wasmtime v%s couldn't be downloaded from %s (%s)"):format(version, url, tostring(result)))
        end
        local got = (os.outputof(("powershell -NoProfile -Command \"(Get-FileHash -Algorithm SHA256 '%s').Hash\""):format(download)) or ""):lower():match("^(%x+)")
        if got ~= sha256 then
                os.remove(download)
                error(("%s.zip has SHA-256 %s, not %s"):format(archive, tostring(got), sha256))
        end
        os.rmdir(wasmtime)
        zip.extract(download, ("%s/build"):format(root))
        if not os.rename(("%s/build/%s"):format(root, archive), wasmtime) then
                error(("%s.zip couldn't be unpacked"):format(archive))
        end
        os.remove(download)
        io.writefile(("%s/VERSION"):format(wasmtime), ("%s mingw"):format(version))
end

local Component = {}

function Component.projects()
        project "imgui"
                kind "StaticLib"
                language "C++"
                cppdialect "C++20"
                toolset "clang"
                targetdir "build"
                files {
                        ("%s/imgui.cpp"):format(V_IMGUI),
                        ("%s/imgui_draw.cpp"):format(V_IMGUI),
                        ("%s/imgui_tables.cpp"):format(V_IMGUI),
                        ("%s/imgui_widgets.cpp"):format(V_IMGUI),
                        ("%s/backends/imgui_impl_dx12.cpp"):format(V_IMGUI),
                }
                includedirs {
                        V_IMGUI,
                        ("%s/backends"):format(V_IMGUI),
                }
                defines { "IMGUI_DISABLE_OBSOLETE_FUNCTIONS", "IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS", "IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS" }
end

function Component.link()
        filter {}
        externalincludedirs {
                V_IMGUI,
                ("%s/backends"):format(V_IMGUI),
                ("%s/include"):format(wasmtime),
        }
        libdirs { ("%s/lib"):format(wasmtime) }
        defines { "IMGUI_DISABLE_OBSOLETE_FUNCTIONS", "IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS", "IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS" }
        defines { "WASM_API_EXTERN=", "WASI_API_EXTERN=" }
        links { "imgui", "wasmtime", "dbghelp", "ws2_32", "advapi32", "userenv", "ntdll", "bcrypt", "ole32", "shell32", "kernel32", "user32", "oleaut32", "propsys", "runtimeobject" }
end

return Component
