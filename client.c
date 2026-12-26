#include "core.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#include <tlhelp32.h>

wchar_t client_folder[520];
u8 client_keys[32];
#if __has_embed("ext/font/overlay.ttf")
const u8 client_notice_face[] = {
#embed "ext/font/overlay.ttf"
};
const size_t client_notice_face_size = sizeof client_notice_face;
#else
const u8 client_notice_face[1];
const size_t client_notice_face_size = 0;
#endif
static wchar_t client_module[520];
static const wchar_t *client_proxy;
static Resource client_resources[256];
static size_t client_count;
static char client_order[4096];
static char client_disable[4096];
static u64 client_watched_at;
static char client_fresh[16][128];
static u64 client_fresh_seen[16];
static u64 client_fresh_tried[16];
static size_t client_fresh_count;
static bool client_loaded;
static HANDLE client_log_file = INVALID_HANDLE_VALUE;
static char client_pending[16384];
static SRWLOCK client_restart_lock = SRWLOCK_INIT;
static char client_restarts[8][128];
static size_t client_restart_count;
static size_t client_pending_size;
static SRWLOCK client_log_lock = SRWLOCK_INIT;

typedef struct ClientSeen {
        s64 thread;
        s64 frames;
        s64 last;
} ClientSeen;

static SRWLOCK client_tick_lock = SRWLOCK_INIT;
static ClientSeen client_seen[64];
static size_t client_seen_count;
static s64 client_chosen = -1;
static s64 client_chosen_seen = -1;
static s64 client_elect_from = -1;
static s64 client_last_frame = -1;

static const u8 CLIENT_SHAPE[] = {
        0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x37, 0x48, 0x8D, 0x3D, 0, 0, 0, 0, 0x48, 0x89, 0xF9, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x5C, 0x24, 0x20, 0x48, 0x89, 0xD9, 0xE8, 0, 0, 0, 0, 0xC5, 0xF8, 0x10, 0x03, 0x48, 0x8B, 0x46, 0x08, 0x48, 0x89, 0xF9, 0xC5, 0xF8, 0x11, 0x00, 0x48, 0x83, 0xC4, 0x30, 0x5B, 0x5F, 0x5E, 0xE9, 0, 0, 0, 0, 0x48, 0x8B, 0x06, 0x48, 0xB9, 0x77, 0x8A, 0x9D, 0xF6, 0x1F, 0xF1, 0x71, 0x64, 0x48, 0x89, 0x08, 0xEB, 0xB7 };
static const size_t CLIENT_SHAPE_RELATIVE[] = { 0x13, 0x1B, 0x28, 0x43 };

void client_log(s32 level, const char *format, ...)
{
        SYSTEMTIME now;
        GetLocalTime(&now);
        char line[4096];
        int head = snprintf(line, sizeof line, "%02u:%02u:%02u.%03u %s ", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, level == LOG_ERROR ? "ERROR" : level == LOG_WARN ? "WARN" : "INFO");
        va_list args;
        va_start(args, format);
        int body = vsnprintf(line + head, sizeof line - (size_t)head - 1, format, args);
        va_end(args);
        size_t length = (size_t)head + (body < 0 ? 0 : (size_t)body < sizeof line - (size_t)head - 2 ? (size_t)body : sizeof line - (size_t)head - 2);
        line[length++] = '\n';
        console_log(line, length);
        AcquireSRWLockExclusive(&client_log_lock);
        if (client_log_file == INVALID_HANDLE_VALUE) {
                if (client_pending_size + length <= sizeof client_pending) {
                        memcpy(client_pending + client_pending_size, line, length);
                        client_pending_size += length;
                }
        } else {
                DWORD wrote = 0;
                WriteFile(client_log_file, line, (DWORD)length, &wrote, NULL);
        }
        ReleaseSRWLockExclusive(&client_log_lock);
}

bool client_read_file(const wchar_t *path, size_t most, char **data, size_t *size)
{
        HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE) {
                return false;
        }
        LARGE_INTEGER length;
        bool fits = GetFileSizeEx(file, &length) && length.QuadPart >= 0 && (u64)length.QuadPart <= most;
        char *buffer = fits ? malloc((size_t)length.QuadPart + 1) : NULL;
        DWORD read = 0;
        bool ok = buffer && (length.QuadPart == 0 || (ReadFile(file, buffer, (DWORD)length.QuadPart, &read, NULL) && read == (DWORD)length.QuadPart));
        CloseHandle(file);
        if (!ok) {
                free(buffer);
                return false;
        }
        buffer[length.QuadPart] = 0;
        *data = buffer;
        *size = (size_t)length.QuadPart;
        return true;
}

static void client_ini_trim(const char **from, const char **to)
{
        while (*from < *to && (**from == ' ' || **from == '\t' || **from == '\r')) {
                (*from)++;
        }
        while (*to > *from && ((*to)[-1] == ' ' || (*to)[-1] == '\t' || (*to)[-1] == '\r')) {
                (*to)--;
        }
}

