#pragma once

#include "api.h"

namespace engine
{
        struct CommandInfo
        {
                std::string name;
                std::string help;
                bool players = false;
                std::string resource;
        };

        inline std::vector<CommandInfo> getCommands()
        {
                std::optional<Value> entries = detail::service("commands.list", {});
                std::vector<CommandInfo> out;
                for (const Value & entry : entries ? entries->items : Args{})
                {
                        out.push_back({ entry["name"].asText(), entry["help"].asText(), entry["players"].asBool(), entry["resource"].asText() });
                }
                return out;
        }

        namespace server
        {
                inline int64_t uptime()
                {
                        return detail::ask("server", "uptime", {}).asInt();
                }

                inline std::string hostname()
                {
                        return detail::ask("server", "hostname", {}).asText();
                }

                inline int maxPlayers()
                {
                        return (int)detail::ask("server", "maxPlayers", {}).asInt();
                }
        }

        namespace world
        {
                inline bool contains(float x, float y, float z)
                {
                        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && x >= -16000.0f && x <= 16000.0f && y >= -16000.0f && y <= 16000.0f && z >= -1000.0f && z <= 3000.0f;
                }
        }

        namespace resources
        {
                struct FileStat
                {
                        bool folder = false;
                        int64_t size = 0;
                        int64_t modifiedMs = 0;
                };

                inline std::optional<std::string> loadFile(std::string_view resource, std::string_view path)
                {
                        std::optional<Value> file = detail::service("resources.loadFile", { std::string(resource), std::string(path), true });
                        return file && !file->isNil() ? std::optional<std::string>(file->asText()) : std::nullopt;
                }

                inline bool saveFile(std::string_view path, std::string_view bytes)
                {
                        return detail::service("resources.saveFile", { std::string(path), Value::bytes(bytes) }).has_value();
                }

                inline bool deleteFile(std::string_view path)
                {
                        std::optional<Value> deleted = detail::service("resources.saveFile", { std::string(path), Value() });
                        return deleted && deleted->asBool();
                }

                inline bool appendFile(std::string_view path, std::string_view bytes)
                {
                        return detail::service("resources.appendFile", { std::string(path), Value::bytes(bytes) }).has_value();
                }

                inline bool renameFile(std::string_view path, std::string_view newPath)
                {
                        return detail::service("resources.renameFile", { std::string(path), std::string(newPath) }).has_value();
                }

                inline std::optional<std::vector<std::string>> listFiles(std::string_view resource, std::string_view folder = "")
                {
                        std::optional<Value> names = detail::service("resources.listFiles", { std::string(resource), std::string(folder) });
                        return names && names->isArray() ? std::optional<std::vector<std::string>>(to<std::vector<std::string>>(*names)) : std::nullopt;
                }

                inline std::optional<FileStat> statFile(std::string_view resource, std::string_view path)
                {
                        std::optional<Value> fields = detail::service("resources.statFile", { std::string(resource), std::string(path) });
                        if (!fields || !fields->isMap())
                        {
                                return std::nullopt;
                        }
                        return FileStat{ (*fields)["folder"].asBool(), (*fields)["size"].asInt(), (int64_t)(*fields)["mtimeMs"].asFloat() };
                }

                inline bool keep(Value value)
                {
                        return detail::service("resource.keep", { std::move(value) }).has_value();
                }

                inline Value kept()
                {
                        return detail::service("resource.kept", {}).value_or(Value());
                }

                inline Off onServerResourceStart(std::function<void(std::string resource)> handler)
                {
                        return on("serverResourceStart", std::move(handler));
                }

                inline Off onServerResourceStop(std::function<void(std::string resource)> handler)
                {
                        return on("serverResourceStop", std::move(handler));
                }
        }

        namespace state
        {
                inline bool set(std::string_view bag, std::string_view key, Value value, std::string_view seen = "everyone")
                {
                        std::optional<Value> done = detail::service("state.set", { std::string(bag), std::string(key), std::move(value), std::string(seen) });
                        return done && done->asBool();
                }

                inline Value get(std::string_view bag, std::string_view key)
                {
                        return detail::service("state.get", { std::string(bag), std::string(key) }).value_or(Value());
                }

