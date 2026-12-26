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

static u64 natives_hashes[0x4000];
static uintptr_t natives_handlers[0x4000];
static bool natives_off[0x4000];
static size_t natives_count;
static uintptr_t natives_base;
static bool natives_globals_known;
static bool natives_frame_known;
static bool natives_own_known;
static u8 *natives_own;
static u8 *natives_own_spare;
static u32 natives_own_tried;
static bool natives_own_warned;
static u32 natives_tls_index = UINT32_MAX;

static bool natives_matches(uintptr_t at, const short *pattern, size_t count)
{
        for (size_t i = 0; i < count; i++) {
                if (pattern[i] != -1 && pattern[i] != ((const u8 *)at)[i]) {
                        return false;
                }
        }
        return true;
}

static size_t natives_slot(u64 hash)
{
        size_t slot = (size_t)((hash * 0x9E3779B97F4A7C15ull) >> 50);
        while (natives_hashes[slot] != 0 && natives_hashes[slot] != hash) {
                slot = (slot + 1) & (sizeof natives_hashes / sizeof *natives_hashes - 1);
        }
        return slot;
}

bool natives_install(uintptr_t base)
{
        memset(natives_hashes, 0, sizeof natives_hashes);
        memset(natives_handlers, 0, sizeof natives_handlers);
        natives_count = 0;
        static const short tls_holder[] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, 0x48, 0x8B, 0x00, 0x48, 0x8B, 0x90, -1, -1, -1, -1, 0x31, 0xC0, 0x48, 0x85, 0xD2, 0x75, 0x03, 0x89, 0x01, 0xC3 };
        static const short thread_count[] = { 0x44, 0x8B, 0x05, -1, -1, -1, -1, 0x45, 0x85, 0xC0, 0x0F, 0x84, -1, -1, -1, -1, 0x89, 0xF0, 0x41, 0xFF, 0xC8, 0xC1, 0xE8, 0x10, 0x31, 0xF0, 0x69, 0xC0, 0x6B, 0xCA, 0xEB, 0x85 };
        static const short thread_table[] = { 0x48, 0x8B, 0x15, -1, -1, -1, -1, 0x44, 0x21, 0xC0, 0x49, 0x89, 0xC1, 0x49, 0xC1, 0xE1, 0x04 };
        static const char table[] = {
#embed "ext/natives/hashes-1.0.2.1.txt"
                , 0
        };
        bool known = natives_matches(base + 0x4F61F00, tls_holder, sizeof tls_holder / sizeof *tls_holder);
        known = known && natives_matches(base + 0x4F61F4F, thread_count, sizeof thread_count / sizeof *thread_count);
        known = known && natives_matches(base + 0x4F61F83, thread_table, sizeof thread_table / sizeof *thread_table);
        if (!known) {
                client_log(LOG_ERROR, "The game script thread code isn't where build 930.048.020 has it, so no natives can be called");
                return false;
        }
        natives_tls_index = *(const u32 *)(base + 0x6E08B2C);
        const char *at = table;
        while (*at) {
                char *end = NULL;
                u64 hash = strtoull(at, &end, 16);
                u64 offset = strtoull(end, &end, 16);
                const char *line = strchr(end, '\n');
                at = line ? line + 1 : end + strlen(end);
                size_t slot = natives_slot(hash);
                if (hash == 0 || offset >= 0xB06D000 || natives_hashes[slot] == hash || natives_count >= sizeof natives_hashes / sizeof *natives_hashes / 2) {
                        continue;
                }
                natives_hashes[slot] = hash;
                natives_handlers[slot] = base + (uintptr_t)offset;
                natives_count++;
        }
        natives_base = base;
        static const u8 global_init[] = { 0x8B, 0x96, 0x28, 0x01, 0x00, 0x00, 0x48, 0x85, 0xD2, 0x74, 0x23, 0x8B, 0x8E, 0x2C, 0x01, 0x00, 0x00, 0xE8, 0xA1, 0x2B, 0xF9, 0x00, 0x48, 0x89, 0x86, 0x58, 0x01, 0x00, 0x00 };
        static const u8 global_address[] = { 0x48, 0x8B, 0x44, 0x24, 0x50, 0x0F, 0xB6, 0x4C, 0x24, 0x30, 0x48, 0x8B, 0x80, 0x48, 0x01, 0x00, 0x00, 0x48, 0x8D, 0x0C, 0x49, 0x48, 0x8B, 0x04, 0xC8, 0x8B, 0x4C, 0x24, 0x31, 0x48, 0x03, 0x88, 0x58, 0x01, 0x00, 0x00 };
        static const u8 program_lookup[] = { 0x89, 0xCA, 0x48, 0x8B, 0x0D, 0x27, 0x26, 0x93, 0x01, 0x4C, 0x8D, 0x05, 0x20, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0x40, 0x18, 0x4C, 0x39, 0xC0, 0x75, 0x05, 0xE9, 0x0F, 0x00, 0x00, 0x00, 0x48, 0xFF, 0xE0 };
        static const u8 frame_count[] = { 0x8B, 0x05, 0x4E, 0xD0, 0xD0, 0x06, 0xC3 };
        static const u8 thread_id[] = { 0x48, 0x8B, 0x42, 0x08, 0x8B, 0x80, 0x48, 0x03, 0x00, 0x00 };
        natives_frame_known = memcmp((const void *)(base + 0x3EB1EF0), frame_count, sizeof frame_count) == 0 && memcmp((const void *)(base + 0x4F61F1D), thread_id, sizeof thread_id) == 0;
        if (!natives_frame_known) {
                client_log(LOG_WARN, "The game frame counter and script thread id aren't where build 930.048.020 has them, so resources never tick");
        }
        natives_globals_known = memcmp((const void *)(base + 0x3E09589), global_init, sizeof global_init) == 0 && memcmp((const void *)(base + 0x3DE8694), global_address, sizeof global_address) == 0 && memcmp((const void *)(base + 0x52FFC50), program_lookup, sizeof program_lookup) == 0;
        if (!natives_globals_known) {
                client_log(LOG_WARN, "The game script program code isn't where build 930.048.020 has it, so script globals can't be read or written");
        }
        return natives_count > 0;
}

