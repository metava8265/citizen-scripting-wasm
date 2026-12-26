#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef struct ModuleImport {
        const char *name;
        wasmtime_func_unchecked_callback_t callback;
        size_t params;
        wasm_valkind_t param[6];
        size_t results;
        wasm_valkind_t result;
} ModuleImport;

static wasm_engine_t *module_engine;

static DWORD WINAPI module_epoch(void *engine)
{
        for (;;) {
                Sleep(10);
                wasmtime_engine_increment_epoch(engine);
        }
}

static void module_report(Resource *resource, const char *what, wasmtime_error_t *error, wasm_trap_t *trap)
{
        wasm_byte_vec_t message = { 0 };
        if (error) {
                wasmtime_error_message(error, &message);
                wasmtime_error_delete(error);
        } else if (trap) {
                wasm_trap_message(trap, &message);
                wasm_trap_delete(trap);
        }
        client_log(LOG_ERROR, "%s failed in %s: %.*s", resource->folder, what, (int)message.size, message.data ? message.data : "");
        wasm_byte_vec_delete(&message);
}

static wasm_trap_t *module_trap(const char *text)
{
        return wasmtime_trap_new(text, strlen(text));
}

static u8 *module_memory(Resource *resource, wasmtime_caller_t *caller, size_t *size)
{
        if (!resource->ready) {
                return NULL;
        }
        wasmtime_context_t *context = wasmtime_caller_context(caller);
        *size = wasmtime_memory_data_size(context, &resource->memory);
        return wasmtime_memory_data(context, &resource->memory);
}

static const char *module_text_at(Resource *resource, wasmtime_caller_t *caller, u32 at, u32 length)
{
        size_t size = 0;
        u8 *memory = module_memory(resource, caller, &size);
        return memory && (u64)at + length <= size ? (const char *)memory + at : NULL;
}

static wasm_trap_t *module_log(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        u32 length = (u32)args[2].i32;
        const char *text = module_text_at(resource, caller, (u32)args[1].i32, length);
        if (!text) {
                return module_trap("log was given text outside the module's memory");
        }
        client_log(args[0].i32 >= 2 ? LOG_ERROR : args[0].i32 == 1 ? LOG_WARN : LOG_INFO, "%s: %.*s", resource->folder, (int)length, text);
        return NULL;
}

static wasm_trap_t *module_notify(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        u32 length = (u32)args[1].i32;
        const char *text = module_text_at(env, caller, (u32)args[0].i32, length);
        if (!text) {
                return module_trap("notify was given text outside the module's memory");
        }
        overlay_notify(text, length);
        return NULL;
}

static wasm_trap_t *module_keep(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)caller;
        (void)count;
        Resource *resource = env;
        if ((u32)args[0].i32 >= 2) {
                return module_trap("keep takes slot 0 or 1");
        }
        resource->kept[args[0].i32] = args[1].i64;
        return NULL;
}

static wasm_trap_t *module_kept(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)caller;
        (void)count;
        Resource *resource = env;
        if ((u32)args[0].i32 >= 2) {
                return module_trap("kept takes slot 0 or 1");
        }
        args[0].i64 = resource->kept[args[0].i32];
        return NULL;
}

static wasm_trap_t *module_now(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)env;
        (void)caller;
        (void)args;
        (void)count;
        args[0].i64 = (s64)GetTickCount64();
        return NULL;
}

static char module_texts[8][1024];
static u32 module_text_args[8];
static u32 module_text_count;

static wasm_trap_t *module_text(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        u32 index = (u32)args[0].i32;
        u32 length = (u32)args[2].i32;
        const char *text = module_text_at(env, caller, (u32)args[1].i32, length);
        if (!text || index >= 32) {
                return module_trap("a native's text was given outside the module's memory, or for an argument past 32");
        }
        if (module_text_count == sizeof module_text_args / sizeof *module_text_args || length >= sizeof *module_texts) {
                return module_trap("a native call was given more text than it takes (8 texts of up to 1023 bytes)");
        }
        memcpy(module_texts[module_text_count], text, length);
        module_texts[module_text_count][length] = 0;
        module_text_args[module_text_count++] = index;
        return NULL;
}