                inline bool has(std::string_view bag, std::string_view key)
                {
                        std::optional<Value> found = detail::service("state.has", { std::string(bag), std::string(key) });
                        return found && found->asBool();
                }

                inline std::vector<std::string> keys(std::string_view bag)
                {
                        std::optional<Value> list = detail::service("state.keys", { std::string(bag) });
                        return list ? to<std::vector<std::string>>(*list) : std::vector<std::string>{};
                }

                inline Off onChange(std::optional<std::string> bag, std::optional<std::string> key, std::function<void(const std::string & bag, const std::string & key, const Value & value, const std::string & by)> handler)
                {
                        uint64_t id = detail::listen(0, false, "@state", detail::Listener{ 0, [bag, key, handler](int, const Args & args)
                        {
                                std::string changedBag = argument<std::string>(args, 0), changedKey = argument<std::string>(args, 1);
                                if ((!bag || changedBag == *bag || changedBag.starts_with(*bag + ":")) && (!key || changedKey == *key))
                                {
                                        handler(changedBag, changedKey, args.size() > 2 ? args[2] : Value(), argument<std::string>(args, 3));
                                }
                        }, nullptr });
                        return [id] { return detail::unlisten(0, false, "@state", id); };
                }
        }

        namespace players
        {
                struct State
                {
                        std::optional<Vector3> position;
                        float heading = 0.0f;
                        int health = 0;
                        int armour = 0;
                        int model = 0;
                        int weapon = 0;
                        int ammo = 0;
                        int clip = 0;
                        bool dead = false;
                        bool inVehicle = false;
                        int seat = 0;
                        int vehicleModel = 0;
                        std::string vehicleType;
                        int64_t lastHeard = 0;
                };

                template<typename... T>
                Value invoke(std::string_view name, T &&... args)
                {
                        return detail::ask("players", name, Args{ Value(std::forward<T>(args))... });
                }

                struct Deferral
                {
                        int player = 0;

                        bool defer() const
                        {
                                return invoke("deferConnecting", player).asBool();
                        }

                        bool update(std::string_view text) const
                        {
                                return invoke("updateConnecting", player, std::string(text)).asBool();
                        }

                        bool done() const
                        {
                                return invoke("doneConnecting", player).asBool();
                        }

                        bool refuse(std::string_view reason = "") const
                        {
                                return invoke("refuseConnecting", player, std::string(reason)).asBool();
                        }
                };

                inline int count()
                {
                        return (int)invoke("count").asInt();
                }

                inline bool exists(int player)
                {
                        return invoke("exists", player).asBool();
                }

                inline bool admin(int player)
                {
                        return invoke("admin", player).asBool();
                }

                inline bool kick(int player, std::string_view reason = "")
                {
                        return invoke("kick", player, std::string(reason)).asBool();
                }

                inline std::optional<Vector3> position(int player)
                {
                        return invoke("position", player).asVector3();
                }

                inline float heading(int player)
                {
                        return (float)invoke("heading", player).asFloat();
                }

                inline bool inVehicle(int player)
                {
                        return invoke("inVehicle", player).asBool();
                }

                inline int seat(int player)
                {
                        return (int)invoke("seat", player).asInt();
                }

                inline bool dead(int player)
                {
                        return invoke("dead", player).asBool();
                }

                inline int health(int player)
                {
                        return (int)invoke("health", player).asInt();
                }

                inline int armour(int player)
                {
                        return (int)invoke("armour", player).asInt();
                }

                inline int model(int player)
                {
                        return (int)invoke("model", player).asInt();
                }

                inline int weapon(int player)
                {
                        return (int)invoke("weapon", player).asInt();
                }

                inline int ammo(int player)
                {
                        return (int)invoke("ammo", player).asInt();
                }

                inline int clip(int player)
                {
                        return (int)invoke("clip", player).asInt();
                }

                inline int64_t lastHeard(int player)
                {
                        return invoke("lastHeard", player).asInt();
                }

                inline int vehicleModel(int player)
                {
                        return (int)invoke("vehicleModel", player).asInt();
                }

