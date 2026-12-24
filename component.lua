local root = os.getcwd()
local wasmtime = ("%s/build/wasmtime"):format(root)
local version = "48.0.12"
local tarball = ("wasmtime-v%s-x86_64-linux-c-api"):format(version)
local sha256 = "90dc896b79480ac4725cad43cb2a3b9173eaf7501e3bdae919dc1c285723455c"
local url = ("https://github.com/bytecodealliance/wasmtime/releases/download/v%s/%s.tar.xz"):format(version, tarball)

if io.readfile(("%s/VERSION"):format(wasmtime)) ~= version then
        os.mkdir(("%s/build"):format(root))
        local download = ("%s/build/%s.tar.xz"):format(root, tarball)
        print(("Fetching wasmtime v%s"):format(version))
        if not os.execute(("curl -fsSL -o '%s' '%s'"):format(download, url)) then
                error(("wasmtime v%s couldn't be downloaded from %s"):format(version, url))
        end
        local got = os.outputof(("sha256sum '%s'"):format(download)):match("^(%x+)")
        if got ~= sha256 then
                os.remove(download)
                error(("%s.tar.xz has SHA-256 %s, not %s"):format(tarball, tostring(got), sha256))
        end
        os.rmdir(wasmtime)
        if not os.execute(("tar -xf '%s' -C '%s/build' && mv '%s/build/%s' '%s'"):format(download, root, root, tarball, wasmtime)) then
                error(("%s.tar.xz couldn't be unpacked"):format(tarball))
        end
        os.remove(download)
        io.writefile(("%s/VERSION"):format(wasmtime), version)
end

return function()
        filter {}
        externalincludedirs { ("%s/include"):format(wasmtime) }
        linkoptions { ("%s/lib/libwasmtime.a"):format(wasmtime), "-lpthread", "-ldl", "-lm" }
end
