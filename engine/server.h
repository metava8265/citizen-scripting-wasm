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

        namespace resources
        {
                struct FileStat
                {
                        bool folder = false;
                        int64_t size = 0;
                        int64_t modifiedMs = 0;
                };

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

                struct Deferral
                {
                        int player = 0;

                        bool defer() const
                        {
                                return detail::playerAction(player, "deferConnecting", {});
                        }

                        bool update(std::string_view text) const
                        {
                                return detail::playerAction(player, "updateConnecting", { std::string(text) });
                        }

                        bool done() const
                        {
                                return detail::playerAction(player, "doneConnecting", {});
                        }

                        bool refuse(std::string_view reason = "") const
                        {
                                return detail::playerAction(player, "refuseConnecting", { std::string(reason) });
                        }
                };

                inline bool exists(int player)
                {
                        return detail::playerExists(player);
                }

                inline bool admin(int player)
                {
                        return detail::playerFlag(player, "admin");
                }

                inline bool inVehicle(int player)
                {
                        return detail::playerFlag(player, "inVehicle");
                }

                inline bool dead(int player)
                {
                        return detail::playerFlag(player, "dead");
                }

                inline bool hasWaypoint(int player)
                {
                        return detail::playerFlag(player, "hasWaypoint");
                }

                inline std::optional<Vector3> position(int player)
                {
                        return detail::playerExists(player) ? detail::succeed(detail::ask("players", "position", { player }).asVector3()) : detail::missing<Vector3>("not-found");
                }

                inline std::optional<Vector3> vehiclePosition(int player)
                {
                        std::optional<Vector3> at = detail::playerExists(player) ? detail::ask("players", "vehiclePosition", { player }).asVector3() : std::nullopt;
                        return at ? detail::succeed(at) : detail::missing<Vector3>("not-found");
                }

                inline std::optional<Vector2> waypoint(int player)
                {
                        std::optional<Vector3> at = detail::playerExists(player) ? detail::ask("players", "waypoint", { player }).asVector3() : std::nullopt;
                        return at ? detail::succeed(std::optional<Vector2>(Vector2{ at->x, at->y })) : detail::missing<Vector2>("not-found");
                }

                inline std::optional<float> heading(int player)
                {
                        return detail::playerValue<float>(player, "heading");
                }

                inline std::optional<int> seat(int player)
                {
                        return detail::playerValue<int>(player, "seat");
                }

                inline std::optional<int> health(int player)
                {
                        return detail::playerValue<int>(player, "health");
                }

                inline std::optional<int> armour(int player)
                {
                        return detail::playerValue<int>(player, "armour");
                }

                inline std::optional<int> model(int player)
                {
                        return detail::playerValue<int>(player, "model");
                }

                inline std::optional<int> weapon(int player)
                {
                        return detail::playerValue<int>(player, "weapon");
                }

                inline std::optional<int> ammo(int player)
                {
                        return detail::playerValue<int>(player, "ammo");
                }

                inline std::optional<int> clip(int player)
                {
                        return detail::playerValue<int>(player, "clip");
                }

                inline std::optional<int64_t> lastHeard(int player)
                {
                        return detail::playerValue<int64_t>(player, "lastHeard");
                }

                inline std::optional<int> vehicleModel(int player)
                {
                        return detail::playerValue<int>(player, "vehicleModel");
                }

                inline std::optional<std::string> vehicleType(int player)
                {
                        return detail::playerValue<std::string>(player, "vehicleType");
                }

                inline bool kick(int player, std::string_view reason = "")
                {
                        return detail::playerAction(player, "kick", { std::string(reason) });
                }

                inline bool teleport(int player, Vector3 position, std::optional<float> heading = std::nullopt)
                {
                        return detail::playerAction(player, "teleport", { position.x, position.y, position.z, Value(heading) });
                }

                inline bool setHealth(int player, int health)
                {
                        return detail::playerAction(player, "setHealth", { health });
                }

                inline bool setArmour(int player, int armour)
                {
                        return detail::playerAction(player, "setArmour", { armour });
                }

                inline bool setProofs(int player, int flags)
                {
                        return detail::playerAction(player, "setProofs", { flags });
                }

                inline bool giveWeapon(int player, Value weapon, int ammo, bool equip = false)
                {
                        return detail::playerAction(player, "giveWeapon", { std::move(weapon), ammo, equip });
                }

                inline bool allowWeapon(int player, Value weapon, bool allow)
                {
                        return detail::playerAction(player, "allowWeapon", { std::move(weapon), allow });
                }

                inline bool removeWeapon(int player, Value weapon)
                {
                        return detail::playerAction(player, "removeWeapon", { std::move(weapon) });
                }

                inline bool removeAllWeapons(int player)
                {
                        return detail::playerAction(player, "removeAllWeapons", {});
                }

                inline bool setAmmo(int player, Value weapon, int ammo)
                {
                        return detail::playerAction(player, "setAmmo", { std::move(weapon), ammo });
                }

                inline std::optional<State> state(int player)
                {
                        std::optional<Value> found = detail::service("players.state", { player });
                        if (!found || !found->isMap())
                        {
                                return detail::missing<State>("not-found");
                        }
                        const Value & s = *found;
                        return detail::succeed(std::optional<State>(State{ s["position"].asVector3(), (float)s["heading"].asFloat(), (int)s["health"].asInt(), (int)s["armour"].asInt(), (int)s["model"].asInt(), (int)s["weapon"].asInt(), (int)s["ammo"].asInt(), (int)s["clip"].asInt(), s["dead"].asBool(), s["inVehicle"].asBool(), (int)s["seat"].asInt(), (int)s["vehicleModel"].asInt(), s["vehicleType"].asText(), s["lastHeard"].asInt() }));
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
                inline std::optional<int> createSphere(Vector3 center, float radius)
                {
                        int colshape = (int)detail::ask("colshapes", "createSphere", { center.x, center.y, center.z, radius }).asInt();
                        return colshape > 0 ? detail::succeed(std::optional<int>(colshape)) : detail::missing<int>("invalid");
                }

                inline bool destroy(int colshape)
                {
                        return detail::ask("colshapes", "destroy", { colshape }).asBool() ? detail::succeed(true) : detail::fail("not-found");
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
