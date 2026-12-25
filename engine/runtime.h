#pragma once

#include "value.h"
#include <coroutine>
#include <cstdlib>
#include <exception>
#include <new>
#include <tuple>

extern "C"
{
        __attribute__((import_module("engine"), import_name("log"))) void __engine_log(int32_t level, const char * text, uint32_t size);
        __attribute__((import_module("engine"), import_name("listen"))) void __engine_listen(int32_t channel, int32_t raw, const char * name, uint32_t size, int32_t on);
        __attribute__((import_module("engine"), import_name("send"))) int32_t __engine_send(int32_t target, int32_t player, const char * name, uint32_t nameSize, const char * payload, uint32_t payloadSize, int32_t raw);
        __attribute__((import_module("engine"), import_name("send_to"))) int32_t __engine_send_to(const char * resource, uint32_t resourceSize, const char * name, uint32_t nameSize, const char * payload, uint32_t payloadSize, int32_t raw);
        __attribute__((import_module("engine"), import_name("engine_event"))) int32_t __engine_engine_event(const char * name, uint32_t size);
        __attribute__((import_module("engine"), import_name("cancel"))) int32_t __engine_cancel();
        __attribute__((import_module("engine"), import_name("invoke"))) int32_t __engine_invoke(const char * resource, uint32_t resourceSize, const char * name, uint32_t nameSize, const char * payload, uint32_t payloadSize);
        __attribute__((import_module("engine"), import_name("service"))) int32_t __engine_service(const char * name, uint32_t nameSize, const char * payload, uint32_t payloadSize);
        __attribute__((import_module("engine"), import_name("native"))) int32_t __engine_native(const char * space, uint32_t spaceSize, const char * name, uint32_t nameSize, const char * payload, uint32_t payloadSize);
        __attribute__((import_module("engine"), import_name("read_file"))) int32_t __engine_read_file(const char * path, uint32_t size);
        __attribute__((import_module("engine"), import_name("caller"))) int32_t __engine_caller();
        __attribute__((import_module("engine"), import_name("resource"))) int32_t __engine_resource();
        __attribute__((import_module("engine"), import_name("take"))) int32_t __engine_take(char * buffer, uint32_t most);
        __attribute__((import_module("engine"), import_name("error"))) int32_t __engine_error(char * buffer, uint32_t most);
        __attribute__((import_module("engine"), import_name("reply"))) void __engine_reply(const char * bytes, uint32_t size);
        __attribute__((import_module("engine"), import_name("token"))) void __engine_token(char * buffer);
        __attribute__((import_module("engine"), import_name("budget"))) int32_t __engine_budget();
        __attribute__((import_module("engine"), import_name("out_of_memory"))) void __engine_out_of_memory();
        __attribute__((import_module("engine"), import_name("now"))) int64_t __engine_now();
        __attribute__((import_module("engine"), import_name("stop"))) void __engine_stop(int32_t restart);
        __attribute__((import_module("engine"), import_name("worker_start"))) int32_t __engine_worker_start(const char * function, uint32_t functionSize, const char * input, uint32_t inputSize);
        __attribute__((import_module("engine"), import_name("worker_poll"))) int32_t __engine_worker_poll(int32_t id);
        __attribute__((import_module("engine"), import_name("process_start"))) int32_t __engine_process_start(const char * command, uint32_t size);
        __attribute__((import_module("engine"), import_name("process_poll"))) int32_t __engine_process_poll(int32_t id);
        __attribute__((import_module("engine"), import_name("pause"))) int32_t __engine_pause(int32_t ms);
        __attribute__((import_module("engine"), import_name("next_event"))) int32_t __engine_next_event();
}

namespace engine
{
        struct Result
        {
                bool ok = false;
                Value value;
                std::string code;
                std::string message;

                explicit operator bool() const
                {
                        return ok;
                }
        };

        struct HttpResponse
        {
                int status = 0;
                std::map<std::string, std::string> headers;
                std::string body;
                std::optional<std::string> error;

                bool ok() const
                {
                        return !error && status >= 200 && status <= 299;
                }

                std::optional<Value> json() const
                {
                        return json::decode(body);
                }
        };

        struct ProcessResult
        {
                bool started = false;
                int exitCode = -1;
                std::string output;
                bool truncated = false;
                bool timedOut = false;
        };

        template<typename T = void>
        class Task;

        namespace detail
        {
                inline void report(std::exception_ptr error);

                struct PromiseBase
                {
                        std::coroutine_handle<> continuation;
                        std::exception_ptr error;
                        bool detached = false;
                        bool done = false;
                        bool observed = false;
                };

                template<typename T>
                struct Returns
                {
                        std::optional<T> value;

                        void return_value(T given)
                        {
                                value = std::move(given);
                        }
                };

                template<>
                struct Returns<void>
                {
                        void return_void()
                        {
                        }
                };
        }

        template<typename T>
        class Task
        {
        public:
                struct promise_type : detail::PromiseBase, detail::Returns<T>
                {
                        Task get_return_object()
                        {
                                return Task(std::coroutine_handle<promise_type>::from_promise(*this));
                        }

                        std::suspend_never initial_suspend() noexcept
                        {
                                return {};
                        }