                inline std::optional<Vector3> vehiclePosition(int player)
                {
                        return invoke("vehiclePosition", player).asVector3();
                }

                inline std::string vehicleType(int player)
                {
                        return invoke("vehicleType", player).asText();
                }

                inline bool teleport(int player, Vector3 position, std::optional<float> heading = std::nullopt)
                {
                        return invoke("teleport", player, position.x, position.y, position.z, Value(heading)).asBool();
                }

                inline bool setHealth(int player, int health)
                {
                        return invoke("setHealth", player, health).asBool();
                }

                inline bool setArmour(int player, int armour)
                {
                        return invoke("setArmour", player, armour).asBool();
                }

                inline bool setProofs(int player, int flags)
                {
                        return invoke("setProofs", player, flags).asBool();
                }

                inline bool setModel(int player, Value model)
                {
                        return invoke("setModel", player, std::move(model)).asBool();
                }

                inline bool giveWeapon(int player, Value weapon, int ammo, bool equip = false)
                {
                        return invoke("giveWeapon", player, std::move(weapon), ammo, equip).asBool();
                }

                inline bool allowWeapon(int player, Value weapon, bool allow)
                {
                        return invoke("allowWeapon", player, std::move(weapon), allow).asBool();
                }

                inline bool removeWeapon(int player, Value weapon)
                {
                        return invoke("removeWeapon", player, std::move(weapon)).asBool();
                }

                inline bool removeAllWeapons(int player)
                {
                        return invoke("removeAllWeapons", player).asBool();
                }

                inline bool setAmmo(int player, Value weapon, int ammo)
                {
                        return invoke("setAmmo", player, std::move(weapon), ammo).asBool();
                }

                inline bool hasWaypoint(int player)
                {
                        return invoke("hasWaypoint", player).asBool();
                }

                inline std::optional<Vector2> waypoint(int player)
                {
                        std::optional<Vector3> at = invoke("waypoint", player).asVector3();
                        return at ? std::optional<Vector2>(Vector2{ at->x, at->y }) : std::nullopt;
                }

                inline std::optional<State> state(int player)
                {
                        std::optional<Value> found = detail::service("players.state", { player });
                        if (!found || !found->isMap())
                        {
                                return std::nullopt;
                        }
                        const Value & s = *found;
                        return State{ s["position"].asVector3(), (float)s["heading"].asFloat(), (int)s["health"].asInt(), (int)s["armour"].asInt(), (int)s["model"].asInt(), (int)s["weapon"].asInt(), (int)s["ammo"].asInt(), (int)s["clip"].asInt(), s["dead"].asBool(), s["inVehicle"].asBool(), (int)s["seat"].asInt(), (int)s["vehicleModel"].asInt(), s["vehicleType"].asText(), s["lastHeard"].asInt() };
                }

                inline Off onJoining(std::function<void(int player, std::string name, std::string identifier)> handler)
                {
                        return on("playerJoining", std::move(handler));
                }

                inline Off onSpawned(std::function<void(int player)> handler)
                {
                        return on("playerSpawned", std::move(handler));
                }

                inline Off onDropped(std::function<void(int player, std::string reason)> handler)
                {
                        return on("playerDropped", std::move(handler));
                }

                inline Off onModelChange(std::function<void(int player, int model, int oldModel)> handler)
                {
                        return on("playerModelChange", std::move(handler));
                }

                inline Off onWeaponChange(std::function<void(int player, int weapon, int oldWeapon)> handler)
                {
                        return on("weaponChange", std::move(handler));
                }

                inline Off onEnterVehicle(std::function<void(int player, int vehicleModel, int seat, std::string vehicleType)> handler)
                {
                        return on("playerEnterVehicle", std::move(handler));
                }

                inline Off onLeftVehicle(std::function<void(int player, int vehicleModel, int seat, std::string vehicleType)> handler)
                {
                        return on("playerLeftVehicle", std::move(handler));
                }

                inline Off onChangeVehicleSeat(std::function<void(int player, int vehicleModel, int seat, int oldSeat, std::string vehicleType)> handler)
                {
                        return on("playerChangeVehicleSeat", std::move(handler));
                }