bool client_ini_find(const char *text, const char *section, const char *key, char *out, size_t cap)
{
        size_t section_length = strlen(section);
        size_t key_length = strlen(key);
        bool inside = false;
        const char *line = text;
        while (*line) {
                const char *end = strchr(line, '\n');
                const char *from = line;
                const char *to = end ? end : line + strlen(line);
                line = end ? end + 1 : to;
                client_ini_trim(&from, &to);
                if (from < to && *from == '[') {
                        inside = (size_t)(to - from) == section_length + 2 && to[-1] == ']' && _strnicmp(from + 1, section, section_length) == 0;
                        continue;
                }
                const char *equals = inside && from < to && *from != ';' && *from != '#' ? memchr(from, '=', (size_t)(to - from)) : NULL;
                if (!equals) {
                        continue;
                }
                const char *name_end = equals;
                const char *value = equals + 1;
                client_ini_trim(&from, &name_end);
                client_ini_trim(&value, &to);
                if ((size_t)(name_end - from) != key_length || _strnicmp(from, key, key_length) != 0) {
                        continue;
                }
                size_t length = (size_t)(to - value) < cap - 1 ? (size_t)(to - value) : cap - 1;
                memcpy(out, value, length);
                out[length] = 0;
                return true;
        }
        return false;
}

bool client_ini_next(const char **list, char *name, size_t cap)
{
        while (**list) {
                const char *comma = strchr(*list, ',');
                const char *from = *list;
                const char *to = comma ? comma : *list + strlen(*list);
                *list = comma ? comma + 1 : to;
                client_ini_trim(&from, &to);
                if (from < to) {
                        size_t length = (size_t)(to - from) < cap - 1 ? (size_t)(to - from) : cap - 1;
                        memcpy(name, from, length);
                        name[length] = 0;
                        return true;
                }
        }
        return false;
}

static int client_ini_listed(const char *list, const char *wanted)
{
        char name[128];
        int at = 0;
        while (client_ini_next(&list, name, sizeof name)) {
                if (_stricmp(name, wanted) == 0) {
                        return at;
                }
                at++;
        }
        return -1;
}

static int client_compare(const void *left, const void *right)
{
        const Resource *a = left;
        const Resource *b = right;
        int a_at = client_ini_listed(client_order, a->folder);
        int b_at = client_ini_listed(client_order, b->folder);
        if (a_at != b_at) {
                return a_at < 0 ? 1 : b_at < 0 ? -1 : a_at - b_at;
        }
        return _stricmp(a->folder, b->folder);
}

static bool client_read_resource(Resource *resource, const wchar_t *resources, const wchar_t *folder)
{
        memset(resource, 0, sizeof *resource);
        if (!WideCharToMultiByte(CP_UTF8, 0, folder, -1, resource->folder, sizeof resource->folder, NULL, NULL)) {
                client_log(LOG_WARN, "The resource folder %ls has too long a name, so it is not loaded", folder);
                return false;
        }
        wchar_t path[520];
        char *text = NULL;
        size_t size = 0;
        _snwprintf(resource->root, sizeof resource->root / sizeof *resource->root, L"%ls\\%ls", resources, folder);
        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\resource.ini", resource->root);
        if (!client_read_file(path, 1u << 20, &text, &size)) {
                client_log(LOG_WARN, "%s has no resource.ini, so it is not loaded", resource->folder);
                return false;
        }
        client_ini_find(text, "resource", "entry", resource->entry, sizeof resource->entry);
        char memory[16] = "";
        client_ini_find(text, "resource", "memory", memory, sizeof memory);
        free(text);
        resource->memory_limit = memory[0] ? (u32)strtoul(memory, NULL, 10) : 64;
        if (resource->memory_limit == 0 || resource->memory_limit > 4096) {
                client_log(LOG_WARN, "%s's resource.ini asks for memory = %s MB, but it takes 1 to 4096, so 64 is used", resource->folder, memory);
                resource->memory_limit = 64;
        }
        if (!resource->entry[0]) {
                client_log(LOG_WARN, "%s's resource.ini has no entry = <file>.wasm, so it is not loaded", resource->folder);
                return false;
        }
        return true;
}

static u64 client_stamp(const Resource *resource)
{
        wchar_t entry[520];
        wchar_t path[2][1040];
        u64 stamp = 0;
        _snwprintf(path[0], sizeof path[0] / sizeof *path[0], L"%ls\\resource.ini", resource->root);
        _snwprintf(path[1], sizeof path[1] / sizeof *path[1], L"%ls\\%ls", resource->root, MultiByteToWideChar(CP_UTF8, 0, resource->entry, -1, entry, sizeof entry / sizeof *entry) ? entry : L"");
        for (size_t i = 0; i < (resource->entry[0] ? 2u : 1u); i++) {
                WIN32_FILE_ATTRIBUTE_DATA data;
                if (GetFileAttributesExW(path[i], GetFileExInfoStandard, &data)) {
                        stamp += ((u64)data.ftLastWriteTime.dwHighDateTime << 32 | data.ftLastWriteTime.dwLowDateTime) + ((u64)data.nFileSizeHigh << 32 | data.nFileSizeLow);
                }
        }
        return stamp;
}

