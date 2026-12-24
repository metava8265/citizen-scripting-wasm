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
        };

        bool EnterSandbox(const Sandbox & sandbox, std::string & error)
        {
                static const int abi = (int)syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION);
                if (abi < 1)
                {
                        return true;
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

        struct Zig
        {
                std::string exe;
                std::string lib;
                std::string version;
        };

        Zig FindZig()
        {
                static Zig zig;
                static std::chrono::steady_clock::time_point retry{};
                auto now = std::chrono::steady_clock::now();
                if (!zig.exe.empty() || now < retry)
                {
                        return zig;
                }
                retry = now + std::chrono::seconds(30);
                ProcessResult env = SpawnProgram({ "zig", "env" }, 65536, 10000, {});
                ProcessResult version = SpawnProgram({ "zig", "version" }, 4096, 10000, {});
                std::string reason;
                if (ProcessFailed(env, reason) || ProcessFailed(version, reason))
                {
                        return zig;
                }
                auto field = [&](const char * key)
                {
                        size_t found = env.output.find(key);
                        size_t separator = found == std::string::npos ? std::string::npos : env.output.find_first_of(":=", found);
                        size_t open = separator == std::string::npos ? std::string::npos : env.output.find('"', separator);
                        size_t close = open == std::string::npos ? std::string::npos : env.output.find('"', open + 1);
                        return close == std::string::npos ? std::string() : env.output.substr(open + 1, close - open - 1);
                };
                std::string exe = RealPath(field("zig_exe"));
                std::string lib = field("lib_dir");
                if (!exe.empty() && !lib.empty())
                {
                        zig = { exe, lib, version.output };
                }
                return zig;
        }

        std::vector<std::string> ZigCpp(const Zig & zig)
        {
                return { zig.exe, "c++", "-target", "wasm32-wasi", "-std=c++23", "-O2", "-fno-exceptions", "-mexec-model=reactor", "-g", "-fdebug-compilation-dir=.", "-Wl,--export-memory" };
        }

        std::string ZigCache()
        {
                if (const char * own = getenv("ZIG_GLOBAL_CACHE_DIR"); own && *own)
                {
                        return own;
                }
                if (const char * xdg = getenv("XDG_CACHE_HOME"); xdg && *xdg)
                {
                        return std::string(xdg) + "/zig";
                }
                const char * home = getenv("HOME");
                return home && *home ? std::string(home) + "/.cache/zig" : std::string();
        }

        Sandbox ZigSandbox(const Zig & zig, std::vector<std::string> read, std::vector<std::string> write, const std::string & temporary)
        {
                std::string cache = ZigCache();
                std::error_code error;
                if (!cache.empty())
                {
                        std::filesystem::create_directories(cache, error);
                }
                read.insert(read.end(), { zig.lib, RealPath(zig.lib), std::filesystem::path(zig.exe).parent_path().string() });
                write.insert(write.end(), { temporary, cache });
                std::vector<std::string> env{ "TMPDIR=" + temporary };
                if (!cache.empty())
                {
                        env.insert(env.end(), { "ZIG_GLOBAL_CACHE_DIR=" + cache, "ZIG_LOCAL_CACHE_DIR=" + cache });
                }
                return { std::move(read), std::move(write), std::move(env) };
        }

        std::string Stamp(const std::string & sdk)
        {
                Zig zig = FindZig();
                std::string key;
                std::error_code error;
                for (const auto & entry : std::filesystem::directory_iterator(sdk, error))
                {
                        key += entry.path().filename().string() + '\0' + std::to_string(ModifiedNs(entry.path().string())) + '\0';
                }
                for (const std::string & part : ZigCpp(zig))
                {
                        key += '\0' + part;
                }
                return Fnv(key + '\0' + zig.version);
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

        std::string Pch(const std::string & sdk, const std::string & cache, const Zig & zig, std::string & log)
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
                std::string temporary = pch + ".tmp-" + std::to_string(getpid());
                std::vector<std::string> args = ZigCpp(zig);
                args.insert(args.end(), { "-Wno-unused-command-line-argument", "-ffile-prefix-map=" + sdk + "/=game/", "-ffile-prefix-map=" + RealPath(sdk) + "/=game/", "-x", "c++-header", "-I" + sdk, sdk + "/core.h", "-o", temporary });
                ProcessResult result = RunSandboxed(args, ZigSandbox(zig, { sdk }, { cache }, cache), 300000);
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

        bool ScanDependencies(const std::string & source, const std::string & depFile, const std::string & sdk, const std::string & overlay, const Zig & zig, const Sandbox & sandbox, std::vector<std::string> & deps, std::string & log)
        {
                std::vector<std::string> args = ZigCpp(zig);
                args.insert(args.end(), { "-ivfsoverlay", overlay, "-I" + sdk, "-MM", "-MF", depFile, source });
                ProcessResult result = RunSandboxed(args, sandbox, 300000);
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

bool CompileCpp(const std::string & source, const std::string & wasmFile, const std::string & root, const std::string & sdk, std::string & log)
{
        for (const char * suffix : { "", ".d", ".stamp" })
        {
                unlink((wasmFile + suffix).c_str());
        }
        Zig zig = FindZig();
        if (zig.exe.empty())
        {
                log += "zig isn't installed or isn't on PATH: C++ files need it to compile\n";
                return false;
        }
        std::string folder = std::filesystem::path(wasmFile).parent_path().string();
        std::string cache = std::filesystem::path(sdk).parent_path().string() + "/cache";
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        std::string sdkReal = RealPath(sdk);
        std::string overlay = wasmFile + ".vfs.yaml";
        if (!Overlay(overlay, { root, sdk, sdkReal, cache, zig.lib, RealPath(zig.lib) }))
        {
                log += "The compiler's file overlay couldn't be written\n";
                return false;
        }
        char pattern[] = "/tmp/citizen-scripting-wasm-XXXXXX";
        char * temporary = mkdtemp(pattern);
        if (!temporary)
        {
                unlink(overlay.c_str());
                log += std::string("A temporary folder couldn't be made: ") + strerror(errno) + "\n";
                return false;
        }
        Sandbox sandbox = ZigSandbox(zig, { root, sdk }, { folder }, temporary);
        std::vector<std::string> sources{ source }, all;
        std::unordered_set<std::string> seenSources{ source }, seenDeps;
        bool ok = true;
        for (size_t i = 0; i < sources.size() && ok; i++)
        {
                std::vector<std::string> deps;
                ok = ScanDependencies(sources[i], wasmFile + ".d.tmp", sdk, overlay, zig, sandbox, deps, log);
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
                std::string pch = Pch(sdk, cache, zig, log);
                std::vector<std::string> args = ZigCpp(zig);
                args.insert(args.end(), { "-ivfsoverlay", overlay, "-I" + sdk, "-ffile-prefix-map=" + root + "/=", "-ffile-prefix-map=" + RealPath(root) + "/=", "-ffile-prefix-map=" + sdk + "/=game/", "-ffile-prefix-map=" + sdkReal + "/=game/" });
                if (pch.empty())
                {
                        args.insert(args.end(), { "-include", sdk + "/core.h" });
                }
                else
                {
                        args.insert(args.end(), { "-include-pch", pch });
                        sandbox.read.push_back(cache);
                }
                args.insert(args.end(), sources.begin(), sources.end());
                args.insert(args.end(), { "-o", wasmFile });
                ProcessResult result = RunSandboxed(args, sandbox, 300000);
                std::string reason;
                if (ProcessFailed(result, reason))
                {
                        log += source + " doesn't compile (" + reason + "):\n" + result.output + "\n";
                        ok = false;
                }
                else if (!result.output.empty())
                {
                        log += result.output + "\n";
                }
        }
        if (ok)
        {
                std::string rule = EscapeDependency(wasmFile) + ":";
                for (const std::string & dep : all)
                {
                        rule += " " + EscapeDependency(dep);
                }
                ok = WriteText(wasmFile + ".d", rule + "\n") && WriteText(wasmFile + ".stamp", Stamp(sdk));
        }
        std::filesystem::remove_all(temporary, error);
        unlink(overlay.c_str());
        return ok;
}

bool ProcessFailed(const ProcessResult & result, std::string & reason)
{
        if (!result.started)
        {
                reason = "it couldn't be started";
        }
        else if (result.timedOut)
        {
                reason = "it took too long";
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
        std::string stamp, rule;
        std::vector<std::string> deps;
        if (!ReadText(wasmFile + ".stamp", stamp) || stamp != Stamp(sdk) || !ReadText(wasmFile + ".d", rule) || !DependencyRule(rule, deps))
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

wasmtime_module_t * LoadWasmFile(const std::string & path, const std::string & root, std::string & error)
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
        wasmtime_module_t * module = nullptr;
        if (wasmtime_error_t * failed = wasmtime_module_new(WasmEngine(), (const uint8_t *)bytes.data(), bytes.size(), &module))
        {
                error = path + " isn't a WebAssembly module this runtime can load: " + WasmError(failed, nullptr);
                return nullptr;
        }
        return module;
}
