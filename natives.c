#include "core.h"
#include <intrin.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef struct NativeContext {
        u64 *args;
        u64 *results;
        s32 count;
        u32 kind;
} NativeContext;

typedef struct NativeThreadRow {
        u32 id;
        u32 word;
        u8 *thread;
} NativeThreadRow;

typedef struct NativeHolder {
        void *field_0x0;
        u8 *thread;
} NativeHolder;

typedef void (*NativeHandler)(NativeContext *context);
typedef bool (*NativeThreadActive)(const u8 *thread);
typedef void (*NativeUnlock)(uintptr_t lock);

_Static_assert(sizeof(NativeContext) == 0x18 && sizeof(NativeThreadRow) == 0x10 && offsetof(NativeHolder, thread) == 0x8, "the native call context, thread rows and thread holder match the game layouts");

static const short NATIVE_TLS_HOLDER[] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, 0x48, 0x8B, 0x00, 0x48, 0x8B, 0x90, -1, -1, -1, -1, 0x31, 0xC0, 0x48, 0x85, 0xD2, 0x75, 0x03, 0x89, 0x01, 0xC3 };
static const short NATIVE_THREAD_COUNT[] = { 0x44, 0x8B, 0x05, -1, -1, -1, -1, 0x45, 0x85, 0xC0, 0x0F, 0x84, -1, -1, -1, -1, 0x89, 0xF0, 0x41, 0xFF, 0xC8, 0xC1, 0xE8, 0x10, 0x31, 0xF0, 0x69, 0xC0, 0x6B, 0xCA, 0xEB, 0x85 };
static const short NATIVE_THREAD_TABLE[] = { 0x48, 0x8B, 0x15, -1, -1, -1, -1, 0x44, 0x21, 0xC0, 0x49, 0x89, 0xC1, 0x49, 0xC1, 0xE1, 0x04 };
static const u8 NATIVE_UNLOCK_ENTRY[] = { 0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75 };
static const char NATIVE_TABLE[] = {
#embed "ext/natives/hashes-1.0.2.1.txt"
        , 0
};

static u64 native_hashes[0x4000];
static uintptr_t native_handlers[0x4000];
static bool native_off[0x4000];
static size_t native_count;
static uintptr_t native_base;
static u32 native_tls_index = UINT32_MAX;

static bool native_matches(uintptr_t at, const short *pattern, size_t count)
{
        for (size_t i = 0; i < count; i++) {
                if (pattern[i] != -1 && pattern[i] != ((const u8 *)at)[i]) {
                        return false;
                }
        }
        return true;
}

static size_t native_slot(u64 hash)
{
        size_t slot = (size_t)((hash * 0x9E3779B97F4A7C15ull) >> 50);
        while (native_hashes[slot] != 0 && native_hashes[slot] != hash) {
                slot = (slot + 1) & (sizeof native_hashes / sizeof *native_hashes - 1);
        }
        return slot;
}

bool natives_install(uintptr_t base)
{
        memset(native_hashes, 0, sizeof native_hashes);
        memset(native_handlers, 0, sizeof native_handlers);
        native_count = 0;
        bool known = native_matches(base + 0x4F61F00, NATIVE_TLS_HOLDER, sizeof NATIVE_TLS_HOLDER / sizeof *NATIVE_TLS_HOLDER);
        known = known && native_matches(base + 0x4F61F4F, NATIVE_THREAD_COUNT, sizeof NATIVE_THREAD_COUNT / sizeof *NATIVE_THREAD_COUNT);
        known = known && native_matches(base + 0x4F61F83, NATIVE_THREAD_TABLE, sizeof NATIVE_THREAD_TABLE / sizeof *NATIVE_THREAD_TABLE);
        if (!known) {
                client_log(LOG_ERROR, "The game script thread code isn't where build 930.048.020 has it, so no natives can be called");
                return false;
        }
        native_tls_index = *(const u32 *)(base + 0x6E08B2C);
        const char *at = NATIVE_TABLE;
        while (*at) {
                char *end = NULL;
                u64 hash = strtoull(at, &end, 16);
                u64 offset = strtoull(end, &end, 16);
                const char *line = strchr(end, '\n');
                at = line ? line + 1 : end + strlen(end);
                size_t slot = native_slot(hash);
                if (hash == 0 || offset >= 0xB06D000 || native_hashes[slot] == hash || native_count >= sizeof native_hashes / sizeof *native_hashes / 2) {
                        continue;
                }
                native_hashes[slot] = hash;
                native_handlers[slot] = base + (uintptr_t)offset;
                native_count++;
        }
        native_base = base;
        return native_count > 0;
}

