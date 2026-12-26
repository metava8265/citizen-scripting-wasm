#include <stdint.h>
#include <stdio.h>
#include <string.h>

__attribute__((import_module("engine"), import_name("log"))) void engine_log(int32_t level, const char *text, uint32_t size);
__attribute__((import_module("engine"), import_name("native"))) int32_t engine_native(uint64_t hash, const uint64_t *args, uint32_t count, uint32_t outs, uint64_t *results, uint32_t room);

static int64_t last;

static void report(void)
{
        _Alignas(16) uint64_t results[4] = { 0 };
        if (!engine_native(0x6471F11FF69D8A77ull, NULL, 0, 0, results, 4)) {
                const char *text = "PLAYER_PED_ID failed";
                engine_log(0, text, (uint32_t)strlen(text));
                return;
        }
        uint64_t args[3] = { results[0], results[1], 1 };
        _Alignas(16) uint64_t at[4] = { 0 };
        if (!engine_native(0x6C660BB25792A0F9ull, args, 3, 0, at, 4)) {
                const char *text = "GET_ENTITY_COORDS failed";
                engine_log(0, text, (uint32_t)strlen(text));
                return;
        }
        float xyz[3];
        memcpy(xyz, at, sizeof xyz);
        char line[160];
        int length = snprintf(line, sizeof line, "player ped %016llx%016llx is at %.2f %.2f %.2f", (unsigned long long)results[1], (unsigned long long)results[0], xyz[0], xyz[1], xyz[2]);
        engine_log(0, line, (uint32_t)(length < (int)sizeof line ? length : (int)sizeof line - 1));
}

__attribute__((export_name("__engine_start"))) void engine_start(void)
{
        const char *text = "hooktest started";
        engine_log(0, text, (uint32_t)strlen(text));
        report();
}

__attribute__((export_name("__engine_stop"))) void engine_stop(void)
{
        const char *text = "hooktest stopped";
        engine_log(0, text, (uint32_t)strlen(text));
}

__attribute__((export_name("__engine_tick"))) void engine_tick(int64_t now)
{
        if (now - last >= 5000) {
                last = now;
                report();
        }
}