Resource *module_running;

static bool module_call(Resource *resource, const wasmtime_func_t *function, const wasmtime_val_t *args, size_t count, const char *what)
{
        wasmtime_context_t *context = wasmtime_store_context(resource->store);
        wasmtime_context_set_epoch_deadline(context, 50);
        wasm_trap_t *trap = NULL;
        Resource *outer = module_running;
        module_running = resource;
        wasmtime_error_t *error = wasmtime_func_call(context, function, args, count, NULL, 0, &trap);
        module_running = outer;
        if (error || trap) {
                module_report(resource, what, error, trap);
                resource->faulted = true;
                client_log(LOG_ERROR, "%s is stopped until it is restarted", resource->folder);
                return false;
        }
        return true;
}

typedef struct ModuleEvent {
        char to[128];
        char *record;
        u32 size;
} ModuleEvent;

typedef struct ModuleCall {
        Resource *caller;
        Resource *callee;
        char *record;
        u32 size;
        char *answer;
        u32 answer_size;
        bool ok;
} ModuleCall;

static ModuleEvent module_events[2][4096];
static size_t module_event_counts[2];
static int module_event_queue;
static ModuleCall module_calls[8];
static size_t module_call_depth;

static char *module_record(const char *first, u32 first_size, const char *second, u32 second_size, const char *data, u32 data_size, u32 *size)
{
        *size = 8 + first_size + second_size + data_size;
        char *record = malloc(*size);
        if (!record) {
                return NULL;
        }
        memcpy(record, &first_size, 4);
        memcpy(record + 4, first, first_size);
        memcpy(record + 4 + first_size, &second_size, 4);
        memcpy(record + 8 + first_size, second, second_size);
        memcpy(record + 8 + first_size + second_size, data, data_size);
        return record;
}

static u32 module_hand(Resource *resource, wasmtime_caller_t *caller, u32 at, u32 room, const char *data, u32 size)
{
        size_t memory_size = 0;
        u8 *memory = module_memory(resource, caller, &memory_size);
        if (memory && room >= size && (u64)at + size <= memory_size) {
                memcpy(memory + at, data, size);
        }
        return size;
}

void module_events_next_frame(void)
{
        int delivered = module_event_queue ^ 1;
        for (size_t i = 0; i < module_event_counts[delivered]; i++) {
                free(module_events[delivered][i].record);
        }
        module_event_counts[delivered] = 0;
        module_event_queue = delivered;
}

static wasm_trap_t *module_emit(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        u32 to_size = (u32)args[1].i32;
        u32 name_size = (u32)args[3].i32;
        u32 data_size = (u32)args[5].i32;
        const char *to = module_text_at(resource, caller, (u32)args[0].i32, to_size);
        const char *name = module_text_at(resource, caller, (u32)args[2].i32, name_size);
        const char *data = module_text_at(resource, caller, (u32)args[4].i32, data_size);
        if (!to || !name || !data || to_size >= sizeof module_events[0][0].to || name_size == 0) {
                return module_trap("emit was given its target, name or arguments outside the module's memory");
        }
        size_t *queued = &module_event_counts[module_event_queue];
        ModuleEvent *event = *queued < sizeof module_events[0] / sizeof *module_events[0] ? &module_events[module_event_queue][*queued] : NULL;
        char *record = event ? module_record(resource->folder, (u32)strlen(resource->folder), name, name_size, data, data_size, &event->size) : NULL;
        if (record) {
                memcpy(event->to, to, to_size);
                event->to[to_size] = 0;
                event->record = record;
                (*queued)++;
        }
        args[0].i32 = record != NULL;
        return NULL;
}

