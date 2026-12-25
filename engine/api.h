#pragma once

#include "runtime.h"
#include <ctime>
#include <unistd.h>

namespace engine
{
        using Off = std::function<bool()>;

        struct RateLimit
        {
                double perSecond = 0.0;
                std::optional<double> burst;
                std::function<void(int player)> onLimited;
        };

        struct CallOptions
        {
                std::string name;
                uint64_t timeoutMs = 10000;
        };

        struct CommandOptions
        {
                std::string help;
        };

        namespace detail
        {
                inline bool sent(int32_t sent)
                {
                        return sent ? succeed(true) : fail("not-found");
                }

                inline bool send(int target, int player, std::string_view name, std::string_view payload, bool raw)
                {
                        return __engine_send(target, player, name.data(), (uint32_t)name.size(), payload.data(), (uint32_t)payload.size(), raw ? 1 : 0) != 0;
                }

                inline bool sendTo(std::string_view resource, std::string_view name, std::string_view payload, bool raw)
                {
                        return __engine_send_to(resource.data(), (uint32_t)resource.size(), name.data(), (uint32_t)name.size(), payload.data(), (uint32_t)payload.size(), raw ? 1 : 0) != 0 ? succeed(true) : fail("invalid");
                }

                inline void limit(int which, const std::string & name, const RateLimit & limit)
                {
                        if (limit.onLimited)
                        {
                                state().limited[which][name] = limit.onLimited;
                                hearRpc();
                        }
                        else
                        {
                                state().limited[which].erase(name);
                        }
                }

                inline Off addRpc(std::string name, bool raw, std::optional<RateLimit> limit, std::function<Task<Value>(int player, const Args & args)> run)
                {
                        auto & rpcs = state().rpcs;
                        std::optional<Value> registered = rpcs.count(name) ? std::nullopt : service("rpc.register", { name, raw, limit ? Value(limit->perSecond) : Value(), limit ? Value(limit->burst) : Value(), limit && limit->onLimited });
                        if (!registered || !registered->asBool())
                        {
                                fail("exists");
                                return [] { return false; };
                        }
                        rpcs[name] = Rpc{ raw, std::move(run) };
                        if (limit)
                        {
                                detail::limit(1, name, *limit);
                        }
                        hearRpc();
                        return [name]
                        {
                                std::optional<Value> removed = service("rpc.unregister", { name });
                                state().limited[1].erase(name);
                                return removed && removed->asBool() && state().rpcs.erase(name) > 0;
                        };
                }

                inline void eventLimit(const std::string & name, const std::optional<RateLimit> & rate)
                {
                        if (rate)
                        {
                                service("events.limit", { name, rate->perSecond, Value(rate->burst), (bool)rate->onLimited });
                                limit(0, name, *rate);
                        }
                }

                inline int64_t clockMs(clockid_t which)
                {
                        timespec now{};
                        clock_gettime(which, &now);
                        return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
                }

                inline std::vector<std::string> words(std::string_view raw)
                {
                        std::vector<std::string> out;
                        size_t at = 0;
                        while (at < raw.size())
                        {
                                if (std::isspace((unsigned char)raw[at]))
                                {
                                        at++;
                                        continue;
                                }
                                if (raw[at] == '"')
                                {
                                        size_t end = raw.find('"', at + 1);
                                        out.emplace_back(raw.substr(at + 1, end == std::string_view::npos ? std::string_view::npos : end - at - 1));
                                        at = end == std::string_view::npos ? raw.size() : end + 1;
                                        continue;
                                }
                                size_t stop = at;
                                while (stop < raw.size() && !std::isspace((unsigned char)raw[stop]))
                                {
                                        stop++;
                                }
                                out.emplace_back(raw.substr(at, stop - at));
                                at = stop;
                        }
                        return out;
                }

                struct Command
                {
                        uint64_t id;
                        std::function<void(const std::vector<std::string> & args, const std::string & raw, std::optional<int> source, const std::string & invoker)> run;
                };

                inline std::map<std::string, std::pair<uint64_t, std::vector<Command>>> & commands()
                {
                        static std::map<std::string, std::pair<uint64_t, std::vector<Command>>> made;
                        return made;
                }