                        auto final_suspend() noexcept
                        {
                                struct Final
                                {
                                        bool await_ready() noexcept
                                        {
                                                return false;
                                        }

                                        std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> handle) noexcept
                                        {
                                                promise_type & promise = handle.promise();
                                                promise.done = true;
                                                if (promise.continuation)
                                                {
                                                        return promise.continuation;
                                                }
                                                if (promise.detached)
                                                {
                                                        if (promise.error)
                                                        {
                                                                detail::report(promise.error);
                                                        }
                                                        handle.destroy();
                                                }
                                                return std::noop_coroutine();
                                        }

                                        void await_resume() noexcept
                                        {
                                        }
                                };
                                return Final{};
                        }

                        void unhandled_exception()
                        {
                                this->error = std::current_exception();
                        }
                };

                Task() = default;

                explicit Task(std::coroutine_handle<promise_type> made) : handle(made)
                {
                }

                Task(Task && other) noexcept : handle(std::exchange(other.handle, {}))
                {
                }

                Task & operator=(Task && other) noexcept
                {
                        if (this != &other)
                        {
                                Drop();
                                handle = std::exchange(other.handle, {});
                        }
                        return *this;
                }

                Task(const Task &) = delete;
                Task & operator=(const Task &) = delete;

                ~Task()
                {
                        Drop();
                }

                bool done() const
                {
                        return !handle || handle.promise().done;
                }

                bool await_ready() const
                {
                        return done();
                }

                void await_suspend(std::coroutine_handle<> waiting)
                {
                        handle.promise().continuation = waiting;
                }

                T await_resume()
                {
                        if (handle.promise().error)
                        {
                                handle.promise().observed = true;
                                std::rethrow_exception(handle.promise().error);
                        }
                        if constexpr (!std::is_void_v<T>)
                        {
                                return std::move(*handle.promise().value);
                        }
                }

        private:
                std::coroutine_handle<promise_type> handle;