static wasm_trap_t *module_next_event(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        int delivered = module_event_queue ^ 1;
        u32 size = 0;
        while (resource->event_at < module_event_counts[delivered]) {
                ModuleEvent *event = &module_events[delivered][resource->event_at];
                if (!event->to[0] || _stricmp(event->to, resource->folder) == 0) {
                        size = module_hand(resource, caller, (u32)args[0].i32, (u32)args[1].i32, event->record, event->size);
                        resource->event_at += (u32)args[1].i32 >= size;
                        break;
                }
                resource->event_at++;
        }
        args[0].i32 = (s32)size;
        return NULL;
}

static wasm_trap_t *module_export_call(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        u32 target_size = (u32)args[1].i32;
        u32 name_size = (u32)args[3].i32;
        u32 data_size = (u32)args[5].i32;
        const char *target = module_text_at(resource, caller, (u32)args[0].i32, target_size);
        const char *name = module_text_at(resource, caller, (u32)args[2].i32, name_size);
        const char *data = module_text_at(resource, caller, (u32)args[4].i32, data_size);
        if (!target || !name || !data) {
                return module_trap("export_call was given its resource, name or arguments outside the module's memory");
        }
        free(resource->answer);
        resource->answer = NULL;
        resource->answer_size = 0;
        Resource *callee = client_resource(target, target_size);
        const char *refused = !callee || !callee->loaded || callee->faulted ? "that resource isn't running" : !callee->exports ? "that resource has no exports" : module_call_depth == sizeof module_calls / sizeof *module_calls ? "exports call each other too deeply" : callee == resource ? "a resource can't call its own exports" : NULL;
        for (size_t i = 0; i < module_call_depth && !refused; i++) {
                refused = module_calls[i].caller == callee ? "that resource is waiting for an answer itself" : NULL;
        }
        s32 status = -1;
        if (!refused) {
                ModuleCall *call = &module_calls[module_call_depth++];
                *call = (ModuleCall){ .caller = resource, .callee = callee };
                call->record = module_record(resource->folder, (u32)strlen(resource->folder), name, name_size, data, data_size, &call->size);
                bool ran = call->record && module_call(callee, &callee->exported, NULL, 0, "an export");
                module_call_depth--;
                free(call->record);
                if (ran && call->answer) {
                        resource->answer = call->answer;
                        resource->answer_size = call->answer_size;
                        status = call->ok ? 1 : 0;
                } else {
                        free(call->answer);
                        refused = ran ? "that resource never answered" : "that resource faulted in its export";
                }
        }
        if (refused) {
                u32 length = (u32)strlen(refused);
                resource->answer = malloc(length + 2);
                resource->answer_size = resource->answer ? length + 2 : 0;
                if (resource->answer) {
                        resource->answer[0] = (char)0xD9;
                        resource->answer[1] = (char)length;
                        memcpy(resource->answer + 2, refused, length);
                }
        }
        args[0].i32 = status;
        return NULL;
}

static wasm_trap_t *module_export_args(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        ModuleCall *call = module_call_depth ? &module_calls[module_call_depth - 1] : NULL;
        if (!call || call->callee != env) {
                return module_trap("export_args was called outside an export");
        }
        args[0].i32 = (s32)module_hand(env, caller, (u32)args[0].i32, (u32)args[1].i32, call->record, call->size);
        return NULL;
}

static wasm_trap_t *module_export_return(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        ModuleCall *call = module_call_depth ? &module_calls[module_call_depth - 1] : NULL;
        u32 size = (u32)args[2].i32;
        const char *answer = module_text_at(env, caller, (u32)args[1].i32, size);
        if (!call || call->callee != env || !answer) {
                return module_trap("export_return was called outside an export, or with its answer outside the module's memory");
        }
        free(call->answer);
        call->answer = malloc(size ? size : 1);
        call->answer_size = call->answer ? size : 0;
        if (call->answer) {
                memcpy(call->answer, answer, size);
        }
        call->ok = args[0].i32 != 0;
        return NULL;
}

static wasm_trap_t *module_export_result(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        args[0].i32 = resource->answer ? (s32)module_hand(resource, caller, (u32)args[0].i32, (u32)args[1].i32, resource->answer, resource->answer_size) : 0;
        return NULL;
}

