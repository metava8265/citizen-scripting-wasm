#include "IScriptPlugin.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <linux/landlock.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <unordered_set>

extern char ** environ;

namespace
{
        std::string Fnv(std::string_view text)
        {
                uint64_t hash = 0xcbf29ce484222325ull;
                for (char c : text)
                {
                        hash ^= (uint8_t)c;
                        hash *= 0x100000001b3ull;
                }
                char out[17];
                snprintf(out, sizeof(out), "%016llx", (unsigned long long)hash);
                return out;
        }

        bool ProcessFailed(const ProcessResult & result, std::string & reason)
        {
                if (!result.started)
                {
                        reason = "it couldn't be started";
                }
                else if (result.timedOut)
                {
                        reason = "it ran past the 60 s a resource's code gets to compile";
                }
                else if (result.exitCode != 0)
                {
                        reason = "exit code " + std::to_string(result.exitCode);
                }
                else
                {
                        return false;
                }
                return true;
        }

        bool ReadText(const std::string & path, std::string & data)
        {
                FILE * file = fopen(path.c_str(), "rb");
                if (!file)
                {
                        return false;
                }
                char chunk[4096];
                size_t read = 0;
                while ((read = fread(chunk, 1, sizeof(chunk), file)) > 0)
                {
                        data.append(chunk, read);
                }
                fclose(file);
                return true;
        }

        bool WriteText(const std::string & path, std::string_view data)
        {
                std::string temporary = path + ".tmp";
                FILE * file = fopen(temporary.c_str(), "wb");
                if (!file)
                {
                        return false;
                }
                bool written = fwrite(data.data(), 1, data.size(), file) == data.size();
                written = fclose(file) == 0 && written;
                if (!written || rename(temporary.c_str(), path.c_str()) != 0)
                {
                        unlink(temporary.c_str());
                        return false;
                }
                return true;
        }

        std::string RealPath(const std::string & path)
        {
                char * real = realpath(path.c_str(), nullptr);
                if (!real)
                {
                        return {};
                }
                std::string out = real;
                free(real);
                return out;
        }

        bool Inside(const std::string & path, const std::string & folder)
        {
                return !folder.empty() && path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/';
        }

        int64_t ModifiedNs(const std::string & path)
        {
                struct stat status;
                return stat(path.c_str(), &status) == 0 ? (int64_t)status.st_mtim.tv_sec * 1000000000 + status.st_mtim.tv_nsec : -1;
        }

        bool DependencyRule(const std::string & data, std::vector<std::string> & deps)
        {
                size_t at = data.find(": ");
                if (at == std::string::npos)
                {
                        return false;
                }
                std::string dep;
                for (size_t i = at + 2; i < data.size(); i++)
                {
                        char c = data[i];
                        char next = i + 1 < data.size() ? data[i + 1] : '\0';
                        if (c == '\\' && (next == ' ' || next == '#'))
                        {
                                dep += next;
                                i++;
                                continue;
                        }
                        if (c == '\\' && next == '\n')
                        {
                                i++;
                                c = ' ';
                        }
                        else if (c == '$' && next == '$')
                        {
                                dep += '$';
                                i++;
                                continue;
                        }
                        if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                        {
                                dep += c;
                                continue;
                        }
                        if (!dep.empty())
                        {
                                deps.push_back(std::move(dep));
                        }
                        dep.clear();
                        if (c == '\n')
                        {
                                break;
                        }
                }
                if (!dep.empty())
                {
                        deps.push_back(std::move(dep));
                }
                return true;
        }

        std::string EscapeDependency(const std::string & path)
        {
                std::string out;
                for (char c : path)
                {
                        if (c == ' ' || c == '#')
                        {
                                out += '\\';
                        }
                        else if (c == '$')
                        {
                                out += '$';
                        }
                        out += c;
                }
                return out;
        }

        struct Sandbox
        {
                std::vector<std::string> read;
                std::vector<std::string> write;
                std::vector<std::string> env;
                std::string cwd;
        };