static void client_restart(const char *name)
{
        wchar_t resources[520];
        wchar_t folder[128];
        _snwprintf(resources, sizeof resources / sizeof *resources, L"%ls\\resources", client_folder);
        if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, folder, sizeof folder / sizeof *folder) || wcschr(folder, L'\\') || wcschr(folder, L'/') || wcsstr(folder, L"..")) {
                client_log(LOG_WARN, "restart takes the name of a folder in resources, not %s", name);
                return;
        }
        Resource *resource = client_resource(name, strlen(name));
        bool known = resource != NULL;
        if (!known && client_count == sizeof client_resources / sizeof *client_resources) {
                client_log(LOG_WARN, "%s can't be started: %zu resources are already loaded", name, client_count);
                return;
        }
        if (known) {
                module_free(resource);
        } else {
                resource = &client_resources[client_count];
        }
        if (!client_read_resource(resource, resources, folder)) {
                if (known) {
                        memmove(resource, resource + 1, (size_t)(&client_resources[client_count] - (resource + 1)) * sizeof *resource);
                        client_count--;
                }
                return;
        }
        if (!known) {
                client_count++;
        }
        if (module_load(resource)) {
                client_log(LOG_INFO, "%s %s", resource->folder, known ? "restarted" : "started");
                module_start(resource);
        }
        resource->stamp = client_stamp(resource);
        resource->seen = resource->stamp;
}

Resource *client_resource(const char *name, size_t size)
{
        for (size_t i = 0; i < client_count; i++) {
                if (strlen(client_resources[i].folder) == size && _strnicmp(client_resources[i].folder, name, size) == 0) {
                        return &client_resources[i];
                }
        }
        return NULL;
}

bool client_restart_request(const char *name)
{
        AcquireSRWLockExclusive(&client_restart_lock);
        bool queued = client_restart_count < sizeof client_restarts / sizeof *client_restarts;
        if (queued) {
                snprintf(client_restarts[client_restart_count++], sizeof *client_restarts, "%s", name);
        }
        ReleaseSRWLockExclusive(&client_restart_lock);
        return queued;
}

bool client_readable(uintptr_t at, size_t size)
{
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQuery((const void *)at, &info, sizeof info) || info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
                return false;
        }
        return at + size <= (uintptr_t)info.BaseAddress + info.RegionSize;
}

static bool client_is_game(uintptr_t base)
{
        if (base <= 0x4504480 || !client_readable(base + 0x4504480, sizeof CLIENT_SHAPE)) {
                return false;
        }
        const u8 *handler = (const u8 *)(base + 0x4504480);
        for (size_t at = 0x0E; at < sizeof CLIENT_SHAPE; at++) {
                bool relative = false;
                for (size_t k = 0; k < sizeof CLIENT_SHAPE_RELATIVE / sizeof *CLIENT_SHAPE_RELATIVE; k++) {
                        relative = relative || (at >= CLIENT_SHAPE_RELATIVE[k] && at < CLIENT_SHAPE_RELATIVE[k] + 4);
                }
                if (!relative && handler[at] != CLIENT_SHAPE[at]) {
                        return false;
                }
        }
        for (size_t k = 0; k < sizeof CLIENT_SHAPE_RELATIVE / sizeof *CLIENT_SHAPE_RELATIVE; k++) {
                s32 relative;
                memcpy(&relative, handler + CLIENT_SHAPE_RELATIVE[k], sizeof relative);
                uintptr_t to = (uintptr_t)handler + CLIENT_SHAPE_RELATIVE[k] + 4 + (uintptr_t)(intptr_t)relative;
                if (to < base || to >= base + 0xB06D000) {
                        return false;
                }
        }
        return true;
}

uintptr_t client_find_game(void)
{
        HMODULE modules[1024];
        DWORD bytes = 0;
        if (client_is_game(0x140000000)) {
                return 0x140000000;
        }
        if (K32EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &bytes)) {
                for (DWORD i = 0; i < bytes / sizeof *modules && i < sizeof modules / sizeof *modules; i++) {
                        if (client_is_game((uintptr_t)modules[i])) {
                                return (uintptr_t)modules[i];
                        }
                }
        }
        MEMORY_BASIC_INFORMATION info;
        for (uintptr_t at = 0x10000; VirtualQuery((const void *)at, &info, sizeof info) && info.RegionSize; at = (uintptr_t)info.BaseAddress + info.RegionSize) {
                if (info.BaseAddress != info.AllocationBase || info.State != MEM_COMMIT) {
                        continue;
                }
                uintptr_t start = (uintptr_t)info.AllocationBase;
                if (client_is_game(start)) {
                        return start;
                }
                if (client_is_game(start - 0x1000)) {
                        return start - 0x1000;
                }
        }
        return 0;
}

static LPTOP_LEVEL_EXCEPTION_FILTER client_filter_below;
static LPTOP_LEVEL_EXCEPTION_FILTER (WINAPI *client_filter_set)(LPTOP_LEVEL_EXCEPTION_FILTER);
static uintptr_t client_game_base;
static volatile LONG client_crashing;

