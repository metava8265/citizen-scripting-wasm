#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ScriptLevel
{
        SCRIPT_LEVEL_INFO,
        SCRIPT_LEVEL_WARNING,
        SCRIPT_LEVEL_ERROR,
} ScriptLevel;

typedef enum ScriptChannel
{
        SCRIPT_CHANNEL_LOCAL,
        SCRIPT_CHANNEL_NET,
        SCRIPT_CHANNEL_UI,
} ScriptChannel;

typedef enum ScriptTarget
{
        SCRIPT_TARGET_LOCAL,
        SCRIPT_TARGET_REMOTE,
        SCRIPT_TARGET_EVERYONE,
        SCRIPT_TARGET_UI,
} ScriptTarget;

typedef enum ScriptParam
{
        SCRIPT_PARAM_INT,
        SCRIPT_PARAM_FLOAT,
        SCRIPT_PARAM_BOOL,
        SCRIPT_PARAM_STRING,
        SCRIPT_PARAM_HASH,
        SCRIPT_PARAM_ANY,
        SCRIPT_PARAM_OUT_INT,
        SCRIPT_PARAM_OUT_FLOAT,
        SCRIPT_PARAM_OUT_BOOL,
        SCRIPT_PARAM_OUT_VECTOR,
        SCRIPT_PARAM_IN_OUT_INT,
        SCRIPT_PARAM_IN_OUT_FLOAT,
        SCRIPT_PARAM_BUFFER,
        SCRIPT_PARAM_OPTIONAL_INT,
        SCRIPT_PARAM_OPTIONAL_FLOAT,
} ScriptParam;

typedef enum ScriptResult
{
        SCRIPT_RESULT_NONE,
        SCRIPT_RESULT_INT,
        SCRIPT_RESULT_FLOAT,
        SCRIPT_RESULT_BOOL,
        SCRIPT_RESULT_STRING,
        SCRIPT_RESULT_VECTOR3,
        SCRIPT_RESULT_LONG,
        SCRIPT_RESULT_OPTIONAL_VECTOR3,
} ScriptResult;

typedef struct ScriptVectorSlots
{
        alignas(8) float x;
        alignas(8) float y;
        alignas(8) float z;
} ScriptVectorSlots;

typedef struct ScriptNativeContext
{
        uint64_t * results;
        uint32_t argCount;
        uint64_t * args;
        uint32_t dataCount;
        ScriptVectorSlots * outVectors[4];
        alignas(16) float inVectors[4][4];
        uint8_t pad[96];
} ScriptNativeContext;

typedef void (*ScriptNativeHandler)(ScriptNativeContext * context);

typedef struct ScriptNative
{
        const char * space;
        size_t spaceSize;
        const char * name;
        size_t nameSize;
        uint64_t hash;
        ScriptNativeHandler handler;
        uint8_t result;
        const uint8_t * params;
        int paramCount;
        bool game;
        int shape;
        const struct ScriptNative * self;
        const uint64_t * fixed;
        int fixedCount;
        bool property;
        const struct ScriptNative * setter;
        const void * owner;
        const char * paramNames;
} ScriptNative;

extern thread_local uint64_t ScriptCallingNative;
extern thread_local int ScriptNativePlacing;

const ScriptNative * ScriptNativeFind(const char * space, size_t spaceSize, const char * name, size_t nameSize);
size_t ScriptNativeParamName(const ScriptNative * native, int index, char * out, size_t size);
const char * ScriptNativeSpaceAt(size_t index, size_t * size);
bool ScriptNativeSpaceHasProperties(const char * space, size_t size);
int InvokeNative(const ScriptNative * native, ScriptNativeContext * context);
void ScriptNativeRaised(const ScriptNative * native);
const char * ScriptKeepText(const char * text, size_t size);

static inline void ScriptNativeCopyText(uint64_t * results, char * text)
{
        const char * given = (const char *)(uintptr_t)results[0];
        if (!given)
        {
                return;
        }
        size_t size = 0;
        for (; size < 8192 - 1 && given[size]; size++)
        {
                text[size] = given[size];
        }
        text[size] = '\0';
        results[0] = (uint64_t)(uintptr_t)text;
}

typedef struct ScriptResource ScriptResource;

typedef struct ScriptSlice
{
        const char * data;
        size_t size;
} ScriptSlice;

typedef struct ScriptBuffer
{
        char * data;
        size_t size;
        size_t capacity;
        bool failed;
} ScriptBuffer;

