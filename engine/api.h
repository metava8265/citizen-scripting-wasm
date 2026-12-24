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

        struct ResourceInfo
        {
                std::string name;
                std::string state;
        };

        struct CommandOptions
        {
                std::string help;
        };

        struct CreateEntityOptions
        {
                float heading = 0.0f;
                std::optional<int> owner;
                std::optional<int> dimension;
        };

        struct EntityQueryOptions
        {
                std::vector<std::string> types;
                std::optional<int> dimension;
                float maxRadius = 0.0f;
        };

        struct EntitySyncState
        {
                Vector3 coords;
                Vector3 rotation;
                float heading = 0.0f;
                std::optional<float> engineHealth;
                std::optional<float> bodyHealth;
                std::optional<float> petrolTankHealth;
                std::optional<float> dirtLevel;
                std::optional<bool> wrecked;
        };

        struct VehicleModSlot
        {
                int type = 0;
                int index = -1;
                int count = 0;
        };

        struct VehicleMods
        {
                int kit = 0;
                int wheelType = -1;
                bool turbo = false;
                bool tireSmoke = false;
                bool xenon = false;
                std::vector<VehicleModSlot> slots;
        };

        struct VehicleProperties
        {
                uint32_t model = 0;
                std::string plate;
                int plateStyle = 0;
                int windowTint = 0;
                int livery = 0;
                int primaryColor = 0;
                int secondaryColor = 0;
                int pearlescentColor = 0;
                int wheelColor = 0;
                VehicleMods mods;
        };

        struct VehicleOccupant
        {
                int seat = 0;
                int64_t ped = 0;
        };

        struct MetaFilter
        {
                std::optional<std::string> scope;
                std::optional<std::string> key;
                std::optional<int64_t> target;
        };

        struct HttpOptions
        {
                std::string method = "GET";
                std::map<std::string, std::string> headers;
                std::map<std::string, std::string> query;
                std::optional<std::string> body;
                std::optional<Value> json;
                std::optional<int> timeoutMs;
                bool followRedirects = true;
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

                inline bool playerExists(int player)
                {
                        return player > 0 && ask("players", "exists", { player }).asBool();
                }

                inline bool ownPath(std::string_view path)
                {
                        return !path.empty() && path[0] != '/' && path[0] != '@' && !(path.size() > 1 && path[1] == ':') && path.find("..") == std::string_view::npos;
                }

                inline std::optional<Value> vehicleReport(int64_t netId)
                {
                        std::optional<Value> answer = service("entities.vehicleReport", { netId });
                        if (answer && answer->size() == 2 && (*answer)[1].isMap())
                        {
                                return succeed(std::optional<Value>((*answer)[1]));
                        }
                        fail(answer && (*answer)[0].isText() ? (*answer)[0].text : "error");
                        return std::nullopt;
                }

                inline std::optional<Value> vehicleLook(int64_t netId)
                {
                        std::optional<Value> report = vehicleReport(netId);
                        if (report && (*report)["look"].isMap())
                        {
                                return (*report)["look"];
                        }
                        if (report)
                        {
                                fail("unavailable");
                        }
                        return std::nullopt;
                }

                inline VehicleMods modsOf(const Value & look)
                {
                        VehicleMods mods;
                        mods.kit = (int)look["kit"].asInt();
                        for (const Value & slot : look["slots"].items)
                        {
                                mods.slots.push_back({ (int)slot[0].asInt(), (int)slot[1].asInt(), (int)slot[2].asInt() });
                        }
                        return mods;
                }

                inline bool vehicleSetting(int64_t netId, std::string_view name, Args values)
                {
                        Args args{ netId, std::string(name) };
                        args.insert(args.end(), values.begin(), values.end());
                        std::optional<Value> answer = service("entities.command", args);
                        if (!answer || answer->size() != 2 || !(*answer)[0].isText())
                        {
                                return fail("error");
                        }
                        const std::string & code = (*answer)[0].text;
                        if (code == "type" || code == "range")
                        {
                                write(2, std::string(name) + ": " + (*answer)[1].asText());
                                return fail("invalid");
                        }
                        return code == "ok" ? succeed(true) : fail(code);
                }

                inline std::optional<Value> entityState(int64_t netId)
                {
                        std::optional<Value> state = service("entities.state", { netId });
                        return state && state->isMap() ? state : std::nullopt;
                }

                inline bool ownership(int64_t netId, std::string_view change, Value value)
                {
                        std::optional<Value> code = service("entities.ownership", { netId, std::string(change), std::move(value) });
                        std::string text = code && code->isText() ? code->text : "error";
                        return text == "ok" ? succeed(true) : fail(text);
                }

                inline float heading(float z)
                {
                        return std::fmod(std::fmod(z, 360.0f) + 360.0f, 360.0f);
                }

                inline bool dimensionValid(int dimension)
                {
                        return dimension >= 0 && dimension <= 65535;
                }

                inline int typesOf(const std::vector<std::string> & types)
                {
                        if (types.empty())
                        {
                                return 15;
                        }
                        int mask = 0;
                        for (const std::string & type : types)
                        {
                                mask |= type == "vehicle" ? 1 : type == "ped" ? 2 : type == "object" ? 4 : type == "playerPed" ? 8 : 0;
                        }
                        return mask;
                }

                inline std::vector<int64_t> query(std::optional<Vector3> position, double radius, int types, std::optional<int> dimension)
                {
                        Args args = position ? Args{ position->x, position->y, position->z, radius, types, Value(dimension) } : Args{ Value(), Value(), Value(), radius, types, Value(dimension) };
                        std::optional<Value> found = service("entities.query", args);
                        std::vector<int64_t> out;
                        for (const Value & id : found ? found->items : Args{})
                        {
                                out.push_back(id.asInt());
                        }
                        return out;
                }

                inline std::string escape(std::string_view text)
                {
                        std::string out;
                        for (unsigned char c : text)
                        {
                                if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
                                {
                                        out += (char)c;
                                }
                                else
                                {
                                        char coded[4];
                                        snprintf(coded, sizeof(coded), "%%%02X", c);
                                        out += coded;
                                }
                        }
                        return out;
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

                inline Value metaGet(std::string bag, std::string_view key)
                {
                        std::optional<Value> value = service("state.get", { std::move(bag), std::string(key) });
                        if (!value)
                        {
                                fail("not-found");
                                return Value();
                        }
                        return succeed(std::move(*value));
                }

                inline bool metaSet(std::string bag, std::string_view key, Value value, std::string_view seen)
                {
                        std::optional<Value> done = service("state.set", { std::move(bag), std::string(key), std::move(value), std::string(seen) });
                        return done && done->asBool() ? succeed(true) : fail("permission");
                }

                inline bool metaHas(std::string bag, std::string_view key)
                {
                        std::optional<Value> found = service("state.has", { std::move(bag), std::string(key) });
                        return found ? succeed(found->asBool()) : fail("not-found");
                }

                inline std::vector<std::string> metaKeys(std::string bag)
                {
                        std::optional<Value> list = service("state.keys", { std::move(bag) });
                        return list ? succeed(to<std::vector<std::string>>(*list)) : (fail("not-found"), std::vector<std::string>{});
                }

                template<typename T>
                std::optional<T> playerValue(int player, std::string_view name)
                {
                        if (!playerExists(player))
                        {
                                return missing<T>("not-found");
                        }
                        return succeed(std::optional<T>(to<T>(ask("players", name, { player }))));
                }

                inline bool playerFlag(int player, std::string_view name)
                {
                        return playerExists(player) ? succeed(ask("players", name, { player }).asBool()) : fail("not-found");
                }

                inline bool playerAction(int player, std::string_view name, Args args)
                {
                        if (!playerExists(player))
                        {
                                return fail("not-found");
                        }
                        args.insert(args.begin(), player);
                        return ask("players", name, args).asBool() ? succeed(true) : fail("invalid");
                }

                inline std::optional<VehicleModSlot> modSlot(int64_t netId, int slot)
                {
                        std::optional<Value> look = slot >= 0 && slot <= 49 ? vehicleLook(netId) : std::nullopt;
                        if (!look)
                        {
                                return std::nullopt;
                        }
                        for (const VehicleModSlot & found : modsOf(*look).slots)
                        {
                                if (found.type == slot)
                                {
                                        return succeed(std::optional<VehicleModSlot>(found));
                                }
                        }
                        return succeed(std::optional<VehicleModSlot>(VehicleModSlot{ slot, -1, 0 }));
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
                if (limit)
                {
                        detail::service("events.limit", { name, limit->perSecond, Value(limit->burst), (bool)limit->onLimited });
                        detail::limit(0, name, *limit);
                }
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
                if (limit)
                {
                        detail::service("events.limit", { name, limit->perSecond, Value(limit->burst), (bool)limit->onLimited });
                        detail::limit(0, name, *limit);
                }
                return [name, id] { return detail::unlisten(1, true, name, id); };
        }

        inline bool emitRaw(std::string_view name, std::string_view bytes)
        {
                return detail::sent(detail::send(0, 0, name, bytes, true));
        }

        inline bool emitClientRaw(int player, std::string_view name, std::string_view bytes)
        {
                return detail::playerExists(player) && detail::send(1, player, name, bytes, true) ? detail::succeed(true) : detail::fail("not-found");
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
                        if (detail::playerExists(player) && detail::send(1, player, name, packed, false))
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

        inline std::vector<int> getPlayers()
        {
                std::optional<Value> all = detail::service("players.all", {});
                std::vector<int> out;
                for (const Value & id : all ? all->items : Args{})
                {
                        out.push_back((int)id.asInt());
                }
                return out;
        }

        template<typename... T>
        int emitAllClients(std::string_view name, T &&... args)
        {
                detail::send(2, 0, name, msgpack::packArgs(Args{ Value(std::forward<T>(args))... }), false);
                return (int)getPlayers().size();
        }

        inline bool notify(const std::vector<int> & targets, std::string_view text)
        {
                if (text.empty() || text.size() > 255)
                {
                        return detail::fail("invalid");
                }
                bool any = false;
                for (int player : targets)
                {
                        any = (player > 0 && detail::ask("players", "notify", { player, std::string(text) }).asBool()) || any;
                }
                return any ? detail::succeed(true) : detail::fail("not-found");
        }

        inline bool notify(int target, std::string_view text)
        {
                return notify(target == -1 ? getPlayers() : std::vector<int>{ target }, text);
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

        inline std::vector<ResourceInfo> getResources()
        {
                std::optional<Value> all = detail::service("resources.list", {});
                std::vector<ResourceInfo> out;
                for (const Value & entry : all ? all->items : Args{})
                {
                        out.push_back({ entry[0].asText(), entry[1].asText() });
                }
                return out;
        }

        inline std::optional<std::string> getResourceState(std::string_view name)
        {
                for (const ResourceInfo & resource : getResources())
                {
                        if (resource.name == name)
                        {
                                return resource.state;
                        }
                }
                return std::nullopt;
        }

        inline const std::string & getResourceName()
        {
                return detail::state().resource;
        }

        inline std::optional<std::string> readResourceFile(std::string_view path)
        {
                int32_t size = detail::ownPath(path) ? __engine_read_file(path.data(), (uint32_t)path.size()) : -1;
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

        inline int64_t getUptime()
        {
                return detail::ask("server", "uptime", {}).asInt();
        }

        inline std::string getHostname()
        {
                return detail::ask("server", "hostname", {}).asText();
        }

        inline int getMaxPlayers()
        {
                return (int)detail::ask("server", "maxPlayers", {}).asInt();
        }

        inline bool isInWorld(Vector3 position)
        {
                return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z) && position.x >= -16000.0f && position.x <= 16000.0f && position.y >= -16000.0f && position.y <= 16000.0f && position.z >= -1000.0f && position.z <= 3000.0f;
        }

        inline std::string gameType()
        {
                return "MP";
        }

        inline int64_t getTickCount()
        {
                timespec now{};
                clock_gettime(CLOCK_MONOTONIC, &now);
                return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
        }

        inline int64_t nowMs()
        {
                timespec now{};
                clock_gettime(CLOCK_REALTIME, &now);
                return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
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

        namespace http
        {
                inline Task<HttpResponse> request(std::string url, HttpOptions options = {})
                {
                        for (char & c : options.method)
                        {
                                c = (char)std::toupper((unsigned char)c);
                        }
                        bool hasBody = options.body || options.json;
                        if (url.empty() || url.find_first_of(" \t\r\n") != std::string::npos || ((options.method == "GET" || options.method == "HEAD") && hasBody) || (options.body && options.json))
                        {
                                return detail::ready(HttpResponse{ 0, {}, "", "the request's url, method or body can't go together" });
                        }
                        bool first = url.find('?') == std::string::npos;
                        for (const auto & [key, value] : options.query)
                        {
                                url += (first ? "?" : "&") + detail::escape(key) + "=" + detail::escape(value);
                                first = false;
                        }
                        Value headers = Value::map();
                        for (const auto & [key, value] : options.headers)
                        {
                                headers.set(key, value);
                        }
                        if (options.json && !headers.has("Content-Type"))
                        {
                                headers.set("Content-Type", "application/json");
                        }
                        Value map = Value::map();
                        map.set("followRedirects", options.followRedirects).set("method", options.method).set("headers", headers);
                        if (hasBody)
                        {
                                map.set("body", options.json ? json::encode(*options.json) : *options.body);
                        }
                        if (options.timeoutMs)
                        {
                                map.set("timeout", *options.timeoutMs);
                        }
                        detail::State & s = detail::state();
                        if (!s.hearingHttp)
                        {
                                s.hearingHttp = true;
                                __engine_listen(0, 0, "@http", 5, 1);
                        }
                        std::optional<Value> id = detail::service("http.request", { url, map });
                        if (!id || !id->isNumber())
                        {
                                return detail::ready(HttpResponse{ 0, {}, "", "the server's http client gave no request id" });
                        }
                        auto waiting = std::make_shared<detail::Waiting<HttpResponse>>();
                        s.requests[id->asInt()] = waiting;
                        return detail::await(waiting);
                }

                inline Task<HttpResponse> get(std::string url, HttpOptions options = {})
                {
                        options.method = "GET";
                        return request(std::move(url), std::move(options));
                }

                inline Task<HttpResponse> post(std::string url, HttpOptions options = {})
                {
                        options.method = "POST";
                        return request(std::move(url), std::move(options));
                }
        }

        inline std::optional<std::string> getPlayerName(int playerId)
        {
                if (!detail::playerExists(playerId))
                {
                        return detail::missing<std::string>("not-found");
                }
                return detail::succeed(std::optional<std::string>(detail::ask("players", "name", { playerId }).asText()));
        }

        inline std::optional<std::string> getPlayerIdentifier(int playerId, std::string_view type)
        {
                if (!detail::playerExists(playerId))
                {
                        return detail::missing<std::string>("not-found");
                }
                if (type != "key" && type != "name")
                {
                        return detail::missing<std::string>("unavailable");
                }
                return detail::succeed(std::optional<std::string>(detail::ask("players", type == "key" ? "identifier" : "name", { playerId }).asText()));
        }

        inline std::optional<int64_t> getPlayerPed(int playerId)
        {
                int64_t ped = detail::ask("players", "ped", { playerId }).asInt();
                return ped ? detail::succeed(std::optional<int64_t>(ped)) : detail::missing<int64_t>("not-found");
        }

        inline std::optional<int> getPlayerDimension(int playerId)
        {
                if (!detail::playerExists(playerId))
                {
                        return detail::missing<int>("not-found");
                }
                return detail::succeed(std::optional<int>((int)detail::ask("players", "dimension", { playerId }).asInt()));
        }

        inline std::optional<int64_t> createEntity(std::string_view type, Value model, Vector3 position, CreateEntityOptions options = {})
        {
                int kind = type == "object" ? 1 : type == "vehicle" ? 2 : type == "ped" ? 3 : 0;
                if (!kind || !(model.isText() ? !model.text.empty() : model.asInt() != 0))
                {
                        return detail::missing<int64_t>("invalid");
                }
                if (options.owner && !detail::playerExists(*options.owner))
                {
                        return detail::missing<int64_t>("not-found");
                }
                std::optional<int> placed = options.owner ? getPlayerDimension(*options.owner) : std::nullopt;
                if (options.owner && options.dimension && options.dimension != placed)
                {
                        return detail::missing<int64_t>("invalid");
                }
                std::optional<int> dimension = options.dimension ? options.dimension : placed;
                int64_t id = detail::ask("entities", "create", { kind, model, position.x, position.y, position.z, options.heading, Value(dimension), Value(options.owner) }).asInt();
                return id ? detail::succeed(std::optional<int64_t>(id)) : detail::missing<int64_t>("invalid");
        }

        inline bool entityExists(int64_t netId)
        {
                return detail::ask("entities", "exists", { netId }).asBool();
        }

        inline bool deleteEntity(int64_t netId)
        {
                if (!entityExists(netId))
                {
                        return detail::fail("not-found");
                }
                return detail::ask("entities", "destroy", { netId }).asBool() ? detail::succeed(true) : detail::fail("invalid");
        }

        inline std::optional<Vector3> getEntityCoords(int64_t netId)
        {
                std::optional<Vector3> at = detail::ask("entities", "position", { netId }).asVector3();
                return at ? detail::succeed(at) : detail::missing<Vector3>("not-found");
        }

        inline std::optional<Vector3> getEntityRotation(int64_t netId)
        {
                std::optional<Vector3> rotation = detail::ask("entities", "rotation", { netId }).asVector3();
                return rotation ? detail::succeed(rotation) : detail::missing<Vector3>("not-found");
        }

        inline std::optional<float> getEntityHeading(int64_t netId)
        {
                std::optional<Vector3> rotation = getEntityRotation(netId);
                return rotation ? std::optional<float>(detail::heading(rotation->z)) : std::nullopt;
        }

        inline std::optional<uint32_t> getEntityModel(int64_t netId)
        {
                if (!entityExists(netId))
                {
                        return detail::missing<uint32_t>("not-found");
                }
                return detail::succeed(std::optional<uint32_t>((uint32_t)detail::ask("entities", "model", { netId }).asInt()));
        }

        inline std::optional<std::string> getEntityType(int64_t netId)
        {
                const char * const types[] = { "", "object", "vehicle", "ped", "blip", "marker", "checkpoint", "label", "pickup" };
                int64_t kind = detail::ask("entities", "kind", { netId }).asInt();
                if (kind > 0 && kind < 9)
                {
                        return detail::succeed(std::optional<std::string>(types[kind]));
                }
                return detail::missing<std::string>("not-found");
        }

        inline std::optional<int> getEntityDimension(int64_t netId)
        {
                if (!entityExists(netId))
                {
                        return detail::missing<int>("not-found");
                }
                return detail::succeed(std::optional<int>((int)detail::ask("entities", "dimension", { netId }).asInt()));
        }

        inline std::optional<EntitySyncState> getEntitySyncState(int64_t netId)
        {
                std::optional<Vector3> at = getEntityCoords(netId);
                std::optional<Vector3> rotation = at ? getEntityRotation(netId) : std::nullopt;
                if (!rotation)
                {
                        return std::nullopt;
                }
                EntitySyncState state{ *at, *rotation, detail::heading(rotation->z) };
                std::optional<Value> answer = getEntityType(netId) == "vehicle" ? detail::service("entities.vehicleReport", { netId }) : std::nullopt;
                if (answer && answer->size() == 2 && (*answer)[1].isMap())
                {
                        const Value & report = (*answer)[1];
                        state.engineHealth = (float)report["engineHealth"].asFloat();
                        state.bodyHealth = (float)report["bodyHealth"].asFloat();
                        state.petrolTankHealth = (float)report["petrolTankHealth"].asFloat();
                        state.dirtLevel = (float)report["dirtLevel"].asFloat();
                        state.wrecked = report["wrecked"].asBool();
                }
                return detail::succeed(std::optional<EntitySyncState>(state));
        }

        inline std::optional<VehicleProperties> getVehicleProperties(int64_t netId)
        {
                std::optional<Value> report = detail::vehicleReport(netId);
                if (!report)
                {
                        return std::nullopt;
                }
                const Value & look = (*report)["look"];
                if (!look.isMap())
                {
                        return detail::missing<VehicleProperties>("unavailable");
                }
                VehicleProperties properties{ (uint32_t)(*report)["model"].asInt(), look["plate"].asText(), (int)look["plateStyle"].asInt(), (int)look["windowTint"].asInt(), (int)look["livery"].asInt(), (int)look["primaryColor"].asInt(), (int)look["secondaryColor"].asInt(), (int)look["pearlescentColor"].asInt(), (int)look["wheelColor"].asInt(), detail::modsOf(look) };
                return detail::succeed(std::optional<VehicleProperties>(properties));
        }

        inline std::optional<VehicleMods> getVehicleMods(int64_t netId)
        {
                std::optional<Value> look = detail::vehicleLook(netId);
                return look ? detail::succeed(std::optional<VehicleMods>(detail::modsOf(*look))) : std::nullopt;
        }

        inline std::optional<int> getVehicleMod(int64_t netId, int slot)
        {
                std::optional<VehicleModSlot> found = detail::modSlot(netId, slot);
                return found ? std::optional<int>(found->index) : std::nullopt;
        }

        inline std::optional<int> getNumVehicleMods(int64_t netId, int slot)
        {
                std::optional<VehicleModSlot> found = detail::modSlot(netId, slot);
                return found ? std::optional<int>(found->count) : std::nullopt;
        }

        inline std::optional<std::string> getVehicleNumberPlateText(int64_t netId)
        {
                std::optional<Value> look = detail::vehicleLook(netId);
                return look ? detail::succeed(std::optional<std::string>((*look)["plate"].asText())) : std::nullopt;
        }

        inline std::optional<std::vector<uint32_t>> getVehicleModItems(int64_t netId)
        {
                std::optional<Value> report = detail::vehicleReport(netId);
                if (!report)
                {
                        return std::nullopt;
                }
                if (!(*report)["modItems"].isArray())
                {
                        return detail::missing<std::vector<uint32_t>>("unavailable");
                }
                std::vector<uint32_t> items;
                for (const Value & item : (*report)["modItems"].items)
                {
                        items.push_back((uint32_t)item.asInt());
                }
                return detail::succeed(std::optional<std::vector<uint32_t>>(items));
        }

        inline bool setVehicleColors(int64_t netId, int primary, int secondary)
        {
                return detail::vehicleSetting(netId, "colors", { primary, secondary });
        }

        inline bool setVehicleColorCombination(int64_t netId, int index)
        {
                return detail::vehicleSetting(netId, "colorCombination", { index });
        }

        inline bool setVehicleCustomPrimaryColor(int64_t netId, Value color)
        {
                return detail::vehicleSetting(netId, "customPrimaryColor", { std::move(color) });
        }

        inline bool setVehicleCustomSecondaryColor(int64_t netId, Value color)
        {
                return detail::vehicleSetting(netId, "customSecondaryColor", { std::move(color) });
        }

        inline bool setVehicleDirtLevel(int64_t netId, float level)
        {
                return detail::vehicleSetting(netId, "dirtLevel", { level });
        }

        inline bool setVehicleBodyHealth(int64_t netId, float health)
        {
                return detail::vehicleSetting(netId, "bodyHealth", { health });
        }

        inline bool setVehicleEngineHealth(int64_t netId, float health)
        {
                return detail::vehicleSetting(netId, "engineHealth", { health });
        }

        inline bool setVehiclePetrolTankHealth(int64_t netId, float health)
        {
                return detail::vehicleSetting(netId, "petrolTankHealth", { health });
        }

        inline bool setVehicleTyreBurst(int64_t netId, int tyre, bool onRim = false)
        {
                return detail::vehicleSetting(netId, "tyre", { tyre, onRim ? 2 : 1 });
        }

        inline bool setVehicleTyreFixed(int64_t netId, int tyre)
        {
                return detail::vehicleSetting(netId, "tyre", { tyre, 0 });
        }

        inline std::optional<bool> isVehicleTyreBurst(int64_t netId, int tyre, bool onRim = false)
        {
                std::optional<Value> report = tyre >= 0 && tyre <= 7 ? detail::vehicleReport(netId) : std::nullopt;
                if (!report || !(*report)[onRim ? "tyresOnRim" : "tyresBurst"].isNumber())
                {
                        return std::nullopt;
                }
                return (((*report)[onRim ? "tyresOnRim" : "tyresBurst"].asInt() >> tyre) & 1) == 1;
        }

        inline bool setVehicleDoorBroken(int64_t netId, int door, bool deleteDoor = false)
        {
                return detail::vehicleSetting(netId, "doorBroken", { door, deleteDoor });
        }

        inline bool setVehicleDoorsLocked(int64_t netId, int status)
        {
                return detail::vehicleSetting(netId, "doorsLocked", { status });
        }

        inline bool setVehicleAlarm(int64_t netId, bool enabled)
        {
                return detail::vehicleSetting(netId, "alarm", { enabled });
        }

        inline bool setVehicleNumberPlateText(int64_t netId, std::string_view text)
        {
                return detail::vehicleSetting(netId, "plateText", { std::string(text) });
        }

        inline bool setVehicleModItems(int64_t netId, const std::vector<uint32_t> & items)
        {
                Value list = Value::array();
                for (uint32_t item : items)
                {
                        list.push(Value((int64_t)item));
                }
                return detail::vehicleSetting(netId, "modItems", { list });
        }

        inline bool setPlayerDimension(int playerId, int dimension)
        {
                if (!detail::dimensionValid(dimension))
                {
                        return detail::fail("invalid");
                }
                return detail::sent(detail::ask("players", "setDimension", { playerId, dimension }).asBool());
        }

        inline bool setEntityDimension(int64_t netId, int dimension)
        {
                if (!detail::dimensionValid(dimension) || (netId > 0x40000000 && detail::playerExists((int)(netId - 0x40000000))))
                {
                        return detail::fail("invalid");
                }
                return detail::sent(detail::ask("entities", "setDimension", { netId, dimension }).asBool());
        }

        inline std::vector<int> getPlayersInDimension(int dimension)
        {
                std::optional<Value> found = detail::dimensionValid(dimension) ? detail::service("players.inDimension", { dimension }) : std::nullopt;
                std::vector<int> out;
                for (const Value & id : found ? found->items : Args{})
                {
                        out.push_back((int)id.asInt());
                }
                return out;
        }

        inline bool setDimensionPopulation(int dimension, bool enabled)
        {
                if (!detail::dimensionValid(dimension))
                {
                        return detail::fail("invalid");
                }
                return detail::ask("entities", "setDimensionPopulation", { dimension, enabled }).asBool() ? detail::succeed(true) : detail::fail("invalid");
        }

        inline std::optional<bool> isDimensionPopulationEnabled(int dimension)
        {
                if (!detail::dimensionValid(dimension))
                {
                        return detail::missing<bool>("invalid");
                }
                return detail::succeed(std::optional<bool>(detail::ask("entities", "dimensionPopulation", { dimension }).asInt() == 1));
        }

        inline bool setPlayerModel(int playerId, Value model)
        {
                return detail::sent(detail::ask("players", "setModel", { playerId, std::move(model) }).asBool());
        }

        inline bool setPlayerControl(int playerId, bool enabled, int flags = 0)
        {
                return detail::sent(detail::ask("players", "setControl", { playerId, enabled, flags }).asBool());
        }

        inline bool setPlayerInvincible(int playerId, bool invincible)
        {
                return detail::sent(detail::ask("players", "setInvincible", { playerId, invincible }).asBool());
        }

        inline bool setPlayerWantedLevel(int playerId, int level, bool delayed = false)
        {
                if (level < 0 || level > 5)
                {
                        return detail::fail("invalid");
                }
                return detail::sent(detail::ask("players", "setWantedLevel", { playerId, level, delayed }).asBool());
        }

        inline bool clearPlayerWantedLevel(int playerId)
        {
                return setPlayerWantedLevel(playerId, 0);
        }

        inline bool setEntityCoords(int64_t netId, Vector3 position, bool clearArea = false, bool keepVehicle = false, bool noOffset = false)
        {
                if (keepVehicle && noOffset)
                {
                        return detail::fail("invalid");
                }
                return detail::vehicleSetting(netId, "coords", { position.x, position.y, position.z, (clearArea ? 1 : 0) | (keepVehicle ? 2 : 0) | (noOffset ? 4 : 0) });
        }

        inline bool setEntityRotation(int64_t netId, Vector3 rotation)
        {
                return detail::vehicleSetting(netId, "rotation", { rotation.x, rotation.y, rotation.z });
        }

        inline bool setEntityHeading(int64_t netId, float heading)
        {
                return detail::vehicleSetting(netId, "heading", { heading });
        }

        inline bool setEntityVelocity(int64_t netId, Vector3 velocity)
        {
                return detail::vehicleSetting(netId, "velocity", { velocity.x, velocity.y, velocity.z });
        }

        inline bool setEntityFrozen(int64_t netId, bool frozen)
        {
                return detail::vehicleSetting(netId, "frozen", { frozen });
        }

        inline std::optional<int> getEntityHealth(int64_t netId)
        {
                std::optional<Value> state = detail::entityState(netId);
                return state && (*state)["health"].isNumber() ? detail::succeed(std::optional<int>((int)(*state)["health"].asInt())) : detail::missing<int>("not-found");
        }

        inline std::optional<bool> isEntityFrozen(int64_t netId)
        {
                std::optional<Value> state = detail::entityState(netId);
                return state && (*state)["frozen"].kind == Kind::Bool ? detail::succeed(std::optional<bool>((*state)["frozen"].flag)) : detail::missing<bool>("not-found");
        }

        inline std::optional<Vector3> getEntityVelocity(int64_t netId)
        {
                std::optional<Value> state = detail::entityState(netId);
                std::optional<Vector3> velocity = state ? (*state)["velocity"].asVector3() : std::nullopt;
                return velocity ? detail::succeed(velocity) : detail::missing<Vector3>("not-found");
        }

        inline std::optional<float> getEntitySpeed(int64_t netId)
        {
                std::optional<Vector3> velocity = getEntityVelocity(netId);
                return velocity ? std::optional<float>(velocity->length()) : std::nullopt;
        }

        inline std::optional<std::vector<VehicleOccupant>> getVehicleOccupants(int64_t vehicle)
        {
                std::optional<Value> state = detail::entityState(vehicle);
                if (!state || !(*state)["occupants"].isArray())
                {
                        return detail::missing<std::vector<VehicleOccupant>>("not-found");
                }
                std::vector<VehicleOccupant> occupants;
                for (const Value & seat : (*state)["occupants"].items)
                {
                        occupants.push_back({ (int)seat[0].asInt(), seat[1].asInt() });
                }
                return detail::succeed(std::optional<std::vector<VehicleOccupant>>(occupants));
        }

        inline std::vector<int64_t> getEntities(EntityQueryOptions options = {})
        {
                return detail::query(std::nullopt, -1, detail::typesOf(options.types), options.dimension);
        }

        inline std::vector<int64_t> getEntitiesInRadius(Vector3 position, float radius, EntityQueryOptions options = {})
        {
                return radius < 0 ? std::vector<int64_t>{} : detail::query(position, radius, detail::typesOf(options.types), options.dimension);
        }

        inline std::optional<int64_t> getClosestEntity(Vector3 position, EntityQueryOptions options = {})
        {
                std::vector<int64_t> found = detail::query(position, options.maxRadius > 0 ? options.maxRadius : -1, detail::typesOf(options.types), options.dimension);
                return found.empty() ? std::nullopt : std::optional<int64_t>(found[0]);
        }

        inline std::optional<int> getClosestPlayer(Vector3 position, EntityQueryOptions options = {})
        {
                std::vector<int64_t> found = detail::query(position, options.maxRadius > 0 ? options.maxRadius : -1, 16, options.dimension);
                return found.empty() ? std::nullopt : std::optional<int>((int)found[0]);
        }

        inline std::optional<int> getEntityOwner(int64_t netId)
        {
                int64_t owner = detail::ask("entities", "owner", { netId }).asInt();
                return owner ? std::optional<int>((int)owner) : std::nullopt;
        }

        inline bool setEntityOwner(int64_t netId, std::optional<int> playerId)
        {
                return detail::ownership(netId, "owner", Value(playerId));
        }

        inline bool setEntityOwnerPolicy(int64_t netId, std::string_view policy)
        {
                return detail::ownership(netId, "ownerPolicy", std::string(policy));
        }

        inline bool setEntityLifePolicy(int64_t netId, std::string_view policy)
        {
                return detail::ownership(netId, "lifePolicy", std::string(policy));
        }

        inline std::optional<int64_t> getVehiclePedIsIn(int64_t ped)
        {
                int64_t vehicle = detail::ask("entities", "vehicleOf", { ped }).asInt();
                return vehicle ? std::optional<int64_t>(vehicle) : std::nullopt;
        }

        inline std::optional<int64_t> getPedInVehicleSeat(int64_t vehicle, int seat)
        {
                int64_t ped = detail::ask("entities", "pedInSeat", { vehicle, seat }).asInt();
                return ped ? std::optional<int64_t>(ped) : std::nullopt;
        }

        inline Value getPlayerMeta(int playerId, std::string_view key)
        {
                return detail::metaGet("player:" + std::to_string(playerId), key);
        }

        inline Value getEntityMeta(int64_t netId, std::string_view key)
        {
                return detail::metaGet("entity:" + std::to_string(netId), key);
        }

        inline Value getGlobalMeta(std::string_view key)
        {
                return detail::metaGet("global", key);
        }

        inline bool setPlayerMeta(int playerId, std::string_view key, Value value, std::string_view seen = "everyone")
        {
                return detail::metaSet("player:" + std::to_string(playerId), key, std::move(value), seen);
        }

        inline bool setEntityMeta(int64_t netId, std::string_view key, Value value, std::string_view seen = "everyone")
        {
                return detail::metaSet("entity:" + std::to_string(netId), key, std::move(value), seen);
        }

        inline bool setGlobalMeta(std::string_view key, Value value, std::string_view seen = "everyone")
        {
                return detail::metaSet("global", key, std::move(value), seen);
        }

        inline bool hasPlayerMeta(int playerId, std::string_view key)
        {
                return detail::metaHas("player:" + std::to_string(playerId), key);
        }

        inline bool hasEntityMeta(int64_t netId, std::string_view key)
        {
                return detail::metaHas("entity:" + std::to_string(netId), key);
        }

        inline bool hasGlobalMeta(std::string_view key)
        {
                return detail::metaHas("global", key);
        }

        inline std::vector<std::string> getPlayerMetaKeys(int playerId)
        {
                return detail::metaKeys("player:" + std::to_string(playerId));
        }

        inline std::vector<std::string> getEntityMetaKeys(int64_t netId)
        {
                return detail::metaKeys("entity:" + std::to_string(netId));
        }

        inline std::vector<std::string> getGlobalMetaKeys()
        {
                return detail::metaKeys("global");
        }

        inline Off onMetaChange(std::function<void(const std::string & scope, std::optional<int64_t> target, const std::string & key, const Value & value, std::optional<int> source)> handler, MetaFilter filter = {})
        {
                uint64_t id = detail::listen(0, false, "@state", detail::Listener{ 0, [handler, filter](int, const Args & args)
                {
                        std::string bag = argument<std::string>(args, 0), key = argument<std::string>(args, 1), by = argument<std::string>(args, 3);
                        std::string scope;
                        std::optional<int64_t> target;
                        if (bag == "global")
                        {
                                scope = "global";
                        }
                        for (const char * prefix : { "player", "entity" })
                        {
                                std::string head = std::string(prefix) + ":";
                                if (bag.starts_with(head) && bag.size() > head.size())
                                {
                                        scope = prefix;
                                        target = std::strtoll(bag.c_str() + head.size(), nullptr, 10);
                                }
                        }
                        if (scope.empty() || (filter.scope && *filter.scope != scope) || (filter.key && *filter.key != key) || (filter.target && filter.target != target))
                        {
                                return;
                        }
                        std::optional<int> source = by.starts_with("player:") ? std::optional<int>(std::atoi(by.c_str() + 7)) : std::nullopt;
                        handler(scope, target, key, args.size() > 2 ? args[2] : Value(), source);
                }, nullptr });
                return [id] { return detail::unlisten(0, false, "@state", id); };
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
                                std::string invoker = source ? getPlayerName(player).value_or("") : "console";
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

        inline std::string executeCommand(std::optional<int> source, std::string_view line)
        {
                std::optional<Value> result = detail::service("commands.execute", { std::string(line), Value(source) });
                if (result && result->asBool())
                {
                        return "ok";
                }
                std::string reason = result ? result->asText() : std::string();
                return reason == "unknown" || reason == "denied" || reason == "invalid" ? reason : "unknown";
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

        template<typename... T>
        std::optional<Args> native(std::string_view space, std::string_view name, T &&... args)
        {
                return detail::native(space, name, Args{ Value(std::forward<T>(args))... });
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