        bool EnterSandbox(const Sandbox & sandbox, std::string & error)
        {
                int abi = LandlockAbi();
                if (abi < 1)
                {
                        error = "the kernel has no Landlock (Linux 5.13 or later), so C++ and Blood files can't be compiled in their sandbox";
                        return false;
                }
                uint64_t fileAccess = LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_FILE;
                if (abi >= 3)
                {
                        fileAccess |= LANDLOCK_ACCESS_FS_TRUNCATE;
                }
                if (abi >= 5)
                {
                        fileAccess |= LANDLOCK_ACCESS_FS_IOCTL_DEV;
                }
                uint64_t fullAccess = fileAccess | LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG | LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_MAKE_BLOCK | LANDLOCK_ACCESS_FS_MAKE_SYM;
                if (abi >= 2)
                {
                        fullAccess |= LANDLOCK_ACCESS_FS_REFER;
                }
                uint64_t readAccess = LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR;
                landlock_ruleset_attr attributes{};
                attributes.handled_access_fs = fullAccess;
                int ruleset = (int)syscall(SYS_landlock_create_ruleset, &attributes, sizeof(attributes), 0);
                if (ruleset < 0)
                {
                        error = std::string("the compile sandbox couldn't be made: ") + strerror(errno);
                        return false;
                }
                auto allow = [&](const std::string & path, uint64_t access)
                {
                        if (path.empty())
                        {
                                return true;
                        }
                        int fd = open(path.c_str(), O_PATH | O_CLOEXEC);
                        if (fd < 0)
                        {
                                return errno == ENOENT;
                        }
                        struct stat status;
                        if (fstat(fd, &status) == 0 && !S_ISDIR(status.st_mode))
                        {
                                access &= fileAccess;
                        }
                        landlock_path_beneath_attr rule{};
                        rule.allowed_access = access;
                        rule.parent_fd = fd;
                        bool added = syscall(SYS_landlock_add_rule, ruleset, LANDLOCK_RULE_PATH_BENEATH, &rule, 0) == 0;
                        if (!added)
                        {
                                error = "the compile sandbox couldn't allow " + path + ": " + strerror(errno);
                        }
                        close(fd);
                        return added;
                };
                bool allowed = allow("/dev/null", fileAccess & ~LANDLOCK_ACCESS_FS_EXECUTE);
                for (const char * path : { "/usr", "/lib", "/lib64", "/bin", "/etc/ld.so.cache" })
                {
                        allowed = allowed && allow(path, readAccess);
                }
                for (const std::string & path : sandbox.read)
                {
                        allowed = allowed && allow(path, readAccess);
                }
                for (const std::string & path : sandbox.write)
                {
                        allowed = allowed && allow(path, fullAccess);
                }
                if (allowed && (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || syscall(SYS_landlock_restrict_self, ruleset, 0) != 0))
                {
                        error = std::string("the compile sandbox couldn't be entered: ") + strerror(errno);
                        allowed = false;
                }
                close(ruleset);
                return allowed;
        }

        ProcessResult RunSandboxed(const std::vector<std::string> & args, const Sandbox & sandbox, int timeoutMs)
        {
                SpawnOptions options;
                options.env = sandbox.env;
                options.env.push_back("PATH=/usr/bin:/bin");
                options.cwd = sandbox.cwd;
                options.beforeSpawn = [&sandbox](std::string & error)
                {
                        return EnterSandbox(sandbox, error);
                };
                ProcessResult result;
                std::thread([&]
                {
                        result = SpawnProgram(args, 1024 * 1024, timeoutMs, options);
                }).join();
                return result;
        }

        struct Toolchain
        {
                std::string root;
                std::string version;
        };

        Toolchain FindToolchain()
        {
                static Toolchain found;
                static std::chrono::steady_clock::time_point retry{};
                auto now = std::chrono::steady_clock::now();
                if (!found.root.empty() || now < retry)
                {
                        return found;
                }
                retry = now + std::chrono::seconds(30);
                const char * own = getenv("WASI_SDK_PATH");
                const char * home = getenv("HOME");
                for (const std::string & candidate : { std::string(own && *own ? own : ""), home && *home ? std::string(home) + "/wasi-sdk" : std::string(), std::string("/opt/wasi-sdk") })
                {
                        std::string root = candidate.empty() ? std::string() : RealPath(candidate);
                        std::string version;
                        if (!root.empty() && access((root + "/bin/clang++").c_str(), X_OK) == 0 && ReadText(root + "/VERSION", version))
                        {
                                found = { root, version };
                                break;
                        }
                }
                return found;
        }

        std::vector<std::string> Cpp(const Toolchain & toolchain)
        {
                return { toolchain.root + "/bin/clang++", "--target=wasm32-wasip1", "--sysroot=" + toolchain.root + "/share/wasi-sysroot", "-std=c++23", "-O2", "-fwasm-exceptions", "-mllvm", "-wasm-use-legacy-eh=false", "-gline-tables-only", "-fdebug-compilation-dir=." };
        }

        std::vector<std::string> LinkFlags()
        {
                return { "-Wno-unused-command-line-argument", "-mexec-model=reactor", "-Wl,--export-memory", "-lunwind" };
        }

        Sandbox ToolchainSandbox(const Toolchain & toolchain, std::vector<std::string> read, std::vector<std::string> write, const std::string & temporary)
        {
                read.push_back(toolchain.root);
                write.push_back(temporary);
                return { std::move(read), std::move(write), { "TMPDIR=" + temporary } };
        }