static bool natives_guarded(uintptr_t handler, NativeContext *context)
{
        __try {
                ((NativeHandler)handler)(context);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
        }
        return true;
}

void natives_redirect(u64 hash, uintptr_t handler)
{
        size_t slot = natives_slot(hash);
        if (natives_hashes[slot] == hash) {
                natives_handlers[slot] = handler;
        }
}

size_t natives_found(void)
{
        return natives_count;
}

u8 *natives_global(u32 hash, u32 offset, u32 width)
{
        if (!natives_globals_known || width == 0 || width > 16) {
                return NULL;
        }
        u8 *program = NULL;
        __try {
                program = ((u8 *(*)(u32))(natives_base + 0x52FFC50))(hash);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
                program = NULL;
        }
        u8 *data = program ? *(u8 **)(program + 0x158) : NULL;
        u32 size = program ? *(const u32 *)(program + 0x128) : 0;
        return data && (u64)offset + width <= size ? data + offset : NULL;
}

static bool natives_thread_gone(const u8 *thread)
{
        return thread[0x344] >= 4 && thread[0x344] <= 7;
}

static bool natives_thread_hosts(const u8 *thread)
{
        const uintptr_t *table = *(const uintptr_t *const *)thread;
        return !natives_thread_gone(thread) && *(void *const *)(thread + 0x378) && ((NativeThreadActive)table[11])(thread);
}

static uintptr_t natives_block(void)
{
        uintptr_t array = __readgsqword(0x58);
        return array ? *(const uintptr_t *)(array + (uintptr_t)natives_tls_index * 8) : 0;
}

bool natives_frame(s64 *frame, s64 *thread)
{
        uintptr_t block = natives_frame_known ? natives_block() : 0;
        NativeHolder *holder = block ? *(NativeHolder *const *)(block + 0x1478) : NULL;
        if (!holder || !holder->thread) {
                return false;
        }
        *frame = (s64)*(const u32 *)(natives_base + 0xABBEF44);
        *thread = (s64)*(const u32 *)(holder->thread + 0x348);
        return true;
}
static u32 natives_lock_depth(uintptr_t block, uintptr_t lock)
{
        u32 me = *(const u32 *)(block + 0x1454);
        u64 word = *(const u64 *)lock;
        return me != UINT32_MAX && (u32)(word >> 32) == me ? *(const u32 *)(lock + 0x10) : 0;
}

static u8 *natives_own_free(u8 *thread, u32 flags)
{
        (void)flags;
        return thread;
}

static void natives_own_update(u8 *thread, u32 budget)
{
        (void)thread;
        (void)budget;
        client_tick(NULL);
}

static u8 **natives_own_entry(void)
{
        u8 **pool = *(u8 ***)(natives_base + 0x9DF7858);
        u16 count = *(const u16 *)(natives_base + 0x9DF7860);
        for (u32 i = 0; pool && natives_own && i < count; i++) {
                if (pool[i] == natives_own) {
                        return &pool[i];
                }
        }
        return NULL;
}

