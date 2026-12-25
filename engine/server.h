#pragma once

#include "api.h"

namespace engine
{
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
        }

        namespace detail
        {
                inline bool playerAction(int player, std::string_view name, Args args)
                {
                        if (!ask("players", "exists", { player }).asBool())
                        {
                                return fail("not-found");
                        }
                        args.insert(args.begin(), player);
                        return ask("players", name, args).asBool() ? succeed(true) : fail("invalid");
                }
        }

        namespace players
        {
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