        std::string Stamp(const std::string & sdk)
        {
                Toolchain toolchain = FindToolchain();
                std::string key;
                std::error_code error;
                for (const auto & entry : std::filesystem::directory_iterator(sdk, error))
                {
                        key += entry.path().filename().string() + '\0' + std::to_string(ModifiedNs(entry.path().string())) + '\0';
                }
                for (const std::string & part : Cpp(toolchain))
                {
                        key += '\0' + part;
                }
                for (const std::string & part : LinkFlags())
                {
                        key += '\0' + part;
                }
                return Fnv(key + '\0' + toolchain.version);
        }

        std::string FindBlood()
        {
                static std::string found;
                static std::chrono::steady_clock::time_point retry{};
                auto now = std::chrono::steady_clock::now();
                if (!found.empty() || now < retry)
                {
                        return found;
                }
                retry = now + std::chrono::seconds(30);
                const char * own = getenv("BLOOD_PATH");
                const char * home = getenv("HOME");
                for (const std::string & candidate : { std::string(own && *own ? own : ""), home && *home ? std::string(home) + "/blood" : std::string(), std::string("/opt/blood") })
                {
                        std::string root = candidate.empty() ? std::string() : RealPath(candidate);
                        if (!root.empty() && access((root + "/blood").c_str(), X_OK) == 0 && std::filesystem::is_directory(root + "/std-store"))
                        {
                                found = root;
                                break;
                        }
                }
                return found;
        }

        std::vector<std::string> BloodBuild(const std::string & blood, const std::string & wasmFile)
        {
                return { blood + "/blood", "build", "glue", "--target", "wasm32-unknown-unknown", "--emit", "cdylib", "--symbols", "-o", wasmFile };
        }

        std::string BloodStamp(const std::string & sdk)
        {
                std::string blood = FindBlood();
                Toolchain toolchain = FindToolchain();
                std::string key;
                std::error_code error;
                for (const auto & entry : std::filesystem::directory_iterator(sdk, error))
                {
                        key += entry.path().filename().string() + '\0' + std::to_string(ModifiedNs(entry.path().string())) + '\0';
                }
                for (const std::string & part : BloodBuild(blood, ""))
                {
                        key += '\0' + part;
                }
                return Fnv(key + '\0' + std::to_string(ModifiedNs(blood + "/blood")) + '\0' + toolchain.version);
        }

        bool Current(const std::string & wasmFile, const std::string & expected)
        {
                std::string stamp, rule;
                std::vector<std::string> deps;
                if (!ReadText(wasmFile + ".stamp", stamp) || stamp != expected || !ReadText(wasmFile + ".d", rule) || !DependencyRule(rule, deps))
                {
                        return false;
                }
                int64_t built = ModifiedNs(wasmFile);
                return built >= 0 && std::all_of(deps.begin(), deps.end(), [&](const std::string & dep)
                {
                        int64_t modified = ModifiedNs(dep);
                        return modified >= 0 && modified <= built;
                });
        }

        std::string Temporary(std::string & log)
        {
                char pattern[] = "/tmp/citizen-scripting-wasm-XXXXXX";
                if (!mkdtemp(pattern))
                {
                        log += std::string("A temporary folder couldn't be made: ") + strerror(errno) + "\n";
                        return {};
                }
                return pattern;
        }

        bool Overlay(const std::string & path, std::initializer_list<std::string> folders)
        {
                std::string yaml = "{ 'version': 0, 'fallthrough': false, 'roots': [";
                std::unordered_set<std::string> seen;
                for (const std::string & folder : folders)
                {
                        if (folder.empty() || !seen.insert(folder).second)
                        {
                                continue;
                        }
                        std::string quoted = "'";
                        for (char c : folder)
                        {
                                quoted += c == '\'' ? std::string("''") : std::string(1, c);
                        }
                        quoted += "'";
                        yaml += seen.size() > 1 ? ",\n" : "\n";
                        yaml += "{ 'type': 'directory-remap', 'name': " + quoted + ", 'external-contents': " + quoted + " }";
                }
                yaml += "\n] }\n";
                return WriteText(path, yaml);
        }