static u64 natives_own_kill(u8 *thread)
{
        u64 result = ((u64 (*)(u8 *))(natives_base + 0x159D6F0))(thread);
        u8 **entry = natives_own_entry();
        if (*(const u32 *)(thread + 0x348) == 0 && thread[0x344] == 7 && natives_own_spare && entry) {
                *entry = natives_own_spare;
                natives_own_spare = NULL;
                client_log(LOG_INFO, "The game ended the scripthook script thread, so it is made again");
        }
        return result;
}

bool natives_thread_alive(void)
{
        static bool checked;
        if (!checked) {
                checked = true;
                static const u32 thread_slots[] = { 0x29D1620, 0x1C18340, 0x29D1650, 0x29D1780, 0x29D1840, 0x0114CC0, 0x1994020, 0x29D1880, 0x29D1890, 0x29D18A0, 0x159D6F0, 0x0004870, 0x50E4F60 };
                static const u8 thread_start[] = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x31, 0xC0, 0x85, 0xC9, 0x0F, 0x84, 0xB0, 0x00, 0x00, 0x00, 0x66, 0x83, 0x3D, 0x17, 0xB8, 0x00, 0x06, 0x00, 0x0F, 0x84, 0xA2, 0x00, 0x00, 0x00, 0x48, 0x89, 0xD6, 0x89, 0xCF, 0x31, 0xDB, 0x48, 0x8B, 0x05, 0xFB, 0xB7, 0x00, 0x06 };
                static const u8 thread_id_next[] = { 0x8B, 0x05, 0xCE, 0xE0, 0xE7, 0x02, 0x89, 0xFA, 0x49, 0x89, 0xF0, 0x8D, 0x48, 0x01, 0x89, 0x0D, 0xC0, 0xE0, 0xE7, 0x02, 0x89, 0x83, 0x48, 0x03, 0x00, 0x00 };
                static const u8 thread_make[] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0xE8, 0xA2, 0x02, 0x00, 0x00 };
                natives_own_known = memcmp((const void *)(natives_base + 0x3DEC030), thread_start, sizeof thread_start) == 0 && memcmp((const void *)(natives_base + 0x3DEC0C8), thread_id_next, sizeof thread_id_next) == 0 && memcmp((const void *)(natives_base + 0x17CAD10), thread_make, sizeof thread_make) == 0;
                for (size_t i = 0; i < sizeof thread_slots / sizeof *thread_slots && natives_own_known; i++) {
                        natives_own_known = ((const uintptr_t *)(natives_base + 0x6308290))[i] == natives_base + thread_slots[i];
                }
                if (!natives_own_known) {
                        client_log(LOG_WARN, "The game script thread code isn't where build 930.048.020 has it, so resources run inside a game script instead of their own");
                }
        }
        if (!natives_own_known) {
                return false;
        }
        if (natives_own_spare && natives_own_entry()) {
                return true;
        }
        if (natives_own_spare) {
                natives_own_spare = NULL;
                client_log(LOG_INFO, "The game rebuilt its script thread pool, so the scripthook script thread is made again");
        }
        return false;
}