typedef void (*ScriptSink)(void * context, const char * data, size_t size);

typedef struct ScriptName
{
        char * data;
        size_t size;
} ScriptName;

typedef struct ScriptNames
{
        ScriptName * items;
        size_t count;
        size_t capacity;
} ScriptNames;

typedef struct ScriptStrikes
{
        int64_t times[3];
        int count;
        int at;
} ScriptStrikes;

static inline bool ScriptStrike(ScriptStrikes * strikes, int64_t now)
{
        strikes->times[strikes->at] = now;
        strikes->at = (strikes->at + 1) % 3;
        if (strikes->count < 3)
        {
                strikes->count++;
        }
        return strikes->count == 3 && now - strikes->times[strikes->at] <= (int64_t)10 * 1000000000;
}

typedef struct ScriptResourceInfo
{
        const char * name;
        bool server;
        bool ui;
        bool report;
        uint64_t now;
        int callMs;
        int startMs;
        int gcStepUs;
        size_t memoryMax;
        const char * root;
        bool trusted;
        bool unsafeWorker;
        bool unsafeChildProcess;
} ScriptResourceInfo;

typedef struct IScriptRuntime
{
        const char * name;
        const char * const * extensions;
        size_t extensionCount;
        void * (*Create)(ScriptResource * resource);
        void (*Destroy)(void * runtime);
        bool (*LoadFile)(void * runtime, const char * file, const char * source, size_t size);
        void (*Tick)(void * runtime, uint64_t now);
        void (*TriggerEvent)(void * runtime, ScriptChannel channel, const char * name, size_t nameSize, const char * payload, size_t payloadSize, uint32_t count, int source, bool raw);
        int (*CallRef)(void * runtime, const char * name, size_t nameSize, const char * payload, size_t payloadSize, uint32_t count, ScriptSink sink, void * context);
        size_t (*GetMemoryUsage)(const void * runtime);
        int (*handlers)(const void * runtime);
        bool (*finish)(void * runtime);
        bool (*listens)(const void * runtime, ScriptChannel channel, const char * name, size_t nameSize, bool raw);
        bool (*revive)(void * runtime);
} IScriptRuntime;

bool ScriptResourceDescribe(ScriptResource * resource, ScriptResourceInfo * info);
void ScriptTrace(ScriptResource * resource, ScriptLevel level, const char * text, size_t size);
void ScriptResourceCondemn(ScriptResource * resource, const char * why);
bool OpenHostFile(ScriptResource * resource, const char * path, ScriptSink sink, void * context);
bool ScriptEventSend(ScriptTarget target, int player, const char * name, size_t nameSize, const char * payload, size_t payloadSize, bool raw);
bool ScriptEventSendTo(const char * resource, size_t resourceSize, const char * name, size_t nameSize, const char * payload, size_t payloadSize, bool raw);
static constexpr size_t SCRIPT_EVENT_WHY_MAX = 384;
bool ScriptEventSendWhy(ScriptTarget target, int player, const char * name, size_t nameSize, const char * payload, size_t payloadSize, bool raw, char * why, size_t whySize);
bool ScriptEventSendToWhy(const char * resource, size_t resourceSize, const char * name, size_t nameSize, const char * payload, size_t payloadSize, bool raw, char * why, size_t whySize);
bool ScriptEventEngine(const char * name, size_t nameSize);
size_t ScriptSourcePosition(ScriptResource * resource, const char * file, size_t fileSize, uint32_t line, uint32_t column, char * out, size_t outSize);
bool ScriptEventQueueFull(void);
bool ScriptEventCancel(void);
const char * ScriptExportCaller(size_t * size);
bool InvokeFunctionReference(const char * resource, size_t resourceSize, const char * name, size_t nameSize, const char * payload, size_t payloadSize, uint32_t * count, ScriptSink sink, void * context);
int64_t ScriptExportNestedNs(void);
bool ScriptServiceCall(const char * name, size_t nameSize, const char * payload, size_t payloadSize, ScriptSink sink, void * context);
bool ScriptNativeCallPacked(const char * space, size_t spaceSize, const char * name, size_t nameSize, const char * payload, size_t payloadSize, ScriptSink sink, void * context, char * why, size_t whySize);
const char * GetResourceName(ScriptResource * resource);
bool ScriptResourcePackages(ScriptResource * resource, ScriptSink sink, void * context);
void ScriptResourceStopLater(ScriptResource * resource);
int64_t ScriptResourceQuotaLeft(ScriptResource * resource);
void ScriptResourceRestartLater(ScriptResource * resource);
uint64_t ScriptNow();
void ScriptRefToken(char token[17]);
void ScriptEngineLog(const char * channel, ScriptLevel level, const char * text, size_t size);