        int Left(std::chrono::steady_clock::time_point deadline)
        {
                return (int)std::max<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count(), 1);
        }

        std::string Pch(const std::string & sdk, const std::string & cache, const Toolchain & toolchain, std::chrono::steady_clock::time_point deadline, std::string & log)
        {
                static std::unordered_set<std::string> failed;
                std::string pch = cache + "/engine-" + Stamp(sdk) + ".pch";
                if (access(pch.c_str(), R_OK) == 0)
                {
                        return pch;
                }
                if (failed.count(pch))
                {
                        return {};
                }
                std::error_code error;
                std::filesystem::create_directories(cache, error);
                for (const auto & entry : std::filesystem::directory_iterator(cache, error))
                {
                        std::string name = entry.path().filename().string();
                        if (name.starts_with("engine-") && name.ends_with(".pch"))
                        {
                                std::filesystem::remove(entry.path(), error);
                        }
                }
                std::string temporary = pch + ".tmp-" + std::to_string(getpid());
                std::vector<std::string> args = Cpp(toolchain);
                args.insert(args.end(), { "-Wno-unused-command-line-argument", "-ffile-prefix-map=" + sdk + "/=game/cpp/", "-ffile-prefix-map=" + RealPath(sdk) + "/=game/cpp/", "-x", "c++-header", "-I" + sdk, sdk + "/core.h", "-o", temporary });
                ProcessResult result = RunSandboxed(args, ToolchainSandbox(toolchain, { sdk }, { cache }, cache), Left(deadline));
                std::string reason;
                if (ProcessFailed(result, reason) || rename(temporary.c_str(), pch.c_str()) != 0)
                {
                        unlink(temporary.c_str());
                        failed.insert(pch);
                        log += "The SDK couldn't be precompiled, so C++ files compile without it (" + reason + "):\n" + result.output + "\n";
                        return {};
                }
                return pch;
        }

        bool ScanDependencies(const std::string & source, const std::string & depFile, const std::string & sdk, const std::string & overlay, const Toolchain & toolchain, const Sandbox & sandbox, std::chrono::steady_clock::time_point deadline, std::vector<std::string> & deps, std::string & log)
        {
                std::vector<std::string> args = Cpp(toolchain);
                args.insert(args.end(), { "-ivfsoverlay", overlay, "-I" + sdk, "-MM", "-MF", depFile, source });
                ProcessResult result = RunSandboxed(args, sandbox, Left(deadline));
                std::string reason;
                if (ProcessFailed(result, reason))
                {
                        unlink(depFile.c_str());
                        log += source + " doesn't compile (" + reason + "):\n" + result.output + "\n";
                        return false;
                }
                std::string data;
                bool read = ReadText(depFile, data) && DependencyRule(data, deps);
                unlink(depFile.c_str());
                if (!read)
                {
                        log += source + "'s dependencies couldn't be read\n";
                }
                return read;
        }
}

int LandlockAbi()
{
        static const int abi = (int)syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION);
        return abi;
}