static wasm_trap_t *module_keys(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        args[0].i32 = (s32)module_hand(env, caller, (u32)args[0].i32, (u32)args[1].i32, (const char *)client_keys, sizeof client_keys);
        return NULL;
}

static wasm_trap_t *module_resource_name(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        args[0].i32 = (s32)module_hand(resource, caller, (u32)args[0].i32, (u32)args[1].i32, resource->folder, (u32)strlen(resource->folder));
        return NULL;
}

static wasm_trap_t *module_metadata(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        u32 name_size = (u32)args[1].i32;
        u32 key_size = (u32)args[3].i32;
        const char *name = module_text_at(resource, caller, (u32)args[0].i32, name_size);
        const char *key = module_text_at(resource, caller, (u32)args[2].i32, key_size);
        char wanted[128];
        if (!name || !key || key_size == 0 || key_size >= sizeof wanted) {
                return module_trap("metadata was given its resource or key outside the module's memory, or a key of more than 127 bytes");
        }
        memcpy(wanted, key, key_size);
        wanted[key_size] = 0;
        Resource *owner = name_size ? client_resource(name, name_size) : resource;
        wchar_t path[600];
        char *text = NULL;
        size_t size = 0;
        char value[1024];
        bool found = false;
        if (owner) {
                _snwprintf(path, sizeof path / sizeof *path, L"%ls\\resource.ini", owner->root);
                found = client_read_file(path, 1u << 20, &text, &size) && client_ini_find(text, "resource", wanted, value, sizeof value);
                free(text);
        }
        args[0].i32 = found ? (s32)module_hand(resource, caller, (u32)args[4].i32, (u32)args[5].i32, value, (u32)strlen(value)) : -1;
        return NULL;
}

static wasm_trap_t *module_global(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        u32 width = (u32)args[2].i32;
        u32 at = (u32)args[3].i32;
        bool write = args[4].i32 != 0;
        u8 *global = natives_global((u32)args[0].i32, (u32)args[1].i32, width);
        size_t size = 0;
        u8 *memory = module_memory(env, caller, &size);
        bool done = global && memory && (u64)at + width <= size;
        if (done && write) {
                memcpy(global, memory + at, width);
        } else if (done) {
                memcpy(memory + at, global, width);
        }
        args[0].i32 = done;
        return NULL;
}

static wasm_trap_t *module_invoke(void *env, wasmtime_caller_t *caller, wasmtime_val_raw_t *args, size_t count)
{
        (void)count;
        Resource *resource = env;
        size_t size = 0;
        u8 *memory = module_memory(resource, caller, &size);
        u64 hash = (u64)args[0].i64;
        u32 at = (u32)args[1].i32;
        u32 given = (u32)args[2].i32;
        u32 outs = (u32)args[3].i32;
        u32 out = (u32)args[4].i32;
        u32 room = (u32)args[5].i32;
        u32 written = 4 + 2 * (u32)__builtin_popcount(outs);
        u32 texts = module_text_count;
        module_text_count = 0;
        if (!memory || hash == 0 || given > 32 || (u64)at + (u64)given * 8 > size || room < written || (u64)out + (u64)room * 8 > size) {
                return module_trap("a native call was given its arguments or results outside the module's memory, or too little room for its results");
        }
        _Alignas(16) u64 call[32];
        _Alignas(16) u64 scratch[32][4];
        memcpy(call, memory + at, (size_t)given * 8);
        for (u32 k = 0; k < texts; k++) {
                if (module_text_args[k] < given) {
                        call[module_text_args[k]] = (u64)(uintptr_t)module_texts[k];
                }
        }
        u32 used = 0;
        for (u32 i = 0; i < given; i++) {
                if (!(outs >> i & 1)) {
                        continue;
                }
                memset(scratch[used], 0, sizeof scratch[used]);
                scratch[used][0] = call[i];
                call[i] = (u64)(uintptr_t)scratch[used];
                used++;
        }
        u64 returned[4] = { 0, 0, 0, 0 };
        bool done = natives_call(hash, call, given, returned);
        memcpy(memory + out, returned, sizeof returned);
        for (u32 k = 0; k < used; k++) {
                memcpy(memory + out + 32 + 16 * k, scratch[k], 16);
        }
        args[0].i32 = done;
        return NULL;
}