#ifdef __cplusplus
}
#endif

#ifndef __cplusplus

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <time.h>

static inline int64_t ScriptClock()
{
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        return (int64_t)now.tv_sec * 1000000000 + (int64_t)now.tv_nsec;
}

static inline int64_t ScriptWholeNumber(double number)
{
        return isfinite(number) && fabs(number) < 9223372036854775808.0 ? (int64_t)number : 0;
}

static inline bool ScriptBufferReserve(ScriptBuffer * buffer, size_t more)
{
        if (buffer->failed)
        {
                return false;
        }
        if (more > SIZE_MAX - buffer->size - 1)
        {
                buffer->failed = true;
                return false;
        }
        size_t needed = buffer->size + more + 1;
        if (needed <= buffer->capacity)
        {
                return true;
        }
        size_t capacity = buffer->capacity ? buffer->capacity : 64;
        while (capacity < needed)
        {
                capacity = capacity > SIZE_MAX / 2 ? needed : capacity * 2;
        }
        char * grown = realloc(buffer->data, capacity);
        if (!grown)
        {
                buffer->failed = true;
                return false;
        }
        buffer->data = grown;
        buffer->capacity = capacity;
        return true;
}

static inline void ScriptBufferFree(ScriptBuffer * buffer)
{
        free(buffer->data);
        *buffer = (ScriptBuffer){};
}

static inline void ScriptBufferClear(ScriptBuffer * buffer)
{
        buffer->size = 0;
        buffer->failed = false;
        if (buffer->data)
        {
                buffer->data[0] = '\0';
        }
}

static inline bool ScriptBufferResize(ScriptBuffer * buffer, size_t size)
{
        if (size > buffer->size && !ScriptBufferReserve(buffer, size - buffer->size))
        {
                return false;
        }
        if (buffer->failed)
        {
                return false;
        }
        buffer->size = size;
        if (buffer->data)
        {
                buffer->data[size] = '\0';
        }
        return true;
}

static inline void ScriptBufferWrite(ScriptBuffer * buffer, const void * data, size_t size)
{
        if (!ScriptBufferReserve(buffer, size))
        {
                return;
        }
        if (size)
        {
                memcpy(buffer->data + buffer->size, data, size);
        }
        buffer->size += size;
        buffer->data[buffer->size] = '\0';
}

static inline void ScriptBufferText(ScriptBuffer * buffer, const char * text)
{
        ScriptBufferWrite(buffer, text, strlen(text));
}

static inline void ScriptBufferList(ScriptBuffer * buffer, const char * format, va_list arguments)
{
        va_list measuring;
        va_copy(measuring, arguments);
        int length = vsnprintf(nullptr, 0, format, measuring);
        va_end(measuring);
        if (length > 0 && ScriptBufferReserve(buffer, (size_t)length))
        {
                vsnprintf(buffer->data + buffer->size, (size_t)length + 1, format, arguments);
                buffer->size += (size_t)length;
        }
}

[[gnu::format(printf, 2, 3)]] static inline void ScriptBufferFormat(ScriptBuffer * buffer, const char * format, ...)
{
        va_list arguments;
        va_start(arguments, format);
        ScriptBufferList(buffer, format, arguments);
        va_end(arguments);
}

static inline const char * ScriptBufferData(const ScriptBuffer * buffer)
{
        return buffer->data && !buffer->failed ? buffer->data : "";
}

static inline size_t ScriptBufferSize(const ScriptBuffer * buffer)
{
        return buffer->failed ? 0 : buffer->size;
}

static inline int ScriptNameCompare(const ScriptName * name, const char * data, size_t size)
{
        size_t common = name->size < size ? name->size : size;
        int order = common > 0 ? memcmp(name->data, data, common) : 0;
        if (order != 0)
        {
                return order;
        }
        return name->size < size ? -1 : name->size > size ? 1 : 0;
}