bool CompileCpp(const std::string & source, const std::string & wasmFile, const std::string & root, const std::string & sdk, std::string & log)
{
        for (const char * suffix : { "", ".d", ".stamp" })
        {
                unlink((wasmFile + suffix).c_str());
        }
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        Toolchain toolchain = FindToolchain();
        if (toolchain.root.empty())
        {
                log += "wasi-sdk wasn't found (WASI_SDK_PATH, ~/wasi-sdk or /opt/wasi-sdk): C++ files need it to compile\n";
                return false;
        }
        std::string folder = std::filesystem::path(wasmFile).parent_path().string();
        std::string cache = std::filesystem::path(sdk).parent_path().parent_path().string() + "/cache/webassembly";
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        std::string sdkReal = RealPath(sdk);
        std::string temporary = Temporary(log);
        if (temporary.empty())
        {
                return false;
        }
        std::string overlay = temporary + "/vfs.yaml";
        std::string built = temporary + "/module.wasm";
        if (!Overlay(overlay, { root, sdk, sdkReal, cache, toolchain.root }))
        {
                std::filesystem::remove_all(temporary, error);
                log += "The compiler's file overlay couldn't be written\n";
                return false;
        }
        Sandbox sandbox = ToolchainSandbox(toolchain, { root, sdk }, {}, temporary);
        std::vector<std::string> sources{ source }, all;
        std::unordered_set<std::string> seenSources{ source }, seenDeps;
        bool ok = true;
        for (size_t i = 0; i < sources.size() && ok; i++)
        {
                std::vector<std::string> deps;
                ok = ScanDependencies(sources[i], temporary + "/deps.d", sdk, overlay, toolchain, sandbox, deadline, deps, log);
                for (const std::string & dep : deps)
                {
                        std::string real = RealPath(dep);
                        if (!Inside(real, root) && !Inside(real, sdkReal))
                        {
                                log += sources[i] + " reads " + dep + " when it compiles: only the resource's own files and the SDK can be used\n";
                                ok = false;
                                break;
                        }
                        if (seenDeps.insert(dep).second)
                        {
                                all.push_back(dep);
                        }
                        if (!dep.ends_with(".h") && !dep.ends_with(".hpp"))
                        {
                                continue;
                        }
                        std::string helper = RealPath(dep.substr(0, dep.rfind('.')) + ".cpp");
                        std::string text;
                        if (helper.empty() || !Inside(helper, root) || seenSources.count(helper) || !ReadText(helper, text) || HasCppEntry(text))
                        {
                                continue;
                        }
                        seenSources.insert(helper);
                        sources.push_back(helper);
                }
        }
        if (ok)
        {
                std::string pch = Pch(sdk, cache, toolchain, deadline, log);
                std::vector<std::string> args = Cpp(toolchain);
                args.insert(args.end(), { "-ivfsoverlay", overlay, "-I" + sdk, "-ffile-prefix-map=" + root + "/=", "-ffile-prefix-map=" + RealPath(root) + "/=", "-ffile-prefix-map=" + sdk + "/=game/cpp/", "-ffile-prefix-map=" + sdkReal + "/=game/cpp/" });
                if (pch.empty())
                {
                        args.insert(args.end(), { "-include", sdk + "/core.h" });
                }
                else
                {
                        args.insert(args.end(), { "-include-pch", pch });
                        sandbox.read.push_back(cache);
                }
                std::vector<ProcessResult> results(sources.size());
                size_t lanes = std::max<size_t>(std::thread::hardware_concurrency(), 1);
                for (size_t first = 0; first < sources.size(); first += lanes)
                {
                        std::vector<std::thread> running;
                        for (size_t i = first; i < std::min(sources.size(), first + lanes); i++)
                        {
                                running.emplace_back([&, i]
                                {
                                        std::vector<std::string> one = args;
                                        one.insert(one.end(), { "-c", sources[i], "-o", temporary + "/" + std::to_string(i) + ".o" });
                                        results[i] = RunSandboxed(one, sandbox, Left(deadline));
                                });
                        }
                        for (std::thread & thread : running)
                        {
                                thread.join();
                        }
                }
                std::vector<std::string> link = Cpp(toolchain);
                for (size_t i = 0; i < sources.size(); i++)
                {
                        std::string reason;
                        if (ProcessFailed(results[i], reason))
                        {
                                log += sources[i] + " doesn't compile (" + reason + "):\n" + results[i].output + "\n";
                                ok = false;
                        }
                        else if (!results[i].output.empty())
                        {
                                log += results[i].output + "\n";
                        }
                        link.push_back(temporary + "/" + std::to_string(i) + ".o");
                }
                std::vector<std::string> flags = LinkFlags();
                link.insert(link.end(), flags.begin(), flags.end());
                link.insert(link.end(), { "-o", built });
                ProcessResult linked = ok ? RunSandboxed(link, sandbox, Left(deadline)) : ProcessResult{};
                std::string reason;
                if (ok && ProcessFailed(linked, reason))
                {
                        log += source + " doesn't link (" + reason + "):\n" + linked.output + "\n";
                        ok = false;
                }
                else if (ok && !linked.output.empty())
                {
                        log += linked.output + "\n";
                }
        }
        if (ok)
        {
                std::string module, rule = EscapeDependency(wasmFile) + ":";
                for (const std::string & dep : all)
                {
                        rule += " " + EscapeDependency(dep);
                }
                ok = ReadText(built, module) && WriteText(wasmFile, module) && WriteText(wasmFile + ".d", rule + "\n") && WriteText(wasmFile + ".stamp", Stamp(sdk));
        }
        std::filesystem::remove_all(temporary, error);
        return ok;
}

ProcessResult SpawnProgram(const std::vector<std::string> & args, size_t outputMost, int timeoutMs, const SpawnOptions & options)
{
        ProcessResult result;
        if (args.empty())
        {
                return result;
        }
        int pipes[2];
        if (pipe2(pipes, O_CLOEXEC) < 0)
        {
                return result;
        }
        std::vector<std::string> env;
        for (char ** at = environ; *at; at++)
        {
                std::string_view entry(*at);
                std::string_view key = entry.substr(0, entry.find('=') + 1);
                bool replaced = std::any_of(options.env.begin(), options.env.end(), [&](const std::string & own) { return std::string_view(own).starts_with(key); });
                if (!replaced && !key.starts_with("LD_"))
                {
                        env.emplace_back(entry);
                }
        }
        env.insert(env.end(), options.env.begin(), options.env.end());
        std::vector<char *> envp;
        for (std::string & entry : env)
        {
                envp.push_back(entry.data());
        }
        envp.push_back(nullptr);
        std::vector<char *> argv;
        for (const std::string & arg : args)
        {
                argv.push_back(const_cast<char *>(arg.c_str()));
        }
        argv.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, pipes[1], STDOUT_FILENO);
        posix_spawn_file_actions_adddup2(&actions, pipes[1], STDERR_FILENO);
        if (!options.cwd.empty())
        {
                posix_spawn_file_actions_addchdir_np(&actions, options.cwd.c_str());
        }
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&attributes, 0);
        std::string refused;
        pid_t pid = 0;
        int spawned = options.beforeSpawn && !options.beforeSpawn(refused) ? EPERM : posix_spawnp(&pid, argv[0], &actions, &attributes, argv.data(), envp.data());
        posix_spawn_file_actions_destroy(&actions);
        posix_spawnattr_destroy(&attributes);
        close(pipes[1]);
        if (spawned != 0)
        {
                close(pipes[0]);
                result.output = refused.empty() ? args[0] + " couldn't be run: " + strerror(spawned) : refused;
                return result;
        }
        result.started = true;
        fcntl(pipes[0], F_SETFL, fcntl(pipes[0], F_GETFL, 0) | O_NONBLOCK);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        char chunk[4096];
        while (true)
        {
                int left = (int)std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
                if (left <= 0 || (options.cancel && options.cancel->load(std::memory_order_relaxed)))
                {
                        result.timedOut = true;
                        break;
                }
                struct pollfd watched{ pipes[0], POLLIN, 0 };
                int ready = poll(&watched, 1, left > 100 ? 100 : left);
                if (ready < 0 && errno == EINTR)
                {
                        continue;
                }
                if (ready == 0)
                {
                        continue;
                }
                ssize_t read = ::read(pipes[0], chunk, sizeof(chunk));
                if (read < 0 && (errno == EINTR || errno == EAGAIN))
                {
                        continue;
                }
                if (read <= 0)
                {
                        break;
                }
                size_t room = outputMost > result.output.size() ? outputMost - result.output.size() : 0;
                result.output.append(chunk, std::min((size_t)read, room));
                result.truncated = result.truncated || (size_t)read > room;
        }
        close(pipes[0]);
        int status = 0;
        if (result.timedOut)
        {
                kill(-pid, SIGKILL);
        }
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        {
        }
        result.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
        while (!result.output.empty() && result.output.back() == '\n')
        {
                result.output.pop_back();
        }
        return result;
}