                void Drop()
                {
                        if (!handle)
                        {
                                return;
                        }
                        if (handle.promise().done)
                        {
                                if (handle.promise().error && !handle.promise().observed)
                                {
                                        detail::report(handle.promise().error);
                                }
                                handle.destroy();
                        }
                        else
                        {
                                handle.promise().detached = true;
                                handle.promise().continuation = {};
                        }
                        handle = {};
                }
        };

        namespace detail
        {
                template<typename T>
                struct IsTask : std::false_type
                {
                };

                template<typename T>
                struct IsTask<Task<T>> : std::true_type
                {
                        using Type = T;
                };

                template<typename Answer>
                struct Waiting
                {
                        bool ready = false;
                        Answer answer{};
                        std::coroutine_handle<> handle;
                };

                template<typename Answer>
                struct Awaited
                {
                        std::shared_ptr<Waiting<Answer>> waiting;

                        bool await_ready() const
                        {
                                return waiting->ready;
                        }

                        void await_suspend(std::coroutine_handle<> handle)
                        {
                                waiting->handle = handle;
                        }

                        Answer await_resume()
                        {
                                return std::move(waiting->answer);
                        }
                };

                template<typename Answer>
                void settle(const std::shared_ptr<Waiting<Answer>> & waiting, Answer answer)
                {
                        if (waiting->ready)
                        {
                                return;
                        }
                        waiting->answer = std::move(answer);
                        waiting->ready = true;
                        if (std::coroutine_handle<> handle = std::exchange(waiting->handle, {}))
                        {
                                handle.resume();
                        }
                }

                template<typename Answer>
                Task<Answer> await(std::shared_ptr<Waiting<Answer>> waiting)
                {
                        co_return co_await Awaited<Answer>{ waiting };
                }

                template<typename Answer>
                Task<Answer> ready(Answer answer)
                {
                        co_return answer;
                }

                struct Listener
                {
                        uint64_t id = 0;
                        std::function<void(int source, const Args & args)> handler;
                        std::function<void(int source, std::string_view bytes)> raw;
                };

                struct Timer
                {
                        uint64_t at = 0;
                        uint64_t ms = 0;
                        bool repeats = false;
                        uint64_t turn = 0;
                        std::function<void()> run;
                };

                struct OwnRef
                {
                        std::shared_ptr<Callable> function;
                        int count = 0;
                        uint64_t until = 0;
                };

                struct Rpc
                {
                        bool raw = false;
                        std::function<Task<Value>(int player, const Args & args)> run;
                };

                struct State
                {
                        std::string resource;
                        uint64_t now = 0;
                        uint64_t turn = 0;
                        uint64_t lastId = 0;
                        bool cancelled = false;
                        bool hearingRpc = false;
                        bool hearingHttp = false;
                        bool hearingDb = false;
                        int logLevel = 1;
                        std::optional<std::string> lastError;
                        std::string caller;
                        std::map<std::tuple<int, bool, std::string>, std::vector<Listener>> listeners;
                        std::map<uint64_t, Timer> timers;
                        std::multimap<uint64_t, uint64_t> due;
                        std::vector<std::pair<uint64_t, std::function<void(uint64_t)>>> ticks;
                        uint64_t lastTick = 0;
                        std::map<std::string, OwnRef> refs;
                        std::map<const Callable *, std::string> refOf;
                        uint64_t swept = 0;
                        std::vector<std::string> released;
                        std::map<std::string, std::shared_ptr<Callable>> exports;
                        std::map<std::string, Rpc> rpcs;
                        std::map<std::string, std::function<void(int player)>> limited[2];
                        std::map<int64_t, std::shared_ptr<Waiting<Result>>> jobs;
                        std::map<int64_t, std::shared_ptr<Waiting<Result>>> calls;
                        std::map<int64_t, std::shared_ptr<Waiting<HttpResponse>>> requests;
                        std::map<int32_t, std::shared_ptr<Waiting<Result>>> workers;
                        std::map<int32_t, std::shared_ptr<Waiting<ProcessResult>>> processes;
                };

                inline State & state()
                {
                        static State made;
                        return made;
                }

                inline uint64_t nextId()
                {
                        return ++state().lastId;
                }

                inline std::string take(int32_t size)
                {
                        std::string out(size > 0 ? (size_t)size : 0, '\0');
                        if (size > 0)
                        {
                                __engine_take(out.data(), (uint32_t)size);
                        }
                        return out;
                }

                inline std::string hostError()
                {
                        char text[1024];
                        int32_t size = __engine_error(text, sizeof(text));
                        return std::string(text, (size_t)std::clamp<int32_t>(size, 0, (int32_t)sizeof(text)));
                }

                inline bool fail(std::string code)
                {
                        state().lastError = std::move(code);
                        return false;
                }

                template<typename T>
                T succeed(T value)
                {
                        state().lastError.reset();
                        return value;
                }

                template<typename T>
                std::optional<T> missing(std::string code)
                {
                        fail(std::move(code));
                        return std::nullopt;
                }

                inline void write(int level, std::string_view text)
                {
                        __engine_log(level, text.data(), (uint32_t)text.size());
                }

                inline std::string thrown()
                {
                        try
                        {
                                throw;
                        }
                        catch (const std::bad_alloc &)
                        {
                                std::abort();
                        }
                        catch (const std::exception & error)
                        {
                                return error.what();
                        }
                        catch (...)
                        {
                                return "something that isn't a std::exception";
                        }
                }

                template<typename F>
                std::string guarded(std::string_view what, std::string_view name, F && run)
                {
                        try
                        {
                                run();
                                return {};
                        }
                        catch (...)
                        {
                                std::string why = thrown();
                                write(2, std::string(what) + (name.empty() ? "" : " " + std::string(name)) + " threw: " + why);
                                return why;
                        }
                }

                inline void report(std::exception_ptr error)
                {
                        guarded("A task", {}, [&] { std::rethrow_exception(error); });
                }

                inline std::optional<Value> service(std::string_view name, const Args & args)
                {
                        std::string payload = msgpack::packArgs(args);
                        int32_t size = __engine_service(name.data(), (uint32_t)name.size(), payload.data(), (uint32_t)payload.size());
                        if (size < 0)
                        {
                                state().lastError = hostError();
                                return std::nullopt;
                        }
                        Args answers = msgpack::unpackArgs(take(size));
                        return answers.empty() ? Value() : std::move(answers[0]);
                }

                inline std::optional<Args> native(std::string_view space, std::string_view name, const Args & args)
                {
                        std::string payload = msgpack::packArgs(args);
                        int32_t size = __engine_native(space.data(), (uint32_t)space.size(), name.data(), (uint32_t)name.size(), payload.data(), (uint32_t)payload.size());
                        if (size < 0)
                        {
                                write(2, hostError());
                                return std::nullopt;
                        }
                        return msgpack::unpackArgs(take(size));
                }

                inline Value ask(std::string_view space, std::string_view name, const Args & args)
                {
                        std::optional<Args> answers = native(space, name, args);
                        return answers && !answers->empty() ? (*answers)[0] : Value();
                }

                inline std::optional<Value> invoke(std::string_view resource, std::string_view name, const Args & args)
                {
                        std::string payload = msgpack::packArgs(args);
                        int32_t size = __engine_invoke(resource.data(), (uint32_t)resource.size(), name.data(), (uint32_t)name.size(), payload.data(), (uint32_t)payload.size());
                        if (size < 0)
                        {
                                state().lastError = hostError();
                                return std::nullopt;
                        }
                        std::optional<Value> all = msgpack::unpack(take(size));
                        return all && all->isArray() && all->size() > 0 ? Value((*all)[0]) : Value();
                }

                inline std::pair<std::string_view, std::string_view> split(std::string_view reference)
                {
                        size_t colon = reference.rfind(':');
                        return colon == std::string_view::npos ? std::pair<std::string_view, std::string_view>{} : std::pair{ reference.substr(0, colon), reference.substr(colon + 1) };
                }

                inline std::string refFor(std::shared_ptr<Callable> function)
                {
                        State & s = state();
                        auto found = s.refOf.find(function.get());
                        if (found == s.refOf.end() || !s.refs.count(found->second))
                        {
                                char token[17] = {};
                                __engine_token(token);
                                std::string own(token, 16);
                                s.refs[own] = OwnRef{ function, 0, 0 };
                                found = s.refOf.insert_or_assign(function.get(), own).first;
                        }
                        s.refs[found->second].until = s.now + 10000;
                        return s.resource + ":" + found->second;
                }

                inline void hold(const std::string & reference)
                {
                        auto [owner, token] = split(reference);
                        if (!owner.empty() && owner != state().resource)
                        {
                                invoke(owner, "$dup:" + std::string(token), {});
                        }
                }

                inline void release(const std::string & reference)
                {
                        auto [owner, token] = split(reference);
                        if (!owner.empty() && owner != state().resource)
                        {
                                state().released.push_back(reference);
                        }
                }

                inline uint64_t listen(int channel, bool raw, const std::string & name, Listener listener)
                {
                        auto & list = state().listeners[{ channel, raw, name }];
                        listener.id = nextId();
                        list.push_back(std::move(listener));
                        if (list.size() == 1)
                        {
                                __engine_listen(channel, raw ? 1 : 0, name.data(), (uint32_t)name.size(), 1);
                        }
                        return list.back().id;
                }

                inline bool unlisten(int channel, bool raw, const std::string & name, uint64_t id)
                {
                        auto & listeners = state().listeners;
                        auto found = listeners.find({ channel, raw, name });
                        if (found == listeners.end())
                        {
                                return false;
                        }
                        auto & list = found->second;
                        auto at = std::find_if(list.begin(), list.end(), [&](const Listener & each) { return each.id == id; });
                        if (at == list.end())
                        {
                                return false;
                        }
                        list.erase(at);
                        if (list.empty())
                        {
                                listeners.erase(found);
                                __engine_listen(channel, raw ? 1 : 0, name.data(), (uint32_t)name.size(), 0);
                        }
                        return true;
                }

                inline std::string heard(const std::string & name)
                {
                        return __engine_engine_event(name.data(), (uint32_t)name.size()) ? "@" + name : name;
                }

                template<typename T>
                struct Traits : Traits<decltype(&std::decay_t<T>::operator())>
                {
                };

                template<typename C, typename R, typename... A>
                struct Traits<R (C::*)(A...) const>
                {
                        using Result = R;
                        using Params = std::tuple<std::decay_t<A>...>;
                };

                template<typename C, typename R, typename... A>
                struct Traits<R (C::*)(A...)>
                {
                        using Result = R;
                        using Params = std::tuple<std::decay_t<A>...>;
                };

                template<typename R, typename... A>
                struct Traits<R (*)(A...)>
                {
                        using Result = R;
                        using Params = std::tuple<std::decay_t<A>...>;
                };

                template<typename F, typename Params, size_t Skip, size_t... I, typename... Pre>
                decltype(auto) applyFrom(F & function, const Args & args, std::index_sequence<I...>, Pre &&... pre)
                {
                        return function(std::forward<Pre>(pre)..., argument<std::tuple_element_t<Skip + I, Params>>(args, I)...);
                }

                template<typename F, typename... Pre>
                decltype(auto) apply(F & function, const Args & args, Pre &&... pre)
                {
                        using Params = typename Traits<F>::Params;
                        constexpr size_t skip = sizeof...(Pre);
                        if constexpr (std::tuple_size_v<Params> == skip + 1)
                        {
                                if constexpr (std::is_same_v<std::tuple_element_t<skip, Params>, Args>)
                                {
                                        return function(std::forward<Pre>(pre)..., args);
                                }
                                else
                                {
                                        return applyFrom<F, Params, skip>(function, args, std::make_index_sequence<1>(), std::forward<Pre>(pre)...);
                                }
                        }
                        else
                        {
                                return applyFrom<F, Params, skip>(function, args, std::make_index_sequence<std::tuple_size_v<Params> - skip>(), std::forward<Pre>(pre)...);
                        }
                }

                template<typename T>
                Task<void> answerLater(std::shared_ptr<Task<T>> task, Value resolve, Value reject)
                {
                        std::optional<Value> answer;
                        std::string why;
                        try
                        {
                                if constexpr (std::is_void_v<T>)
                                {
                                        co_await *task;
                                        answer = Value();
                                }
                                else
                                {
                                        answer = Value(co_await *task);
                                }
                        }
                        catch (...)
                        {
                                why = thrown();
                        }
                        if (answer)
                        {
                                resolve.call(std::is_void_v<T> ? Args{} : Args{ std::move(*answer) });
                        }
                        else
                        {
                                write(2, "An export threw: " + why);
                                reject.call({ Value(why) });
                        }
                }

                template<typename R>
                Value answer(R && returned)
                {
                        using Plain = std::decay_t<R>;
                        if constexpr (IsTask<Plain>::value)
                        {
                                auto task = std::make_shared<Plain>(std::move(returned));
                                if (task->done())
                                {
                                        if constexpr (std::is_void_v<typename IsTask<Plain>::Type>)
                                        {
                                                return Value();
                                        }
                                        else
                                        {
                                                return Value(task->await_resume());
                                        }
                                }
                                Function settle{ std::make_shared<Callable>([task](const Args & args) -> Value
                                {
                                        answerLater(task, args.size() > 0 ? args[0] : Value(), args.size() > 1 ? args[1] : Value());
                                        return Value();
                                }) };
                                Value promise = Value::map();
                                promise.set("@promise", Value(settle));
                                return promise;
                        }
                        else
                        {
                                return Value(std::forward<R>(returned));
                        }
                }

                template<typename F>
                std::shared_ptr<Callable> callable(F function)
                {
                        return std::make_shared<Callable>([function](const Args & args) mutable -> Value
                        {
                                if constexpr (std::is_void_v<typename Traits<F>::Result>)
                                {
                                        apply(function, args);
                                        return Value();
                                }
                                else
                                {
                                        return answer(apply(function, args));
                                }
                        });
                }

                inline Task<Result> answered(Value value)
                {
                        const Value & settle = value["@promise"];
                        if (!value.isMap() || value.size() != 1 || !settle.isRef())
                        {
                                co_return Result{ true, std::move(value) };
                        }
                        auto waiting = std::make_shared<Waiting<Result>>();
                        Function resolve{ std::make_shared<Callable>([waiting](const Args & args) -> Value
                        {
                                detail::settle(waiting, Result{ true, args.size() > 0 ? args[0] : Value() });
                                return Value();
                        }) };
                        Function reject{ std::make_shared<Callable>([waiting](const Args & args) -> Value
                        {
                                detail::settle(waiting, Result{ false, Value(), "error", args.size() > 0 ? describe(args[0]) : "the call failed" });
                                return Value();
                        }) };
                        settle.call({ Value(resolve), Value(reject) });
                        co_return co_await Awaited<Result>{ waiting };
                }

                inline void hearRpc()
                {
                        State & s = state();
                        if (!s.hearingRpc)
                        {
                                s.hearingRpc = true;
                                __engine_listen(0, 0, "@rpc", 4, 1);
                        }
                }

                inline Task<void> rpcAnswer(int64_t id, std::string name, bool raw, Task<Value> task)
                {
                        std::optional<Value> result;
                        std::string why;
                        try
                        {
                                result = co_await task;
                        }
                        catch (...)
                        {
                                why = thrown();
                                write(2, "The rpc " + name + " threw: " + why);
                        }
                        std::optional<Value> sent = result ? service("rpc.reply", { id, true, Value::bytes(raw ? result->asText() : msgpack::packArgs({ *result })) }) : service("rpc.reply", { id, false, why });
                        if (!sent || !sent->asBool(true))
                        {
                                write(2, "rpc '" + name + "' couldn't answer");
                        }
                }

                inline Task<Result> rpcStart(std::string_view service, Args head, std::string payload)
                {
                        head.push_back(Value::bytes(payload));
                        std::optional<Value> id = detail::service(service, head);
                        if (!id || !id->isNumber())
                        {
                                return ready(Result{ false, Value(), "error", "the call got no id" });
                        }
                        hearRpc();
                        auto waiting = std::make_shared<Waiting<Result>>();
                        state().calls[id->asInt()] = waiting;
                        return await(waiting);
                }

                inline Task<Result> dbLater(std::string_view action, Args args)
                {
                        State & s = state();
                        if (!s.hearingDb)
                        {
                                s.hearingDb = true;
                                __engine_listen(0, 0, "@db", 3, 1);
                        }
                        args.insert(args.begin(), std::string(action));
                        std::optional<Value> id = service("db.start", args);
                        if (!id || !id->isNumber())
                        {
                                return ready(Result{ false, Value(), "error", s.lastError.value_or("the database gave no call id") });
                        }
                        auto waiting = std::make_shared<Waiting<Result>>();
                        s.jobs[id->asInt()] = waiting;
                        return await(waiting);
                }

                inline uint64_t schedule(uint64_t ms, bool repeats, std::function<void()> run)
                {
                        State & s = state();
                        uint64_t id = nextId();
                        uint64_t at = s.now + ms;
                        s.timers[id] = Timer{ at, ms, repeats, s.turn, std::move(run) };
                        s.due.emplace(at, id);
                        return id;
                }

                inline void deliver(int channel, std::string_view name, std::string_view payload, int source, bool raw)
                {
                        State & s = state();
                        if (channel == 0 && !raw && name == "@rpc")
                        {
                                Args message = msgpack::unpackArgs(payload);
                                if (message.size() < 3 || !message[0].isNumber())
                                {
                                        return;
                                }
                                int64_t kind = message[0].asInt();
                                if (kind == 2)
                                {
                                        auto found = s.calls.find(message[1].asInt());
                                        if (found == s.calls.end())
                                        {
                                                return;
                                        }
                                        auto waiting = found->second;
                                        s.calls.erase(found);
                                        __engine_budget();
                                        if (message[2].asBool())
                                        {
                                                settle(waiting, Result{ true, message.size() > 4 ? message[4] : Value() });
                                        }
                                        else
                                        {
                                                settle(waiting, Result{ false, Value(), message.size() > 3 && message[3].isText() ? message[3].text : "error", message.size() > 4 ? describe(message[4]) : "the rpc failed" });
                                        }
                                        return;
                                }
                                if (kind == 3)
                                {
                                        int64_t which = message[1].asInt();
                                        auto limited = which == 1 || which == 2 ? s.limited[which - 1].find(message[2].asText()) : s.limited[0].end();
                                        if (which >= 1 && which <= 2 && limited != s.limited[which - 1].end() && message.size() > 3)
                                        {
                                                __engine_budget();
                                                guarded("The rate limit callback of", message[2].asText(), [&] { limited->second((int)message[3].asInt()); });
                                        }
                                        return;
                                }
                                if (kind != 1 || message.size() < 5 || !message[2].isText())
                                {
                                        return;
                                }
                                auto handler = s.rpcs.find(message[2].text);
                                bool raw = message[3].asBool();
                                if (handler == s.rpcs.end() || handler->second.raw != raw)
                                {
                                        return;
                                }
                                Args args(message.begin() + 5, message.end());
                                __engine_budget();
                                Task<Value> task;
                                std::string why = guarded("The rpc", message[2].text, [&] { task = handler->second.run(source, args); });
                                if (why.empty())
                                {
                                        rpcAnswer(message[1].asInt(), message[2].text, raw, std::move(task));
                                }
                                else
                                {
                                        service("rpc.reply", { message[1].asInt(), false, why });
                                }
                
                                return;
                        }
                        if (channel == 0 && !raw && name == "@http")
                        {
                                Value ids = Value::array();
                                for (const auto & [id, waiting] : s.requests)
                                {
                                        ids.push(Value(id));
                                }
                                std::optional<Value> answers = service("http.poll", { ids });
                                if (!answers)
                                {
                                        return;
                                }
                                for (const Value & answer : answers->items)
                                {
                                        auto found = s.requests.find(answer["id"].asInt(-1));
                                        if (found == s.requests.end())
                                        {
                                                continue;
                                        }
                                        auto waiting = found->second;
                                        s.requests.erase(found);
                                        HttpResponse response;
                                        response.status = (int)answer["status"].asInt();
                                        for (const auto & [name, value] : answer["headers"].pairs)
                                        {
                                                response.headers[name.text] = value.text;
                                        }
                                        response.body = answer["body"].asText();
                                        if (answer["error"].isText())
                                        {
                                                response.error = answer["error"].text;
                                        }
                                        __engine_budget();
                                        settle(waiting, std::move(response));
                                }
                
                                return;
                        }
                        if (channel == 0 && !raw && name == "@db")
                        {
                                Value ids = Value::array();
                                for (const auto & [id, waiting] : s.jobs)
                                {
                                        ids.push(Value(id));
                                }
                                std::optional<Value> answers = service("db.poll", { ids });
                                for (const Value & entry : answers ? answers->items : Args{})
                                {
                                        auto found = s.jobs.find(entry[0].asInt(-1));
                                        if (entry.size() != 3 || found == s.jobs.end())
                                        {
                                                continue;
                                        }
                                        auto waiting = found->second;
                                        s.jobs.erase(found);
                                        __engine_budget();
                                        settle(waiting, entry[1].isText() ? Result{ false, Value(), "error", entry[1].text } : Result{ true, entry[2][0] });
                                }
                
                                return;
                        }
                        auto found = s.listeners.find({ channel, raw, std::string(name) });
                        if (found == s.listeners.end())
                        {
                                return;
                        }
                        std::vector<Listener> list = found->second;
                        Args args = raw ? Args{} : msgpack::unpackArgs(payload);
                        bool outer = std::exchange(s.cancelled, false);
                        for (const Listener & listener : list)
                        {
                                if (s.cancelled)
                                {
                                        break;
                                }
                                bool now = __engine_budget() != 0;
                                if (raw && now)
                                {
                                        guarded("A handler of", name, [&] { listener.raw(source, payload); });
                                }
                                else if (raw)
                                {
                                        schedule(0, false, [listener, source, bytes = std::string(payload), event = std::string(name)] { guarded("A handler of", event, [&] { listener.raw(source, bytes); }); });
                                }
                                else if (now)
                                {
                                        guarded("A handler of", name, [&] { listener.handler(source, args); });
                                }
                                else
                                {
                                        schedule(0, false, [listener, source, args, event = std::string(name)] { guarded("A handler of", event, [&] { listener.handler(source, args); }); });
                                }
                        }
                        s.cancelled = outer;
                }

                inline int32_t call(std::string_view name, std::string_view payload, std::string_view caller)
                {
                        State & s = state();
                        std::string outer = std::exchange(s.caller, std::string(caller));
                        int32_t status = 0;
                        Value result = true;
                        std::string why;
                        if (name.starts_with("$"))
                        {
                                size_t colon = name.find(':');
                                std::string_view verb = colon == std::string_view::npos ? std::string_view() : name.substr(1, colon - 1);
                                auto found = colon == std::string_view::npos ? s.refs.end() : s.refs.find(std::string(name.substr(colon + 1)));
                                if (found != s.refs.end() && verb == "ref")
                                {
                                        std::shared_ptr<Callable> function = found->second.function;
                                        why = guarded("The function reference", name, [&] { result = (*function)(msgpack::unpackArgs(payload)); });
                                        status = why.empty() ? 1 : 2;
                                }
                                else if (found != s.refs.end() && verb == "dup")
                                {
                                        found->second.count++;
                                        status = 1;
                                }
                                else if (found != s.refs.end() && verb == "del")
                                {
                                        if (--found->second.count <= 0 && found->second.until <= s.now)
                                        {
                                                s.refOf.erase(found->second.function.get());
                                                s.refs.erase(found);
                                        }
                                        status = 1;
                                }
                        }
                        else if (auto found = s.exports.find(std::string(name)); found != s.exports.end())
                        {
                                std::shared_ptr<Callable> function = found->second;
                                why = guarded("The export", name, [&] { result = (*function)(msgpack::unpackArgs(payload)); });
                                status = why.empty() ? 1 : 2;
                        }
                        if (status == 1)
                        {
                                std::string bytes = msgpack::packArgs({ result });
                                __engine_reply(bytes.data(), (uint32_t)bytes.size());
                        }
                        else if (status == 2)
                        {
                                __engine_reply(why.data(), (uint32_t)why.size());
                        }
                        s.caller = std::move(outer);
                        return status;
                }

                inline void poll()
                {
                        State & s = state();
                        for (auto at = s.workers.begin(); at != s.workers.end();)
                        {
                                int32_t size = __engine_worker_poll(at->first);
                                if (size == -3)
                                {
                                        ++at;
                                        continue;
                                }
                                auto waiting = at->second;
                                at = s.workers.erase(at);
                                settle(waiting, size >= 0 ? Result{ true, Value(take(size)) } : Result{ false, Value(), size == -2 ? "not-found" : "error", size == -2 ? "the worker is gone" : hostError() });
                        }
                        for (auto at = s.processes.begin(); at != s.processes.end();)
                        {
                                int32_t size = __engine_process_poll(at->first);
                                if (size == -3)
                                {
                                        ++at;
                                        continue;
                                }
                                auto waiting = at->second;
                                at = s.processes.erase(at);
                                Args fields = size >= 0 ? msgpack::unpackArgs(take(size)) : Args{};
                                ProcessResult done;
                                if (fields.size() == 5)
                                {
                                        done = ProcessResult{ fields[0].asBool(), (int)fields[1].asInt(-1), fields[2].asText(), fields[3].asBool(), fields[4].asBool() };
                                }
                                settle(waiting, std::move(done));
                        }
                }

                inline void tick(uint64_t now)
                {
                        State & s = state();
                        uint64_t delta = s.lastTick ? now - s.lastTick : 0;
                        s.lastTick = now;
                        s.now = now;
                        s.turn++;
                        std::vector<std::string> released;
                        released.swap(s.released);
                        for (const std::string & reference : released)
                        {
                                auto [owner, token] = split(reference);
                                invoke(owner, "$del:" + std::string(token), {});
                        }
                        if (now - s.swept >= 1000)
                        {
                                s.swept = now;
                                for (auto at = s.refs.begin(); at != s.refs.end();)
                                {
                                        if (at->second.count <= 0 && at->second.until <= now)
                                        {
                                                s.refOf.erase(at->second.function.get());
                                                at = s.refs.erase(at);
                                        }
                                        else
                                        {
                                                ++at;
                                        }
                                }
                        }
                        std::vector<uint64_t> ready;
                        for (auto at = s.due.begin(); at != s.due.end() && at->first <= now;)
                        {
                                auto timer = s.timers.find(at->second);
                                if (timer != s.timers.end() && timer->second.at == at->first && timer->second.turn != s.turn)
                                {
                                        ready.push_back(at->second);
                                        at = s.due.erase(at);
                                }
                                else if (timer == s.timers.end() || timer->second.at != at->first)
                                {
                                        at = s.due.erase(at);
                                }
                                else
                                {
                                        ++at;
                                }
                        }
                        for (uint64_t id : ready)
                        {
                                auto timer = s.timers.find(id);
                                if (timer == s.timers.end())
                                {
                                        continue;
                                }
                                std::function<void()> run = timer->second.run;
                                if (timer->second.repeats)
                                {
                                        timer->second.at = now + std::max<uint64_t>(timer->second.ms, 1);
                                        s.due.emplace(timer->second.at, id);
                                }
                                else
                                {
                                        s.timers.erase(timer);
                                }
                                guarded("A timer", {}, run);
                        }
                        auto ticks = s.ticks;
                        for (auto & [id, run] : ticks)
                        {
                                guarded("An onTick handler", {}, [&] { run(delta); });
                        }
                        poll();
                }

                inline void start(void (*block)())
                {
                        std::set_new_handler([]
                        {
                                __engine_out_of_memory();
                                std::abort();
                        });
                        State & s = state();
                        s.resource = take(__engine_resource());
                        s.now = (uint64_t)__engine_now();
                        guarded("The Server block", {}, block);
                }

                inline int32_t handlers()
                {
                        State & s = state();
                        size_t total = s.ticks.size() + s.timers.size() + s.exports.size() + s.rpcs.size();
                        for (const auto & [key, list] : s.listeners)
                        {
                                total += list.size();
                        }
                        return (int32_t)total;
                }
        }

        inline Value Value::call(Args args) const
        {
                if (function)
                {
                        return (*function)(args);
                }
                if (kind != Kind::Ref)
                {
                        return Value();
                }
                auto [owner, token] = detail::split(text);
                if (owner == detail::state().resource)
                {
                        auto found = detail::state().refs.find(std::string(token));
                        return found != detail::state().refs.end() ? (*found->second.function)(args) : Value();
                }
                return detail::invoke(owner, "$ref:" + std::string(token), args).value_or(Value());
        }

        template<typename F>
        Function function(F body)
        {
                return Function{ detail::callable(std::move(body)) };
        }

        namespace detail
        {
                inline bool pump(uint64_t ms)
                {
                        if (__engine_pause((int32_t)std::min<uint64_t>(ms, INT32_MAX)) < 0)
                        {
                                return false;
                        }
                        for (int32_t size = __engine_next_event(); size >= 0; size = __engine_next_event())
                        {
                                Args fields = msgpack::unpackArgs(take(size));
                                if (fields.size() == 5)
                                {
                                        deliver((int)fields[0].asInt(), fields[1].asText(), fields[2].asText(), (int)fields[3].asInt(), fields[4].asBool());
                                }
                        }
                        tick((uint64_t)__engine_now());
                        return true;
                }
        }

        inline bool block(uint64_t ms)
        {
                uint64_t until = (uint64_t)__engine_now() + ms;
                for (uint64_t now = (uint64_t)__engine_now(); now < until; now = (uint64_t)__engine_now())
                {
                        if (!detail::pump(until - now))
                        {
                                return false;
                        }
                }
                return true;
        }

        template<typename T>
        auto block(Task<T> task, uint64_t timeoutMs)
        {
                uint64_t until = (uint64_t)__engine_now() + timeoutMs;
                while (!task.done() && (uint64_t)__engine_now() < until && detail::pump(std::min<uint64_t>(until - (uint64_t)__engine_now(), 50)))
                {
                }
                if constexpr (std::is_void_v<T>)
                {
                        if (task.done())
                        {
                                task.await_resume();
                        }
                        return task.done();
                }
                else
                {
                        return task.done() ? std::optional<T>(task.await_resume()) : std::nullopt;
                }
        }

        inline Task<void> wait(uint64_t ms = 0)
        {
                auto waiting = std::make_shared<detail::Waiting<bool>>();
                detail::schedule(ms, false, [waiting] { detail::settle(waiting, true); });
                co_await detail::Awaited<bool>{ waiting };
        }

        template<typename T>
        Task<std::vector<T>> all(std::vector<Task<T>> tasks)
        {
                std::vector<T> answers;
                answers.reserve(tasks.size());
                for (Task<T> & task : tasks)
                {
                        answers.push_back(co_await task);
                }
                co_return answers;
        }

        inline Task<void> all(std::vector<Task<void>> tasks)
        {
                for (Task<void> & task : tasks)
                {
                        co_await task;
                }
        }

        template<typename T>
        Task<std::pair<size_t, T>> race(std::vector<Task<T>> tasks)
        {
                auto waiting = std::make_shared<detail::Waiting<std::pair<size_t, T>>>();
                for (size_t i = 0; i < tasks.size(); i++)
                {
                        [](size_t index, Task<T> task, std::shared_ptr<detail::Waiting<std::pair<size_t, T>>> first) -> Task<void>
                        {
                                T answer = co_await task;
                                detail::settle(first, std::pair<size_t, T>(index, std::move(answer)));
                        }(i, std::move(tasks[i]), waiting);
                }
                co_return co_await detail::Awaited<std::pair<size_t, T>>{ waiting };
        }

        inline uint64_t setTimeout(uint64_t ms, std::function<void()> run)
        {
                return detail::schedule(ms, false, std::move(run));
        }

        inline uint64_t setInterval(uint64_t ms, std::function<void()> run)
        {
                return detail::schedule(ms, true, std::move(run));
        }

        inline bool clearTimer(uint64_t id)
        {
                return detail::state().timers.erase(id) > 0;
        }

        inline std::function<bool()> onTick(std::function<void(uint64_t dt)> run)
        {
                uint64_t id = detail::nextId();
                detail::state().ticks.emplace_back(id, std::move(run));
                return [id]
                {
                        auto & ticks = detail::state().ticks;
                        auto at = std::find_if(ticks.begin(), ticks.end(), [id](const auto & tick) { return tick.first == id; });
                        if (at == ticks.end())
                        {
                                return false;
                        }
                        ticks.erase(at);
                        return true;
                };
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
}

