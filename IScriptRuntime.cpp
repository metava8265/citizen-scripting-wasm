#include "IScriptPlugin.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <utility>
#include <sys/random.h>

const IScriptHost * g_host = nullptr;

namespace
{
        int64_t Clock()
        {
                return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        void Limit(wasmtime_store_t * store, int64_t memory)
        {
                wasmtime_store_limiter(store, std::max<int64_t>(memory, 0), 1 << 20, 4, 4, 1);
        }

        wasmtime_val_t I32(int32_t value)
        {
                wasmtime_val_t out{};
                out.kind = WASMTIME_I32;
                out.of.i32 = value;
                return out;
        }

        wasmtime_val_t I64(int64_t value)
        {
                wasmtime_val_t out{};
                out.kind = WASMTIME_I64;
                out.of.i64 = value;
                return out;
        }

        uint32_t U32(const wasmtime_val_t & value)
        {
                return (uint32_t)value.of.i32;
        }

        wasm_functype_t * FunctionType(std::initializer_list<wasm_valkind_t> params, std::initializer_list<wasm_valkind_t> results)
        {
                wasm_valtype_vec_t in, out;
                wasm_valtype_vec_new_uninitialized(&in, params.size());
                wasm_valtype_vec_new_uninitialized(&out, results.size());
                size_t i = 0;
                for (wasm_valkind_t kind : params)
                {
                        in.data[i++] = wasm_valtype_new(kind);
                }
                i = 0;
                for (wasm_valkind_t kind : results)
                {
                        out.data[i++] = wasm_valtype_new(kind);
                }
                return wasm_functype_new(&in, &out);
        }

        struct Placed
        {
                WasmModule & module;
                size_t size;
                bool owned;
                uint32_t at;

                Placed(WasmModule & into, std::string_view bytes, size_t & used) : module(into), size(bytes.size()), owned(into.depth > 0 || !into.scratch || used + bytes.size() > 65536), at(owned ? into.Copy(bytes) : into.Stage(bytes, used))
                {
                }

                ~Placed()
                {
                        if (owned)
                        {
                                module.Free(at, size);
                        }
                }
        };

        wasm_trap_t * Trap(const std::string & text)
        {
                return wasmtime_trap_new(text.data(), text.size());
        }

        WasmScriptRuntime & Owner(void * env)
        {
                return *((WasmModule *)env)->runtime;
        }

        void Big(std::string & out, uint64_t value, int size)
        {
                for (int shift = (size - 1) * 8; shift >= 0; shift -= 8)
                {
                        out += (char)(value >> shift);
                }
        }

        uint8_t * At(wasmtime_caller_t * caller, uint32_t at, size_t size)
        {
                wasmtime_extern_t exported;
                if (!wasmtime_caller_export_get(caller, "memory", 6, &exported) || exported.kind != WASMTIME_EXTERN_MEMORY)
                {
                        return nullptr;
                }
                wasmtime_context_t * context = wasmtime_caller_context(caller);
                uint8_t * base = wasmtime_memory_data(context, &exported.of.memory);
                size_t total = wasmtime_memory_data_size(context, &exported.of.memory);
                return (size_t)at <= total && size <= total - at ? base + at : nullptr;
        }

        bool Read(wasmtime_caller_t * caller, const wasmtime_val_t & at, const wasmtime_val_t & size, uint32_t most, std::string & out)
        {
                uint8_t * bytes = U32(size) <= most ? At(caller, U32(at), U32(size)) : nullptr;
                if (bytes)
                {
                        out.assign((const char *)bytes, U32(size));
                }
                return bytes != nullptr;
        }

        void Collect(void * context, const char * data, size_t size)
        {
                ((std::string *)context)->append(data, size);
        }

        void Clean(std::string & text)
        {
                size_t out = 0;
                for (char c : text)
                {
                        unsigned char byte = (unsigned char)c;
                        if (byte == '\n' || byte == '\t' || (byte >= 0x20 && byte != 0x7F))
                        {
                                text[out++] = c;
                        }
                }
                text.resize(out);
        }

        void Lines(std::string & buffer, bool all, const WasmScriptRuntime & runtime)
        {
                size_t start = 0;
                for (size_t end = buffer.find('\n'); end != std::string::npos; end = buffer.find('\n', start))
                {
                        std::string line = buffer.substr(start, end - start);
                        Clean(line);
                        runtime.Trace(SCRIPT_LEVEL_INFO, line);
                        start = end + 1;
                }
                buffer.erase(0, start);
                if (!buffer.empty() && (all || buffer.size() >= 64 * 1024))
                {
                        std::string line;
                        line.swap(buffer);
                        Clean(line);
                        runtime.Trace(SCRIPT_LEVEL_INFO, line);
                }
        }

        int32_t FdWrite(wasmtime_caller_t * caller, const wasmtime_val_t * args, std::string & buffer, size_t most, size_t & dropped)
        {
                if (args[0].of.i32 != 1 && args[0].of.i32 != 2)
                {
                        return 8;
                }
                uint32_t count = U32(args[2]);
                uint8_t * vectors = count <= 1024 ? At(caller, U32(args[1]), (size_t)count * 8) : nullptr;
                uint8_t * written = At(caller, U32(args[3]), 4);
                if (!vectors || !written)
                {
                        return 21;
                }
                uint32_t total = 0;
                for (uint32_t i = 0; i < count; i++)
                {
                        uint32_t at = 0, length = 0;
                        memcpy(&at, vectors + i * 8, 4);
                        memcpy(&length, vectors + i * 8 + 4, 4);
                        uint8_t * bytes = At(caller, at, length);
                        if (!bytes)
                        {
                                return 21;
                        }
                        size_t room = most > buffer.size() ? most - buffer.size() : 0;
                        buffer.append((const char *)bytes, std::min<size_t>(length, room));
                        dropped += length > room ? length - room : 0;
                        total += length;
                }
                memcpy(written, &total, 4);
                return 0;
        }

        wasm_functype_t * FdWriteType()
        {
                static wasm_functype_t * type = FunctionType({ WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, { WASM_I32 });
                return type;
        }

        int32_t Result(WasmScriptRuntime & runtime, std::string bytes)
        {
                runtime.result = std::move(bytes);
                runtime.error.clear();
                return (int32_t)std::min<size_t>(runtime.result.size(), INT32_MAX);
        }

        int32_t Failed(WasmScriptRuntime & runtime, std::string why)
        {
                runtime.result.clear();
                runtime.error = std::move(why);
                return -1;
        }

        int32_t Sent(WasmScriptRuntime & runtime, bool sent, const char * why)
        {
                if (!sent)
                {
                        Failed(runtime, why);
                }
                return sent ? 1 : 0;
        }

        wasm_trap_t * Log(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t *, size_t)
        {
                std::string text;
                if (!Read(caller, args[1], args[2], 1u << 20, text))
                {
                        return Trap("engine.log was given text outside the module's memory, or over 1 MB");
                }
                Clean(text);
                Owner(env).Trace((ScriptLevel)std::clamp(args[0].of.i32, (int32_t)SCRIPT_LEVEL_INFO, (int32_t)SCRIPT_LEVEL_ERROR), text);
                return nullptr;
        }

        wasm_trap_t * Listen(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t *, size_t)
        {
                std::string name;
                int channel = args[0].of.i32;
                if (channel < SCRIPT_CHANNEL_LOCAL || channel > SCRIPT_CHANNEL_NET || !Read(caller, args[2], args[3], 63, name))
                {
                        return Trap("engine.listen was given a channel or name it can't take");
                }
                Owner(env).Listen(*(WasmModule *)env, channel, args[1].of.i32 != 0, std::move(name), args[4].of.i32 != 0);
                return nullptr;
        }

        wasm_trap_t * Send(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                std::string name, payload;
                int target = args[0].of.i32;
                if (target < SCRIPT_TARGET_LOCAL || target > SCRIPT_TARGET_UI || !Read(caller, args[2], args[3], 63, name) || !Read(caller, args[4], args[5], 16u << 20, payload))
                {
                        return Trap("engine.send was given a target, name or payload it can't take");
                }
                char why[SCRIPT_EVENT_WHY_MAX] = {};
                results[0] = I32(Sent(Owner(env), g_host->EventSend((ScriptTarget)target, args[1].of.i32, name.data(), name.size(), payload.data(), payload.size(), args[6].of.i32 != 0, why, sizeof(why)), why));
                return nullptr;
        }

        wasm_trap_t * SendTo(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                std::string resource, name, payload;
                if (!Read(caller, args[0], args[1], 63, resource) || !Read(caller, args[2], args[3], 63, name) || !Read(caller, args[4], args[5], 16u << 20, payload))
                {
                        return Trap("engine.send_to was given a resource, name or payload it can't take");
                }
                char why[SCRIPT_EVENT_WHY_MAX] = {};
                results[0] = I32(Sent(Owner(env), g_host->EventSendTo(resource.data(), resource.size(), name.data(), name.size(), payload.data(), payload.size(), args[6].of.i32 != 0, why, sizeof(why)), why));
                return nullptr;
        }

        wasm_trap_t * EngineEvent(void *, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                std::string name;
                if (!Read(caller, args[0], args[1], 63, name))
                {
                        return Trap("engine.engine_event was given a name it can't take");
                }
                results[0] = I32(g_host->EventEngine(name.data(), name.size()) ? 1 : 0);
                return nullptr;
        }

        wasm_trap_t * Cancel(void *, wasmtime_caller_t *, const wasmtime_val_t *, size_t, wasmtime_val_t * results, size_t)
        {
                results[0] = I32(g_host->EventCancel() ? 1 : 0);
                return nullptr;
        }

        wasm_trap_t * Invoke(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                std::string resource, name, payload, answer;
                if (!Read(caller, args[0], args[1], 63, resource) || !Read(caller, args[2], args[3], 1u << 20, name) || !Read(caller, args[4], args[5], 16u << 20, payload))
                {
                        return Trap("engine.invoke was given a resource, name or payload it can't take");
                }
                uint32_t count = 0;
                bool done = g_host->FunctionReference(resource.data(), resource.size(), name.data(), name.size(), payload.data(), payload.size(), &count, Collect, &answer);
                WasmScriptRuntime & runtime = Owner(env);
                int64_t nested = g_host->ExportNestedNs();
                if (nested > 0 && runtime.deadline != INT64_MAX)
                {
                        runtime.deadline += nested;
                }
                if (!done)
                {
                        results[0] = I32(Failed(Owner(env), answer.empty() ? resource + " has no " + name : answer));
                        return nullptr;
                }
                results[0] = I32(Result(Owner(env), answer));
                return nullptr;
        }

        wasm_trap_t * Service(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                std::string name, payload, answer;
                if (!Read(caller, args[0], args[1], 63, name) || !Read(caller, args[2], args[3], 16u << 20, payload))
                {
                        return Trap("engine.service was given a name or payload it can't take");
                }
                bool done = g_host->ServiceCall(name.data(), name.size(), payload.data(), payload.size(), Collect, &answer);
                results[0] = I32(done ? Result(Owner(env), std::move(answer)) : Failed(Owner(env), answer.empty() ? "the engine has no service " + name : answer));
                return nullptr;
        }

        wasm_trap_t * Native(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                std::string space, name, payload, answer;
                if (!Read(caller, args[0], args[1], 63, space) || !Read(caller, args[2], args[3], 63, name) || !Read(caller, args[4], args[5], 16u << 20, payload))
                {
                        return Trap("engine.native was given a space, name or payload it can't take");
                }
                char why[512] = {};
                bool done = g_host->NativeCall(space.data(), space.size(), name.data(), name.size(), payload.data(), payload.size(), Collect, &answer, why, sizeof(why));
                results[0] = I32(done ? Result(Owner(env), std::move(answer)) : Failed(Owner(env), why));
                return nullptr;
        }

        wasm_trap_t * ReadFile(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                WasmScriptRuntime & runtime = Owner(env);
                std::string path, content;
                if (!Read(caller, args[0], args[1], 127, path))
                {
                        return Trap("engine.read_file was given a path it can't take");
                }
                bool read = g_host->OpenFile(runtime.resource, path.c_str(), Collect, &content);
                results[0] = I32(read ? Result(runtime, std::move(content)) : Failed(runtime, path + " isn't a file of " + runtime.name));
                return nullptr;
        }

        wasm_trap_t * Caller(void * env, wasmtime_caller_t *, const wasmtime_val_t *, size_t, wasmtime_val_t * results, size_t)
        {
                size_t size = 0;
                const char * caller = g_host->ExportCaller(&size);
                results[0] = I32(Result(Owner(env), caller ? std::string(caller, size) : std::string()));
                return nullptr;
        }

        wasm_trap_t * Resource(void * env, wasmtime_caller_t *, const wasmtime_val_t *, size_t, wasmtime_val_t * results, size_t)
        {
                results[0] = I32(Result(Owner(env), Owner(env).name));
                return nullptr;
        }

        wasm_trap_t * Take(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                std::string & held = Owner(env).result;
                uint8_t * buffer = held.size() <= U32(args[1]) ? At(caller, U32(args[0]), held.size()) : nullptr;
                if (!buffer)
                {
                        return Trap("engine.take was given a buffer smaller than the result, or outside the module's memory");
                }
                memcpy(buffer, held.data(), held.size());
                results[0] = I32((int32_t)held.size());
                held.clear();
                return nullptr;
        }

        wasm_trap_t * Error(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                const std::string & error = Owner(env).error;
                size_t copied = std::min<size_t>(error.size(), U32(args[1]));
                uint8_t * buffer = At(caller, U32(args[0]), copied);
                if (!buffer)
                {
                        return Trap("engine.error was given a buffer outside the module's memory");
                }
                memcpy(buffer, error.data(), copied);
                results[0] = I32((int32_t)std::min<size_t>(error.size(), INT32_MAX));
                return nullptr;
        }

        wasm_trap_t * Reply(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t *, size_t)
        {
                WasmScriptRuntime & runtime = Owner(env);
                if (!Read(caller, args[0], args[1], 16u << 20, runtime.reply))
                {
                        return Trap("engine.reply was given an answer outside the module's memory");
                }
                runtime.replied = true;
                return nullptr;
        }

        wasm_trap_t * Token(void *, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t *, size_t)
        {
                uint8_t * buffer = At(caller, U32(args[0]), 17);
                if (!buffer)
                {
                        return Trap("engine.token was given a buffer outside the module's memory");
                }
                g_host->RefToken((char *)buffer);
                return nullptr;
        }

        wasm_trap_t * Keep(void * env, wasmtime_caller_t *, const wasmtime_val_t * args, size_t, wasmtime_val_t *, size_t)
        {
                if (args[0].of.i32 < 0 || args[0].of.i32 > 1)
                {
                        return Trap("engine.keep was given a slot other than 0 or 1");
                }
                ((WasmModule *)env)->kept[args[0].of.i32] = args[1].of.i64;
                return nullptr;
        }

        wasm_trap_t * Kept(void * env, wasmtime_caller_t *, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                if (args[0].of.i32 < 0 || args[0].of.i32 > 1)
                {
                        return Trap("engine.kept was given a slot other than 0 or 1");
                }
                results[0] = I64(((WasmModule *)env)->kept[args[0].of.i32]);
                return nullptr;
        }

        wasm_trap_t * Random(void *, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                uint8_t * buffer = U32(args[1]) <= 65536 ? At(caller, U32(args[0]), U32(args[1])) : nullptr;
                if (!buffer)
                {
                        return Trap("engine.random was given a buffer over 64 KB, or outside the module's memory");
                }
                size_t filled = 0;
                while (filled < U32(args[1]))
                {
                        ssize_t got = getrandom(buffer + filled, U32(args[1]) - filled, 0);
                        if (got <= 0)
                        {
                                return Trap("engine.random couldn't read the system's random source");
                        }
                        filled += (size_t)got;
                }
                results[0] = I32((int32_t)filled);
                return nullptr;
        }

        wasm_trap_t * ClockMs(void *, wasmtime_caller_t *, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                timespec now{};
                clock_gettime(args[0].of.i32 != 0 ? CLOCK_REALTIME : CLOCK_MONOTONIC, &now);
                results[0] = I64((int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000);
                return nullptr;
        }

        void Pause(void * env, wasmtime_caller_t *, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t, wasm_trap_t **, wasmtime_async_continuation_t * continuation)
        {
                WasmModule & module = *(WasmModule *)env;
                results[0] = I32(-1);
                continuation->callback = [](void *) { return true; };
                continuation->env = nullptr;
                continuation->finalizer = nullptr;
                if (!module.pausable || module.depth != 1)
                {
                        return;
                }
                module.wakeAt = Clock() + (int64_t)std::max(args[0].of.i32, 0) * 1000000;
                module.pauseResult = results;
                continuation->env = &module;
                continuation->callback = [](void * env)
                {
                        WasmModule & paused = *(WasmModule *)env;
                        bool ready = Clock() >= paused.wakeAt || !paused.queued.empty();
                        if (ready)
                        {
                                *paused.pauseResult = I32((int32_t)paused.queued.size());
                        }
                        return ready;
                };
        }

        wasm_trap_t * NextEvent(void * env, wasmtime_caller_t *, const wasmtime_val_t *, size_t, wasmtime_val_t * results, size_t)
        {
                WasmModule & module = *(WasmModule *)env;
                if (module.queued.empty())
                {
                        results[0] = I32(-1);
                        return nullptr;
                }
                QueuedEvent next = std::move(module.queued.front());
                module.queued.erase(module.queued.begin());
                std::string packed = "\x95\xD3";
                Big(packed, (uint64_t)(int64_t)next.channel, 8);
                packed += '\xDB';
                Big(packed, next.name.size(), 4);
                packed += next.name;
                packed += '\xC6';
                Big(packed, next.payload.size(), 4);
                packed += next.payload;
                packed += '\xD3';
                Big(packed, (uint64_t)(int64_t)next.source, 8);
                packed += next.raw ? '\xC3' : '\xC2';
                results[0] = I32(Result(*module.runtime, std::move(packed)));
                return nullptr;
        }

        wasm_trap_t * OutOfMemory(void * env, wasmtime_caller_t *, const wasmtime_val_t *, size_t, wasmtime_val_t *, size_t)
        {
                ((WasmModule *)env)->outOfMemory = true;
                return nullptr;
        }

        wasm_trap_t * Budget(void * env, wasmtime_caller_t *, const wasmtime_val_t *, size_t, wasmtime_val_t * results, size_t)
        {
                WasmScriptRuntime & runtime = Owner(env);
                int64_t left = g_host->ResourceQuotaLeft(runtime.resource);
                if (runtime.calls == 1 && left != INT64_MAX)
                {
                        runtime.deadline = Clock() + (int64_t)runtime.budgetMs * 1000000;
                }
                results[0] = I32(left > 0 ? 1 : 0);
                return nullptr;
        }

        wasm_trap_t * Now(void *, wasmtime_caller_t *, const wasmtime_val_t *, size_t, wasmtime_val_t * results, size_t)
        {
                results[0] = I64((int64_t)g_host->Now());
                return nullptr;
        }

        wasm_trap_t * Stop(void * env, wasmtime_caller_t *, const wasmtime_val_t * args, size_t, wasmtime_val_t *, size_t)
        {
                ScriptResource * resource = Owner(env).resource;
                if (args[0].of.i32 != 0)
                {
                        g_host->ResourceRestartLater(resource);
                }
                else
                {
                        g_host->ResourceStopLater(resource);
                }
                return nullptr;
        }

        wasm_trap_t * ModuleFdWrite(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                WasmModule & module = *(WasmModule *)env;
                size_t dropped = 0;
                results[0] = I32(FdWrite(caller, args, module.stdio, module.stdio.size() + 65536, dropped));
                Lines(module.stdio, false, *module.runtime);
                if (dropped > 0)
                {
                        module.runtime->Trace(SCRIPT_LEVEL_WARNING, module.file + " wrote over 64 KB in one go: " + std::to_string(dropped) + " bytes were left out");
                }
                return nullptr;
        }

        wasm_trap_t * WorkerLog(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t *, size_t)
        {
                auto & worker = *(WasmScriptRuntime::Worker *)env;
                std::string text;
                if (Read(caller, args[1], args[2], 1u << 20, text))
                {
                        std::lock_guard<std::mutex> guard(worker.lock);
                        size_t room = worker.stdio.size() < 1024 * 1024 ? 1024 * 1024 - worker.stdio.size() : 0;
                        worker.stdio.append(text.substr(0, room)).append(text.size() < room ? "\n" : "");
                        worker.dropped += text.size() > room ? text.size() - room : 0;
                }
                return nullptr;
        }

        wasm_trap_t * WorkerFdWrite(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                auto & worker = *(WasmScriptRuntime::Worker *)env;
                std::lock_guard<std::mutex> guard(worker.lock);
                results[0] = I32(FdWrite(caller, args, worker.stdio, 1024 * 1024, worker.dropped));
                return nullptr;
        }

        wasmtime_error_t * ModuleEpoch(wasmtime_context_t *, void * env, uint64_t * delta, wasmtime_update_deadline_kind_t * kind)
        {
                WasmScriptRuntime & runtime = Owner(env);
                if (runtime.condemned || Clock() >= runtime.deadline)
                {
                        runtime.overran = !runtime.condemned;
                        return wasmtime_error_new(runtime.condemned ? "the resource is stopping" : "the script ran over its budget");
                }
                *delta = 1;
                *kind = WASMTIME_UPDATE_DEADLINE_CONTINUE;
                return nullptr;
        }

        wasmtime_error_t * WorkerEpoch(wasmtime_context_t *, void * env, uint64_t * delta, wasmtime_update_deadline_kind_t * kind)
        {
                auto & worker = *(WasmScriptRuntime::Worker *)env;
                if (worker.cancelled.load(std::memory_order_relaxed))
                {
                        return wasmtime_error_new("the worker was cancelled");
                }
                if (Clock() >= worker.deadline)
                {
                        return wasmtime_error_new("the worker ran for more than 60 s");
                }
                *delta = 1;
                *kind = WASMTIME_UPDATE_DEADLINE_CONTINUE;
                return nullptr;
        }

        void RunWorker(std::shared_ptr<WasmScriptRuntime::Worker> worker, wasmtime_module_t * code, std::string function, std::string input)
        {
                static wasm_functype_t * logType = FunctionType({ WASM_I32, WASM_I32, WASM_I32 }, {});
                wasmtime_store_t * store = wasmtime_store_new(WasmEngine(), nullptr, nullptr);
                Limit(store, worker->limit);
                wasmtime_context_t * context = wasmtime_store_context(store);
                wasmtime_context_set_epoch_deadline(context, 1);
                wasmtime_store_epoch_deadline_callback(store, WorkerEpoch, worker.get(), nullptr);
                wasmtime_linker_t * linker = wasmtime_linker_new(WasmEngine());
                wasmtime_linker_allow_shadowing(linker, true);
                wasmtime_error_t * failed = wasmtime_linker_define_wasi(linker);
                failed = failed ? failed : wasmtime_context_set_wasi(context, wasi_config_new());
                for (const char * space : { "engine", "env" })
                {
                        failed = failed ? failed : wasmtime_linker_define_func(linker, space, strlen(space), "log", 3, logType, WorkerLog, worker.get(), nullptr);
                }
                failed = failed ? failed : wasmtime_linker_define_func(linker, "wasi_snapshot_preview1", 22, "fd_write", 8, FdWriteType(), WorkerFdWrite, worker.get(), nullptr);
                failed = failed ? failed : wasmtime_linker_define_unknown_imports_as_traps(linker, code);
                wasmtime_instance_t instance{};
                wasm_trap_t * trap = nullptr;
                if (!failed)
                {
                        failed = wasmtime_linker_instantiate(linker, context, code, &instance, &trap);
                }
                wasmtime_extern_t initialize, memory, alloc, entry;
                bool linked = !failed && !trap && wasmtime_instance_export_get(context, &instance, "memory", 6, &memory) && memory.kind == WASMTIME_EXTERN_MEMORY && wasmtime_instance_export_get(context, &instance, "__engine_alloc", 14, &alloc) && alloc.kind == WASMTIME_EXTERN_FUNC && wasmtime_instance_export_get(context, &instance, function.data(), function.size(), &entry) && entry.kind == WASMTIME_EXTERN_FUNC;
                if (linked && (wasmtime_instance_export_get(context, &instance, "_initialize", 11, &initialize) || wasmtime_instance_export_get(context, &instance, "__wasm_call_ctors", 17, &initialize)) && initialize.kind == WASMTIME_EXTERN_FUNC)
                {
                        failed = wasmtime_func_call(context, &initialize.of.func, nullptr, 0, nullptr, 0, &trap);
                        linked = !failed && !trap;
                }
                auto place = [&](size_t size) -> uint32_t
                {
                        wasmtime_val_t args[1] = { I32((int32_t)size) }, results[1] = {};
                        failed = wasmtime_func_call(context, &alloc.of.func, args, 1, results, 1, &trap);
                        uint32_t at = failed || trap ? 0 : U32(results[0]);
                        size_t memorySize = wasmtime_memory_data_size(context, &memory.of.memory);
                        return at && (size_t)at <= memorySize && size <= memorySize - at ? at : 0;
                };
                bool done = false;
                std::string answer;
                uint32_t in = linked ? place(std::max<size_t>(input.size(), 1)) : 0;
                uint32_t out = in ? place(1u << 20) : 0;
                if (in && out)
                {
                        memcpy(wasmtime_memory_data(context, &memory.of.memory) + in, input.data(), input.size());
                        wasmtime_val_t args[4] = { I32((int32_t)in), I32((int32_t)input.size()), I32((int32_t)out), I32(1 << 20) }, results[1] = {};
                        failed = wasmtime_func_call(context, &entry.of.func, args, 4, results, 1, &trap);
                        int32_t size = results[0].of.i32;
                        done = !failed && !trap && size >= 0 && (uint32_t)size <= 1u << 20;
                        if (done)
                        {
                                answer.assign((const char *)wasmtime_memory_data(context, &memory.of.memory) + out, (size_t)size);
                        }
                }
                std::string why = failed || trap ? WasmError(failed, trap) : std::string();
                {
                        std::lock_guard<std::mutex> guard(worker->lock);
                        worker->done = true;
                        worker->failed = !done;
                        worker->result = done ? std::move(answer) : why.empty() ? "worker " + function + " couldn't run: the module has no such export, or no memory or __engine_alloc" : std::move(why);
                }
                wasmtime_linker_delete(linker);
                wasmtime_store_delete(store);
                wasmtime_module_delete(code);
        }

        wasm_trap_t * WorkerStart(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                WasmModule & module = *(WasmModule *)env;
                WasmScriptRuntime & runtime = *module.runtime;
                std::string function, input;
                if (!Read(caller, args[0], args[1], 63, function) || !Read(caller, args[2], args[3], 16u << 20, input))
                {
                        return Trap("engine.worker_start was given a name or input outside the module's memory");
                }
                if (!runtime.info.unsafeWorker)
                {
                        results[0] = I32(Failed(runtime, runtime.name + " may not start workers: list it in server.hcl's SandboxUnsafeWorker"));
                        return nullptr;
                }
                if (runtime.workers.size() >= 8)
                {
                        results[0] = I32(Failed(runtime, "a resource runs at most 8 workers at once"));
                        return nullptr;
                }
                int64_t limit = std::min(runtime.Spare(nullptr), runtime.memoryMost / 4);
                if (limit < 1024 * 1024)
                {
                        results[0] = I32(Failed(runtime, "less than 1 MB of " + runtime.name + "'s memory is left, too little for a worker"));
                        return nullptr;
                }
                auto worker = std::make_shared<WasmScriptRuntime::Worker>();
                worker->owner = &module;
                worker->limit = limit;
                worker->deadline = Clock() + (int64_t)60 * 1000000000;
                wasmtime_module_t * code = wasmtime_module_clone(module.module);
                try
                {
                        worker->thread = std::thread(RunWorker, worker, code, std::move(function), std::move(input));
                }
                catch (...)
                {
                        wasmtime_module_delete(code);
                        results[0] = I32(Failed(runtime, "a worker thread couldn't be started"));
                        return nullptr;
                }
                int32_t id = runtime.nextWorker++;
                runtime.workers[id] = worker;
                results[0] = I32(id);
                return nullptr;
        }

        template<typename Job>
        int32_t Finished(std::map<int32_t, std::shared_ptr<Job>> & jobs, int32_t id, const void * owner, std::shared_ptr<Job> & found)
        {
                auto at = jobs.find(id);
                if (at == jobs.end() || at->second->owner != owner)
                {
                        return -2;
                }
                {
                        std::lock_guard<std::mutex> guard(at->second->lock);
                        if (!at->second->done)
                        {
                                return -3;
                        }
                }
                found = at->second;
                jobs.erase(at);
                found->thread.join();
                return 0;
        }

        wasm_trap_t * WorkerPoll(void * env, wasmtime_caller_t *, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                WasmScriptRuntime & runtime = Owner(env);
                std::shared_ptr<WasmScriptRuntime::Worker> worker;
                int32_t status = Finished(runtime.workers, args[0].of.i32, env, worker);
                if (worker)
                {
                        Lines(worker->stdio, true, runtime);
                        if (worker->dropped > 0)
                        {
                                runtime.Trace(SCRIPT_LEVEL_WARNING, "A worker wrote over 1 MB: " + std::to_string(worker->dropped) + " bytes were left out");
                        }
                        status = worker->failed ? Failed(runtime, worker->result) : Result(runtime, worker->result);
                }
                results[0] = I32(status);
                return nullptr;
        }

        wasm_trap_t * ProcessStart(void * env, wasmtime_caller_t * caller, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                WasmScriptRuntime & runtime = Owner(env);
                std::string command;
                if (!Read(caller, args[0], args[1], 1u << 20, command))
                {
                        return Trap("engine.process_start was given a command outside the module's memory");
                }
                if (!runtime.info.unsafeChildProcess)
                {
                        results[0] = I32(Failed(runtime, runtime.name + " may not start processes: list it in server.hcl's SandboxUnsafeChildProcess"));
                        return nullptr;
                }
                if (runtime.processes.size() >= 8)
                {
                        results[0] = I32(Failed(runtime, "a resource runs at most 8 processes at once"));
                        return nullptr;
                }
                auto process = std::make_shared<WasmScriptRuntime::Process>();
                process->owner = (const WasmModule *)env;
                try
                {
                        process->thread = std::thread([process, command, folder = runtime.root]
                        {
                                SpawnOptions options;
                                options.cancel = &process->cancelled;
                                ProcessResult done = SpawnProgram({ "sh", "-c", "cd \"$0\" && exec sh -c \"$1\"", folder, command }, 1024 * 1024, 60000, options);
                                std::lock_guard<std::mutex> guard(process->lock);
                                process->result = std::move(done);
                                process->done = true;
                        });
                }
                catch (...)
                {
                        results[0] = I32(Failed(runtime, "a process thread couldn't be started"));
                        return nullptr;
                }
                int32_t id = runtime.nextProcess++;
                runtime.processes[id] = process;
                results[0] = I32(id);
                return nullptr;
        }

        wasm_trap_t * ProcessPoll(void * env, wasmtime_caller_t *, const wasmtime_val_t * args, size_t, wasmtime_val_t * results, size_t)
        {
                WasmScriptRuntime & runtime = Owner(env);
                std::shared_ptr<WasmScriptRuntime::Process> process;
                int32_t status = Finished(runtime.processes, args[0].of.i32, env, process);
                if (process)
                {
                        const ProcessResult & done = process->result;
                        std::string packed = "\x95";
                        packed += done.started ? '\xC3' : '\xC2';
                        packed += '\xD3';
                        Big(packed, (uint64_t)(int64_t)done.exitCode, 8);
                        packed += '\xDB';
                        Big(packed, done.output.size(), 4);
                        packed += done.output;
                        packed += done.truncated ? '\xC3' : '\xC2';
                        packed += done.timedOut ? '\xC3' : '\xC2';
                        status = Result(runtime, std::move(packed));
                }
                results[0] = I32(status);
                return nullptr;
        }

        struct Import
        {
                const char * name;
                std::initializer_list<wasm_valkind_t> params;
                std::initializer_list<wasm_valkind_t> results;
                wasmtime_func_callback_t callback;
        };

        const Import IMPORTS[] = {
                { "log", { WASM_I32, WASM_I32, WASM_I32 }, {}, Log },
                { "listen", { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, {}, Listen },
                { "send", { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, { WASM_I32 }, Send },
                { "send_to", { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, { WASM_I32 }, SendTo },
                { "engine_event", { WASM_I32, WASM_I32 }, { WASM_I32 }, EngineEvent },
                { "cancel", {}, { WASM_I32 }, Cancel },
                { "invoke", { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, { WASM_I32 }, Invoke },
                { "service", { WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, { WASM_I32 }, Service },
                { "native", { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, { WASM_I32 }, Native },
                { "read_file", { WASM_I32, WASM_I32 }, { WASM_I32 }, ReadFile },
                { "caller", {}, { WASM_I32 }, Caller },
                { "resource", {}, { WASM_I32 }, Resource },
                { "take", { WASM_I32, WASM_I32 }, { WASM_I32 }, Take },
                { "error", { WASM_I32, WASM_I32 }, { WASM_I32 }, Error },
                { "reply", { WASM_I32, WASM_I32 }, {}, Reply },
                { "token", { WASM_I32 }, {}, Token },
                { "budget", {}, { WASM_I32 }, Budget },
                { "out_of_memory", {}, {}, OutOfMemory },
                { "now", {}, { WASM_I64 }, Now },
                { "stop", { WASM_I32 }, {}, Stop },
                { "worker_start", { WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, { WASM_I32 }, WorkerStart },
                { "worker_poll", { WASM_I32 }, { WASM_I32 }, WorkerPoll },
                { "process_start", { WASM_I32, WASM_I32 }, { WASM_I32 }, ProcessStart },
                { "process_poll", { WASM_I32 }, { WASM_I32 }, ProcessPoll },
                { "keep", { WASM_I32, WASM_I64 }, {}, Keep },
                { "kept", { WASM_I32 }, { WASM_I64 }, Kept },
                { "random", { WASM_I32, WASM_I32 }, { WASM_I32 }, Random },
                { "clock", { WASM_I32 }, { WASM_I64 }, ClockMs },
                { "next_event", {}, { WASM_I32 }, NextEvent },
        };
}

std::string WasmError(wasmtime_error_t * error, wasm_trap_t * trap)
{
        wasm_name_t message{};
        if (error)
        {
                wasmtime_error_message(error, &message);
                wasmtime_error_delete(error);
        }
        else if (trap)
        {
                wasm_trap_message(trap, &message);
        }
        if (trap)
        {
                wasm_trap_delete(trap);
        }
        std::string out(message.data ? message.data : "", message.size);
        wasm_byte_vec_delete(&message);
        while (!out.empty() && out.back() == '\0')
        {
                out.pop_back();
        }
        return out;
}

wasm_engine_t * WasmEngine()
{
        static wasm_engine_t * engine = []
        {
                setenv("WASMTIME_BACKTRACE_DETAILS", "1", 1);
                wasm_config_t * config = wasm_config_new();
                wasmtime_config_epoch_interruption_set(config, true);
                wasmtime_config_wasm_exceptions_set(config, true);
                if (wasmtime_error_t * failed = wasmtime_config_cache_config_load(config, nullptr))
                {
                        wasmtime_error_delete(failed);
                }
                wasm_engine_t * made = wasm_engine_new_with_config(config);
                std::thread([made]
                {
                        while (true)
                        {
                                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                                wasmtime_engine_increment_epoch(made);
                        }
                }).detach();
                return made;
        }();
        return engine;
}

uint32_t WasmModule::Copy(std::string_view bytes)
{
        wasmtime_val_t args[1] = { I32((int32_t)std::max<size_t>(bytes.size(), 1)) }, results[1] = {};
        if (!Call(alloc, args, 1, results, 1, "__engine_alloc", false))
        {
                return 0;
        }
        wasmtime_context_t * context = wasmtime_store_context(store);
        size_t size = wasmtime_memory_data_size(context, &memory);
        uint32_t at = U32(results[0]);
        if (!at || (size_t)at > size || bytes.size() > size - at)
        {
                return 0;
        }
        memcpy(wasmtime_memory_data(context, &memory) + at, bytes.data(), bytes.size());
        return at;
}

uint32_t WasmModule::Stage(std::string_view bytes, size_t & used)
{
        uint32_t at = scratch + (uint32_t)used;
        memcpy(wasmtime_memory_data(wasmtime_store_context(store), &memory) + at, bytes.data(), bytes.size());
        used += bytes.size();
        return at;
}

void WasmModule::Free(uint32_t at, size_t size)
{
        if (at && waiting)
        {
                laterFrees.emplace_back(at, size);
        }
        else if (at)
        {
                wasmtime_val_t args[2] = { I32((int32_t)at), I32((int32_t)std::max<size_t>(size, 1)) };
                Call(release, args, 2, nullptr, 0, "__engine_free", false);
        }
}

namespace
{
        struct Entered
        {
                WasmModule & module;
                bool outer;

                Entered(WasmModule & into, bool start) : module(into), outer(into.runtime->calls == 0)
                {
                        WasmScriptRuntime & owner = *module.runtime;
                        if (outer)
                        {
                                owner.budgetMs = start || g_host->ResourceQuotaLeft(owner.resource) == INT64_MAX ? owner.info.startMs : owner.info.callMs;
                                owner.deadline = Clock() + (int64_t)owner.budgetMs * 1000000;
                        }
                        if (module.depth == 0)
                        {
                                module.limit = owner.Spare(&module);
                                Limit(module.store, module.limit);
                        }
                        owner.calls++;
                        module.depth++;
                }

                ~Entered()
                {
                        module.depth--;
                        module.runtime->calls--;
                        if (outer)
                        {
                                module.runtime->deadline = INT64_MAX;
                        }
                }
        };
}

bool WasmModule::Call(const wasmtime_func_t & function, const wasmtime_val_t * args, size_t count, wasmtime_val_t * results, size_t resultCount, const char * what, bool start)
{
        if (faulted || gone || runtime->condemned || waiting)
        {
                return false;
        }
        wasm_trap_t * trap = nullptr;
        wasmtime_error_t * failed = nullptr;
        wasmtime_call_future_t * future = nullptr;
        bool mayPause = false;
        bool done = false;
        {
                Entered entered(*this, start);
                bool outerPausable = std::exchange(pausable, !start && depth == 1 && resultCount == 0);
                mayPause = pausable;
                if (mayPause)
                {
                        waitingArgs.assign(args, args + count);
                        waitingTrap = nullptr;
                        waitingFailed = nullptr;
                }
                future = wasmtime_func_call_async(wasmtime_store_context(store), &function, mayPause ? waitingArgs.data() : args, count, results, resultCount, mayPause ? &waitingTrap : &trap, mayPause ? &waitingFailed : &failed);
                done = wasmtime_call_future_poll(future);
                pausable = outerPausable;
        }
        if (!done)
        {
                waiting = future;
                waitingWhat = what;
                return true;
        }
        wasmtime_call_future_delete(future);
        return mayPause ? Settle(waitingFailed, waitingTrap, what) : Settle(failed, trap, what);
}

bool WasmModule::Resume()
{
        bool done = false;
        {
                Entered entered(*this, false);
                pausable = true;
                done = wasmtime_call_future_poll(waiting);
                pausable = false;
        }
        if (!done)
        {
                return true;
        }
        wasmtime_call_future_delete(waiting);
        waiting = nullptr;
        waitingArgs.clear();
        bool settled = Settle(waitingFailed, waitingTrap, waitingWhat);
        std::vector<std::pair<uint32_t, size_t>> frees;
        frees.swap(laterFrees);
        for (const auto & [at, size] : frees)
        {
                Free(at, size);
        }
        return settled;
}

bool WasmModule::Settle(wasmtime_error_t * failed, wasm_trap_t * trap, const std::string & what)
{
        WasmScriptRuntime & owner = *runtime;
        if (!failed && !trap)
        {
                return true;
        }
        bool overran = std::exchange(owner.overran, false);
        bool trapped = trap != nullptr;
        std::string why = WasmError(failed, trap);
        if (blood && trapped)
        {
                static const char * const NAMES[] = { "integer_overflow", "division_by_zero", "shift_out_of_bounds", "bounds_check", "requires_violation", "ensures_violation", "arena_out_of_memory", "step_budget_exceeded", "assertion_failed", "utf8_boundary", "heap_budget_exceeded", "callback_off_thread", "host_memory_limit", "host_depth_limit" };
                wasmtime_context_t * context = wasmtime_store_context(store);
                wasmtime_val_t pointer{};
                wasm_trap_t * recordTrap = nullptr;
                wasmtime_error_t * recordFailed = nullptr;
                wasmtime_call_future_t * record = wasmtime_func_call_async(context, &bloodTrap, nullptr, 0, &pointer, 1, &recordTrap, &recordFailed);
                while (!wasmtime_call_future_poll(record))
                {
                }
                wasmtime_call_future_delete(record);
                uint32_t kind = 0;
                if (!recordFailed && !recordTrap && U32(pointer) + 16 <= wasmtime_memory_data_size(context, &memory))
                {
                        memcpy(&kind, wasmtime_memory_data(context, &memory) + U32(pointer), 4);
                }
                else
                {
                        WasmError(recordFailed, recordTrap);
                }
                if (why.find("wasm `unreachable` instruction executed") != std::string::npos && kind != 0)
                {
                        std::string out = kind <= sizeof(NAMES) / sizeof(NAMES[0]) ? NAMES[kind - 1] : kind == 21 ? "deadlock" : "trap " + std::to_string(kind - 1);
                        size_t at = 0;
                        int frame = 0;
                        while (at < why.size())
                        {
                                size_t end = why.find('\n', at);
                                std::string line = why.substr(at, end == std::string::npos ? std::string::npos : end - at);
                                at = end == std::string::npos ? why.size() : end + 1;
                                size_t bang = line.find('!');
                                if (line.find(" - ") == std::string::npos || bang == std::string::npos)
                                {
                                        continue;
                                }
                                std::string name = line.substr(bang + 1);
                                if (name.starts_with(".L__blood") || name.starts_with("__blood_") || name.starts_with("qfnthunk_"))
                                {
                                        continue;
                                }
                                if (name.starts_with("blood$"))
                                {
                                        name = name.substr(6, name.find('$', 6) - 6);
                                        name = name.substr(name.find('_') + 1);
                                        size_t hash = name.rfind('_');
                                        if (hash != std::string::npos && name.size() - hash > 16 && std::all_of(name.begin() + (ptrdiff_t)hash + 1, name.end(), [](char c) { return std::isxdigit((unsigned char)c); }))
                                        {
                                                name.erase(hash);
                                        }
                                }
                                std::string function = name.starts_with("server.") ? name.substr(7) : std::string();
                                std::string at;
                                for (size_t source = 0; source < sources.size() && !function.empty() && at.empty(); source++)
                                {
                                        std::string text;
                                        if (!g_host->OpenFile(owner.resource, sources[source].c_str(), Collect, &text))
                                        {
                                                continue;
                                        }
                                        size_t start = 0;
                                        for (int number = 1; start < text.size() && at.empty(); number++)
                                        {
                                                size_t end = text.find('\n', start);
                                                std::string_view row = std::string_view(text).substr(start, end == std::string::npos ? std::string::npos : end - start);
                                                row.remove_prefix(std::min(row.find_first_not_of(" \t"), row.size()));
                                                for (const char * open : { "(", "<" })
                                                {
                                                        size_t hit = row.starts_with("//") ? std::string_view::npos : row.find("fn " + function + open);
                                                        if (hit != std::string_view::npos && (hit == 0 || row[hit - 1] == ' '))
                                                        {
                                                                at = sources[source] + ":" + std::to_string(number);
                                                        }
                                                }
                                                start = end == std::string::npos ? text.size() : end + 1;
                                        }
                                }
                                if (!at.empty())
                                {
                                        name += " (" + at + ")";
                                }
                                out += (frame++ == 0 ? " in " : " < ") + name;
                        }
                        why = out;
                }
        }
        faulted = true;
        owner.Trace(SCRIPT_LEVEL_ERROR, file + ": " + what + (overran ? " ran for over " + std::to_string(owner.budgetMs) + " ms and was stopped (" : " failed (") + why + "); the module starts again on the next tick");
        if (std::exchange(outOfMemory, false))
        {
                owner.Condemn("used all of their " + std::to_string(owner.memoryMost / (1024 * 1024)) + " MB of memory");
        }
        else if (overran && ScriptStrike(&owner.budgetStrikes, Clock()))
        {
                owner.Condemn("ran over their " + std::to_string(owner.budgetMs) + " ms budget 3 times in 10 s");
        }
        return false;
}

WasmScriptRuntime::WasmScriptRuntime(ScriptResource * owner, const ScriptResourceInfo & described) : resource(owner), info(described), name(described.name), root(described.root), sdk(std::string(g_host->folder) + "/game/cpp"), bloodSdk(std::string(g_host->folder) + "/game/blood"), cache(std::string(g_host->folder) + "/cache/webassembly"), bloodCache(std::string(g_host->folder) + "/cache/blood"), memoryMost(std::clamp<int64_t>((int64_t)described.memoryMax, 16ll * 1024 * 1024, 4ll * 1024 * 1024 * 1024))
{
}

WasmScriptRuntime::~WasmScriptRuntime()
{
        if (building)
        {
                std::lock_guard<std::mutex> guard(building->lock);
                if (building->done)
                {
                        building->thread.join();
                        for (Part & part : building->parts)
                        {
                                if (part.code)
                                {
                                        wasmtime_module_delete(part.code);
                                }
                        }
                }
                else
                {
                        building->abandoned = true;
                        building->thread.detach();
                }
        }
        for (auto & [id, worker] : workers)
        {
                worker->cancelled.store(true, std::memory_order_relaxed);
        }
        for (auto & [id, process] : processes)
        {
                process->cancelled.store(true, std::memory_order_relaxed);
        }
        for (auto & [id, worker] : workers)
        {
                worker->thread.join();
        }
        for (auto & [id, process] : processes)
        {
                process->thread.join();
        }
        for (auto & module : modules)
        {
                Destroy(*module);
        }
}

void WasmScriptRuntime::Trace(ScriptLevel level, const std::string & text) const
{
        g_host->Trace(resource, level, text.data(), text.size());
}

void WasmScriptRuntime::Condemn(const std::string & why)
{
        if (condemned)
        {
                return;
        }
        condemned = true;
        g_host->ResourceCondemn(resource, ("Its WebAssembly modules " + why).c_str());
}

bool WasmScriptRuntime::Revive()
{
        if (!condemned || calls > 0)
        {
                return !condemned;
        }
        condemned = false;
        strikes = {};
        budgetStrikes = {};
        memoryMost += 4 * 1024 * 1024 - Spare(nullptr);
        for (const auto & module : modules)
        {
                module->faulted = false;
        }
        return true;
}

int64_t WasmScriptRuntime::Spare(const WasmModule * except) const
{
        int64_t left = memoryMost;
        for (const auto & module : modules)
        {
                if (module.get() != except && !module->gone && module->store)
                {
                        left -= (int64_t)wasmtime_memory_data_size(wasmtime_store_context(module->store), &module->memory);
                }
        }
        for (const auto & [id, worker] : workers)
        {
                left -= worker->limit;
        }
        return left;
}

void WasmScriptRuntime::Listen(WasmModule & module, int channel, bool raw, std::string event, bool on)
{
        Listened key{ channel, raw, std::move(event) };
        if (on && module.listening.insert(key).second)
        {
                listening[key]++;
        }
        else if (!on && module.listening.erase(key) && --listening[key] <= 0)
        {
                listening.erase(key);
        }
}

void WasmScriptRuntime::Destroy(WasmModule & module)
{
        for (const Listened & key : module.listening)
        {
                if (--listening[key] <= 0)
                {
                        listening.erase(key);
                }
        }
        module.listening.clear();
        Lines(module.stdio, true, *this);
        module.gone = true;
        if (module.waiting)
        {
                wasmtime_call_future_delete(module.waiting);
                module.waiting = nullptr;
        }
        module.queued.clear();
        module.laterFrees.clear();
        if (module.linker)
        {
                wasmtime_linker_delete(module.linker);
                module.linker = nullptr;
        }
        if (module.store)
        {
                wasmtime_store_delete(module.store);
                module.store = nullptr;
        }
        if (module.module)
        {
                wasmtime_module_delete(module.module);
                module.module = nullptr;
        }
}

bool WasmScriptRuntime::Instantiate(const std::shared_ptr<WasmModule> & module)
{
        static wasm_functype_t * types[sizeof(IMPORTS) / sizeof(IMPORTS[0])] = {};
        module->runtime = this;
        module->store = wasmtime_store_new(WasmEngine(), nullptr, nullptr);
        module->limit = Spare(module.get());
        Limit(module->store, module->limit);
        wasmtime_store_epoch_deadline_callback(module->store, ModuleEpoch, module.get(), nullptr);
        wasmtime_context_t * context = wasmtime_store_context(module->store);
        wasmtime_context_set_epoch_deadline(context, 1);
        module->linker = wasmtime_linker_new(WasmEngine());
        wasmtime_linker_allow_shadowing(module->linker, true);
        wasmtime_error_t * failed = wasmtime_linker_define_wasi(module->linker);
        failed = failed ? failed : wasmtime_context_set_wasi(context, wasi_config_new());
        for (size_t i = 0; i < sizeof(IMPORTS) / sizeof(IMPORTS[0]) && !failed; i++)
        {
                types[i] = types[i] ? types[i] : FunctionType(IMPORTS[i].params, IMPORTS[i].results);
                for (const char * space : { "engine", "env" })
                {
                        failed = failed ? failed : wasmtime_linker_define_func(module->linker, space, strlen(space), IMPORTS[i].name, strlen(IMPORTS[i].name), types[i], IMPORTS[i].callback, module.get(), nullptr);
                }
        }
        static wasm_functype_t * pauseType = FunctionType({ WASM_I32 }, { WASM_I32 });
        for (const char * space : { "engine", "env" })
        {
                failed = failed ? failed : wasmtime_linker_define_async_func(module->linker, space, strlen(space), "pause", 5, pauseType, Pause, module.get(), nullptr);
        }
        failed = failed ? failed : wasmtime_linker_define_func(module->linker, "wasi_snapshot_preview1", 22, "fd_write", 8, FdWriteType(), ModuleFdWrite, module.get(), nullptr);
        wasm_trap_t * trap = nullptr;
        if (!failed)
        {
                deadline = Clock() + (int64_t)info.startMs * 1000000;
                wasmtime_call_future_t * made = wasmtime_linker_instantiate_async(module->linker, context, module->module, &module->instance, &trap, &failed);
                while (!wasmtime_call_future_poll(made))
                {
                }
                wasmtime_call_future_delete(made);
                deadline = INT64_MAX;
        }
        if (failed || trap)
        {
                Trace(SCRIPT_LEVEL_ERROR, module->file + " couldn't be loaded: " + WasmError(failed, trap));
                return false;
        }
        auto exported = [&](const char * exportName, wasmtime_func_t & out)
        {
                wasmtime_extern_t found;
                if (!wasmtime_instance_export_get(context, &module->instance, exportName, strlen(exportName), &found) || found.kind != WASMTIME_EXTERN_FUNC)
                {
                        return false;
                }
                out = found.of.func;
                return true;
        };
        wasmtime_extern_t memory;
        bool complete = wasmtime_instance_export_get(context, &module->instance, "memory", 6, &memory) && memory.kind == WASMTIME_EXTERN_MEMORY;
        for (auto [exportName, out] : { std::pair<const char *, wasmtime_func_t *>{ "__engine_alloc", &module->alloc }, { "__engine_free", &module->release }, { "__engine_start", &module->start }, { "__engine_tick", &module->tick }, { "__engine_event", &module->event }, { "__engine_call", &module->call }, { "__engine_handlers", &module->handlers } })
        {
                complete = complete && exported(exportName, *out);
        }
        if (!complete)
        {
                Trace(SCRIPT_LEVEL_ERROR, module->file + " isn't a module made with the engine SDK: it needs memory and the __engine_ exports core.h gives it");
                return false;
        }
        module->memory = memory.of.memory;
        module->blood = exported("__blood_last_trap_ptr", module->bloodTrap);
        wasmtime_func_t initialize;
        if ((exported("_initialize", initialize) || exported("__wasm_call_ctors", initialize)) && !module->Call(initialize, nullptr, 0, nullptr, 0, "_initialize", true))
        {
                return false;
        }
        wasmtime_val_t scratchSize[1] = { I32(65536) }, scratchAt[1] = {};
        if (!module->Call(module->alloc, scratchSize, 1, scratchAt, 1, "__engine_alloc", true))
        {
                return false;
        }
        module->scratch = U32(scratchAt[0]);
        return module->Call(module->start, nullptr, 0, nullptr, 0, "its Server block", true);
}

bool WasmScriptRuntime::LoadFile(const char * file)
{
        files.emplace_back(file);
        return true;
}

bool WasmScriptRuntime::Finish()
{
        bool all = true;
        bool bloodDone = false;
        std::vector<std::string> bloodFiles;
        for (const std::string & each : files)
        {
                if (each.ends_with(".blood"))
                {
                        bloodFiles.push_back(each);
                }
        }
        auto build = std::make_shared<Build>();
        for (const std::string & file : files)
        {
                if (file.ends_with(".h") || file.ends_with(".hpp") || (file.ends_with(".blood") && bloodDone))
                {
                        continue;
                }
                Part part;
                part.file = file;
                part.blood = file.ends_with(".blood");
                std::string stem = std::filesystem::path(file).replace_extension().string();
                std::string key = name + "." + stem;
                std::replace(key.begin(), key.end(), '/', '.');
                part.compiledStem = (part.blood ? bloodCache : cache) + "/" + key;
                part.wasmFile = root + "/" + file;
                part.folder = root;
                if (file.ends_with(".wasm"))
                {
                        std::error_code error;
                        if (std::filesystem::exists(root + "/" + stem + ".cpp", error) || std::filesystem::exists(root + "/" + stem + ".blood", error))
                        {
                                continue;
                        }
                }
                else
                {
                        if (part.blood)
                        {
                                bloodDone = true;
                                part.sources = bloodFiles;
                        }
                        else
                        {
                                std::string text;
                                if (!g_host->OpenFile(resource, file.c_str(), Collect, &text))
                                {
                                        Trace(SCRIPT_LEVEL_ERROR, file + " couldn't be read");
                                        all = false;
                                        continue;
                                }
                                if (!HasCppEntry(text))
                                {
                                        continue;
                                }
                        }
                        part.wasmFile = part.compiledStem + ".wasm";
                        part.folder = part.blood ? bloodCache : cache;
                        part.compile = !WasmIsCurrent(part.wasmFile, part.blood ? bloodSdk : sdk, part.blood);
                        if (part.compile)
                        {
                                Trace(SCRIPT_LEVEL_INFO, "Compiling " + file);
                        }
                }
                build->parts.push_back(std::move(part));
        }
        files.clear();
        if (!all || build->parts.empty())
        {
                return all;
        }
        building = build;
        build->thread = std::thread([build, root = root, sdk = sdk, bloodSdk = bloodSdk]
        {
                static std::mutex compiling;
                for (Part & part : build->parts)
                {
                        int64_t began = Clock();
                        if (part.compile)
                        {
                                std::string log;
                                bool compiled = false;
                                {
                                        std::lock_guard<std::mutex> guard(compiling);
                                        compiled = part.blood ? CompileBlood(part.sources, part.wasmFile, root, bloodSdk, log) : CompileCpp(root + "/" + part.file, part.wasmFile, root, sdk, log);
                                }
                                while (!log.empty() && log.back() == '\n')
                                {
                                        log.pop_back();
                                }
                                if (!log.empty())
                                {
                                        part.notes.emplace_back(compiled ? SCRIPT_LEVEL_INFO : SCRIPT_LEVEL_ERROR, log);
                                }
                                if (!compiled)
                                {
                                        continue;
                                }
                        }
                        std::string why;
                        std::string warning;
                        part.code = LoadWasmFile(part.wasmFile, part.folder, part.compiledStem, why, warning);
                        if (!warning.empty())
                        {
                                part.notes.emplace_back(SCRIPT_LEVEL_WARNING, warning);
                        }
                        std::error_code touched;
                        if (!part.file.ends_with(".wasm"))
                        {
                                std::filesystem::last_write_time(part.wasmFile, std::filesystem::file_time_type::clock::now(), touched);
                        }
                        if (!part.code)
                        {
                                part.notes.emplace_back(SCRIPT_LEVEL_ERROR, why);
                                continue;
                        }
                        std::string ms = std::to_string((Clock() - began) / 1000000);
                        if (part.compile)
                        {
                                part.notes.emplace_back(SCRIPT_LEVEL_INFO, "Successfully compiled " + part.file + ", sandboxed (" + ms + " ms)");
                        }
                        else if (!part.file.ends_with(".wasm"))
                        {
                                part.notes.emplace_back(SCRIPT_LEVEL_INFO, part.file + ": source unchanged, using cache (" + ms + " ms)");
                        }
                }
                std::lock_guard<std::mutex> guard(build->lock);
                build->done = true;
                if (build->abandoned)
                {
                        for (Part & part : build->parts)
                        {
                                if (part.code)
                                {
                                        wasmtime_module_delete(part.code);
                                }
                        }
                }
        });
        return true;
}

void WasmScriptRuntime::Tick(uint64_t now)
{
        if (condemned)
        {
                return;
        }
        if (building)
        {
                {
                        std::lock_guard<std::mutex> guard(building->lock);
                        if (!building->done)
                        {
                                return;
                        }
                }
                building->thread.join();
                std::shared_ptr<Build> built = std::move(building);
                bool every = true;
                for (Part & part : built->parts)
                {
                        for (const auto & [level, text] : part.notes)
                        {
                                Trace(level, text);
                        }
                        if (!part.code)
                        {
                                every = false;
                                continue;
                        }
                        auto module = std::make_shared<WasmModule>();
                        module->file = part.file;
                        module->sources = part.sources;
                        module->module = std::exchange(part.code, nullptr);
                        modules.push_back(module);
                        if (!Instantiate(module))
                        {
                                Destroy(*module);
                                modules.pop_back();
                                every = false;
                        }
                }
                std::vector<QueuedEvent> waited;
                waited.swap(early);
                if (!every)
                {
                        Condemn("couldn't all be built and started");
                        return;
                }
                for (const QueuedEvent & queued : waited)
                {
                        TriggerEvent((ScriptChannel)queued.channel, queued.name, queued.payload, queued.source, queued.raw);
                }
        }
        for (size_t i = 0; i < modules.size(); i++)
        {
                std::shared_ptr<WasmModule> & module = modules[i];
                if (!module->faulted || module->depth > 0)
                {
                        continue;
                }
                if (ScriptStrike(&strikes, Clock()))
                {
                        Condemn("failed 3 times in 10 s");
                        return;
                }
                auto fresh = std::make_shared<WasmModule>();
                fresh->file = module->file;
                fresh->sources = module->sources;
                fresh->module = wasmtime_module_clone(module->module);
                Destroy(*module);
                module = fresh;
                if (!Instantiate(module))
                {
                        Destroy(*module);
                        modules.erase(modules.begin() + (ptrdiff_t)i);
                        i--;
                }
        }
        std::vector<std::shared_ptr<WasmModule>> targets = modules;
        for (const auto & module : targets)
        {
                if (module->waiting && (Clock() >= module->wakeAt || !module->queued.empty()))
                {
                        module->Resume();
                }
                while (!module->waiting && !module->faulted && !module->queued.empty())
                {
                        QueuedEvent next = std::move(module->queued.front());
                        module->queued.erase(module->queued.begin());
                        Deliver(module, next.channel, next.name, next.payload, next.source, next.raw);
                }
                if (!module->waiting)
                {
                        wasmtime_val_t args[1] = { I64((int64_t)now) };
                        module->Call(module->tick, args, 1, nullptr, 0, "a tick", false);
                }
        }
}

void WasmScriptRuntime::Deliver(const std::shared_ptr<WasmModule> & module, int channel, std::string_view event, std::string_view payload, int source, bool raw)
{
        if (module->waiting)
        {
                module->queued.push_back(QueuedEvent{ channel, std::string(event), std::string(payload), source, raw });
                return;
        }
        size_t used = 0;
        Placed named(*module, event, used), bytes(*module, payload, used);
        if (named.at && bytes.at)
        {
                wasmtime_val_t args[7] = { I32((int32_t)channel), I32((int32_t)named.at), I32((int32_t)event.size()), I32((int32_t)bytes.at), I32((int32_t)payload.size()), I32(source), I32(raw ? 1 : 0) };
                module->Call(module->event, args, 7, nullptr, 0, ("event " + std::string(event)).c_str(), false);
        }
}

void WasmScriptRuntime::TriggerEvent(ScriptChannel channel, std::string_view event, std::string_view payload, int source, bool raw)
{
        if (building)
        {
                if (early.size() < 4096)
                {
                        early.push_back(QueuedEvent{ (int)channel, std::string(event), std::string(payload), source, raw });
                }
                else if (!earlyDropped)
                {
                        earlyDropped = true;
                        Trace(SCRIPT_LEVEL_WARNING, "4096 events came while it was still compiling: the ones after them are dropped");
                }
                return;
        }
        Listened key{ (int)channel, raw, std::string(event) };
        std::vector<std::shared_ptr<WasmModule>> targets = modules;
        for (const auto & module : targets)
        {
                if (module->listening.count(key))
                {
                        Deliver(module, (int)channel, event, payload, source, raw);
                }
        }
}

int WasmScriptRuntime::CallRef(std::string_view event, std::string_view payload, ScriptSink sink, void * context)
{
        if (building)
        {
                std::string why = name + " is still compiling and takes no calls until it starts";
                sink(context, why.data(), why.size());
                return 2;
        }
        size_t callerSize = 0;
        const char * caller = g_host->ExportCaller(&callerSize);
        std::string callerName(caller ? caller : "", caller ? callerSize : 0);
        std::vector<std::shared_ptr<WasmModule>> targets = modules;
        bool waited = false;
        for (const auto & module : targets)
        {
                if (module->waiting)
                {
                        waited = true;
                        continue;
                }
                std::string outer;
                outer.swap(reply);
                bool outerReplied = replied;
                replied = false;
                int status = 2;
                {
                        size_t used = 0;
                        Placed named(*module, event, used), bytes(*module, payload, used), from(*module, callerName, used);
                        if (named.at && bytes.at && from.at)
                        {
                                wasmtime_val_t args[6] = { I32((int32_t)named.at), I32((int32_t)event.size()), I32((int32_t)bytes.at), I32((int32_t)payload.size()), I32((int32_t)from.at), I32((int32_t)callerName.size()) }, results[1] = {};
                                status = module->Call(module->call, args, 6, results, 1, ("export " + std::string(event)).c_str(), false) ? results[0].of.i32 : 2;
                        }
                }
                std::string answer;
                answer.swap(reply);
                bool answered = replied;
                reply.swap(outer);
                replied = outerReplied;
                if (status == 0)
                {
                        continue;
                }
                if (status != 1)
                {
                        if (!answered || answer.empty())
                        {
                                answer = module->file + "'s " + std::string(event) + " failed";
                        }
                        sink(context, answer.data(), answer.size());
                        return 2;
                }
                if (!answered)
                {
                        answer = "\x91\xC0";
                }
                sink(context, answer.data(), answer.size());
                return 1;
        }
        if (waited)
        {
                std::string why = name + " is waiting inside a handler and takes no calls until it resumes";
                sink(context, why.data(), why.size());
                return 2;
        }
        return 0;
}

size_t WasmScriptRuntime::GetMemoryUsage() const
{
        size_t total = 0;
        for (const auto & module : modules)
        {
                total += module->gone || !module->store ? 0 : wasmtime_memory_data_size(wasmtime_store_context(module->store), &module->memory);
        }
        for (const auto & [id, worker] : workers)
        {
                total += (size_t)worker->limit;
        }
        return total;
}

int WasmScriptRuntime::Handlers()
{
        if (building)
        {
                return 1;
        }
        int total = 0;
        for (const auto & module : modules)
        {
                wasmtime_val_t results[1] = {};
                if (module->waiting)
                {
                        total++;
                }
                else if (module->Call(module->handlers, nullptr, 0, results, 1, "__engine_handlers", false))
                {
                        total += results[0].of.i32;
                }
        }
        return total;
}

bool WasmScriptRuntime::Listens(ScriptChannel channel, std::string_view event, bool raw) const
{
        return building || listening.count(Listened{ (int)channel, raw, std::string(event) }) > 0;
}

namespace
{
        const char * const EXTENSIONS[] = { ".cpp", ".blood", ".wasm", ".h", ".hpp" };

        const IScriptRuntime RUNTIME = {
                "WebAssembly",
                EXTENSIONS,
                sizeof(EXTENSIONS) / sizeof(EXTENSIONS[0]),
                [](ScriptResource * resource) -> void *
                {
                        ScriptResourceInfo info{};
                        return g_host->ResourceDescribe(resource, &info) && info.name && info.root ? new WasmScriptRuntime(resource, info) : nullptr;
                },
                [](void * runtime) { delete (WasmScriptRuntime *)runtime; },
                [](void * runtime, const char * file, const char *, size_t) { return ((WasmScriptRuntime *)runtime)->LoadFile(file); },
                [](void * runtime, uint64_t now) { ((WasmScriptRuntime *)runtime)->Tick(now); },
                [](void * runtime, ScriptChannel channel, const char * name, size_t nameSize, const char * payload, size_t payloadSize, uint32_t, int source, bool raw) { ((WasmScriptRuntime *)runtime)->TriggerEvent(channel, std::string_view(name, nameSize), std::string_view(payload, payloadSize), source, raw); },
                [](void * runtime, const char * name, size_t nameSize, const char * payload, size_t payloadSize, uint32_t, ScriptSink sink, void * context) { return ((WasmScriptRuntime *)runtime)->CallRef(std::string_view(name, nameSize), std::string_view(payload, payloadSize), sink, context); },
                [](const void * runtime) { return ((const WasmScriptRuntime *)runtime)->GetMemoryUsage(); },
                [](const void * runtime) { return ((WasmScriptRuntime *)runtime)->Handlers(); },
                [](void * runtime) { return ((WasmScriptRuntime *)runtime)->Finish(); },
                [](const void * runtime, ScriptChannel channel, const char * name, size_t nameSize, bool raw) { return ((const WasmScriptRuntime *)runtime)->Listens(channel, std::string_view(name, nameSize), raw); },
                [](void * runtime) { return ((WasmScriptRuntime *)runtime)->Revive(); },
        };
}

extern "C" __attribute__((visibility("default"))) const IScriptRuntime * ScriptPluginStart(const IScriptHost * host)
{
        if (!host || host->version != SCRIPT_PLUGIN_VERSION || !host->folder)
        {
                return nullptr;
        }
        g_host = host;
        std::filesystem::path cache = std::filesystem::path(host->folder) / "cache";
        std::error_code error;
        std::filesystem::create_directories(cache, error);
        std::filesystem::permissions(cache, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, error);
        for (const auto & entry : std::filesystem::directory_iterator(cache, error))
        {
                std::string name = entry.path().filename().string();
                if (name != "webassembly" && name != "blood")
                {
                        std::filesystem::remove_all(entry.path(), error);
                }
        }
        for (const char * kind : { "webassembly", "blood" })
        {
                std::filesystem::path folder = cache / kind;
                std::filesystem::create_directories(folder, error);
                std::map<std::string, std::filesystem::file_time_type> newest;
                std::vector<std::pair<std::string, std::filesystem::path>> owned;
                for (const auto & entry : std::filesystem::directory_iterator(folder, error))
                {
                        std::string name = entry.path().filename().string();
                        size_t wasm = name.find(".wasm");
                        size_t dash = name.rfind('-');
                        std::string key = name.ends_with(".cwasm") && dash != std::string::npos ? name.substr(0, dash) : wasm != std::string::npos ? name.substr(0, wasm) : std::string();
                        if (key.empty() || name.starts_with("engine-"))
                        {
                                continue;
                        }
                        std::filesystem::file_time_type at = entry.last_write_time(error);
                        newest[key] = std::max(newest.count(key) ? newest[key] : at, at);
                        owned.emplace_back(key, entry.path());
                }
                std::vector<std::pair<std::filesystem::file_time_type, std::string>> order;
                for (const auto & [key, at] : newest)
                {
                        order.emplace_back(at, key);
                }
                std::sort(order.begin(), order.end(), [](const auto & a, const auto & b) { return a.first > b.first; });
                std::set<std::string> dropped;
                for (size_t i = 64; i < order.size(); i++)
                {
                        dropped.insert(order[i].second);
                }
                for (const auto & [key, path] : owned)
                {
                        if (dropped.count(key))
                        {
                                std::filesystem::remove(path, error);
                        }
                }
        }
        if (LandlockAbi() < 1)
        {
                std::string text = "The WebAssembly runtime can't compile C++ or Blood files: the kernel has no Landlock (Linux 5.13 or later); prebuilt .wasm files still load";
                g_host->EngineLog("scripting", SCRIPT_LEVEL_WARNING, text.data(), text.size());
        }
        return &RUNTIME;
}