bool HasCppEntry(std::string_view text)
{
        auto ident = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
        bool lineStart = true;
        size_t i = 0;
        while (i < text.size())
        {
                if (text.compare(i, 2, "//") == 0)
                {
                        size_t end = text.find('\n', i);
                        i = end == std::string_view::npos ? text.size() : end;
                        continue;
                }
                if (text.compare(i, 2, "/*") == 0)
                {
                        size_t end = text.find("*/", i + 2);
                        i = end == std::string_view::npos ? text.size() : end + 2;
                        continue;
                }
                char c = text[i];
                if (c == '\n')
                {
                        lineStart = true;
                        i++;
                        continue;
                }
                if (std::isspace((unsigned char)c))
                {
                        i++;
                        continue;
                }
                if (lineStart && text.compare(i, 6, "Server") == 0 && (i == 0 || !ident(text[i - 1])))
                {
                        size_t j = i + 6;
                        while (j < text.size() && std::isspace((unsigned char)text[j]))
                        {
                                j++;
                        }
                        if (j < text.size() && text[j] == '{')
                        {
                                return true;
                        }
                }
                lineStart = false;
                i++;
        }
        return false;
}

bool WasmIsCurrent(const std::string & wasmFile, const std::string & sdk)
{
        return Current(wasmFile, Stamp(sdk));
}

bool BloodIsCurrent(const std::string & wasmFile, const std::string & sdk)
{
        return Current(wasmFile, BloodStamp(sdk));
}