                template<typename F>
                Task<Value> rpcRun(F handler, int player, Args args)
                {
                        using R = decltype(apply(handler, args, player));
                        if constexpr (IsTask<std::decay_t<R>>::value)
                        {
                                if constexpr (std::is_void_v<typename IsTask<std::decay_t<R>>::Type>)
                                {
                                        co_await apply(handler, args, player);
                                        co_return Value();
                                }
                                else
                                {
                                        co_return Value(co_await apply(handler, args, player));
                                }
                        }
                        else if constexpr (std::is_void_v<R>)
                        {
                                apply(handler, args, player);
                                co_return Value();
                        }
                        else
                        {
                                co_return Value(apply(handler, args, player));
                        }
                }

                template<typename... T>
                void line(int rank, int level, const T &... values)
                {
                        if (rank < state().logLevel)
                        {
                                return;
                        }
                        std::string text;
                        ((text += (text.empty() ? "" : " ") + describe(Value(values))), ...);
                        write(level, text);
                }
        }

        template<typename F>
        Off on(std::string name, F handler)
        {
                std::string heard = detail::heard(name);
                uint64_t id = detail::listen(0, false, heard, detail::Listener{ 0, [handler](int, const Args & args) mutable { detail::apply(handler, args); }, nullptr });
                return [heard, id] { return detail::unlisten(0, false, heard, id); };
        }

        inline Task<std::optional<Args>> waitFor(std::string name, std::optional<uint64_t> timeoutMs = std::nullopt)
        {
                auto waiting = std::make_shared<detail::Waiting<std::optional<Args>>>();
                auto off = std::make_shared<Off>();
                auto timer = std::make_shared<uint64_t>(0);
                *off = on(std::move(name), [waiting, off, timer](const Args & args)
                {
                        (*off)();
                        clearTimer(*timer);
                        detail::settle(waiting, std::optional<Args>(args));
                });
                if (timeoutMs)
                {
                        *timer = setTimeout(*timeoutMs, [waiting, off]
                        {
                                (*off)();
                                detail::settle(waiting, std::optional<Args>());
                        });
                }
                return detail::await(waiting);
        }

        template<typename F>
        Off once(std::string name, F handler)
        {
                std::string heard = detail::heard(name);
                auto id = std::make_shared<uint64_t>(0);
                *id = detail::listen(0, false, heard, detail::Listener{ 0, [handler, heard, id](int, const Args & args) mutable
                {
                        detail::unlisten(0, false, heard, *id);
                        detail::apply(handler, args);
                }, nullptr });
                return [heard, id] { return detail::unlisten(0, false, heard, *id); };
        }