static inline bool ScriptNamesFind(const ScriptNames * names, const char * data, size_t size, size_t * at)
{
        size_t low = 0, high = names->count;
        while (low < high)
        {
                size_t middle = low + (high - low) / 2;
                int order = ScriptNameCompare(&names->items[middle], data, size);
                if (order == 0)
                {
                        *at = middle;
                        return true;
                }
                if (order < 0)
                {
                        low = middle + 1;
                }
                else
                {
                        high = middle;
                }
        }
        *at = low;
        return false;
}

static inline bool ScriptNamesAdd(ScriptNames * names, const char * data, size_t size, size_t at)
{
        if (names->count == names->capacity)
        {
                size_t capacity = names->capacity ? names->capacity * 2 : 8;
                ScriptName * grown = realloc(names->items, capacity * sizeof(ScriptName));
                if (!grown)
                {
                        return false;
                }
                names->items = grown;
                names->capacity = capacity;
        }
        char * copy = malloc(size + 1);
        if (!copy)
        {
                return false;
        }
        if (size > 0)
        {
                memcpy(copy, data, size);
        }
        copy[size] = '\0';
        memmove(&names->items[at + 1], &names->items[at], (names->count - at) * sizeof(ScriptName));
        names->items[at] = (ScriptName){ copy, size };
        names->count++;
        return true;
}

static inline void ScriptNamesRemove(ScriptNames * names, size_t at)
{
        free(names->items[at].data);
        memmove(&names->items[at], &names->items[at + 1], (names->count - at - 1) * sizeof(ScriptName));
        names->count--;
}

static inline bool ScriptNamesHas(const ScriptNames * names, const char * data, size_t size)
{
        size_t at = 0;
        return ScriptNamesFind(names, data, size, &at);
}

static inline bool ScriptNamesSet(ScriptNames * names, const char * data, size_t size, bool listed)
{
        size_t at = 0;
        bool found = ScriptNamesFind(names, data, size, &at);
        if (listed && !found)
        {
                return ScriptNamesAdd(names, data, size, at);
        }
        if (!listed && found)
        {
                ScriptNamesRemove(names, at);
        }
        return true;
}

static inline void ScriptNamesFree(ScriptNames * names)
{
        for (size_t i = 0; i < names->count; i++)
        {
                free(names->items[i].data);
        }
        free(names->items);
        *names = (ScriptNames){};
}

#endif

#ifdef __cplusplus

#include <wasmtime.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

typedef struct IScriptHost IScriptHost;

extern const IScriptHost * g_host;

struct ProcessResult
{
        bool started = false;
        bool timedOut = false;
        bool truncated = false;
        int32_t exitCode = -1;
        std::string output;
};

struct SpawnOptions
{
        std::vector<std::string> env;
        std::string cwd;
        std::function<bool(std::string & error)> beforeSpawn;
        const std::atomic<bool> * cancel = nullptr;
};

ProcessResult SpawnProgram(const std::vector<std::string> & args, size_t outputMost, int timeoutMs, const SpawnOptions & options);
std::string WasmError(wasmtime_error_t * error, wasm_trap_t * trap);
wasm_engine_t * WasmEngine();

int LandlockAbi();
bool HasCppEntry(std::string_view text);
bool WasmIsCurrent(const std::string & wasmFile, const std::string & sdk, bool blood);
bool CompileCpp(const std::string & source, const std::string & wasmFile, const std::string & root, const std::string & sdk, std::string & log);
bool CompileBlood(const std::vector<std::string> & sources, const std::string & wasmFile, const std::string & root, const std::string & sdk, std::string & log);
wasmtime_module_t * LoadWasmFile(const std::string & path, const std::string & root, const std::string & compiledStem, std::string & error, std::string & warning);

class WasmScriptRuntime;

using Listened = std::tuple<int, bool, std::string>;

struct QueuedEvent
{
        int channel = 0;
        std::string name;
        std::string payload;
        int source = 0;
        bool raw = false;
};