bool CompileBlood(const std::vector<std::string> & sources, const std::string & wasmFile, const std::string & root, const std::string & sdk, std::string & log)
{
        for (const char * suffix : { "", ".d", ".stamp" })
        {
                unlink((wasmFile + suffix).c_str());
        }
        std::string blood = FindBlood();
        if (blood.empty())
        {
                log += "Blood wasn't found (BLOOD_PATH, ~/blood or /opt/blood): .blood files need it to compile\n";
                return false;
        }
        Toolchain toolchain = FindToolchain();
        if (toolchain.root.empty())
        {
                log += "wasi-sdk wasn't found (WASI_SDK_PATH, ~/wasi-sdk or /opt/wasi-sdk): .blood files link with its wasm-ld\n";
                return false;
        }
        std::string folder = std::filesystem::path(wasmFile).parent_path().string();
        const char * home = getenv("HOME");
        const char * cacheHome = getenv("XDG_CACHE_HOME");
        const char * stateHome = getenv("XDG_STATE_HOME");
        std::string own = home && *home ? home : "";
        std::string bloodCache = (cacheHome && *cacheHome ? std::string(cacheHome) : own + "/.cache") + "/blood";
        std::string bloodState = (stateHome && *stateHome ? std::string(stateHome) : own + "/.local/state") + "/blood";
        std::string rootReal = RealPath(root);
        std::string temporary = Temporary(log);
        if (temporary.empty())
        {
                return false;
        }
        std::string work = temporary + "/work";
        std::error_code error;
        for (const char * part : { "/engine", "/server", "/glue", "/tmp" })
        {
                std::filesystem::create_directories(work + part, error);
        }
        std::filesystem::create_directories(bloodCache, error);
        std::filesystem::create_directories(bloodState, error);
        std::filesystem::create_directories(folder, error);
        bool ok = true;
        std::vector<std::pair<std::string, std::string>> renames{ { work + "/", "" } };
        for (const auto & entry : std::filesystem::directory_iterator(sdk, error))
        {
                std::string name = entry.path().filename().string();
                std::string text;
                if (!entry.is_regular_file(error) || !name.ends_with(".blood"))
                {
                        continue;
                }
                renames.emplace_back("engine/" + name, "game/blood/" + name);
                if (!(ReadText(entry.path().string(), text) && WriteText(work + "/engine/" + name, text)))
                {
                        log += "The Blood SDK's " + name + " couldn't be copied\n";
                        ok = false;
                }
        }
        bool worker = false;
        for (const std::string & source : sources)
        {
                std::string real = RealPath(source);
                std::string text;
                if (!Inside(real, rootReal) || !ReadText(real, text))
                {
                        log += source + " couldn't be read from the resource's folder\n";
                        ok = false;
                        continue;
                }
                worker = worker || text.find("pub fn worker(") != std::string::npos;
                std::string relative = real.substr(rootReal.size() + 1);
                renames.emplace_back("server/" + relative, relative);
                std::filesystem::path copy = std::filesystem::path(work + "/server") / relative;
                std::filesystem::create_directories(copy.parent_path(), error);
                ok = WriteText(copy.string(), text) && ok;
        }
        std::string glue = R"(namespace glue

@export("__engine_alloc") pub fn engine_alloc(size: u32) -> u32 needs { engine.Host } {
        engine.Host.blood_alloc(size, 16)
}

@export("__engine_free") pub fn engine_free(at: u32, size: u32) needs { engine.Host } {
        engine.Host.blood_free(at, size)
}

@export("__engine_start") pub fn engine_start() needs { engine.Host } {
        engine.run_start<server.State>() { => server.start() }
}

@export("__engine_tick") pub fn engine_tick(now: i64) needs { engine.Host } {
        engine.run_tick<server.State>(now) { mut s, e => server.event(mut s, e) }
}

@export("__engine_event") pub fn engine_event(channel: i32, name: [u8], payload: [u8], source: i32, raw: i32) needs { engine.Host } {
        engine.run_event<server.State>(channel, name, payload, source, raw) { mut s, e => server.event(mut s, e) }
}

@export("__engine_call") pub fn engine_call(name: [u8], payload: [u8], caller: [u8]) -> i32 needs { engine.Host } {
        engine.run_call<server.State>(name, payload, caller) { mut s, e => server.event(mut s, e) }
}

@export("__engine_handlers") pub fn engine_handlers() -> i32 needs { engine.Host } {
        engine.run_handlers()
}
)";
        if (worker)
        {
                glue += R"(
@export("__engine_worker") pub fn engine_worker(input: [u8], mut result: [u8]) -> i32 {
        engine.run_worker_entry(input, mut result) { name, bytes => server.worker(name, bytes) }
}
)";
        }
        ok = ok && WriteText(work + "/workspace.blood", R"(Workspace { members: ["engine", "server", "glue"] }
)");
        ok = ok && WriteText(work + "/server/package.blood", R"(Package {
        name: "server"
        deps: [Dep { name: "engine", allow_ffi: true }]
}
)");
        ok = ok && WriteText(work + "/glue/package.blood", R"(Package {
        name: "glue"
        deps: [Dep { name: "engine", allow_ffi: true }, Dep { name: "server" }]
        ffi: Ffi {
                symbols: ["__engine_*"]
                common: Link { ld_flags: ["--allow-undefined"] }
        }
}
)") && WriteText(work + "/glue/glue.blood", glue);
        if (!ok)
        {
                std::filesystem::remove_all(temporary, error);
                return false;
        }
        std::string built = temporary + "/module.wasm";
        Sandbox sandbox{ { blood, toolchain.root, "/proc/cpuinfo" }, { temporary, bloodCache, bloodState }, { "TMPDIR=" + work + "/tmp", "BLOOD_WASM_LD=" + toolchain.root + "/bin/wasm-ld", "BLOOD_OFFLINE=1", "BLOOD_TOOLCHAIN_AUTO=0", "NO_COLOR=1" }, work };
        ProcessResult result = RunSandboxed(BloodBuild(blood, built), sandbox, 60000);
        std::string module;
        bool made = ReadText(built, module);
        std::filesystem::remove_all(temporary, error);
        std::string reason;
        std::string output;
        size_t at = 0;
        while (at < result.output.size())
        {
                size_t end = result.output.find('\n', at);
                std::string line = result.output.substr(at, end == std::string::npos ? std::string::npos : end - at);
                at = end == std::string::npos ? result.output.size() : end + 1;
                if (line.starts_with("ok: built "))
                {
                        continue;
                }
                for (const auto & [from, to] : renames)
                {
                        for (size_t found = line.find(from); found != std::string::npos; found = line.find(from, found + to.size()))
                        {
                                line.replace(found, from.size(), to);
                        }
                }
                output += line + "\n";
        }
        if (ProcessFailed(result, reason) || !made)
        {
                log += sources.front() + " doesn't compile (" + (reason.empty() ? "no module was written" : reason) + "):\n" + output;
                return false;
        }
        log += output;
        std::string rule = EscapeDependency(wasmFile) + ":";
        for (const std::string & source : sources)
        {
                rule += " " + EscapeDependency(RealPath(source));
        }
        return WriteText(wasmFile, module) && WriteText(wasmFile + ".d", rule + "\n") && WriteText(wasmFile + ".stamp", BloodStamp(sdk));
}