static bool module_export(Resource *resource, const char *name, wasmtime_func_t *out)
{
        wasmtime_extern_t item;
        if (!wasmtime_instance_export_get(wasmtime_store_context(resource->store), &resource->instance, name, strlen(name), &item) || item.kind != WASMTIME_EXTERN_FUNC) {
                return false;
        }
        *out = item.of.func;
        return true;
}

bool module_load(Resource *resource)
{
        wchar_t entry[520];
        wchar_t path[520];
        bool inside = !strstr(resource->entry, "..") && !strchr(resource->entry, ':') && resource->entry[0] != '\\' && resource->entry[0] != '/';
        if (!inside || !MultiByteToWideChar(CP_UTF8, 0, resource->entry, -1, entry, sizeof entry / sizeof *entry)) {
                client_log(LOG_ERROR, "%s's entry = %s must name a .wasm file inside its folder", resource->folder, resource->entry);
                return false;
        }
        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\%ls", resource->root, entry);
        char *bytes = NULL;
        size_t size = 0;
        if (!client_read_file(path, 64u << 20, &bytes, &size)) {
                client_log(LOG_ERROR, "%s's %s couldn't be read (missing, or over 64 MB)", resource->folder, resource->entry);
                return false;
        }
        if (!module_engine) {
                wasm_config_t *config = wasm_config_new();
                wasmtime_config_epoch_interruption_set(config, true);
                module_engine = wasm_engine_new_with_config(config);
                HANDLE thread = CreateThread(NULL, 0, module_epoch, module_engine, 0, NULL);
                if (thread) {
                        CloseHandle(thread);
                }
        }
        wasmtime_error_t *error = wasmtime_module_new(module_engine, (const u8 *)bytes, size, &resource->module);
        free(bytes);
        if (error) {
                module_report(resource, resource->entry, error, NULL);
                return false;
        }
        static const ModuleImport imports[] = {
                { "log", module_log, 3, { WASM_I32, WASM_I32, WASM_I32 }, 0, WASM_I32 },
                { "now", module_now, 0, { 0 }, 1, WASM_I64 },
                { "native", module_invoke, 6, { WASM_I64, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "native_text", module_text, 3, { WASM_I32, WASM_I32, WASM_I32 }, 0, WASM_I32 },
                { "notify", module_notify, 2, { WASM_I32, WASM_I32 }, 0, WASM_I32 },
                { "keep", module_keep, 2, { WASM_I32, WASM_I64 }, 0, WASM_I32 },
                { "kept", module_kept, 1, { WASM_I32 }, 1, WASM_I64 },
                { "keys", module_keys, 2, { WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "resource_name", module_resource_name, 2, { WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "metadata", module_metadata, 6, { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "global", module_global, 5, { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "emit", module_emit, 6, { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "next_event", module_next_event, 2, { WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "export_call", module_export_call, 6, { WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "export_args", module_export_args, 2, { WASM_I32, WASM_I32 }, 1, WASM_I32 },
                { "export_return", module_export_return, 3, { WASM_I32, WASM_I32, WASM_I32 }, 0, WASM_I32 },
                { "export_result", module_export_result, 2, { WASM_I32, WASM_I32 }, 1, WASM_I32 },
        };
        static wasm_functype_t *types[sizeof imports / sizeof *imports];
        resource->store = wasmtime_store_new(module_engine, NULL, NULL);
        wasmtime_store_limiter(resource->store, (int64_t)resource->memory_limit << 20, -1, -1, -1, -1);
        if (resource->memory_limit != 64) {
                client_log(LOG_INFO, "%s may use up to %u MB of memory", resource->folder, resource->memory_limit);
        }
        wasmtime_context_t *context = wasmtime_store_context(resource->store);
        wasmtime_context_set_epoch_deadline(context, 50);
        resource->linker = wasmtime_linker_new(module_engine);
        error = wasmtime_linker_define_wasi(resource->linker);
        error = error ? error : wasmtime_context_set_wasi(context, wasi_config_new());
        for (size_t i = 0; i < sizeof imports / sizeof *imports && !error; i++) {
                if (!types[i]) {
                        wasm_valtype_t *param[6];
                        for (size_t k = 0; k < imports[i].params; k++) {
                                param[k] = wasm_valtype_new(imports[i].param[k]);
                        }
                        wasm_valtype_vec_t params;
                        wasm_valtype_vec_t results;
                        wasm_valtype_vec_new(&params, imports[i].params, param);
                        if (imports[i].results) {
                                wasm_valtype_t *result = wasm_valtype_new(imports[i].result);
                                wasm_valtype_vec_new(&results, 1, &result);
                        } else {
                                wasm_valtype_vec_new_empty(&results);
                        }
                        types[i] = wasm_functype_new(&params, &results);
                }
                const char *spaces[] = { "engine", "env" };
                for (size_t k = 0; k < 2 && !error; k++) {
                        error = wasmtime_linker_define_func_unchecked(resource->linker, spaces[k], strlen(spaces[k]), imports[i].name, strlen(imports[i].name), types[i], imports[i].callback, resource, NULL);
                }
        }
        wasm_trap_t *trap = NULL;
        error = error ? error : wasmtime_linker_instantiate(resource->linker, context, resource->module, &resource->instance, &trap);
        if (error || trap) {
                module_report(resource, "loading", error, trap);
                module_free(resource);
                return false;
        }
        wasmtime_extern_t memory;
        wasmtime_func_t setup;
        bool complete = wasmtime_instance_export_get(context, &resource->instance, "memory", 6, &memory) && memory.kind == WASMTIME_EXTERN_MEMORY;
        complete = complete && module_export(resource, "__engine_start", &resource->start) && module_export(resource, "__engine_tick", &resource->tick);
        if (!complete) {
                client_log(LOG_ERROR, "%s's %s isn't a module made with the scripthook SDK: it needs memory, __engine_start and __engine_tick", resource->folder, resource->entry);
                module_free(resource);
                return false;
        }
        resource->memory = memory.of.memory;
        resource->exports = module_export(resource, "__engine_export", &resource->exported);
        resource->stops = module_export(resource, "__engine_stop", &resource->stop);
        resource->event_at = module_event_counts[module_event_queue ^ 1];
        resource->ready = true;
        bool set = !(module_export(resource, "_initialize", &setup) || module_export(resource, "__wasm_call_ctors", &setup)) || module_call(resource, &setup, NULL, 0, "its setup");
        if (!set) {
                module_free(resource);
                return false;
        }
        resource->loaded = true;
        return true;
}

void module_start(Resource *resource)
{
        if (resource->loaded && !module_call(resource, &resource->start, NULL, 0, "its start")) {
                module_free(resource);
        }
}

void module_tick(Resource *resource, s64 now)
{
        if (!resource->loaded || resource->faulted) {
                return;
        }
        wasmtime_val_t args[1];
        args[0].kind = WASMTIME_I64;
        args[0].of.i64 = now;
        module_call(resource, &resource->tick, args, 1, "a tick");
}

void module_free(Resource *resource)
{
        if (resource->loaded && !resource->faulted && resource->stops) {
                module_call(resource, &resource->stop, NULL, 0, "its stop");
        }
        if (resource->linker) {
                wasmtime_linker_delete(resource->linker);
        }
        if (resource->store) {
                wasmtime_store_delete(resource->store);
        }
        if (resource->module) {
                wasmtime_module_delete(resource->module);
        }
        free(resource->answer);
        resource->answer = NULL;
        resource->answer_size = 0;
        resource->linker = NULL;
        resource->store = NULL;
        resource->module = NULL;
        resource->exports = false;
        resource->stops = false;
        resource->ready = false;
        resource->loaded = false;
}