struct WasmModule
{
        WasmScriptRuntime * runtime = nullptr;
        std::string file;
        wasmtime_module_t * module = nullptr;
        wasmtime_store_t * store = nullptr;
        wasmtime_linker_t * linker = nullptr;
        wasmtime_instance_t instance{};
        wasmtime_memory_t memory{};
        wasmtime_func_t alloc{};
        wasmtime_func_t release{};
        wasmtime_func_t start{};
        wasmtime_func_t tick{};
        wasmtime_func_t event{};
        wasmtime_func_t call{};
        wasmtime_func_t handlers{};
        wasmtime_func_t bloodTrap{};
        bool blood = false;
        std::vector<std::string> sources;
        std::set<Listened> listening;
        std::string stdio;
        uint32_t scratch = 0;
        int64_t kept[2] = {};
        int64_t limit = 0;
        int depth = 0;
        wasmtime_call_future_t * waiting = nullptr;
        std::vector<wasmtime_val_t> waitingArgs;
        wasm_trap_t * waitingTrap = nullptr;
        wasmtime_error_t * waitingFailed = nullptr;
        std::string waitingWhat;
        wasmtime_val_t * pauseResult = nullptr;
        int64_t wakeAt = 0;
        bool pausable = false;
        std::vector<QueuedEvent> queued;
        std::vector<std::pair<uint32_t, size_t>> laterFrees;
        bool outOfMemory = false;
        bool faulted = false;
        bool gone = false;

        uint32_t Copy(std::string_view bytes);
        uint32_t Stage(std::string_view bytes, size_t & used);
        void Free(uint32_t at, size_t size);
        bool Call(const wasmtime_func_t & function, const wasmtime_val_t * args, size_t count, wasmtime_val_t * results, size_t resultCount, const char * what, bool start);
        bool Resume();
        bool Settle(wasmtime_error_t * failed, wasm_trap_t * trap, const std::string & what);
};

class WasmScriptRuntime
{
public:
        struct Job
        {
                std::thread thread;
                std::mutex lock;
                bool done = false;
                std::atomic<bool> cancelled{ false };
                const WasmModule * owner = nullptr;
        };

        struct Worker : Job
        {
                int64_t limit = 0;
                int64_t deadline = 0;
                size_t dropped = 0;
                bool failed = false;
                std::string result;
                std::string stdio;
        };

        struct Process : Job
        {
                ProcessResult result;
        };

        struct Part
        {
                std::string file;
                std::string wasmFile;
                std::string folder;
                std::string compiledStem;
                bool blood = false;
                bool compile = false;
                std::vector<std::string> sources;
                wasmtime_module_t * code = nullptr;
                std::vector<std::pair<ScriptLevel, std::string>> notes;
        };

        struct Build
        {
                std::thread thread;
                std::mutex lock;
                bool done = false;
                bool abandoned = false;
                std::vector<Part> parts;
        };

        WasmScriptRuntime(ScriptResource * resource, const ScriptResourceInfo & info);
        ~WasmScriptRuntime();

        bool LoadFile(const char * file);
        bool Finish();
        void Tick(uint64_t now);
        void TriggerEvent(ScriptChannel channel, std::string_view name, std::string_view payload, int source, bool raw);
        int CallRef(std::string_view name, std::string_view payload, ScriptSink sink, void * context);
        size_t GetMemoryUsage() const;
        int Handlers();
        bool Listens(ScriptChannel channel, std::string_view name, bool raw) const;
        bool Revive();
        int64_t Spare(const WasmModule * except) const;

        ScriptResource * resource = nullptr;
        ScriptResourceInfo info{};
        std::string name;
        std::string root;
        std::string sdk;
        std::string bloodSdk;
        std::string cache;
        std::string bloodCache;
        int64_t memoryMost = 0;
        int64_t deadline = INT64_MAX;
        int budgetMs = 0;
        int calls = 0;
        bool overran = false;
        bool condemned = false;
        ScriptStrikes budgetStrikes{};
        std::string result;
        std::string error;
        std::string reply;
        bool replied = false;
        std::map<Listened, int> listening;
        std::map<int32_t, std::shared_ptr<Worker>> workers;
        std::map<int32_t, std::shared_ptr<Process>> processes;
        int32_t nextWorker = 1;
        int32_t nextProcess = 1;

        void Trace(ScriptLevel level, const std::string & text) const;
        void Condemn(const std::string & why);
        void Listen(WasmModule & module, int channel, bool raw, std::string name, bool on);

private:
        std::vector<std::shared_ptr<WasmModule>> modules;
        std::vector<std::string> files;
        std::shared_ptr<Build> building;
        std::vector<QueuedEvent> early;
        bool earlyDropped = false;
        ScriptStrikes strikes{};

        bool Instantiate(const std::shared_ptr<WasmModule> & module);
        void Destroy(WasmModule & module);
        void Deliver(const std::shared_ptr<WasmModule> & module, int channel, std::string_view event, std::string_view payload, int source, bool raw);
};

#endif