static LONG WINAPI client_crashed(EXCEPTION_POINTERS *pointers)
{
        LONG verdict = client_filter_below ? client_filter_below(pointers) : EXCEPTION_CONTINUE_SEARCH;
        if (verdict == EXCEPTION_CONTINUE_EXECUTION || InterlockedExchange(&client_crashing, 1)) {
                return verdict;
        }
        SYSTEMTIME now;
        GetLocalTime(&now);
        wchar_t name[64];
        wchar_t path[600];
        _snwprintf(name, sizeof name / sizeof *name, L"crash-%04u%02u%02u-%02u%02u%02u.dmp", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\crashes", client_folder);
        CreateDirectoryW(path, NULL);
        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\crashes\\%ls", client_folder, name);
        HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        MINIDUMP_EXCEPTION_INFORMATION exception = { .ThreadId = GetCurrentThreadId(), .ExceptionPointers = pointers, .ClientPointers = FALSE };
        bool saved = file != INVALID_HANDLE_VALUE && MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules), &exception, NULL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
                CloseHandle(file);
        }
        uintptr_t at = (uintptr_t)pointers->ExceptionRecord->ExceptionAddress;
        uintptr_t game_end = client_game_base ? client_game_base + *(const u32 *)(client_game_base + *(const u32 *)(client_game_base + 0x3C) + 0x50) : 0;
        wchar_t owner[260] = L"an unknown module";
        uintptr_t start = 0;
        HMODULE module = NULL;
        if (at >= client_game_base && at < game_end) {
                wcscpy(owner, L"game");
                start = client_game_base;
        } else if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)at, &module) && GetModuleFileNameW(module, path, sizeof path / sizeof *path)) {
                wchar_t *cut = wcsrchr(path, L'\\');
                wcsncpy(owner, cut ? cut + 1 : path, sizeof owner / sizeof *owner - 1);
                start = (uintptr_t)module;
        }
        char line[1024];
        int length = snprintf(line, sizeof line, "%02u:%02u:%02u.%03u ERROR The game crashed with code 0x%08lX at %ls+0x%llX%s%s%s, %s%ls\n", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, pointers->ExceptionRecord->ExceptionCode, owner, (u64)(at - start), module_running ? " while " : "", module_running ? module_running->folder : "", module_running ? " ran" : "", saved ? "the crash dump is crashes/" : "the crash dump couldn't be written", saved ? name : L"");
        DWORD wrote = 0;
        if (client_log_file != INVALID_HANDLE_VALUE && length > 0) {
                WriteFile(client_log_file, line, (DWORD)(length < (int)sizeof line ? length : (int)sizeof line - 1), &wrote, NULL);
        }
        return verdict;
}

static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI client_filter_from_game(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
        LPTOP_LEVEL_EXCEPTION_FILTER previous = client_filter_set(filter);
        LPTOP_LEVEL_EXCEPTION_FILTER below = SetUnhandledExceptionFilter(client_crashed);
        if (below != client_crashed) {
                client_filter_below = below;
        }
        return previous;
}

static bool client_write(u8 *at, u64 value)
{
        DWORD old = 0;
        if (!VirtualProtect(at, 8, PAGE_EXECUTE_READWRITE, &old)) {
                return false;
        }
        InterlockedExchange64((volatile LONG64 *)at, (LONG64)value);
        VirtualProtect(at, 8, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, 8);
        return true;
}