static bool native_guarded(uintptr_t handler, NativeContext *context)
{
        __try {
                ((NativeHandler)handler)(context);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
        }
        return true;
}

uintptr_t natives_handler(u64 hash)
{
        size_t slot = native_slot(hash);
        return native_hashes[slot] == hash ? native_handlers[slot] : 0;
}

void natives_redirect(u64 hash, uintptr_t handler)
{
        size_t slot = native_slot(hash);
        if (native_hashes[slot] == hash) {
                native_handlers[slot] = handler;
        }
}

size_t natives_found(void)
{
        return native_count;
}

bool natives_quick(u64 hash, u64 results[4])
{
        size_t slot = native_slot(hash);
        if (native_hashes[slot] != hash || native_off[slot]) {
                return false;
        }
        _Alignas(16) u64 returned[4] = { 0, 0, 0, 0 };
        NativeContext context = { .args = returned, .results = returned, .count = 0, .kind = 3 };
        if (!native_guarded(native_handlers[slot], &context)) {
                native_off[slot] = true;
                return false;
        }
        memcpy(results, returned, sizeof returned);
        return true;
}

static uintptr_t native_block(void)
{
        uintptr_t array = __readgsqword(0x58);
        return array ? *(const uintptr_t *)(array + (uintptr_t)native_tls_index * 8) : 0;
}

static bool native_thread_gone(const u8 *thread)
{
        return thread[0x344] >= 4 && thread[0x344] <= 7;
}

static bool native_thread_hosts(const u8 *thread)
{
        const uintptr_t *table = *(const uintptr_t *const *)thread;
        return !native_thread_gone(thread) && *(void *const *)(thread + 0x378) && ((NativeThreadActive)table[11])(thread);
}

static u8 *native_active_thread(void)
{
        u32 count = *(const u32 *)(native_base + 0x98C1840);
        const NativeThreadRow *rows = *(const NativeThreadRow *const *)(native_base + 0x98C1848);
        if (!rows || count == 0 || count > 4096) {
                return NULL;
        }
        u8 *fallback = NULL;
        for (u32 i = 0; i < count; i++) {
                if (rows[i].id == 0 || !rows[i].thread || native_thread_gone(rows[i].thread)) {
                        continue;
                }
                if (native_thread_hosts(rows[i].thread)) {
                        return rows[i].thread;
                }
                if (!fallback) {
                        fallback = rows[i].thread;
                }
        }
        return fallback;
}

static u32 native_lock_depth(uintptr_t block, uintptr_t lock)
{
        u32 me = *(const u32 *)(block + 0x1454);
        u64 word = *(const u64 *)lock;
        return me != UINT32_MAX && (u32)(word >> 32) == me ? *(const u32 *)(lock + 0x10) : 0;
}

bool natives_call(u64 hash, u64 *args, u32 count, u64 results[4])
{
        size_t slot = native_slot(hash);
        if (native_hashes[slot] != hash || native_off[slot]) {
                return false;
        }
        uintptr_t block = native_block();
        NativeHolder *holder = block ? *(NativeHolder *const *)(block + 0x1478) : NULL;
        u8 *before = NULL;
        if (holder && !(holder->thread && native_thread_hosts(holder->thread))) {
                u8 *found = native_active_thread();
                if (found) {
                        before = holder->thread;
                        holder->thread = found;
                }
        }
        uintptr_t lock = native_base + 0x0AAD44E0;
        u32 depth = block ? native_lock_depth(block, lock) : 0;
        _Alignas(16) u64 returned[4] = { 0, 0, 0, 0 };
        NativeContext context = { .args = args, .results = returned, .count = (s32)count, .kind = 3 };
        bool done = native_guarded(native_handlers[slot], &context);
        if (holder && before) {
                holder->thread = before;
        }
        if (!done) {
                native_off[slot] = true;
                client_log(LOG_ERROR, "Native 0x%016llx faulted with %u arguments, so it is switched off until the game restarts", hash, count);
                uintptr_t unlock = native_base + 0x04D9DAB0;
                u32 released = 0;
                while (block && memcmp((const void *)unlock, NATIVE_UNLOCK_ENTRY, sizeof NATIVE_UNLOCK_ENTRY) == 0 && native_lock_depth(block, lock) > depth && released < 8) {
                        ((NativeUnlock)unlock)(lock);
                        released++;
                }
                if (released) {
                        client_log(LOG_WARN, "The game native lock was still held after that fault and was released, so other scripts keep running");
                }
                return false;
        }
        memcpy(results, returned, sizeof returned);
        return true;
}