                inline Off onDamaged(std::function<void(int player, int damage, int armour, int weapon, std::string attacker, int attackerModel)> handler)
                {
                        return on("playerDamaged", std::move(handler));
                }

                inline Off onDeath(std::function<void(int player, int cause)> handler)
                {
                        return on("playerDeath", [handler](const Args & args) { handler(argument<int>(args, 0), argument<int>(args, 2)); });
                }

                inline Off onRespawn(std::function<void(int player)> handler)
                {
                        return on("playerRespawn", std::move(handler));
                }

                inline Off onWaypointCreated(std::function<void(int player, float x, float y)> handler)
                {
                        return on("waypointCreated", std::move(handler));
                }

                inline Off onWaypointReached(std::function<void(int player, float x, float y)> handler)
                {
                        return on("waypointReached", std::move(handler));
                }

                inline Off onWaypointRemoved(std::function<void(int player, float x, float y)> handler)
                {
                        return on("waypointRemoved", std::move(handler));
                }

                inline Off onConnecting(std::function<void(int player, const std::string & name, const std::string & identifier, Deferral deferral)> handler)
                {
                        return on("playerConnecting", [handler](const Args & args)
                        {
                                int player = argument<int>(args, 0);
                                handler(player, argument<std::string>(args, 1), argument<std::string>(args, 2), Deferral{ player });
                        });
                }
        }

        namespace colshapes
        {
                inline int createSphere(Vector3 center, float radius)
                {
                        return (int)detail::ask("colshapes", "createSphere", { center.x, center.y, center.z, radius }).asInt();
                }

                inline bool destroy(int colshape)
                {
                        return detail::ask("colshapes", "destroy", { colshape }).asBool();
                }

                inline bool exists(int colshape)
                {
                        return detail::ask("colshapes", "exists", { colshape }).asBool();
                }

                inline bool isInside(int colshape, int player)
                {
                        return detail::ask("colshapes", "isInside", { colshape, player }).asBool();
                }

                inline Off onEnter(std::function<void(int player, int colshape)> handler)
                {
                        return on("playerEnterColshape", std::move(handler));
                }

                inline Off onExit(std::function<void(int player, int colshape)> handler)
                {
                        return on("playerLeftColshape", std::move(handler));
                }
        }

        namespace db
        {
                struct Changes
                {
                        int64_t changes = 0;
                        int64_t lastId = 0;
                };

                struct Statement
                {
                        std::string sql;
                        Args parameters;
                };

                struct Outcome : Changes
                {
                        std::vector<Value> rows;
                };
        }

        namespace detail
        {
                template<typename... T>
                Args dbStatement(std::string_view sql, T &&... parameters)
                {
                        return Args{ std::string(sql), Value(std::forward<T>(parameters))... };
                }

                inline db::Changes dbChanges(const Value & value)
                {
                        return { value["changes"].asInt(), value["lastId"].asInt() };
                }

                inline std::vector<Value> dbRows(const Value & value)
                {
                        std::vector<Value> out;
                        for (const Value & row : value.items)
                        {
                                if (row.isMap())
                                {
                                        out.push_back(row);
                                }
                        }
                        return out;
                }

                inline Value dbStatements(const std::vector<db::Statement> & list)
                {
                        Value out = Value::array();
                        for (const db::Statement & each : list)
                        {
                                Args args{ each.sql };
                                args.insert(args.end(), each.parameters.begin(), each.parameters.end());
                                out.push(Value(std::move(args)));
                        }
                        return out;
                }

                inline std::vector<db::Outcome> dbOutcomes(const Value & value)
                {
                        std::vector<db::Outcome> out;
                        for (const Value & entry : value.items)
                        {
                                out.push_back({ dbChanges(entry), dbRows(entry["rows"]) });
                        }
                        return out;
                }
        }

        namespace db
        {
                template<typename... T>
                std::optional<std::vector<Value>> query(std::string_view sql, T &&... parameters)
                {
                        std::optional<Value> answer = detail::service("db.query", detail::dbStatement(sql, std::forward<T>(parameters)...));
                        return answer ? std::optional<std::vector<Value>>(detail::dbRows(*answer)) : std::nullopt;
                }