void client_tick(void *context)
{
        if ((context && *(const s32 *)((const u8 *)context + 0x10) < 0) || !TryAcquireSRWLockExclusive(&client_tick_lock)) {
                return;
        }
        s64 frame = -1;
        s64 thread = -1;
        bool run = false;
        if (!context) {
                natives_frame(&frame, &thread);
                run = frame != client_last_frame;
                client_last_frame = frame;
        } else if (!natives_thread_alive() && natives_frame(&frame, &thread)) {
                size_t at = 0;
                while (at < client_seen_count && client_seen[at].thread != thread) {
                        at++;
                }
                if (at == client_seen_count && client_seen_count < sizeof client_seen / sizeof *client_seen) {
                        client_seen[client_seen_count++] = (ClientSeen){ thread, 0, -1 };
                }
                if (at < client_seen_count && client_seen[at].last != frame) {
                        client_seen[at].frames++;
                        client_seen[at].last = frame;
                }
                if (client_chosen < 0) {
                        client_elect_from = client_elect_from < 0 ? frame : client_elect_from;
                        if (frame - client_elect_from >= 60 && client_seen_count) {
                                size_t best = 0;
                                for (size_t k = 1; k < client_seen_count; k++) {
                                        best = client_seen[k].frames > client_seen[best].frames ? k : best;
                                }
                                client_chosen = client_seen[best].thread;
                                client_chosen_seen = frame;
                                client_seen_count = 0;
                        }
                } else if (thread == client_chosen) {
                        client_chosen_seen = frame;
                        run = frame != client_last_frame;
                        client_last_frame = run ? frame : client_last_frame;
                } else if (frame - client_chosen_seen > 90) {
                        client_log(LOG_INFO, "Game script thread %lld stopped calling PLAYER_PED_ID, so another one is chosen", client_chosen);
                        client_chosen = -1;
                        client_elect_from = -1;
                        client_seen_count = 0;
                }
                if (run) {
                        natives_thread_start();
                }
        }
        if (run) {
                if (!client_loaded) {
                        client_loaded = true;
                        client_filter_below = SetUnhandledExceptionFilter(client_crashed);
                        const u8 *call = (const u8 *)(client_game_base + 0x2474600);
                        u8 *slot = (u8 *)(client_game_base + 0x67939C8);
                        bool known = call[0] == 0xFF && call[1] == 0x15 && call + 6 + *(const s32 *)(call + 2) == slot;
                        client_filter_set = known ? *(LPTOP_LEVEL_EXCEPTION_FILTER (WINAPI **)(LPTOP_LEVEL_EXCEPTION_FILTER))slot : NULL;
                        if (!client_filter_set || !client_write(slot, (u64)(uintptr_t)client_filter_from_game)) {
                                client_log(LOG_WARN, "The game crash filter call isn't where build 930.048.020 has it, so crash dumps stop once the game sets its own filter");
                        }
                        wchar_t resources[520];
                        wchar_t path[520];
                        char *text = NULL;
                        size_t size = 0;
                        _snwprintf(resources, sizeof resources / sizeof *resources, L"%ls\\resources", client_folder);
                        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\resources.ini", resources);
                        if (client_read_file(path, 1u << 20, &text, &size)) {
                                client_ini_find(text, "resources", "order", client_order, sizeof client_order);
                                client_ini_find(text, "resources", "disable", client_disable, sizeof client_disable);
                                free(text);
                        }
                        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\*", resources);
                        WIN32_FIND_DATAW found;
                        HANDLE search = FindFirstFileW(path, &found);
                        if (search == INVALID_HANDLE_VALUE) {
                                client_log(LOG_INFO, "There is no resources folder next to the scripthook (%ls), so no resources are loaded", resources);
                        }
                        while (search != INVALID_HANDLE_VALUE) {
                                bool folder = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && found.cFileName[0] != L'.';
                                if (folder && client_count == sizeof client_resources / sizeof *client_resources) {
                                        client_log(LOG_WARN, "The resources folder has more than %zu resources, so the rest are not loaded", sizeof client_resources / sizeof *client_resources);
                                        FindClose(search);
                                        break;
                                }
                                Resource *resource = &client_resources[client_count];
                                if (folder && client_read_resource(resource, resources, found.cFileName)) {
                                        if (client_ini_listed(client_disable, resource->folder) >= 0) {
                                                client_log(LOG_INFO, "%s is disabled in resources.ini, so it is not loaded", resource->folder);
                                        } else {
                                                client_count++;
                                        }
                                }
                                if (!FindNextFileW(search, &found)) {
                                        FindClose(search);
                                        search = INVALID_HANDLE_VALUE;
                                }
                        }
                        qsort(client_resources, client_count, sizeof client_resources[0], client_compare);
                        const char *list = client_order;
                        char wanted[128];
                        while (client_ini_next(&list, wanted, sizeof wanted)) {
                                bool present = false;
                                for (size_t i = 0; i < client_count && !present; i++) {
                                        present = _stricmp(client_resources[i].folder, wanted) == 0;
                                }
                                if (!present && client_ini_listed(client_disable, wanted) < 0) {
                                        client_log(LOG_WARN, "resources.ini puts %s in the load order, but the resources folder has no folder of that name", wanted);
                                }
                        }
                        size_t loaded = 0;
                        for (size_t i = 0; i < client_count; i++) {
                                loaded += module_load(&client_resources[i]);
                        }
                        client_log(LOG_INFO, "%zu of %zu resources loaded", loaded, client_count);
                        for (size_t i = 0; i < client_count; i++) {
                                module_start(&client_resources[i]);
                                client_resources[i].stamp = client_stamp(&client_resources[i]);
                                client_resources[i].seen = client_resources[i].stamp;
                        }
                }
                if (GetTickCount64() - client_watched_at >= 1000) {
                        client_watched_at = GetTickCount64();
                        char changed[24][128];
                        size_t count = 0;
                        for (size_t i = 0; i < client_count && count < 24; i++) {
                                Resource *resource = &client_resources[i];
                                u64 stamp = client_stamp(resource);
                                if (stamp != resource->stamp && stamp == resource->seen) {
                                        client_log(LOG_INFO, "%s changed on disk, so it is restarted", resource->folder);
                                        snprintf(changed[count++], sizeof *changed, "%s", resource->folder);
                                }
                                resource->seen = stamp;
                        }
                        wchar_t path[520];
                        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\resources\\*", client_folder);
                        WIN32_FIND_DATAW found;
                        HANDLE search = FindFirstFileW(path, &found);
                        char fresh[16][128];
                        u64 fresh_seen[16];
                        u64 fresh_tried[16];
                        size_t fresh_count = 0;
                        while (search != INVALID_HANDLE_VALUE) {
                                char name[128];
                                bool folder = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && found.cFileName[0] != L'.' && WideCharToMultiByte(CP_UTF8, 0, found.cFileName, -1, name, sizeof name, NULL, NULL);
                                if (folder && !client_resource(name, strlen(name)) && client_ini_listed(client_disable, name) < 0 && fresh_count < 16) {
                                        Resource probe = { 0 };
                                        _snwprintf(probe.root, sizeof probe.root / sizeof *probe.root, L"%ls\\resources\\%ls", client_folder, found.cFileName);
                                        u64 stamp = client_stamp(&probe);
                                        u64 before = 0;
                                        u64 tried = 0;
                                        for (size_t k = 0; k < client_fresh_count; k++) {
                                                if (_stricmp(client_fresh[k], name) == 0) {
                                                        before = client_fresh_seen[k];
                                                        tried = client_fresh_tried[k];
                                                }
                                        }
                                        if (stamp && stamp == before && stamp != tried && count < 24) {
                                                client_log(LOG_INFO, "%s appeared in the resources folder, so it is started", name);
                                                snprintf(changed[count++], sizeof *changed, "%s", name);
                                                tried = stamp;
                                        }
                                        if (stamp) {
                                                snprintf(fresh[fresh_count], sizeof *fresh, "%s", name);
                                                fresh_seen[fresh_count] = stamp;
                                                fresh_tried[fresh_count++] = tried;
                                        }
                                }
                                if (!FindNextFileW(search, &found)) {
                                        FindClose(search);
                                        search = INVALID_HANDLE_VALUE;
                                }
                        }
                        memcpy(client_fresh, fresh, sizeof fresh);
                        memcpy(client_fresh_seen, fresh_seen, sizeof fresh_seen);
                        memcpy(client_fresh_tried, fresh_tried, sizeof fresh_tried);
                        client_fresh_count = fresh_count;
                        for (size_t i = 0; i < count; i++) {
                                client_restart(changed[i]);
                        }
                }
                char restarts[8][128];
                AcquireSRWLockExclusive(&client_restart_lock);
                size_t restart_count = client_restart_count;
                memcpy(restarts, client_restarts, sizeof restarts);
                client_restart_count = 0;
                ReleaseSRWLockExclusive(&client_restart_lock);
                for (size_t i = 0; i < restart_count; i++) {
                        client_restart(restarts[i]);
                }
                bool keys = overlay_game_has_keys();
                for (int vk = 1; vk < 256; vk++) {
                        u8 bit = (u8)(1 << (vk & 7));
                        client_keys[vk >> 3] = keys && (GetAsyncKeyState(vk) & 0x8000) ? (u8)(client_keys[vk >> 3] | bit) : (u8)(client_keys[vk >> 3] & ~bit);
                }
                module_events_next_frame();
                s64 now = (s64)GetTickCount64();
                for (size_t i = 0; i < client_count; i++) {
                        client_resources[i].event_at = 0;
                        module_tick(&client_resources[i], now);
                }
        }
        ReleaseSRWLockExclusive(&client_tick_lock);
}

