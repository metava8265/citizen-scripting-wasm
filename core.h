#ifndef CORE_H
#define CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>
#include <wasmtime.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed char s8;
typedef int s32;
typedef long long s64;

enum { LOG_ERROR, LOG_WARN, LOG_INFO };

typedef struct Resource {
        char folder[128];
        char entry[520];
        wchar_t root[520];
        wasmtime_module_t *module;
        wasmtime_store_t *store;
        wasmtime_linker_t *linker;
        wasmtime_instance_t instance;
        wasmtime_memory_t memory;
        wasmtime_func_t start;
        wasmtime_func_t tick;
        wasmtime_func_t exported;
        wasmtime_func_t stop;
        s64 kept[2];
        char *answer;
        u32 answer_size;
        size_t event_at;
        u32 memory_limit;
        u64 stamp;
        u64 seen;
        bool exports;
        bool stops;
        bool ready;
        bool loaded;
        bool faulted;
} Resource;

extern wchar_t client_folder[520];
extern u8 client_keys[32];
extern const u8 client_notice_face[];
extern const size_t client_notice_face_size;

void client_log(s32 level, const char *format, ...) __attribute__((format(printf, 2, 3)));
bool client_readable(uintptr_t at, size_t size);
bool client_restart_request(const char *name);
Resource *client_resource(const char *name, size_t size);
bool client_read_file(const wchar_t *path, size_t most, char **data, size_t *size);
bool client_ini_find(const char *text, const char *section, const char *key, char *out, size_t cap);
bool client_ini_next(const char **list, char *name, size_t cap);
u8 *client_page_near(const u8 *code);
uintptr_t client_find_game(void);
void mods_begin(void);
const wchar_t *proxy_attach(const wchar_t *module);
bool natives_install(uintptr_t base);
bool natives_call(u64 hash, u64 *args, u32 count, u64 results[4]);
extern Resource *module_running;
u8 *natives_global(u32 hash, u32 offset, u32 width);
bool natives_frame(s64 *frame, s64 *thread);
bool natives_thread_alive(void);
void natives_thread_start(void);
void client_tick(void *context);
void natives_redirect(u64 hash, uintptr_t handler);
size_t natives_found(void);
bool module_load(Resource *resource);
void module_start(Resource *resource);
void module_tick(Resource *resource, s64 now);
void module_free(Resource *resource);
void module_events_next_frame(void);
void overlay_install(void);
void overlay_notify(const char *text, size_t size);
void overlay_quit(void);
bool overlay_game_has_keys(void);
void console_log(const char *line, size_t size);
struct ImFont;
bool console_draw(struct ImFont *face, float pixels, bool released, bool let_go, bool opened);

#endif