wasmtime_module_t * LoadWasmFile(const std::string & path, const std::string & root, const std::string & compiledStem, std::string & error)
{
        int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        std::string real = fd >= 0 ? RealPath("/proc/self/fd/" + std::to_string(fd)) : std::string();
        std::string rootReal = RealPath(root);
        if (fd < 0 || !Inside(real, rootReal))
        {
                if (fd >= 0)
                {
                        close(fd);
                }
                error = path + " couldn't be read, or isn't inside its resource";
                return nullptr;
        }
        std::string bytes;
        char chunk[65536];
        ssize_t read = 0;
        while ((read = ::read(fd, chunk, sizeof(chunk))) > 0)
        {
                bytes.append(chunk, (size_t)read);
        }
        close(fd);
        std::string compiled = compiledStem + "-" + Fnv(bytes) + ".cwasm";
        wasmtime_module_t * module = nullptr;
        if (int saved = open(compiled.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC); saved >= 0)
        {
                auto owned = [](const struct stat & status) { return status.st_uid == geteuid() && !(status.st_mode & (S_IWGRP | S_IWOTH)); };
                struct stat status;
                bool trusted = fstat(saved, &status) == 0 && S_ISREG(status.st_mode) && owned(status);
                std::filesystem::path top = std::filesystem::path(compiledStem).parent_path().parent_path();
                for (std::filesystem::path folder = std::filesystem::path(compiled).parent_path(); trusted; folder = folder.parent_path())
                {
                        struct stat within;
                        trusted = lstat(folder.c_str(), &within) == 0 && S_ISDIR(within.st_mode) && owned(within);
                        if (folder == top || folder == folder.parent_path())
                        {
                                break;
                        }
                }
                std::string code;
                while (trusted && (read = ::read(saved, chunk, sizeof(chunk))) > 0)
                {
                        code.append(chunk, (size_t)read);
                }
                close(saved);
                if (!trusted)
                {
                        std::string text = compiled + " isn't owned by the server or others can write it, so it isn't loaded: the module is compiled from its .wasm again";
                        g_host->EngineLog("scripting", SCRIPT_LEVEL_WARNING, text.data(), text.size());
                }
                else if (wasmtime_error_t * failed = wasmtime_module_deserialize(WasmEngine(), (const uint8_t *)code.data(), code.size(), &module))
                {
                        wasmtime_error_delete(failed);
                        module = nullptr;
                }
                else
                {
                        return module;
                }
        }
        if (wasmtime_error_t * failed = wasmtime_module_new(WasmEngine(), (const uint8_t *)bytes.data(), bytes.size(), &module))
        {
                error = path + " isn't a WebAssembly module this runtime can load: " + WasmError(failed, nullptr);
                return nullptr;
        }
        wasm_byte_vec_t serialized{};
        if (wasmtime_error_t * failed = wasmtime_module_serialize(module, &serialized))
        {
                wasmtime_error_delete(failed);
                return module;
        }
        std::filesystem::path folder = std::filesystem::path(compiled).parent_path();
        std::string prefix = std::filesystem::path(compiledStem).filename().string() + "-";
        std::error_code ignored;
        std::filesystem::create_directories(folder, ignored);
        for (const auto & entry : std::filesystem::directory_iterator(folder, ignored))
        {
                std::string name = entry.path().filename().string();
                bool hex = name.size() == prefix.size() + 22 && std::all_of(name.begin() + (ptrdiff_t)prefix.size(), name.end() - 6, [](char c) { return std::isxdigit((unsigned char)c); });
                if (name.starts_with(prefix) && name.ends_with(".cwasm") && hex && entry.path() != compiled)
                {
                        std::filesystem::remove(entry.path(), ignored);
                }
        }
        WriteText(compiled, std::string_view((const char *)serialized.data, serialized.size));
        wasm_byte_vec_delete(&serialized);
        return module;
}