u8 *client_page_near(const u8 *code)
{
        u8 *page = NULL;
        for (uintptr_t step = 0x10000; step < 0x70000000 && !page; step += 0x10000) {
                uintptr_t above = ((uintptr_t)code + step) & ~(uintptr_t)0xFFFF;
                uintptr_t below = (uintptr_t)code > step ? ((uintptr_t)code - step) & ~(uintptr_t)0xFFFF : 0;
                page = VirtualAlloc((void *)above, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
                if (!page && below) {
                        page = VirtualAlloc((void *)below, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
                }
        }
        return page;
}

static DWORD WINAPI client_watch(void *unused)
{
        (void)unused;
        if (client_proxy[0]) {
                wchar_t pattern[520];
                wchar_t path[520];
                _snwprintf(pattern, sizeof pattern / sizeof *pattern, L"%ls\\*.asi", client_folder);
                WIN32_FIND_DATAW found;
                HANDLE search = FindFirstFileW(pattern, &found);
                while (search != INVALID_HANDLE_VALUE) {
                        if (_wcsnicmp(found.cFileName, L"scripthook", 10) != 0) {
                                _snwprintf(path, sizeof path / sizeof *path, L"%ls\\%ls", client_folder, found.cFileName);
                                if (LoadLibraryW(path)) {
                                        client_log(LOG_INFO, "Loaded the plugin %ls", found.cFileName);
                                } else {
                                        client_log(LOG_WARN, "The plugin %ls couldn't be loaded (Windows error %lu)", found.cFileName, GetLastError());
                                }
                        }
                        if (!FindNextFileW(search, &found)) {
                                FindClose(search);
                                search = INVALID_HANDLE_VALUE;
                        }
                }
        }
        __try {
                u64 began = GetTickCount64();
                u64 found = 0;
                const char *why = "the game native table wasn't found";
                while (GetTickCount64() - began < 600000) {
                        uintptr_t base = client_find_game();
                        if (!base) {
                                Sleep(50);
                                continue;
                        }
                        if (!found) {
                                found = GetTickCount64();
                                wchar_t log[520];
                                wchar_t previous[520];
                                _snwprintf(log, sizeof log / sizeof *log, L"%ls\\scripthook.log", client_folder);
                                _snwprintf(previous, sizeof previous / sizeof *previous, L"%ls\\scripthook.previous.log", client_folder);
                                MoveFileExW(log, previous, MOVEFILE_REPLACE_EXISTING);
                                AcquireSRWLockExclusive(&client_log_lock);
                                client_log_file = CreateFileW(log, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                                DWORD wrote = 0;
                                if (client_log_file != INVALID_HANDLE_VALUE && client_pending_size) {
                                        WriteFile(client_log_file, client_pending, (DWORD)client_pending_size, &wrote, NULL);
                                }
                                client_pending_size = 0;
                                ReleaseSRWLockExclusive(&client_log_lock);
                                client_log(LOG_INFO, "Found game image (0x%llx)", (u64)base);
                                client_game_base = base;
                        }
                        if (natives_install(base)) {
                                u8 *handler = (u8 *)(base + 0x4504480);
                                static const u8 entry[] = { 0xFF, 0x25, 0xFA, 0x00, 0x00, 0x00 };
                                static const u8 stub[] = { 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x89, 0xF1, 0xFF, 0x15, 0xE6, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x4C, 0x24, 0x20, 0x48, 0x83, 0xC4, 0x28, 0xFF, 0x25, 0xDF, 0x00, 0x00, 0x00 };
                                static const u8 unwind_stub[] = { 1, 4, 1, 0, 4, 0x42, 0, 0 };
                                static const u8 unwind_copy[] = { 1, 7, 4, 0, 7, 0x52, 3, 0x30, 2, 0x70, 1, 0x60 };
                                bool aligned = ((uintptr_t)handler + 0x18) % 8 == 0;
                                u8 *page = aligned ? client_page_near(handler) : NULL;
                                u8 *copy = page ? page + 0x40 : NULL;
                                s64 to_page = page ? (s64)(intptr_t)page - (s64)(intptr_t)(handler + 0x1F) : 0;
                                why = !aligned ? "PLAYER_PED_ID's lock call can't be changed in one write here" : !page ? "no memory near the game code was free for the hook" : to_page != (s32)to_page ? "the memory found is too far from PLAYER_PED_ID" : NULL;
                                if (!why) {
                                        memcpy(page, entry, sizeof entry);
                                        memcpy(page + 0x10, stub, sizeof stub);
                                        page[0x38] = 0xC3;
                                        memcpy(copy, CLIENT_SHAPE, 0x0E);
                                        memcpy(copy + 0x0E, handler + 0x0E, sizeof CLIENT_SHAPE - 0x0E);
                                }
                                for (size_t k = 0; !why && k < sizeof CLIENT_SHAPE_RELATIVE / sizeof *CLIENT_SHAPE_RELATIVE; k++) {
                                        size_t at = CLIENT_SHAPE_RELATIVE[k];
                                        s32 relative;
                                        memcpy(&relative, handler + at, sizeof relative);
                                        s64 moved = (s64)(intptr_t)(handler + at + 4 + relative) - (s64)(intptr_t)(copy + at + 4);
                                        if (moved != (s32)moved) {
                                                why = "the memory found is too far from the game code";
                                        } else {
                                                s32 near_copy = (s32)moved;
                                                memcpy(copy + at, &near_copy, sizeof near_copy);
                                        }
                                }
                                if (why && page) {
                                        VirtualFree(page, 0, MEM_RELEASE);
                                }
                                if (!why) {
                                        s32 lock_relative;
                                        memcpy(&lock_relative, handler + 0x1B, sizeof lock_relative);
                                        u64 lock = (u64)(uintptr_t)(handler + 0x1F + lock_relative);
                                        u64 body = (u64)(uintptr_t)(page + 0x10);
                                        u64 tick = (u64)(uintptr_t)client_tick;
                                        memcpy(page + 0x100, &body, 8);
                                        memcpy(page + 0x108, &tick, 8);
                                        memcpy(page + 0x110, &lock, 8);
                                        memcpy(page + 0x120, unwind_stub, sizeof unwind_stub);
                                        memcpy(page + 0x130, unwind_copy, sizeof unwind_copy);
                                        RUNTIME_FUNCTION *functions = (RUNTIME_FUNCTION *)(page + 0x140);
                                        functions[0] = (RUNTIME_FUNCTION){ .BeginAddress = 0x10, .EndAddress = 0x10 + sizeof stub, .UnwindData = 0x120 };
                                        functions[1] = (RUNTIME_FUNCTION){ .BeginAddress = 0x40, .EndAddress = 0x40 + sizeof CLIENT_SHAPE, .UnwindData = 0x130 };
                                        RtlAddFunctionTable(functions, 2, (DWORD64)(uintptr_t)page);
                                        FlushInstructionCache(GetCurrentProcess(), page, 0x1000);
                                        natives_redirect(0x6471F11FF69D8A77ull, (uintptr_t)copy);
                                        s32 call = (s32)to_page;
                                        u64 patched;
                                        memcpy(&patched, handler + 0x18, sizeof patched);
                                        memcpy((u8 *)&patched + 3, &call, sizeof call);
                                        why = client_write(handler + 0x18, patched) ? NULL : "PLAYER_PED_ID's code couldn't be made writable";
                                }
                                if (!why) {
                                        client_log(LOG_INFO, "Found %zu natives", natives_found());
                                        overlay_install();
                                        Sleep(20000);
                                        if (!client_loaded) {
                                                u8 *timer_handler = (u8 *)(base + 0x3E85810);
                                                static const u8 prologue[] = { 0x56, 0x48, 0x83, 0xEC, 0x20, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x14, 0xE8 };
                                                static const u8 enter[] = { 0x51, 0x48, 0x83, 0xEC, 0x20, 0xFF, 0x15, 0x35, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x20, 0x59 };
                                                static const u8 unwind[] = { 1, 5, 2, 0, 5, 0x32, 1, 0x10 };
                                                static const u8 jump[] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
                                                bool chained = timer_handler[0] == 0xE9;
                                                bool known = chained || memcmp(timer_handler, prologue, sizeof prologue) == 0;
                                                s32 next_relative;
                                                memcpy(&next_relative, timer_handler + 1, sizeof next_relative);
                                                u8 *resume = chained ? timer_handler + 5 + next_relative : timer_handler + 5;
                                                u8 *timer_page = known ? client_page_near(timer_handler) : NULL;
                                                s64 to_timer = timer_page ? (s64)(intptr_t)timer_page - (s64)(intptr_t)(timer_handler + 5) : 0;
                                                const char *timer = !known ? "GET_GAME_TIMER's handler isn't the code this scripthook knows (another game version, or another program changed it)" : !timer_page ? "no memory near the game code was free for the hook" : to_timer != (s32)to_timer ? "the memory found is too far from GET_GAME_TIMER" : NULL;
                                                if (timer && timer_page) {
                                                        VirtualFree(timer_page, 0, MEM_RELEASE);
                                                }
                                                if (!timer) {
                                                        u64 tick = (u64)(uintptr_t)client_tick;
                                                        u64 back = (u64)(uintptr_t)resume;
                                                        memcpy(timer_page, enter, sizeof enter);
                                                        size_t at = sizeof enter;
                                                        if (!chained) {
                                                                memcpy(timer_page + at, prologue, 5);
                                                                at += 5;
                                                        }
                                                        memcpy(timer_page + at, jump, sizeof jump);
                                                        memcpy(timer_page + at + sizeof jump, &back, 8);
                                                        memcpy(timer_page + 0x40, &tick, 8);
                                                        memcpy(timer_page + 0x80, unwind, sizeof unwind);
                                                        RUNTIME_FUNCTION *functions = (RUNTIME_FUNCTION *)(timer_page + 0xA0);
                                                        functions[0] = (RUNTIME_FUNCTION){ .BeginAddress = 0, .EndAddress = sizeof enter, .UnwindData = 0x80 };
                                                        RtlAddFunctionTable(functions, 1, (DWORD64)(uintptr_t)timer_page);
                                                        FlushInstructionCache(GetCurrentProcess(), timer_page, 0x1000);
                                                        natives_redirect(0x582C0998B0981713ull, (uintptr_t)(timer_page + sizeof enter));
                                                        u64 patched;
                                                        memcpy(&patched, timer_handler, sizeof patched);
                                                        s32 call = (s32)to_timer;
                                                        ((u8 *)&patched)[0] = 0xE9;
                                                        memcpy((u8 *)&patched + 1, &call, sizeof call);
                                                        bool written = false;
                                                        bool writable = true;
                                                        for (int tries = 0; tries < 100 && !written; tries++) {
                                                                HANDLE threads[4096];
                                                                size_t count = 0;
                                                                HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                                                                THREADENTRY32 entry = { .dwSize = sizeof entry };
                                                                for (bool more = snapshot != INVALID_HANDLE_VALUE && Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
                                                                        if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == GetCurrentThreadId() || count == sizeof threads / sizeof *threads) {
                                                                                continue;
                                                                        }
                                                                        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, entry.th32ThreadID);
                                                                        if (thread && SuspendThread(thread) != (DWORD)-1) {
                                                                                threads[count++] = thread;
                                                                        } else if (thread) {
                                                                                CloseHandle(thread);
                                                                        }
                                                                }
                                                                bool inside = false;
                                                                for (size_t k = 0; k < count && !inside; k++) {
                                                                        CONTEXT context = { .ContextFlags = CONTEXT_CONTROL };
                                                                        inside = GetThreadContext(threads[k], &context) && context.Rip > (DWORD64)(uintptr_t)timer_handler && context.Rip < (DWORD64)(uintptr_t)(timer_handler + 5);
                                                                }
                                                                if (!inside) {
                                                                        writable = client_write(timer_handler, patched);
                                                                        written = true;
                                                                }
                                                                for (size_t k = 0; k < count; k++) {
                                                                        ResumeThread(threads[k]);
                                                                        CloseHandle(threads[k]);
                                                                }
                                                                if (snapshot != INVALID_HANDLE_VALUE) {
                                                                        CloseHandle(snapshot);
                                                                }
                                                                if (!written) {
                                                                        Sleep(1);
                                                                }
                                                        }
                                                        timer = !writable ? "GET_GAME_TIMER's code couldn't be made writable" : written ? NULL : "a game thread kept running GET_GAME_TIMER's first instructions";
                                                }
                                                if (timer) {
                                                        client_log(LOG_WARN, "Hook failed: %s", timer);
                                                } else {
                                                        client_log(LOG_INFO, "No game image found");
                                                }
                                        }
                                        return 0;
                                }
                        }
                        if (GetTickCount64() - found > 60000) {
                                client_log(LOG_ERROR, "The scripthook couldn't hook the game, so resources never run: %s", why);
                                return 0;
                        }
                        Sleep(5);
                }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
                client_log(LOG_ERROR, "Looking for the game faulted (exception 0x%08lX), so resources never run", GetExceptionCode());
        }
        return 0;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void *reserved)
{
        (void)reserved;
        if (reason != DLL_PROCESS_ATTACH) {
                return TRUE;
        }
        DisableThreadLibraryCalls(self);
        DWORD length = GetModuleFileNameW(self, client_module, sizeof client_module / sizeof *client_module);
        if (!length || length >= sizeof client_module / sizeof *client_module) {
                return FALSE;
        }
        memcpy(client_folder, client_module, sizeof client_folder);
        wchar_t *cut = wcsrchr(client_folder, L'\\');
        if (cut) {
                *cut = 0;
        }
        client_proxy = proxy_attach(client_module);
        if (!client_proxy) {
                return FALSE;
        }
        client_log(LOG_INFO, "Scripthook started%s%ls, waiting for the game", client_proxy[0] ? " as " : "", client_proxy);
        mods_begin();
        HANDLE thread = CreateThread(NULL, 0, client_watch, NULL, 0, NULL);
        if (thread) {
                CloseHandle(thread);
        }
        return TRUE;
}