        template<typename... T>
        bool emit(std::string_view name, T &&... args)
        {
                return detail::sent(detail::send(0, 0, name, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }), false));
        }

        template<typename F>
        Off onClient(std::string name, F handler, std::optional<RateLimit> limit = std::nullopt)
        {
                uint64_t id = detail::listen(1, false, name, detail::Listener{ 0, [handler](int source, const Args & args) mutable { detail::apply(handler, args, source); }, nullptr });
                detail::eventLimit(name, limit);
                return [name, id] { return detail::unlisten(1, false, name, id); };
        }

        inline Off onRaw(std::string name, std::function<void(std::string_view bytes)> handler)
        {
                std::string heard = detail::heard(name);
                uint64_t id = detail::listen(0, true, heard, detail::Listener{ 0, nullptr, [handler](int, std::string_view bytes) { handler(bytes); } });
                return [heard, id] { return detail::unlisten(0, true, heard, id); };
        }

        inline Off onClientRaw(std::string name, std::function<void(int player, std::string_view bytes)> handler, std::optional<RateLimit> limit = std::nullopt)
        {
                uint64_t id = detail::listen(1, true, name, detail::Listener{ 0, nullptr, std::move(handler) });
                detail::eventLimit(name, limit);
                return [name, id] { return detail::unlisten(1, true, name, id); };
        }

        inline bool emitRaw(std::string_view name, std::string_view bytes)
        {
                return detail::sent(detail::send(0, 0, name, bytes, true));
        }

        inline bool emitClientRaw(int player, std::string_view name, std::string_view bytes)
        {
                return detail::send(1, player, name, bytes, true) ? detail::succeed(true) : detail::fail("not-found");
        }

        inline bool emitAllClientsRaw(std::string_view name, std::string_view bytes)
        {
                return detail::sent(detail::send(2, 0, name, bytes, true));
        }

        template<typename... T>
        bool emitTo(std::string_view resource, std::string_view name, T &&... args)
        {
                return detail::sendTo(resource, name, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }), false);
        }

        inline bool emitToRaw(std::string_view resource, std::string_view name, std::string_view bytes)
        {
                return detail::sendTo(resource, name, bytes, true);
        }

        template<typename... T>
        bool emitClient(const std::vector<int> & targets, std::string_view name, T &&... args)
        {
                std::string packed = msgpack::packArgs(Args{ Value(std::forward<T>(args))... });
                bool any = false;
                for (int player : targets)
                {
                        if (detail::send(1, player, name, packed, false))
                        {
                                any = true;
                        }
                }
                return any ? detail::succeed(true) : detail::fail("not-found");
        }

        template<typename... T>
        bool emitClient(int target, std::string_view name, T &&... args)
        {
                return emitClient(std::vector<int>{ target }, name, std::forward<T>(args)...);
        }

        template<typename... T>
        int emitAllClients(std::string_view name, T &&... args)
        {
                detail::send(2, 0, name, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }), false);
                std::optional<Value> all = detail::service("players.all", {});
                return all ? (int)all->items.size() : 0;
        }

        inline bool notify(int target, std::string_view text)
        {
                if (text.empty() || text.size() > 255)
                {
                        return detail::fail("invalid");
                }
                std::vector<int> targets{ target };
                if (target == -1)
                {
                        std::optional<Value> all = detail::service("players.all", {});
                        targets.clear();
                        for (const Value & id : all ? all->items : Args{})
                        {
                                targets.push_back((int)id.asInt());
                        }
                }
                bool any = false;
                for (int player : targets)
                {
                        any = (player > 0 && detail::ask("players", "notify", { player, std::string(text) }).asBool()) || any;
                }
                return any ? detail::succeed(true) : detail::fail("not-found");
        }

        inline Off registerCommand(std::string name, CommandOptions options, std::function<void(const std::vector<std::string> & args, const std::string & raw, std::optional<int> source, const std::string & invoker)> run)
        {
                size_t start = name.find_first_not_of('/');
                std::string key = start == std::string::npos ? std::string() : name.substr(start);
                for (char & c : key)
                {
                        c = (char)std::tolower((unsigned char)c);
                }
                auto & commands = detail::commands();
                auto found = commands.find(key);
                if (found == commands.end())
                {
                        if (!detail::ask("commands", "add", { key, options.help, true }).asBool())
                        {
                                detail::fail("exists");
                                return [] { return false; };
                        }
                        std::string heard = detail::heard("command:" + key);
                        uint64_t listener = detail::listen(0, false, heard, detail::Listener{ 0, [key](int, const Args & args)
                        {
                                auto & all = detail::commands();
                                auto at = all.find(key);
                                if (at == all.end())
                                {
                                        return;
                                }
                                int player = argument<int>(args, 0);
                                std::string raw = argument<std::string>(args, 2);
                                if (raw.empty())
                                {
                                        for (const Value & word : args.size() > 1 ? args[1].items : Args{})
                                        {
                                                raw += (raw.empty() ? "" : " ") + word.asText();
                                        }
                                }
                                std::string text = raw.substr(std::min(raw.size(), raw.find_first_not_of(" \t")));
                                std::optional<int> source = player > 0 ? std::optional<int>(player) : std::nullopt;
                                std::string invoker = source ? detail::ask("players", "name", { player }).asText() : "console";
                                std::vector<std::string> words = detail::words(text);
                                std::vector<detail::Command> handlers = at->second.second;
                                for (const detail::Command & command : handlers)
                                {
                                        command.run(words, text, source, invoker);
                                }
                        }, nullptr });
                        found = commands.emplace(key, std::make_pair(listener, std::vector<detail::Command>{})).first;
                }
                uint64_t id = detail::nextId();
                found->second.second.push_back({ id, std::move(run) });
                return [key, id]
                {
                        auto & all = detail::commands();
                        auto at = all.find(key);
                        if (at == all.end())
                        {
                                return false;
                        }
                        auto & list = at->second.second;
                        auto entry = std::find_if(list.begin(), list.end(), [id](const detail::Command & command) { return command.id == id; });
                        if (entry == list.end())
                        {
                                return false;
                        }
                        list.erase(entry);
                        if (list.empty())
                        {
                                detail::unlisten(0, false, detail::heard("command:" + key), at->second.first);
                                detail::native("commands", "remove", { key });
                                all.erase(at);
                        }
                        return true;
                };
        }

        inline Off registerCommand(std::string name, std::function<void(const std::vector<std::string> & args, const std::string & raw, std::optional<int> source, const std::string & invoker)> run)
        {
                return registerCommand(std::move(name), CommandOptions{}, std::move(run));
        }

        template<typename F>
        Off onCall(std::string name, F handler, std::optional<RateLimit> limit = std::nullopt)
        {
                return detail::addRpc(std::move(name), false, std::move(limit), [handler](int player, const Args & args) { return detail::rpcRun(handler, player, args); });
        }

        inline Off onCallRaw(std::string name, std::function<std::string(int player, std::string_view bytes)> handler, std::optional<RateLimit> limit = std::nullopt)
        {
                return detail::addRpc(std::move(name), true, std::move(limit), [handler](int player, const Args & args) { return detail::ready(Value::bytes(handler(player, args.empty() ? std::string_view() : std::string_view(args[0].asText())))); });
        }

        inline Task<Result> callClientRaw(int player, std::string name, std::string bytes, std::optional<uint64_t> timeoutMs = std::nullopt)
        {
                return detail::rpcStart("rpc.call", { player, std::move(name), timeoutMs ? Value(*timeoutMs) : Value(), true }, std::move(bytes));
        }

        inline Task<Result> callRaw(std::string name, std::string bytes, std::optional<uint64_t> timeoutMs = std::nullopt)
        {
                return detail::rpcStart("rpc.local", { std::move(name), timeoutMs ? Value(*timeoutMs) : Value(), true }, std::move(bytes));
        }

        template<typename... T>
        Task<Result> callClient(int player, const CallOptions & options, T &&... args)
        {
                return detail::rpcStart("rpc.call", { player, options.name, (int64_t)options.timeoutMs, false }, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }));
        }

        template<typename... T>
        Task<Result> callClient(int player, std::string name, T &&... args)
        {
                return detail::rpcStart("rpc.call", { player, std::move(name), Value(), false }, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }));
        }

        template<typename... T>
        Task<Result> call(const CallOptions & options, T &&... args)
        {
                return detail::rpcStart("rpc.local", { options.name, (int64_t)options.timeoutMs, false }, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }));
        }

        template<typename... T>
        Task<Result> call(std::string name, T &&... args)
        {
                return detail::rpcStart("rpc.local", { std::move(name), Value(), false }, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }));
        }

        template<typename... T>
        void debug(const T &... values)
        {
                detail::line(0, 0, values...);
        }

        template<typename... T>
        void log(const T &... values)
        {
                detail::line(1, 0, values...);
        }

        template<typename... T>
        void warn(const T &... values)
        {
                detail::line(2, 1, values...);
        }

        template<typename... T>
        void error(const T &... values)
        {
                detail::line(3, 2, values...);
        }

        inline bool setLogLevel(std::string_view name)
        {
                const char * const levels[] = { "debug", "info", "warn", "error", "off" };
                for (int i = 0; i < 5; i++)
                {
                        if (name == levels[i])
                        {
                                detail::state().logLevel = i;
                                return true;
                        }
                }
                return detail::fail("invalid");
        }

        inline std::string getLogLevel()
        {
                const char * const levels[] = { "debug", "info", "warn", "error", "off" };
                return levels[std::clamp(detail::state().logLevel, 0, 4)];
        }

        inline std::optional<std::string> getLastError()
        {
                return detail::state().lastError;
        }

        inline void cancelEvent()
        {
                detail::state().cancelled = true;
                __engine_cancel();
        }

        inline const std::string & getInvokingResource()
        {
                return detail::state().caller;
        }

        inline const std::string & getResourceName()
        {
                return detail::state().resource;
        }

        inline std::optional<std::string> readResourceFile(std::string_view path)
        {
                bool own = !path.empty() && path[0] != '/' && path[0] != '@' && !(path.size() > 1 && path[1] == ':') && path.find("..") == std::string_view::npos;
                int32_t size = own ? __engine_read_file(path.data(), (uint32_t)path.size()) : -1;
                if (size < 0)
                {
                        return detail::missing<std::string>("not-found");
                }
                return detail::succeed(std::optional<std::string>(detail::take(size)));
        }

        inline bool resourceFileExists(std::string_view path)
        {
                return readResourceFile(path).has_value();
        }

        inline std::optional<std::string> readResourceFile(std::string_view resource, std::string_view path)
        {
                std::optional<Value> file = detail::service("resources.loadFile", { std::string(resource), std::string(path), true });
                return file && !file->isNil() ? detail::succeed(std::optional<std::string>(file->asText())) : detail::missing<std::string>("not-found");
        }

        inline bool resourceFileExists(std::string_view resource, std::string_view path)
        {
                return readResourceFile(resource, path).has_value();
        }

        inline int64_t getTickCount()
        {
                return detail::clockMs(CLOCK_MONOTONIC);
        }

        inline int64_t nowMs()
        {
                return detail::clockMs(CLOCK_REALTIME);
        }

        inline uint32_t hash(std::string_view name)
        {
                uint32_t value = 0;
                for (char c : name)
                {
                        value += (uint8_t)(c >= 'A' && c <= 'Z' ? c + 32 : c);
                        value += value << 10;
                        value ^= value >> 6;
                }
                value += value << 3;
                value ^= value >> 11;
                value += value << 15;
                return value;
        }

        inline uint32_t joaat(std::string_view name)
        {
                return hash(name);
        }

        inline std::optional<std::string> randomBytes(size_t count)
        {
                if (count < 1 || count > 65536)
                {
                        return detail::missing<std::string>("invalid");
                }
                std::string out(count, '\0');
                for (size_t at = 0; at < count; at += 256)
                {
                        getentropy(out.data() + at, std::min<size_t>(256, count - at));
                }
                return out;
        }

        template<typename F>
        void addExport(std::string name, F function)
        {
                detail::state().exports[std::move(name)] = detail::callable(std::move(function));
        }

        template<typename... T>
        Result callExport(std::string_view resource, std::string_view name, T &&... args)
        {
                std::optional<Value> value = detail::invoke(resource, name, Args{ Value(std::forward<T>(args))... });
                return value ? Result{ true, std::move(*value) } : Result{ false, Value(), "error", getLastError().value_or("the export failed") };
        }

        template<typename... T>
        Task<Result> callExportAsync(std::string_view resource, std::string_view name, T &&... args)
        {
                std::optional<Value> value = detail::invoke(resource, name, Args{ Value(std::forward<T>(args))... });
                if (!value)
                {
                        return detail::ready(Result{ false, Value(), "error", getLastError().value_or("the export failed") });
                }
                return detail::answered(std::move(*value));
        }

        inline Task<Result> runWorker(std::string_view function, std::string_view input)
        {
                int32_t id = __engine_worker_start(function.data(), (uint32_t)function.size(), input.data(), (uint32_t)input.size());
                if (id < 0)
                {
                        return detail::ready(Result{ false, Value(), "denied", detail::hostError() });
                }
                auto waiting = std::make_shared<detail::Waiting<Result>>();
                detail::state().workers[id] = waiting;
                return detail::await(waiting);
        }

        inline Task<ProcessResult> spawnProcess(std::string_view command)
        {
                int32_t id = __engine_process_start(command.data(), (uint32_t)command.size());
                if (id < 0)
                {
                        return detail::ready(ProcessResult{ false, -1, detail::hostError() });
                }
                auto waiting = std::make_shared<detail::Waiting<ProcessResult>>();
                detail::state().processes[id] = waiting;
                return detail::await(waiting);
        }

        inline void stopResource()
        {
                __engine_stop(0);
        }

        inline void restartResource()
        {
                __engine_stop(1);
        }
}