void natives_thread_start(void)
{
        u32 frame = *(const u32 *)(natives_base + 0xABBEF44);
        if (natives_own_tried && frame - natives_own_tried < 60) {
                return;
        }
        natives_own_tried = frame | 1;
        const char *why = NULL;
        uintptr_t block = natives_block();
        NativeHolder *holder = block ? *(NativeHolder *const *)(block + 0x1478) : NULL;
        u8 *carrier = holder ? holder->thread : NULL;
        u8 *program = carrier ? *(u8 *const *)(carrier + 0x270) : NULL;
        u32 parts = program ? *(const u32 *)(program + 0x144) : 0;
        __try {
                u8 **pool = *(u8 ***)(natives_base + 0x9DF7858);
                u16 count = *(const u16 *)(natives_base + 0x9DF7860);
                u32 slot = count;
                for (u32 i = 0; pool && i < count && slot == count; i++) {
                        slot = pool[i] && pool[i] != natives_own && *(const u32 *)(pool[i] + 0x348) == 0 ? i : count;
                }
                const uintptr_t *manager = *(const uintptr_t *const *)(natives_base + 0xAAD5EB0);
                if (!program || (parts > 1 && !((void *(*)(u8 *))(*(const uintptr_t *const *)program)[1])(program))) {
                        why = "the game script it runs inside has no program to carry";
                } else if (!manager || manager[15] != natives_base + 0x1876350) {
                        why = "the game script handler manager isn't set up yet";
                } else if (slot == count) {
                        why = "the game script thread pool has no free thread";
                } else {
                        if (!natives_own) {
                                natives_own = VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                                ((void (*)(u8 *, u64))(natives_base + 0x17CAD10))(natives_own, 0);
                                uintptr_t *table = (uintptr_t *)(natives_own + 0x600);
                                memcpy(table, (const uintptr_t *)(natives_base + 0x6308290) - 1, 14 * sizeof *table);
                                table[1] = (uintptr_t)natives_own_free;
                                table[4] = (uintptr_t)natives_own_update;
                                table[11] = (uintptr_t)natives_own_kill;
                                *(uintptr_t *)natives_own = (uintptr_t)(table + 1);
                        }
                        u32 *next = (u32 *)(natives_base + 0x6C6A19C);
                        *(u32 *)(natives_own + 0x348) = (*next)++;
                        u64 entry[8] = { 1 };
                        ((void (*)(u8 *, u32, u64 *))(natives_base + 0x1C18340))(natives_own, *(const u32 *)(carrier + 0x2B8), entry);
                        if (*(const u32 *)(natives_own + 0x348) == 0) {
                                why = "the game didn't take the program of the game script it runs inside";
                        } else {
                                natives_own[0x344] = 2;
                                natives_own_spare = pool[slot];
                                pool[slot] = natives_own;
                                ((void (*)(u8 *))(natives_base + 0x17CAE00))(natives_own);
                                ((void (*)(uintptr_t, u8 *))manager[15])(natives_base + 0xAAD5EB0, natives_own);
                                why = *(void *const *)(natives_own + 0x378) ? NULL : "the game script handler manager didn't take the thread";
                        }
                }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
                why = "making it faulted";
        }
        if (!why) {
                natives_own_warned = false;
                client_log(LOG_INFO, "Resources run on their own game script thread %u, carrying the program 0x%08X", *(const u32 *)(natives_own + 0x348), *(const u32 *)(natives_own + 0x2B8));
        } else if (!natives_own_warned) {
                natives_own_warned = true;
                client_log(LOG_WARN, "The scripthook script thread couldn't be made (%s), so resources run inside a game script until it can", why);
        }
}

bool natives_call(u64 hash, u64 *args, u32 count, u64 results[4])
{
        size_t slot = natives_slot(hash);
        if (natives_hashes[slot] != hash || natives_off[slot]) {
                return false;
        }
        uintptr_t block = natives_block();
        NativeHolder *holder = block ? *(NativeHolder *const *)(block + 0x1478) : NULL;
        u8 *before = NULL;
        if (holder && !(holder->thread && natives_thread_hosts(holder->thread))) {
                u32 threads = *(const u32 *)(natives_base + 0x98C1840);
                const NativeThreadRow *rows = *(const NativeThreadRow *const *)(natives_base + 0x98C1848);
                u8 *found = NULL;
                for (u32 i = 0; rows && threads <= 4096 && i < threads; i++) {
                        if (rows[i].id == 0 || !rows[i].thread || natives_thread_gone(rows[i].thread)) {
                                continue;
                        }
                        if (natives_thread_hosts(rows[i].thread)) {
                                found = rows[i].thread;
                                break;
                        }
                        if (!found) {
                                found = rows[i].thread;
                        }
                }
                if (found) {
                        before = holder->thread;
                        holder->thread = found;
                }
        }
        uintptr_t lock = natives_base + 0x0AAD44E0;
        u32 depth = block ? natives_lock_depth(block, lock) : 0;
        _Alignas(16) u64 returned[4] = { 0, 0, 0, 0 };
        NativeContext context = { .args = args, .results = returned, .count = (s32)count, .kind = 3 };
        bool done = natives_guarded(natives_handlers[slot], &context);
        if (holder && before) {
                holder->thread = before;
        }
        if (!done) {
                natives_off[slot] = true;
                client_log(LOG_ERROR, "Native 0x%016llx faulted with %u arguments, so it is switched off until the game restarts", hash, count);
                static const u8 unlock_entry[] = { 0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75 };
                uintptr_t unlock = natives_base + 0x04D9DAB0;
                u32 released = 0;
                while (block && memcmp((const void *)unlock, unlock_entry, sizeof unlock_entry) == 0 && natives_lock_depth(block, lock) > depth && released < 8) {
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