                template<typename... T>
                std::optional<Changes> execute(std::string_view sql, T &&... parameters)
                {
                        std::optional<Value> answer = detail::service("db.execute", detail::dbStatement(sql, std::forward<T>(parameters)...));
                        return answer ? std::optional<Changes>(detail::dbChanges(*answer)) : std::nullopt;
                }

                template<typename... T>
                std::optional<Value> scalar(std::string_view sql, T &&... parameters)
                {
                        return detail::service("db.scalar", detail::dbStatement(sql, std::forward<T>(parameters)...));
                }

                inline std::optional<std::vector<Outcome>> transaction(const std::vector<Statement> & statements)
                {
                        std::optional<Value> answer = detail::service("db.transaction", { detail::dbStatements(statements) });
                        return answer ? std::optional<std::vector<Outcome>>(detail::dbOutcomes(*answer)) : std::nullopt;
                }

                template<typename... T>
                Task<std::optional<std::vector<Value>>> queryAsync(std::string sql, T... parameters)
                {
                        Result answer = co_await detail::dbLater("query", detail::dbStatement(sql, std::move(parameters)...));
                        co_return answer ? std::optional<std::vector<Value>>(detail::dbRows(answer.value)) : (detail::fail(answer.message), std::nullopt);
                }

                template<typename... T>
                Task<std::optional<Changes>> executeAsync(std::string sql, T... parameters)
                {
                        Result answer = co_await detail::dbLater("execute", detail::dbStatement(sql, std::move(parameters)...));
                        co_return answer ? std::optional<Changes>(detail::dbChanges(answer.value)) : (detail::fail(answer.message), std::nullopt);
                }

                template<typename... T>
                Task<std::optional<Value>> scalarAsync(std::string sql, T... parameters)
                {
                        Result answer = co_await detail::dbLater("scalar", detail::dbStatement(sql, std::move(parameters)...));
                        co_return answer ? std::optional<Value>(answer.value) : (detail::fail(answer.message), std::nullopt);
                }

                inline Task<std::optional<std::vector<Outcome>>> transactionAsync(std::vector<Statement> statements)
                {
                        Result answer = co_await detail::dbLater("transaction", { detail::dbStatements(statements) });
                        co_return answer ? std::optional<std::vector<Outcome>>(detail::dbOutcomes(answer.value)) : (detail::fail(answer.message), std::nullopt);
                }
        }

        namespace kvp
        {
                inline Value get(std::string_view key)
                {
                        return detail::service("kvp.get", { std::string(key) }).value_or(Value());
                }

                inline bool set(std::string_view key, Value value)
                {
                        return detail::service("kvp.set", { std::string(key), std::move(value) }).has_value();
                }

                inline bool remove(std::string_view key)
                {
                        std::optional<Value> removed = detail::service("kvp.delete", { std::string(key) });
                        return removed && removed->asBool();
                }

                inline std::vector<std::string> keys(std::string_view prefix = "")
                {
                        std::optional<Value> list = detail::service("kvp.keys", { std::string(prefix) });
                        return list ? to<std::vector<std::string>>(*list) : std::vector<std::string>{};
                }

                inline Task<Value> getAsync(std::string key)
                {
                        Result answer = co_await detail::dbLater("kvp.get", { key });
                        co_return answer ? answer.value : (detail::fail(answer.message), Value());
                }

                inline Task<bool> setAsync(std::string key, Value value)
                {
                        Result answer = co_await detail::dbLater("kvp.set", { key, value });
                        co_return answer ? true : detail::fail(answer.message);
                }

                inline Task<bool> removeAsync(std::string key)
                {
                        Result answer = co_await detail::dbLater("kvp.delete", { key });
                        co_return answer && answer.value.asBool();
                }

                inline Task<std::vector<std::string>> keysAsync(std::string prefix = "")
                {
                        Result answer = co_await detail::dbLater("kvp.keys", { prefix });
                        co_return answer ? to<std::vector<std::string>>(answer.value) : std::vector<std::string>{};
                }
        }
}