#define ENGINE_WORKER(name) extern "C" __attribute__((export_name(#name))) int32_t name(const char * input, int32_t inputSize, char * result, int32_t resultMost)

#define Server \
        static void engine_server(); \
        extern "C" __attribute__((export_name("__engine_alloc"))) void * __engine_alloc(uint32_t size) { return std::malloc(size); } \
        extern "C" __attribute__((export_name("__engine_free"))) void __engine_free(void * at, uint32_t) { std::free(at); } \
        extern "C" __attribute__((export_name("__engine_start"))) void __engine_start() { engine::detail::start(engine_server); } \
        extern "C" __attribute__((export_name("__engine_tick"))) void __engine_tick(int64_t now) { engine::detail::guarded("The engine's tick", {}, [&] { engine::detail::tick((uint64_t)now); }); } \
        extern "C" __attribute__((export_name("__engine_event"))) void __engine_event(int32_t channel, const char * name, uint32_t nameSize, const char * payload, uint32_t payloadSize, int32_t source, int32_t raw) { engine::detail::guarded("The delivery of", std::string_view(name, nameSize), [&] { engine::detail::deliver(channel, std::string_view(name, nameSize), std::string_view(payload, payloadSize), source, raw != 0); }); } \
        extern "C" __attribute__((export_name("__engine_call"))) int32_t __engine_call(const char * name, uint32_t nameSize, const char * payload, uint32_t payloadSize, const char * caller, uint32_t callerSize) { int32_t status = 2; std::string why = engine::detail::guarded("The call of", std::string_view(name, nameSize), [&] { status = engine::detail::call(std::string_view(name, nameSize), std::string_view(payload, payloadSize), std::string_view(caller, callerSize)); }); if (!why.empty()) { __engine_reply(why.data(), (uint32_t)why.size()); } return status; } \
        extern "C" __attribute__((export_name("__engine_handlers"))) int32_t __engine_handlers() { int32_t count = 0; engine::detail::guarded("Counting handlers", {}, [&] { count = engine::detail::handlers(); }); return count; } \
        static void engine_server()
