#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern "C" {
#include "core.h"
}

namespace {

struct ModsSignature {
        const char *name;
        u32 rva;
        const char *pattern;
        uintptr_t at;
};

ModsSignature s_game_device{ "game device", 0x01D8E4D0, "48 83 EC 28 48 8D 05 ? ? ? ? 48 8D 0D ? ? ? ? 48 8D 15 ? ? ? ? 48 89 05 ? ? ? ? E8 ? ? ? ? 48 8B 0D", 0 };
ModsSignature s_local_device{ "local device", 0x02932510, "56 48 83 EC 30 48 89 CE 48 8D 44 24 28 48 8D 0D ? ? ? ? 41 B8 00 01 00 00 48 89 10 48 89 4E 08", 0 };
ModsSignature s_device_mount{ "device mount", 0x01FB2210, "56 57 53 48 83 EC 20 44 8A 81 14 01 00 00 48 89 CE 48 89 D7 48 89 D1 48 89 F2", 0 };
ModsSignature s_device_unmount{ "device unmount", 0x028CB640, "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 28 48 89 CF 48 8D 0D ? ? ? ? E8", 0 };
ModsSignature s_device_path{ "device path", 0x028CB210, "41 56 56 57 53 48 81 EC 38 01 00 00 4C 89 CF 44 89 C3 49 89 D6 48 89 CE", 0 };
ModsSignature s_device_for{ "device for a path", 0x00968490, "56 57 53 48 83 EC 30 89 D3 48 89 CE E8 ? ? ? ? 8A 0E 48 83 F8 0F BA 0F 00 00 00 48 0F 42 D0", 0 };
ModsSignature s_relative_device{ "relative device", 0x0165FA50, "56 48 83 EC 20 48 89 CE E8 23 00 00 00 48 8D 05 AC CD C9 04 48 89 06 48 C7 46 08 00 00 00 00", 0 };
ModsSignature s_archive_open{ "archive open", 0x00FC2540, "41 57 41 56 41 54 56 57 55 53 48 81 EC 90 00 00 00 40 8A AC 24 F8 00 00 00 4C 8B A4 24 F0 00 00 00 4C 89 CB 44 89 C7 49 89 D6 48 89 CE", 0 };
ModsSignature s_archive_header{ "archive header", 0x01FB2600, "41 57 41 56 41 54 56 57 55 53 48 83 EC 70 4D 85 C9 74 21", 0 };
ModsSignature s_archive_check{ "archive check", 0x008EC210, "56 57 53 48 83 EC 20 89 D3 48 89 CE E8 ? ? ? ? 84 C0 74 ? 84 DB 74 ? 48 89 F1 E8 ? ? ? ? 84 C0", 0 };
ModsSignature s_inner_check{ "inner archive check", 0x00FA87E0, "56 57 48 83 EC 28 4C 8B 41 18 48 8D 79 28 48 89 CE 31 D2 45 31 C9 48 89 F9 E8 ? ? ? ? 48 8B 56 08 48 89 F9 E8 ? ? ? ? 84 C0 74", 0 };
ModsSignature s_mount_point{ "mount point", 0x012C5670, "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 28 48 89 D6 48 8D 15 ? ? ? ? 44 89 C3", 0 };
ModsSignature s_runtime_mount{ "runtime pack mount", 0x0275AB10, "41 57 41 56 56 57 55 53 48 83 EC 38 0F B6 6A 0F", 0 };
ModsSignature s_pack_lookup{ "pack lookup", 0x0186E780, "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 38 02 00 00 4C 8D B4 24 30 01 00 00 C5 F8 57 C0 4C 89 C6 48 89 CF", 0 };
ModsSignature s_content_action{ "content action", 0x01D4C980, "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 98 00 00 00 48 85 D2 0F 84", 0 };
ModsSignature s_pack_activation{ "pack activation", 0x0275AEF0, "41 57 41 56 56 57 53 48 83 EC 20 48 8B 05 ? ? ? ? 41 89 D0 48 89 CE 8B 48 0C 48 8B 50", 0 };
ModsSignature s_map_changes{ "map changes", 0x0275724A, "45 0F B7 46 18 48 8B 0D ? ? ? ? 49 8B 56 10 E8", 0 };
ModsSignature s_stream_register{ "streaming registration", 0x0258E220, "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 48 49 89 CE 48 8B 0D ? ? ? ? 89 D6 E8 ? ? ? ? 48 89 C7 48 8B 00 89 F2 48 89 F9 FF 90 C0 02 00 00", 0 };
ModsSignature s_loose_register{ "loose file registration", 0x0258E470, "56 57 53 48 83 EC 20 48 89 CE 48 89 D7 48 89 D1 B2 01 E8 ? ? ? ? 48 85 C0 74 ? 48 89 C3 48 8B 00 48 89 D9 FF 90 D0 01 00 00 84 C0 75 07 48 8B 1D", 0 };
ModsSignature s_stream_module{ "streaming module", 0x055AEC90, "81 F9 FF 00 00 00 74 0F 48 63 C1 48 8D 15 ? ? ? ? 48 8B 04 C2 C3", 0 };
ModsSignature s_streaming_files{ "streaming files", 0x01D532E0, "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 38 03 00 00 48 8B 1D ? ? ? ? 48 8D BC 24 B0 00 00 00 31 D2", 0 };
ModsSignature s_file_type{ "file type", 0x0056EE50, "41 57 41 56 41 54 56 57 53 48 83 EC 28 48 8D 15 ? ? ? ? 48 89 CE E8 ? ? ? ? 89 C3 4C 8D 3D ? ? ? ? 31 FF 45 31 E4 45 31 F6 85 DB 0F 84", 0 };

struct ModsSettings {
        std::string mods;
        std::string merged;
        bool verbose = false;
        bool devices = true;
        bool streams = true;
        bool packs = true;
        std::vector<std::string> order;
        std::vector<std::string> disable;
};

struct ModsLayer {
        std::string name;
        std::string root;
};

struct ModsEntry {
        std::string path;
        u32 attributes = INVALID_FILE_ATTRIBUTES;
        const ModsLayer *winner = nullptr;
        std::vector<const ModsLayer *> also;
        mutable std::atomic<bool> told = false;
};

struct ModsHash {
        using is_transparent = void;

        size_t operator()(std::string_view text) const
        {
                return std::hash<std::string_view>{}(text);
        }
};

struct FindData {
        char name[0x100];
        u64 size;
        u64 time;
        u32 attributes;
};
static_assert(offsetof(FindData, size) == 0x100 && offsetof(FindData, attributes) == 0x110);

struct PackfileSource {
        void *vtable;
        u8 pad0[0x10 - 0x08];
        void *device;
        u8 pad1[0x38 - 0x18];
        char path[16];
};
static_assert(offsetof(PackfileSource, device) == 0x10 && offsetof(PackfileSource, path) == 0x38);

struct Packfile {
        void *vtable;
        PackfileSource *source;
        u8 pad0[0x18 - 0x10];
        u8 *header;
        u8 *names;
        u32 layout;
};
static_assert(offsetof(Packfile, source) == 0x08 && offsetof(Packfile, header) == 0x18 && offsetof(Packfile, layout) == 0x28);

struct alignas(16) RelativeDevice {
        void *vtable;
        u8 engine[0x118];
};
static_assert(sizeof(RelativeDevice) == 0x120);

enum ModsCount { COUNT_ARCHIVE, COUNT_EDITED, COUNT_FOLDER, COUNT_LOOSE, COUNT_REPLACED, COUNT_ADDED, COUNT_PACK, COUNT_MERGED, COUNT_SKIPPED, COUNT_BROKEN, COUNT_CONFLICT, COUNT_DISABLED, COUNT_KINDS };

uintptr_t s_base;
u8 *s_stubs;
size_t s_stubs_used;
ModsSettings s_settings;
std::mutex s_found_mu;
std::unordered_set<std::string> s_found;
std::mutex s_count_mu;
std::condition_variable s_count_cv;
std::array<std::unordered_set<std::string>, COUNT_KINDS> s_counted;
std::chrono::steady_clock::time_point s_count_last;
bool s_count_changed;
bool s_count_reporting;

uintptr_t mods_rip(uintptr_t at)
{
        s32 relative = 0;
        memcpy(&relative, (const void *)at, sizeof relative);
        return at + sizeof relative + (uintptr_t)(intptr_t)relative;
}

template<typename T>
T mods_read(const void *base, intptr_t offset)
{
        T value{};
        memcpy(&value, (const u8 *)base + offset, sizeof value);
        return value;
}

template<typename R, typename O, typename... A>
R mods_call(O *object, intptr_t slot, A... args)
{
        return (*(R (***)(O *, A...))object)[slot](object, args...);
}

void mods_write(uintptr_t at, const void *bytes, size_t size)
{
        DWORD old = 0;
        VirtualProtect((void *)at, size, PAGE_EXECUTE_READWRITE, &old);
        memcpy((void *)at, bytes, size);
        VirtualProtect((void *)at, size, old, &old);
        FlushInstructionCache(GetCurrentProcess(), (void *)at, size);
}

void mods_jump(u8 *out, uintptr_t target)
{
        static const u8 head[6] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
        memcpy(out, head, sizeof head);
        memcpy(out + sizeof head, &target, sizeof target);
}

u8 *mods_stub(void)
{
        u8 *stub = s_stubs + s_stubs_used;
        s_stubs_used += 48;
        return stub;
}

template<typename F>
F mods_swap(uintptr_t slot, F target)
{
        void *before = nullptr;
        memcpy(&before, (const void *)slot, sizeof before);
        const void *now = (const void *)target;
        mods_write(slot, &now, sizeof now);
        return (F)before;
}

template<typename F>
F mods_redirect(uintptr_t call, F target)
{
        uintptr_t before = mods_rip(call + 1);
        u8 *stub = mods_stub();
        mods_jump(stub, (uintptr_t)target);
        FlushInstructionCache(GetCurrentProcess(), stub, 14);
        s32 relative = (s32)((uintptr_t)stub - (call + 1 + sizeof(s32)));
        mods_write(call + 1, &relative, sizeof relative);
        return (F)before;
}

template<typename F>
F mods_hook(uintptr_t entry, size_t prologue, F target)
{
        u8 *trampoline = mods_stub();
        memcpy(trampoline, (const void *)entry, prologue);
        mods_jump(trampoline + prologue, entry + prologue);
        FlushInstructionCache(GetCurrentProcess(), trampoline, prologue + 14);
        u8 code[48];
        mods_jump(code, (uintptr_t)target);
        memset(code + 14, 0x90, prologue - 14);
        mods_write(entry, code, prologue);
        return (F)trampoline;
}

bool mods_matches(ModsSignature *signature)
{
        uintptr_t at = s_base + signature->rva;
        const char *p = signature->pattern;
        size_t length = 0;
        for (const char *q = p; *q; q++) {
                length += *q == ' ';
        }
        if (!client_readable(at, length + 1)) {
                return false;
        }
        for (size_t i = 0; *p; i++) {
                while (*p == ' ') {
                        p++;
                }
                if (!*p) {
                        break;
                }
                if (*p == '?') {
                        p++;
                        continue;
                }
                char *end = nullptr;
                unsigned long want = strtoul(p, &end, 16);
                if (((const u8 *)at)[i] != want) {
                        return false;
                }
                p = end;
        }
        signature->at = at;
        return true;
}

std::string mods_lower(std::string_view text)
{
        std::string out(text);
        for (char &c : out) {
                c = c == '\\' ? '/' : (char)tolower((unsigned char)c);
        }
        return out;
}

bool mods_is_archive(std::string_view name)
{
        return name.size() >= 4 && _strnicmp(name.data() + name.size() - 4, ".rpf", 4) == 0;
}

std::string mods_join(std::string_view base, std::string_view relative)
{
        std::string out(base);
        out += '/';
        size_t from = relative.find_first_not_of("/\\");
        if (from == std::string_view::npos) {
                return out;
        }
        for (char c : relative.substr(from)) {
                out += c == '\\' ? '/' : c;
        }
        return out;
}

std::string mods_path_for(std::string_view mods, std::string_view path)
{
        if (path.size() > 1 && path[1] == ':') {
                return mods_join(mods, path.substr(2));
        }
        size_t mount = path.find(":/");
        if (mount == std::string_view::npos) {
                return mods_join(mods, path);
        }
        std::string_view name = path.substr(0, mount);
        if (name.size() > 3 && _strnicmp(name.data() + name.size() - 3, "crc", 3) == 0) {
                name.remove_suffix(3);
        }
        return mods_join(mods_join(mods, name), path.substr(mount + 2));
}

void mods_log(bool detail, const char *format, ...) __attribute__((format(printf, 2, 3)));

void mods_log(bool detail, const char *format, ...)
{
        if (detail && !s_settings.verbose) {
                return;
        }
        char line[1024];
        va_list args;
        va_start(args, format);
        vsnprintf(line, sizeof line, format, args);
        va_end(args);
        client_log(LOG_INFO, "Mods: %s", line);
}

void mods_part(std::string &out, size_t n, std::string_view phrase)
{
        if (!n) {
                return;
        }
        if (!out.empty()) {
                out += ", ";
        }
        out += std::to_string(n) + " ";
        for (size_t at = phrase.find("{s}"); at != std::string_view::npos; at = phrase.find("{s}")) {
                out += phrase.substr(0, at);
                if (n != 1) {
                        out += 's';
                }
                phrase.remove_prefix(at + 3);
        }
        out += phrase;
}

void mods_report(void)
{
        std::unique_lock<std::mutex> lock(s_count_mu);
        for (;;) {
                s_count_cv.wait(lock, [] { return s_count_changed; });
                while (!s_count_cv.wait_until(lock, s_count_last + std::chrono::seconds(10), [] { return std::chrono::steady_clock::now() >= s_count_last + std::chrono::seconds(10); })) {
                }
                s_count_changed = false;
                std::string used;
                std::string skipped;
                std::string loose;
                mods_part(used, s_counted[COUNT_ARCHIVE].size(), "archive{s}");
                if (s_counted[COUNT_EDITED].size()) {
                        used += " (" + std::to_string(s_counted[COUNT_EDITED].size()) + " edited)";
                }
                mods_part(used, s_counted[COUNT_FOLDER].size(), "folder{s} used as archive{s}");
                mods_part(used, s_counted[COUNT_REPLACED].size(), "loose file{s} replacing the game");
                mods_part(used, s_counted[COUNT_ADDED].size(), "new loose asset{s}");
                mods_part(used, s_counted[COUNT_PACK].size(), "pack{s}");
                mods_part(used, s_counted[COUNT_MERGED].size(), "merged file{s}");
                mods_part(skipped, s_counted[COUNT_SKIPPED].size(), "file{s} left out");
                mods_part(skipped, s_counted[COUNT_BROKEN].size(), "broken or refused");
                mods_part(skipped, s_counted[COUNT_CONFLICT].size(), "conflict{s} (the mod earlier in the load order wins)");
                mods_part(skipped, s_counted[COUNT_DISABLED].size(), "mod{s} disabled in mods.ini");
                mods_part(loose, s_counted[COUNT_LOOSE].size(), "loose file{s} found");
                std::string line = "in use: " + (used.empty() ? std::string("none") : used);
                if (!loose.empty()) {
                        line += " (" + loose + ")";
                }
                if (!skipped.empty()) {
                        line += "; " + skipped + ", see the mods lines above";
                }
                lock.unlock();
                mods_log(false, "%s", line.c_str());
                lock.lock();
        }
}

void mods_count(ModsCount what, const std::string &key)
{
        std::lock_guard<std::mutex> lock(s_count_mu);
        if (!s_counted[what].insert(key).second) {
                return;
        }
        s_count_last = std::chrono::steady_clock::now();
        s_count_changed = true;
        if (!s_count_reporting) {
                s_count_reporting = true;
                std::thread(mods_report).detach();
        }
        s_count_cv.notify_all();
}

void mods_uncount(ModsCount what, const std::string &key)
{
        std::lock_guard<std::mutex> lock(s_count_mu);
        if (!s_counted[what].erase(key)) {
                return;
        }
        s_count_last = std::chrono::steady_clock::now();
        s_count_changed = true;
        s_count_cv.notify_all();
}

void mods_found(const char *how, const char *path)
{
        if (s_settings.verbose) {
                mods_log(false, "%s %s", how, path);
                return;
        }
        bool fresh = false;
        {
                std::lock_guard<std::mutex> lock(s_found_mu);
                fresh = s_found.emplace(path).second;
        }
        if (fresh) {
                mods_log(false, "using mods for %s", path);
        }
}

void *mods_local(void)
{
        return (void *)mods_rip(s_local_device.at + 16);
}

void *mods_device_for(const char *path)
{
        return ((void *(*)(const char *, bool))s_device_for.at)(path, true);
}

u32 mods_attributes(void *device, const char *path)
{
        return mods_call<u32>(device, 45, path);
}

bool mods_is_file(void *device, const char *path)
{
        u32 found = mods_attributes(device, path);
        return found != INVALID_FILE_ATTRIBUTES && !(found & FILE_ATTRIBUTE_DIRECTORY);
}

bool mods_is_folder(void *device, const char *path)
{
        u32 found = mods_attributes(device, path);
        return found != INVALID_FILE_ATTRIBUTES && (found & FILE_ATTRIBUTE_DIRECTORY);
}

template<typename F>
void mods_each(const char *folder, F each)
{
        void *local = mods_local();
        FindData found{};
        u64 find = mods_call<u64>(local, 36, folder, &found);
        if (find == ~0ull) {
                return;
        }
        do {
                std::string_view name(found.name);
                if (name == "." || name == "..") {
                        continue;
                }
                if constexpr (std::is_void_v<decltype(each(found))>) {
                        each(found);
                } else if (!each(found)) {
                        break;
                }
        } while (mods_call<bool>(local, 37, find, &found));
        mods_call<int>(local, 38, find);
}

bool mods_mount(void *device, const char *point)
{
        mods_log(true, "mount %s", point);
        return ((bool (*)(void *, const char *))s_device_mount.at)(device, point);
}

void mods_unmount(void *device)
{
        mods_log(true, "unmount");
        ((void (*)(void *))s_device_unmount.at)(device);
}

const char *mods_source_path(const PackfileSource *source)
{
        if ((s8)source->path[sizeof source->path - 1] < 0) {
                return source->path;
        }
        const char *text = nullptr;
        memcpy(&text, source->path, sizeof text);
        return text ? text : "";
}

bool mods_is_packfile(const void *object)
{
        return object && *(void *const *)object == (void *)mods_rip(s_archive_open.at + 0x35);
}

const void *mods_relative_vtable(void)
{
        return (const void *)mods_rip(s_relative_device.at + 16);
}

std::mutex s_devices_mu;
std::deque<RelativeDevice> s_folders;
std::unordered_map<std::string, std::vector<RelativeDevice *>> s_points;
std::unordered_map<const void *, std::string> s_roots;
RelativeDevice *s_root;
bool s_root_tried;
std::array<void *, 81> s_vtable;
u32 (*s_attributes_next)(void *, const char *);
u64 (*s_open_next)(void *, const char *, u8);

bool mods_is_ours(const void *device)
{
        return s_attributes_next && *(void *const *)device == s_vtable.data();
}

bool mods_disabled(std::string_view name)
{
        std::string wanted = mods_lower(name);
        for (const std::string &off : s_settings.disable) {
                if (mods_lower(off) == wanted) {
                        return true;
                }
        }
        return false;
}

bool mods_mod_folder(std::string_view name)
{
        std::string folder = mods_lower(name);
        if (folder == "stream" || folder == "packs" || mods_is_archive(folder)) {
                return false;
        }
        return mods_attributes(mods_local(), mods_join("G:", name).c_str()) == INVALID_FILE_ATTRIBUTES;
}

const std::vector<ModsLayer> &mods_layers(void)
{
        static std::once_flag once;
        static std::vector<ModsLayer> out;
        std::call_once(once, [] {
                const std::string &root = s_settings.mods;
                std::vector<std::string> found;
                mods_each(root.c_str(), [&](const FindData &entry) {
                        std::string_view name(entry.name);
                        if (!(entry.attributes & FILE_ATTRIBUTE_DIRECTORY) || !mods_mod_folder(name)) {
                                return;
                        }
                        if (mods_disabled(name)) {
                                mods_log(false, "the mod %s is disabled in mods.ini, so it is not loaded", entry.name);
                                mods_count(COUNT_DISABLED, std::string(name));
                                return;
                        }
                        found.emplace_back(name);
                });
                for (const std::string &wanted : s_settings.order) {
                        auto at = std::find_if(found.begin(), found.end(), [&](const std::string &name) { return mods_lower(name) == mods_lower(wanted); });
                        if (at == found.end()) {
                                if (!mods_disabled(wanted)) {
                                        mods_log(false, "mods.ini puts %s in the load order, but the mods folder has no mod folder of that name", wanted.c_str());
                                }
                                continue;
                        }
                        out.push_back(ModsLayer{ *at, mods_join(root, *at) });
                        found.erase(at);
                }
                std::sort(found.begin(), found.end(), [](const std::string &a, const std::string &b) { return mods_lower(a) < mods_lower(b); });
                for (const std::string &name : found) {
                        out.push_back(ModsLayer{ name, mods_join(root, name) });
                }
                std::string order;
                for (const ModsLayer &layer : out) {
                        order += (order.empty() ? "" : ", ") + layer.name;
                }
                if (!order.empty()) {
                        mods_log(false, "mod folders, first in the load order wins: %s, then the top of the mods folder", order.c_str());
                }
                out.push_back(ModsLayer{ std::string(), root });
        });
        return out;
}

std::string mods_label(const ModsLayer &layer)
{
        return layer.name.empty() ? std::string("the top of the mods folder") : "the mod " + layer.name;
}

std::string mods_prefix(const ModsLayer &layer)
{
        return layer.name.empty() ? std::string() : layer.name + "/";
}

using ModsIndex = std::unordered_map<std::string, ModsEntry, ModsHash, std::equal_to<>>;

void mods_walk(ModsIndex &into, const ModsLayer &layer, const std::string &folder, const std::string &relative, int deep)
{
        mods_each(folder.c_str(), [&](const FindData &found) {
                std::string_view name(found.name);
                bool directory = found.attributes & FILE_ATTRIBUTE_DIRECTORY;
                if (directory && deep == 0 && layer.name.empty() && mods_mod_folder(name)) {
                        return;
                }
                std::string inside = relative.empty() ? std::string(name) : relative + "/" + std::string(name);
                auto [at, fresh] = into.try_emplace(mods_lower(inside));
                ModsEntry &entry = at->second;
                if (fresh) {
                        entry.path = mods_join(layer.root, inside);
                        entry.attributes = found.attributes;
                        entry.winner = &layer;
                } else if (!directory && !(entry.attributes & FILE_ATTRIBUTE_DIRECTORY)) {
                        entry.also.push_back(&layer);
                }
                if (directory && deep < 16) {
                        mods_walk(into, layer, mods_join(folder, name), inside, deep + 1);
                }
        });
}

const ModsEntry &mods_lookup(std::string_view game_path)
{
        static const ModsEntry none;
        static ModsIndex index;
        static std::once_flag once;
        std::call_once(once, [] {
                for (const ModsLayer &layer : mods_layers()) {
                        mods_walk(index, layer, layer.root, "", 0);
                }
        });
        thread_local std::string key;
        key.clear();
        std::string_view rest = game_path;
        if (game_path.size() > 1 && game_path[1] == ':') {
                rest = game_path.substr(2);
        } else if (size_t mount = game_path.find(":/"); mount != std::string_view::npos) {
                std::string_view name = game_path.substr(0, mount);
                if (name.size() > 3 && _strnicmp(name.data() + name.size() - 3, "crc", 3) == 0) {
                        name.remove_suffix(3);
                }
                key = mods_lower(name);
                rest = game_path.substr(mount + 2);
        }
        size_t from = rest.find_first_not_of("/\\");
        if (from != std::string_view::npos) {
                if (!key.empty()) {
                        key += '/';
                }
                key += mods_lower(rest.substr(from));
        }
        while (!key.empty() && key.back() == '/') {
                key.pop_back();
        }
        auto hit = index.find(key);
        if (hit == index.end()) {
                return none;
        }
        const ModsEntry &entry = hit->second;
        if (!entry.also.empty() && !entry.told.exchange(true)) {
                for (const ModsLayer *other : entry.also) {
                        mods_log(false, "%s is in %s and in %s: %s's copy is used, as it comes first in the load order", std::string(game_path).c_str(), mods_label(*entry.winner).c_str(), mods_label(*other).c_str(), mods_label(*entry.winner).c_str());
                }
                mods_count(COUNT_CONFLICT, std::string(game_path));
        }
        return entry;
}

const ModsEntry *mods_file(const char *game_path)
{
        if (!game_path) {
                return nullptr;
        }
        const ModsEntry &entry = mods_lookup(game_path);
        return entry.attributes != INVALID_FILE_ATTRIBUTES && !(entry.attributes & FILE_ATTRIBUTE_DIRECTORY) ? &entry : nullptr;
}

bool mods_reaches(const void *device)
{
        for (int depth = 0; device && s_attributes_next && depth < 8; depth++) {
                if (mods_is_ours(device)) {
                        return true;
                }
                if (*(void *const *)device != mods_relative_vtable()) {
                        return false;
                }
                device = mods_read<const void *>(device, 8);
        }
        return false;
}

std::string mods_folder_of(const void *device)
{
        std::lock_guard<std::mutex> lock(s_devices_mu);
        auto found = s_roots.find(device);
        return found == s_roots.end() ? std::string() : found->second;
}

void mods_merge_pending(const void *device, const char *path);

u32 mods_device_attributes(void *device, const char *path)
{
        mods_merge_pending(device, path);
        u32 found = s_attributes_next(device, path);
        if (found != INVALID_FILE_ATTRIBUTES && (found & FILE_ATTRIBUTE_DIRECTORY) && mods_is_archive(path)) {
                return INVALID_FILE_ATTRIBUTES;
        }
        if (found == INVALID_FILE_ATTRIBUTES) {
                mods_log(true, "not in mods: %s", path);
        } else if (!(found & FILE_ATTRIBUTE_DIRECTORY)) {
                mods_found("lookup", path);
        }
        return found;
}

u64 mods_device_open(void *device, const char *path, u8 read_only)
{
        if (read_only) {
                return s_open_next(device, path, read_only);
        }
        mods_log(false, "refused to open %s for writing: the mods folder is read only", path ? path : "");
        return ~0ull;
}

u64 mods_device_create(void *, const char *path)
{
        mods_log(false, "refused to create %s: the mods folder is read only", path ? path : "");
        return ~0ull;
}

bool mods_device_change(void *, const char *path)
{
        mods_log(false, "refused to change %s: the mods folder is read only", path ? path : "");
        return false;
}

void mods_make(RelativeDevice &ours, const std::string &root)
{
        ((void (*)(RelativeDevice *))s_relative_device.at)(&ours);
        if (!s_attributes_next) {
                std::copy_n(*(void ***)&ours, 81, s_vtable.begin());
                s_attributes_next = (u32 (*)(void *, const char *))s_vtable[45];
                s_vtable[45] = (void *)&mods_device_attributes;
                s_open_next = (u64 (*)(void *, const char *, u8))s_vtable[4];
                s_vtable[4] = (void *)&mods_device_open;
                s_vtable[9] = (void *)&mods_device_create;
                for (size_t slot : { 23u, 24u, 26u, 27u, 34u, 46u }) {
                        s_vtable[slot] = (void *)&mods_device_change;
                }
        }
        ours.vtable = s_vtable.data();
        void *files = mods_device_for("G:/");
        mods_log(true, "path %s", root.c_str());
        ((void (*)(void *, const char *, bool, void *))s_device_path.at)(&ours, root.c_str(), true, files ? files : mods_local());
        s_roots[&ours] = root;
}

const char *mods_point(void)
{
        std::lock_guard<std::mutex> lock(s_devices_mu);
        if (!s_root_tried) {
                s_root_tried = true;
                RelativeDevice &ours = s_folders.emplace_back();
                mods_make(ours, mods_join(s_settings.mods, ""));
                if (mods_mount(&ours, "scripthookmods:/")) {
                        s_root = &ours;
                        mods_log(true, "%s is mounted on scripthookmods:/", s_settings.mods.c_str());
                } else {
                        mods_log(false, "could not mount the mods folder on scripthookmods:/, so loose streamed files and packs are not used");
                }
        }
        return s_root ? "scripthookmods:/" : nullptr;
}

struct MetaNode {
        std::string name;
        std::vector<std::pair<std::string, std::string>> attributes;
        std::string text;
        std::vector<MetaNode> children;
};

std::string_view mods_trim(std::string_view text)
{
        size_t from = text.find_first_not_of(" \t\r\n");
        if (from == std::string_view::npos) {
                return {};
        }
        return text.substr(from, text.find_last_not_of(" \t\r\n") - from + 1);
}

void mods_meta_skip(std::string_view s, size_t &at)
{
        for (;;) {
                while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\r' || s[at] == '\n')) {
                        at++;
                }
                std::string_view close = s.compare(at, 4, "<!--") == 0 ? "-->" : s.compare(at, 2, "<?") == 0 || s.compare(at, 9, "<!DOCTYPE") == 0 ? ">" : "";
                if (close.empty()) {
                        return;
                }
                size_t end = s.find(close, at + 2);
                at = end == std::string_view::npos ? s.size() : end + close.size();
        }
}

bool mods_meta_parse(std::string_view s, size_t &at, MetaNode &node, int depth)
{
        if (depth > 64 || at >= s.size() || s[at] != '<') {
                return false;
        }
        size_t name_end = s.find_first_of(" \t\r\n/>", at + 1);
        if (name_end == std::string_view::npos || name_end == at + 1) {
                return false;
        }
        node.name = s.substr(at + 1, name_end - at - 1);
        at = name_end;
        for (;;) {
                while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\r' || s[at] == '\n')) {
                        at++;
                }
                if (at >= s.size()) {
                        return false;
                }
                if (s[at] == '/') {
                        if (s.compare(at, 2, "/>") != 0) {
                                return false;
                        }
                        at += 2;
                        return true;
                }
                if (s[at] == '>') {
                        at++;
                        break;
                }
                size_t equals = s.find('=', at);
                size_t quote = equals == std::string_view::npos ? equals : s.find_first_of("\"'", equals + 1);
                size_t close = quote == std::string_view::npos ? quote : s.find(s[quote], quote + 1);
                if (close == std::string_view::npos) {
                        return false;
                }
                node.attributes.emplace_back(mods_trim(s.substr(at, equals - at)), s.substr(quote + 1, close - quote - 1));
                at = close + 1;
        }
        for (;;) {
                size_t next = s.find('<', at);
                if (next == std::string_view::npos) {
                        return false;
                }
                node.text.append(s.substr(at, next - at));
                at = next;
                if (s.compare(at, 4, "<!--") == 0) {
                        size_t end = s.find("-->", at + 4);
                        if (end == std::string_view::npos) {
                                return false;
                        }
                        at = end + 3;
                } else if (s.compare(at, 9, "<![CDATA[") == 0) {
                        size_t end = s.find("]]>", at + 9);
                        if (end == std::string_view::npos) {
                                return false;
                        }
                        node.text.append(s.substr(at, end + 3 - at));
                        at = end + 3;
                } else if (s.compare(at, 2, "</") == 0) {
                        size_t end = s.find('>', at);
                        if (end == std::string_view::npos || mods_trim(s.substr(at + 2, end - at - 2)) != node.name) {
                                return false;
                        }
                        at = end + 1;
                        if (!node.children.empty() && mods_trim(node.text).empty()) {
                                node.text.clear();
                        }
                        return true;
                } else if (!mods_meta_parse(s, at, node.children.emplace_back(), depth + 1)) {
                        return false;
                }
        }
}

bool mods_meta_read(std::string_view s, std::string &head, MetaNode &root)
{
        size_t at = s.starts_with("\xEF\xBB\xBF") ? 3 : 0;
        size_t from = at;
        mods_meta_skip(s, at);
        head = mods_trim(s.substr(from, at - from));
        if (!mods_meta_parse(s, at, root, 0)) {
                return false;
        }
        mods_meta_skip(s, at);
        return at == s.size();
}

void mods_meta_write(std::string &out, const MetaNode &node, int depth, std::string_view line)
{
        out.append((size_t)depth * 2, ' ');
        out += '<';
        out += node.name;
        for (const auto &[name, value] : node.attributes) {
                char quote = value.find('"') == std::string::npos ? '"' : '\'';
                out += ' ';
                out += name;
                out += '=';
                out += quote;
                out += value;
                out += quote;
        }
        if (node.children.empty() && node.text.empty()) {
                out += " />";
                out += line;
                return;
        }
        out += '>';
        if (node.children.empty()) {
                out += node.text;
        } else {
                out += line;
                for (const MetaNode &child : node.children) {
                        mods_meta_write(out, child, depth + 1, line);
                }
                out.append((size_t)depth * 2, ' ');
        }
        out += "</";
        out += node.name;
        out += '>';
        out += line;
}

const std::string *mods_meta_attribute(const MetaNode &node, std::string_view name)
{
        for (const auto &[key, value] : node.attributes) {
                if (key == name) {
                        return &value;
                }
        }
        return nullptr;
}

MetaNode *mods_meta_find(MetaNode &game, const MetaNode &patch)
{
        const std::string *key = mods_meta_attribute(patch, "key");
        for (MetaNode &child : game.children) {
                if (child.name != patch.name) {
                        continue;
                }
                if (patch.name != "Item") {
                        return &child;
                }
                if (key) {
                        const std::string *have = mods_meta_attribute(child, "key");
                        if (have && *have == *key) {
                                return &child;
                        }
                        continue;
                }
                if (patch.children.empty()) {
                        if (mods_trim(child.text) == mods_trim(patch.text)) {
                                return &child;
                        }
                        continue;
                }
                const MetaNode &mark = patch.children.front();
                auto same = std::find_if(child.children.begin(), child.children.end(), [&](const MetaNode &have) { return have.name == mark.name; });
                if (same != child.children.end() && same->attributes == mark.attributes && mods_trim(same->text) == mods_trim(mark.text)) {
                        return &child;
                }
        }
        return nullptr;
}

void mods_meta_apply(MetaNode &game, const MetaNode &patch)
{
        for (const auto &[name, value] : patch.attributes) {
                auto have = std::find_if(game.attributes.begin(), game.attributes.end(), [&](const auto &pair) { return pair.first == name; });
                if (have == game.attributes.end()) {
                        game.attributes.emplace_back(name, value);
                } else {
                        have->second = value;
                }
        }
        if (patch.children.empty()) {
                if (!mods_trim(patch.text).empty()) {
                        game.text = patch.text;
                        game.children.clear();
                }
                return;
        }
        for (const MetaNode &child : patch.children) {
                if (MetaNode *hit = mods_meta_find(game, child)) {
                        mods_meta_apply(*hit, child);
                } else {
                        game.children.push_back(child);
                }
        }
}

bool mods_merge_text(std::string &text, const std::vector<std::pair<std::string, std::string>> &merges, const std::string &label)
{
        std::string head;
        MetaNode root;
        if (!mods_meta_read(text, head, root)) {
                mods_log(false, "%s isn't XML text, so it can't be merged", label.c_str());
                return false;
        }
        size_t applied = 0;
        for (const auto &[from, patch_text] : merges) {
                std::string patch_head;
                MetaNode patch;
                if (!mods_meta_read(patch_text, patch_head, patch) || patch.name != root.name) {
                        mods_log(false, "%s is left out: it isn't XML whose top element is <%s>, as in %s", from.c_str(), root.name.c_str(), label.c_str());
                        mods_count(COUNT_BROKEN, from);
                        continue;
                }
                mods_meta_apply(root, patch);
                mods_log(false, "merged %s into %s", from.c_str(), label.c_str());
                applied++;
        }
        if (!applied) {
                return false;
        }
        std::string_view line = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
        std::string out = text.starts_with("\xEF\xBB\xBF") ? "\xEF\xBB\xBF" : "";
        if (!head.empty()) {
                out += head;
                out += line;
        }
        mods_meta_write(out, root, 0, line);
        text = std::move(out);
        return true;
}

bool mods_read_local(const std::string &path, std::string &text)
{
        std::ifstream in(std::filesystem::path(std::u8string((const char8_t *)path.data(), path.size())), std::ios::binary);
        if (!in) {
                return false;
        }
        std::stringstream all;
        all << in.rdbuf();
        text = all.str();
        return true;
}

void mods_merges_of(std::map<std::string, std::vector<std::pair<std::string, std::string>>> &into, std::map<std::string, std::string> &names, const std::string &folder, const std::string &relative, int deep)
{
        mods_each(folder.c_str(), [&](const FindData &found) {
                std::string_view name(found.name);
                std::string inside = relative.empty() ? std::string(name) : relative + "/" + std::string(name);
                if (found.attributes & FILE_ATTRIBUTE_DIRECTORY) {
                        if (deep < 16) {
                                mods_merges_of(into, names, mods_join(folder, name), inside, deep + 1);
                        }
                        return;
                }
                if (name.size() <= 6 || _stricmp(found.name + name.size() - 6, ".merge") != 0) {
                        return;
                }
                std::string target = inside.substr(0, inside.size() - 6);
                std::string path = mods_join(folder, name);
                std::string text;
                if (!mods_read_local(path, text)) {
                        mods_log(false, "%s could not be read, so it is left out", path.c_str());
                        mods_count(COUNT_BROKEN, path);
                        return;
                }
                into[mods_lower(target)].emplace_back(path, std::move(text));
                names.emplace(mods_lower(target), target);
        });
}

struct ModsMergeFile {
        std::string relative;
        std::vector<std::pair<std::string, std::string>> merges;
};

struct ModsMergeJob {
        void *archive;
        std::string point;
        std::string source;
        std::string root;
        std::map<std::string, ModsMergeFile> files;
};

std::mutex s_merge_mu;
std::unordered_map<const void *, ModsMergeJob> s_merge_jobs;
std::atomic<bool> s_merge_waiting;

void mods_merge(void *archive, const char *point, const char *source)
{
        std::map<std::string, std::vector<std::pair<std::string, std::string>>> merges;
        std::map<std::string, std::string> names;
        for (auto layer = mods_layers().rbegin(); layer != mods_layers().rend(); ++layer) {
                std::string folder = mods_path_for(layer->root, source);
                if (mods_is_folder(mods_local(), folder.c_str())) {
                        mods_merges_of(merges, names, folder, "", 0);
                }
        }
        if (merges.empty()) {
                return;
        }
        ModsMergeJob job{ archive, point, source, mods_path_for(s_settings.merged, source), {} };
        for (auto &[key, files] : merges) {
                job.files.emplace(key, ModsMergeFile{ names[key], std::move(files) });
        }
        std::error_code error;
        std::filesystem::create_directories(std::filesystem::path(std::u8string((const char8_t *)job.root.data(), job.root.size())), error);
        RelativeDevice &ours = s_folders.emplace_back();
        mods_make(ours, mods_join(job.root, ""));
        {
                std::lock_guard<std::mutex> lock(s_merge_mu);
                s_merge_jobs.emplace(&ours, std::move(job));
                s_merge_waiting.store(true, std::memory_order_release);
        }
        if (!mods_mount(&ours, point)) {
                mods_log(false, "the merged files for %s could not be mounted on %s", source, point);
        }
}

void mods_merge_pending(const void *device, const char *path)
{
        if (!s_merge_waiting.load(std::memory_order_acquire)) {
                return;
        }
        std::lock_guard<std::mutex> lock(s_merge_mu);
        auto job = s_merge_jobs.find(device);
        if (job == s_merge_jobs.end() || !path || _strnicmp(path, job->second.point.c_str(), job->second.point.size()) != 0) {
                return;
        }
        auto wanted = job->second.files.find(mods_lower(path + job->second.point.size()));
        if (wanted == job->second.files.end()) {
                return;
        }
        ModsMergeFile file = std::move(wanted->second);
        job->second.files.erase(wanted);
        ModsMergeJob at = job->second;
        if (at.files.empty()) {
                s_merge_jobs.erase(job);
                s_merge_waiting.store(!s_merge_jobs.empty(), std::memory_order_release);
        }
        std::string text;
        std::string base;
        for (const ModsLayer &layer : mods_layers()) {
                std::string copy = mods_join(mods_path_for(layer.root, at.source), file.relative);
                if (base.empty() && mods_is_file(mods_local(), copy.c_str()) && mods_read_local(copy, text)) {
                        base = copy;
                }
        }
        if (base.empty()) {
                u64 size = mods_call<u64>(at.archive, 31, path);
                if (size && size <= 64u << 20) {
                        text.resize(size);
                }
                if (text.size() != size || !size || mods_call<u32>(at.archive, 11, path, text.data(), (u32)size) != size) {
                        mods_log(false, "%s is left out: the archive %s has no file %s to merge it into", file.merges.front().first.c_str(), at.source.c_str(), path);
                        mods_count(COUNT_SKIPPED, file.merges.front().first);
                        return;
                }
        }
        mods_log(true, "merging into %s, read from %s", path, base.empty() ? at.source.c_str() : base.c_str());
        if (!mods_merge_text(text, file.merges, path)) {
                return;
        }
        std::string written = mods_join(at.root, file.relative);
        std::filesystem::path out(std::u8string((const char8_t *)written.data(), written.size()));
        std::error_code error;
        std::filesystem::create_directories(out.parent_path(), error);
        std::ofstream stream(out, std::ios::binary | std::ios::trunc);
        stream.write(text.data(), (std::streamsize)text.size());
        if (!stream.good()) {
                mods_log(false, "the merged %s could not be written to %s", path, at.root.c_str());
                return;
        }
        mods_count(COUNT_MERGED, path);
}

bool (*s_mount_point_next)(const char *, void *, bool);

bool mods_mount_point(const char *point, void *device, bool allow_root)
{
        bool mounted = s_mount_point_next(point, device, allow_root);
        if (!mounted || !point || mods_is_ours(device)) {
                return mounted;
        }
        mods_log(true, "the game mounted %s", point);
        std::lock_guard<std::mutex> lock(s_devices_mu);
        if (mods_is_packfile(device)) {
                const PackfileSource *source = ((const Packfile *)device)->source;
                bool inner = source && source->device && (mods_is_packfile(source->device) || mods_is_ours(source->device));
                if (source) {
                        mods_log(true, "the archive %s is mounted on %s", mods_source_path(source), point);
                }
                for (auto layer = mods_layers().rbegin(); source && !inner && layer != mods_layers().rend(); ++layer) {
                        std::string folder = mods_path_for(layer->root, mods_source_path(source));
                        if (!mods_is_folder(mods_local(), folder.c_str())) {
                                continue;
                        }
                        RelativeDevice &ours = s_folders.emplace_back();
                        mods_make(ours, mods_join(folder, ""));
                        if (mods_mount(&ours, point)) {
                                mods_log(false, "using the folder %s as the archive %s (%s), from %s", folder.c_str(), mods_source_path(source), point, mods_label(*layer).c_str());
                                mods_count(COUNT_FOLDER, folder);
                        } else {
                                mods_log(false, "the folder %s could not be used as the archive %s", folder.c_str(), mods_source_path(source));
                        }
                }
                if (source && !inner) {
                        mods_merge(device, point, mods_source_path(source));
                }
        }
        std::string_view name(point);
        if (name.size() <= 2 || !name.ends_with(":/")) {
                return mounted;
        }
        auto [entry, fresh] = s_points.try_emplace(mods_lower(name));
        if (fresh) {
                for (auto layer = mods_layers().rbegin(); layer != mods_layers().rend(); ++layer) {
                        std::string root = mods_path_for(layer->root, point);
                        if (!mods_is_folder(mods_local(), root.substr(0, root.size() - 1).c_str())) {
                                continue;
                        }
                        RelativeDevice *ours = &s_folders.emplace_back();
                        mods_make(*ours, root);
                        entry->second.push_back(ours);
                }
        } else {
                for (RelativeDevice *ours : entry->second) {
                        mods_unmount(ours);
                }
        }
        for (RelativeDevice *ours : entry->second) {
                if (mods_mount(ours, point)) {
                        mods_log(true, "%s is mounted on %s, before the game's own", s_roots[ours].c_str(), point);
                } else {
                        mods_log(false, "could not mount the mods folder on %s", point);
                }
        }
        return mounted;
}

HANDLE (*s_open_bulk_next)(void *, const char *, u64 *);
u64 (*s_file_time_next)(void *, const char *);
u64 (*s_file_size_next)(void *, const char *);
u32 (*s_file_attributes_next)(void *, const char *);

HANDLE mods_open_bulk(void *device, const char *path, u64 *bias)
{
        const ModsEntry *mod = mods_file(path);
        if (!mod) {
                return s_open_bulk_next(device, path, bias);
        }
        mods_found("open", path);
        return s_open_bulk_next(device, mod->path.c_str(), bias);
}

u64 mods_file_time(void *device, const char *path)
{
        const ModsEntry *mod = mods_file(path);
        if (!mod) {
                return s_file_time_next(device, path);
        }
        mods_found("stat", path);
        return mods_call<u64>(mods_local(), 33, mod->path.c_str());
}

u64 mods_file_size(void *device, const char *path)
{
        const ModsEntry *mod = mods_file(path);
        if (!mod) {
                return s_file_size_next(device, path);
        }
        mods_found("stat", path);
        return mods_call<u64>(mods_local(), 31, mod->path.c_str());
}

u32 mods_file_attributes(void *device, const char *path)
{
        u32 mod = path ? mods_lookup(path).attributes : INVALID_FILE_ATTRIBUTES;
        if (mod != INVALID_FILE_ATTRIBUTES && !(mod & FILE_ATTRIBUTE_DIRECTORY)) {
                return mod;
        }
        u32 game = s_file_attributes_next(device, path);
        return game != INVALID_FILE_ATTRIBUTES ? game : mod;
}

struct ArchiveKeys {
        const u8 *iv = nullptr;
        const u8 *blob_table = nullptr;
        const u8 *initial[2] = {};
        const u32 (*tables[2])[256] = {};
};

ArchiveKeys s_keys;

const u8 *mods_blob(const ArchiveKeys &keys, u32 id)
{
        for (size_t i = 0; i < 24; i++) {
                const u8 *record = keys.blob_table + i * 24;
                u64 identity = mods_read<u64>(record, 0);
                if ((u32)identity == 0x02000000 && (u32)(identity >> 32) == id && mods_read<u64>(record, 16) == 0x10F4) {
                        return (const u8 *)mods_read<u64>(record, 8);
                }
        }
        return nullptr;
}

int mods_byte(u32 word, int shift)
{
        return (int)((word >> shift) & 255);
}

struct ArchiveCipher {
        u32 keys[60];
        const u8 *final_table;
        const u8 *initial_table;
        const u32 (*tables)[256];
        u8 iv[16];
        bool forward;

        bool open(const ArchiveKeys &k, u32 id, const u8 *vector)
        {
                const u8 *b = mods_blob(k, id);
                if (!b) {
                        return false;
                }
                u32 magic = mods_read<u32>(b, 0);
                forward = magic == 0x2718CE5D;
                if (!forward && magic != 0x4E3B9B8Eu) {
                        return false;
                }
                for (size_t i = 0; i < 60; i++) {
                        keys[i] = mods_read<u32>(b, 4 + (intptr_t)i * 4);
                }
                final_table = b + 244;
                initial_table = k.initial[forward ? 1 : 0];
                tables = k.tables[forward ? 1 : 0];
                memcpy(iv, vector ? vector : k.iv, 16);
                return true;
        }

        void block(const u8 *in, u8 *out) const
        {
                u32 state[4];
                u32 next[4];
                const u32 (*t)[256] = tables;
                for (int i = 0; i < 4; i++) {
                        u32 w = 0;
                        for (int j = 0; j < 4; j++) {
                                w = (w << 8) | initial_table[(i * 4 + j) * 256 + in[i * 4 + j]];
                        }
                        state[i] = w ^ keys[i];
                }
                for (int r = 0; r < 13; r++) {
                        u32 a = state[0];
                        u32 b = state[1];
                        u32 x = state[2];
                        u32 d = state[3];
                        if (forward) {
                                next[0] = t[0][mods_byte(a, 24)] ^ t[5][mods_byte(b, 16)] ^ t[10][mods_byte(x, 8)] ^ t[15][mods_byte(d, 0)];
                                next[1] = t[3][mods_byte(a, 0)] ^ t[4][mods_byte(b, 24)] ^ t[9][mods_byte(x, 16)] ^ t[14][mods_byte(d, 8)];
                                next[2] = t[2][mods_byte(a, 8)] ^ t[7][mods_byte(b, 0)] ^ t[8][mods_byte(x, 24)] ^ t[13][mods_byte(d, 16)];
                                next[3] = t[1][mods_byte(a, 16)] ^ t[6][mods_byte(b, 8)] ^ t[11][mods_byte(x, 0)] ^ t[12][mods_byte(d, 24)];
                        } else {
                                next[0] = t[0][mods_byte(a, 24)] ^ t[7][mods_byte(b, 0)] ^ t[10][mods_byte(x, 8)] ^ t[13][mods_byte(d, 16)];
                                next[1] = t[1][mods_byte(a, 16)] ^ t[4][mods_byte(b, 24)] ^ t[11][mods_byte(x, 0)] ^ t[14][mods_byte(d, 8)];
                                next[2] = t[2][mods_byte(a, 8)] ^ t[5][mods_byte(b, 16)] ^ t[8][mods_byte(x, 24)] ^ t[15][mods_byte(d, 0)];
                                next[3] = t[3][mods_byte(a, 0)] ^ t[6][mods_byte(b, 8)] ^ t[9][mods_byte(x, 16)] ^ t[12][mods_byte(d, 24)];
                        }
                        for (int i = 0; i < 4; i++) {
                                state[i] = next[i] ^ keys[4 + r * 4 + i];
                        }
                }
                for (int col = 0; col < 4; col++) {
                        for (int row = 0; row < 4; row++) {
                                out[col * 4 + row] = final_table[(col * 4 + row) * 256 + mods_byte(state[forward ? (col + row) % 4 : (col - row + 4) % 4], 24 - row * 8)];
                        }
                }
        }

        bool unlock(u8 *data, s64 length) const
        {
                if (forward || length < 0 || length % 16) {
                        return false;
                }
                u8 prev[16];
                u8 plain[16];
                memcpy(prev, iv, sizeof prev);
                for (s64 p = 0; p < length; p += 16) {
                        block(data + p, plain);
                        for (int i = 0; i < 16; i++) {
                                u8 held = data[p + i];
                                data[p + i] = plain[i] ^ prev[i];
                                prev[i] = held;
                        }
                }
                return true;
        }
};

struct ArchivePivot {
        u32 vector;
        u32 mask;
};

struct ArchiveInverse {
        ArchiveCipher c;
        int member[4][4];
        u32 bias[4];
        u32 solve[4][4][256];
        u8 pick[4][4][256];
        u8 final[16][256];
        u8 initial[16][256];

        static bool invert(const u8 *table, u8 inverse[256])
        {
                u8 seen[256] = {};
                for (int x = 0; x < 256; x++) {
                        if (seen[table[x]]) {
                                return false;
                        }
                        seen[table[x]] = 1;
                        inverse[table[x]] = (u8)x;
                }
                return true;
        }

        static bool pivot_add(ArchivePivot pivots[32], u32 vector, u32 mask)
        {
                for (int bit = 31; bit >= 0; bit--) {
                        if (!((vector >> bit) & 1)) {
                                continue;
                        }
                        if (!pivots[bit].vector) {
                                pivots[bit] = { vector, mask };
                                return true;
                        }
                        vector ^= pivots[bit].vector;
                        mask ^= pivots[bit].mask;
                }
                return false;
        }

        static u32 pivot_solve(const ArchivePivot pivots[32], u32 vector)
        {
                u32 mask = 0;
                for (int bit = 31; bit >= 0; bit--) {
                        if ((vector >> bit) & 1) {
                                vector ^= pivots[bit].vector;
                                mask ^= pivots[bit].mask;
                        }
                }
                return mask;
        }

        bool open_column(int j)
        {
                ArchivePivot pivots[32] = {};
                bias[j] = 0;
                for (int m = 0; m < 4; m++) {
                        const u32 *t = c.tables[member[j][m]];
                        bias[j] ^= t[0];
                        int found = 0;
                        for (int x = 1; x < 256 && found < 8; x++) {
                                if (pivot_add(pivots, t[x] ^ t[0], 1u << (8 * m + found))) {
                                        found++;
                                }
                        }
                        if (found != 8) {
                                return false;
                        }
                }
                for (int p = 0; p < 4; p++) {
                        for (u32 v = 0; v < 256; v++) {
                                solve[j][p][v] = pivot_solve(pivots, v << (8 * p));
                        }
                }
                for (int m = 0; m < 4; m++) {
                        const u32 *t = c.tables[member[j][m]];
                        u8 seen[256] = {};
                        for (int x = 0; x < 256; x++) {
                                u32 coords = pivot_solve(pivots, t[x] ^ t[0]);
                                int at = mods_byte(coords, 8 * m);
                                if ((coords & ~(255u << (8 * m))) || seen[at]) {
                                        return false;
                                }
                                seen[at] = 1;
                                pick[j][m][at] = (u8)x;
                        }
                }
                return true;
        }

        bool open(const ArchiveKeys &k, u32 id, const u8 *vector)
        {
                if (!c.open(k, id, vector) || c.forward) {
                        return false;
                }
                int filled[4] = {};
                for (int t = 0; t < 16; t++) {
                        int j = (t / 4 + t % 4) % 4;
                        if (filled[j] == 4) {
                                return false;
                        }
                        member[j][filled[j]++] = t;
                }
                for (int i = 0; i < 16; i++) {
                        if (!invert(c.final_table + i * 256, final[i]) || !invert(c.initial_table + i * 256, initial[i])) {
                                return false;
                        }
                }
                for (int j = 0; j < 4; j++) {
                        if (!open_column(j)) {
                                return false;
                        }
                }
                return true;
        }

        void unblock(const u8 *in, u8 *out) const
        {
                u32 state[4] = {};
                for (int col = 0; col < 4; col++) {
                        for (int row = 0; row < 4; row++) {
                                state[(col - row + 4) % 4] |= (u32)final[col * 4 + row][in[col * 4 + row]] << (24 - row * 8);
                        }
                }
                for (int r = 12; r >= 0; r--) {
                        u32 prev[4] = {};
                        for (int j = 0; j < 4; j++) {
                                u32 y = state[j] ^ c.keys[4 + r * 4 + j] ^ bias[j];
                                u32 coords = 0;
                                for (int p = 0; p < 4; p++) {
                                        coords ^= solve[j][p][mods_byte(y, 8 * p)];
                                }
                                for (int m = 0; m < 4; m++) {
                                        int k = member[j][m];
                                        prev[k / 4] |= (u32)pick[j][m][mods_byte(coords, 8 * m)] << (24 - 8 * (k % 4));
                                }
                        }
                        memcpy(state, prev, sizeof state);
                }
                for (int i = 0; i < 4; i++) {
                        u32 w = state[i] ^ c.keys[i];
                        for (int j = 0; j < 4; j++) {
                                out[i * 4 + j] = initial[i * 4 + j][mods_byte(w, 24 - 8 * j)];
                        }
                }
        }

        bool lock(u8 *data, s64 length) const
        {
                if (length < 0 || length % 16) {
                        return false;
                }
                u8 prev[16];
                u8 block[16];
                memcpy(prev, c.iv, sizeof prev);
                for (s64 p = 0; p < length; p += 16) {
                        for (int i = 0; i < 16; i++) {
                                block[i] = data[p + i] ^ prev[i];
                        }
                        unblock(block, data + p);
                        memcpy(prev, data + p, sizeof prev);
                }
                return true;
        }
};

struct ArchiveLayout {
        s64 primary = 0;
        s64 total = 0;
        s64 config_start = 0;
        s64 first_end = 0;
};

bool mods_layout(const u8 *header, ArchiveLayout &out)
{
        out.primary = mods_read<u32>(header, 8);
        out.total = mods_read<u32>(header, 4);
        out.config_start = 0x40 + ((mods_read<u16>(header, 0x1A) * (s64)8 + 15) & ~(s64)15);
        out.first_end = out.config_start + mods_read<u32>(header, 0x1C) - mods_read<u32>(header, 0x30);
        return out.config_start <= out.first_end && out.first_end <= out.primary && out.primary <= out.total;
}

s64 mods_main_config(const ArchiveLayout &l, const u8 *plain)
{
        s64 found = -1;
        for (s64 p = 0x40; p < l.config_start; p += 8) {
                if (mods_read<u32>(plain, p) == 1) {
                        found = l.config_start + mods_read<u32>(plain, p + 4);
                }
        }
        return found >= l.config_start && found + 22 <= l.first_end && mods_read<u16>(plain, found + 4) == 16 ? found : -1;
}

bool mods_toc_readable(const u8 *header)
{
        ArchiveLayout l;
        if (!mods_layout(header, l)) {
                return false;
        }
        std::vector<u8> plain(header, header + l.first_end);
        ArchiveCipher outer;
        if (!outer.open(s_keys, 0x10000001u, nullptr) || !outer.unlock(plain.data() + 0x40, l.first_end - 0x40)) {
                return false;
        }
        s64 main_config = mods_main_config(l, plain.data());
        return main_config >= 0 && mods_blob(s_keys, mods_read<u32>(plain.data(), main_config));
}

bool mods_lock_toc(u8 *header, u8 *names)
{
        ArchiveLayout l;
        if (!mods_layout(header, l)) {
                return false;
        }
        s64 main_config = mods_main_config(l, header);
        if (main_config < 0) {
                return false;
        }
        std::unique_ptr<ArchiveInverse> inverse = std::make_unique<ArchiveInverse>();
        if (!inverse->open(s_keys, mods_read<u32>(header, main_config), header + main_config + 6)) {
                return false;
        }
        if (!inverse->lock(header + l.first_end, l.primary - l.first_end) || (names && !inverse->lock(names, l.total - l.primary))) {
                return false;
        }
        return inverse->open(s_keys, 0x10000001u, nullptr) && inverse->lock(header + 0x40, l.first_end - 0x40);
}

thread_local const char *t_mod;
thread_local bool t_header_read;

const char *mods_archive_from_mods(const PackfileSource *source)
{
        const PackfileSource *asked = source;
        for (int depth = 0; source && depth < 8; depth++) {
                if (const ModsEntry *mod = mods_file(mods_source_path(source))) {
                        return source == asked ? mod->path.c_str() : mods_source_path(asked);
                }
                if (mods_reaches(source->device)) {
                        return mods_source_path(asked);
                }
                if (!mods_is_packfile(source->device)) {
                        return nullptr;
                }
                source = ((const Packfile *)source->device)->source;
        }
        return nullptr;
}

bool mods_archive_in_mods(const PackfileSource *source)
{
        return source && (mods_file(mods_source_path(source)) || mods_reaches(source->device));
}

void mods_seal(u8 *header, u8 *apart, const char *mod)
{
        if (mods_read<u32>(header, 0) != 0x52504639) {
                return;
        }
        if (header[0x2D] & 1) {
                if (mod && !mods_toc_readable(header)) {
                        mods_log(false, "%s is broken: its table of contents is damaged, or not encrypted with this game keys", mod);
                        mods_count(COUNT_BROKEN, mod);
                }
                return;
        }
        if (!mods_lock_toc(header, apart)) {
                mods_log(false, "%s is broken: it is unencrypted, but its table of contents is damaged", mod ? mod : "an archive");
                if (mod) {
                        mods_count(COUNT_BROKEN, mod);
                }
                return;
        }
        header[0x2D] |= 1;
        mods_log(false, "opened the unencrypted archive %s", mod ? mod : "an archive");
}

void mods_log_toc(const char *mod, const u8 *header)
{
        mods_log(true, "%s has a table of contents of %u bytes, %u of them entries", mod, mods_read<u32>(header, 4), mods_read<u32>(header, 8));
}

bool (*s_read_header_next)(u8 **, u8 **, u32, u8 *, void *, u64, u64, u64);
bool (*s_signature_next)(void *);
Packfile *(*s_archive_open_next)(Packfile *, PackfileSource *, u32, u8 *, const u8 *, u64);
u64 (*s_archive_finish_next)(Packfile *);

bool mods_read_header(u8 **header, u8 **names, u32 mode, u8 *loaded, void *device, u64 a, u64 b, u64 c)
{
        bool ok = s_read_header_next(header, names, mode, loaded, device, a, b, c);
        t_header_read = ok;
        if (!ok && t_mod) {
                mods_log(false, "%s is broken: it is not an RPF9 archive, or it is cut short", t_mod);
                mods_count(COUNT_BROKEN, t_mod);
        }
        if (ok && *header) {
                mods_seal(*header, mode == 0 ? *header + mods_read<u32>(*header, 8) : mode == 1 ? *names : nullptr, t_mod);
        }
        return ok;
}

bool mods_signature(void *contents)
{
        bool signed_by_game = s_signature_next(contents);
        if (signed_by_game || !t_mod) {
                return signed_by_game;
        }
        mods_log(false, "%s is an edited archive: its contents no longer match the game signature, so it is loaded without that check", t_mod);
        mods_count(COUNT_EDITED, t_mod);
        return true;
}

Packfile *mods_archive_open(Packfile *archive, PackfileSource *source, u32 mode, u8 *loaded, const u8 *start, u64 b)
{
        t_mod = mods_archive_from_mods(source);
        if (source) {
                mods_log(true, "the game opens the archive %s%s (table mode %u%s)", mods_source_path(source), t_mod ? " from mods" : "", mode, loaded ? ", table already read" : "");
        }
        t_header_read = false;
        Packfile *opened = s_archive_open_next(archive, source, mode, loaded, start, b);
        if (t_mod && archive->header && archive->source) {
                mods_log_toc(t_mod, archive->header);
        }
        if (archive->source && mods_archive_in_mods(source)) {
                mods_count(COUNT_ARCHIVE, mods_source_path(source));
        }
        if (t_mod && t_header_read && !archive->source) {
                mods_count(COUNT_BROKEN, t_mod);
                mods_log(false, "the game rejected %s: %s", t_mod, s_signature_next ? "its table of contents could not be read" : "its contents do not match the game signature");
        }
        t_mod = nullptr;
        return opened;
}

u64 mods_archive_finish(Packfile *archive)
{
        t_mod = mods_archive_from_mods(archive->source);
        if (mods_archive_in_mods(archive->source)) {
                mods_count(COUNT_ARCHIVE, mods_source_path(archive->source));
        }
        if (t_mod && archive->header) {
                mods_log_toc(t_mod, archive->header);
                mods_seal(archive->header, archive->header + mods_read<u32>(archive->header, 8), t_mod);
        }
        u64 finished = s_archive_finish_next(archive);
        t_mod = nullptr;
        return finished;
}

struct GameString {
        const char *text;
        u16 length;
        u8 unused[5];
        u8 inline_length;
};

u64 (*s_runtime_mount_next)(void *, const GameString *, u8 *, void *, void *);
u64 (*s_content_action_next)(void *, void *, void *, void *);
bool s_packs_added;
std::vector<std::string> s_pack_names;
size_t s_packs_added_count;
u32 s_activated[64];
size_t s_activated_count;
bool s_activating;

void mods_add_pack(void *manager, const char *point, const ModsLayer &layer, const std::string &folder, std::string_view name)
{
        std::string label = mods_prefix(layer) + "packs/" + std::string(name);
        if (mods_disabled(name)) {
                mods_log(false, "the pack %s is disabled in mods.ini, so it is not loaded", label.c_str());
                mods_count(COUNT_DISABLED, label);
                return;
        }
        if (!mods_is_file(mods_local(), mods_join(folder, "setup2.xml").c_str())) {
                mods_log(false, "the pack folder %s has no setup2.xml, so it is left out", label.c_str());
                mods_count(COUNT_SKIPPED, label);
                return;
        }
        if (s_packs_added_count == 64) {
                mods_log(false, "more than 64 packs: %s and the rest are left out", label.c_str());
                mods_count(COUNT_SKIPPED, label);
                return;
        }
        std::string path = std::string(point) + label + "/";
        if (path.size() > 255) {
                mods_log(false, "the pack folder %s is left out: the game device paths hold 255 characters, and %s takes %u", label.c_str(), path.c_str(), (unsigned)path.size());
                mods_count(COUNT_SKIPPED, label);
                return;
        }
        u32 index = 0;
        if (((bool (*)(void *, const char *, u32 *))s_pack_lookup.at)(manager, path.c_str(), &index)) {
                return;
        }
        for (const std::string &earlier : s_pack_names) {
                if (_stricmp(earlier.c_str(), std::string(name).c_str()) == 0) {
                        mods_log(false, "the pack %s is not loaded: a pack named %s comes first in the load order", label.c_str(), std::string(name).c_str());
                        mods_count(COUNT_CONFLICT, label);
                        return;
                }
        }
        s_pack_names.emplace_back(name);
        u32 before = mods_read<u32>(manager, 0x0C);
        GameString text{ path.c_str(), (u16)path.size(), {}, 0 };
        s_runtime_mount_next(manager, &text, nullptr, nullptr, nullptr);
        if (mods_read<u32>(manager, 0x0C) > before) {
                s_packs_added_count++;
                mods_log(false, "added the pack %s as the game pack %u", label.c_str(), mods_read<u32>(manager, 0x0C) - 1);
        } else {
                mods_log(false, "the game did not take the pack %s: its setup2.xml could not be read, or its version.txt does not match the game", label.c_str());
                mods_count(COUNT_BROKEN, label);
        }
}

void mods_activate_packs(void)
{
        if (s_activating || s_activated_count == s_packs_added_count) {
                return;
        }
        const char *point = mods_point();
        if (!point || !*(void **)mods_rip(s_map_changes.at + 8)) {
                return;
        }
        void *manager = *(void **)mods_rip(s_pack_activation.at + 14);
        if (!manager || (mods_read<u32>(manager, 0x14C) != 2 && mods_read<u8>(manager, 0x151) != 1)) {
                return;
        }
        s_activating = true;
        const u8 *packs = mods_read<const u8 *>(manager, 0x10);
        u32 count = mods_read<u32>(manager, 0x0C);
        std::string mine(point);
        for (u32 i = 0; i < count && s_activated_count < s_packs_added_count; i++) {
                const u8 *pack = packs + (size_t)i * 0x200;
                const char *stored = mods_read<s8>(pack, 0x1A7) < 0 ? (const char *)pack + 0x198 : mods_read<const char *>(pack, 0x198);
                std::string_view path(stored ? stored : "");
                u32 hash = mods_read<u32>(pack, 0x140);
                bool seen = std::find(s_activated, s_activated + s_activated_count, hash) != s_activated + s_activated_count;
                if (!path.starts_with(mine) || seen || mods_read<u32>(pack, 0x1E0) != 2) {
                        continue;
                }
                s_activated[s_activated_count++] = hash;
                if (!(u8)((u64 (*)(void *, u32))s_pack_activation.at)(manager, hash)) {
                        s_activated_count--;
                        continue;
                }
                std::string_view rest = path.substr(strlen(point));
                if (rest.ends_with('/')) {
                        rest.remove_suffix(1);
                }
                std::string label(rest);
                mods_log(false, "the game ran the change sets of the pack %s", label.c_str());
                mods_count(COUNT_PACK, label);
                std::string folder = mods_join(s_settings.mods, label);
                if (mods_read<u8>(pack, 0x194) != 1 && (mods_is_folder(mods_local(), mods_join(folder, "xbsx").c_str()) || mods_is_folder(mods_local(), mods_join(folder, "common").c_str()))) {
                        mods_log(false, "the pack %s has xbsx or common folders, but its setup2.xml has platformDataUnderRoot off, so the game does not look in them: files its change sets list as $(target)/... or $(common)/... are not found until it is set to true", label.c_str());
                }
        }
        s_activating = false;
}

u64 mods_content_action(void *self, void *action, void *extra, void *more)
{
        u64 result = s_content_action_next(self, action, extra, more);
        if (s_packs_added) {
                mods_activate_packs();
        }
        return result;
}

u64 mods_runtime_mount(void *manager, const GameString *path, u8 *flags, void *extra, void *more)
{
        u64 mounted = s_runtime_mount_next(manager, path, flags, extra, more);
        if (s_packs_added || !(u8)mounted) {
                return mounted;
        }
        s_packs_added = true;
        const char *point = mods_point();
        if (!point) {
                return mounted;
        }
        for (const ModsLayer &layer : mods_layers()) {
                std::string folder = mods_join(layer.root, "packs");
                if (!mods_is_folder(mods_local(), folder.c_str())) {
                        continue;
                }
                mods_each(folder.c_str(), [&](const FindData &found) {
                        if (found.attributes & FILE_ATTRIBUTE_DIRECTORY) {
                                mods_add_pack(manager, point, layer, mods_join(folder, found.name), found.name);
                        }
                });
        }
        return mounted;
}

struct StreamFile {
        std::string path;
        std::string scope;
        std::string layer;
        u32 handle;
        u32 version;
        u32 type;
        u64 hash64;
        u32 hash32;
        u32 added = 0xFFFFFFFu;
        bool used = false;
};

std::mutex s_stream_mu;
std::atomic<bool> s_stream_listed;
std::deque<StreamFile> s_stream_files;
std::multimap<std::pair<u32, u64>, StreamFile *> s_stream_by_name;
std::multimap<std::pair<u32, u32>, StreamFile *> s_stream_by_short_name;
u32 *(*s_register_next)(u32 *, u32);
void (*s_stream_files_next)(void);

void *mods_collection_of(u32 handle)
{
        return ((void *(*)(void *, u32))mods_rip(s_stream_register.at + 29))(*(void **)mods_rip(s_stream_register.at + 22), handle);
}

u32 mods_type_of(const char *extension)
{
        return ((u32 (*)(const char *))s_file_type.at)(extension);
}

u32 mods_resource_version(void *collection, u32 handle)
{
        if (!mods_call<bool>(collection, 97, handle)) {
                return ~0u;
        }
        u32 sizes[2] = {};
        mods_call<void>(collection, 99, (u32 *)sizes, handle);
        return (sizes[0] & 0xFu) << 4 | (sizes[1] & 0xFu);
}

std::string mods_inside_mods(std::string_view full)
{
        std::string root = mods_lower(mods_join(s_settings.mods, ""));
        std::string path = mods_lower(full);
        if (!path.starts_with(root)) {
                return {};
        }
        std::string relative = path.substr(root.size());
        for (const ModsLayer &layer : mods_layers()) {
                std::string prefix = mods_lower(mods_prefix(layer));
                if (!prefix.empty() && relative.starts_with(prefix)) {
                        return relative.substr(prefix.size());
                }
        }
        return relative;
}

std::string mods_scope_of(std::string_view relative)
{
        std::string path = mods_lower(relative);
        if (path.starts_with("stream/")) {
                return {};
        }
        size_t end = std::string::npos;
        for (size_t at = path.find(".rpf"); at != std::string::npos; at = path.find(".rpf", at + 1)) {
                if (at + 4 == path.size() || path[at + 4] == '/') {
                        end = at + 4;
                }
        }
        return end == std::string::npos ? std::string() : path.substr(0, end);
}

std::string mods_archive_scope(const Packfile *archive, int deep)
{
        const PackfileSource *source = archive ? archive->source : nullptr;
        if (!source || deep > 8) {
                return {};
        }
        std::string_view path(mods_source_path(source));
        size_t point = path.find(":/");
        std::string_view inside = point == std::string_view::npos ? path : path.substr(point + 2);
        if (mods_is_packfile(source->device)) {
                std::string outer = mods_archive_scope((const Packfile *)source->device, deep + 1);
                return outer.empty() ? outer : outer + "/" + mods_lower(inside);
        }
        if (mods_is_ours(source->device)) {
                return mods_inside_mods(mods_join(mods_folder_of(source->device), inside));
        }
        return mods_inside_mods(mods_path_for(s_settings.mods, path));
}

void mods_list(void *loose, const char *point, const std::string &prefix, const std::string &folder, const std::string &relative, int deep)
{
        mods_each(folder.c_str(), [&](const FindData &found) {
                std::string_view name(found.name);
                std::string inside = relative.empty() ? std::string(name) : relative + "/" + std::string(name);
                if (found.attributes & FILE_ATTRIBUTE_DIRECTORY) {
                        if (deep == 0 && mods_lower(name) == "packs") {
                                return true;
                        }
                        if (deep == 0 && prefix.empty() && mods_mod_folder(name)) {
                                return true;
                        }
                        if (deep < 16) {
                                mods_list(loose, point, prefix, mods_join(folder, name), inside, deep + 1);
                        }
                        return true;
                }
                size_t dot = name.rfind('.');
                if (dot == std::string_view::npos || mods_is_archive(name) || mods_type_of(found.name + dot + 1) >= 0xFF) {
                        return true;
                }
                std::string path = std::string(point) + prefix + inside;
                if (s_stream_files.size() >= 0xF000) {
                        mods_log(false, "more than 61440 loose streamed files; %s and the rest are not used", path.c_str());
                        mods_count(COUNT_SKIPPED, path);
                        return false;
                }
                u16 entry = mods_call<u16>(loose, 85, path.c_str());
                if (entry == 0xFFFF) {
                        mods_log(false, "the game could not take the loose streamed file %s", path.c_str());
                        mods_count(COUNT_BROKEN, path);
                        return true;
                }
                StreamFile &file = s_stream_files.emplace_back(StreamFile{ path, mods_scope_of(inside), prefix, entry, mods_resource_version(loose, entry), mods_call<u32>(loose, 88, (u32)entry), mods_call<u64>(loose, 87, (u32)entry), mods_call<u32>(loose, 86, (u32)entry) });
                const StreamFile *twin = nullptr;
                for (auto [at, end] = s_stream_by_name.equal_range({ file.type, file.hash64 }); at != end && !twin; ++at) {
                        if (at->second->scope == file.scope) {
                                twin = at->second;
                        }
                }
                if (twin) {
                        if (twin->layer == prefix) {
                                mods_log(false, "%s has the same name, type and place as %s, and is not used", path.c_str(), twin->path.c_str());
                                mods_count(COUNT_SKIPPED, path);
                        } else {
                                mods_log(false, "%s is not used: %s has the same name, type and place, and comes first in the load order", path.c_str(), twin->path.c_str());
                                mods_count(COUNT_CONFLICT, path);
                        }
                        s_stream_files.pop_back();
                        return true;
                }
                s_stream_by_name.emplace(std::pair{ file.type, file.hash64 }, &file);
                s_stream_by_short_name.emplace(std::pair{ file.type, file.hash32 }, &file);
                mods_count(COUNT_LOOSE, path);
                if (!file.scope.empty()) {
                        mods_log(true, "%s replaces files only in the archive %s", path.c_str(), file.scope.c_str());
                }
                return true;
        });
}

void mods_ensure_listed(void)
{
        if (s_stream_listed.load(std::memory_order_acquire)) {
                return;
        }
        const char *point = mods_point();
        std::lock_guard<std::mutex> lock(s_stream_mu);
        void *loose = *(void **)mods_rip(s_loose_register.at + 50);
        if (!loose || s_stream_listed.load(std::memory_order_relaxed)) {
                return;
        }
        for (const ModsLayer &layer : mods_layers()) {
                if (point) {
                        mods_list(loose, point, mods_prefix(layer), layer.root, "", 0);
                }
        }
        mods_log(false, "loose streamed files in the mods folder: %u", (unsigned)s_stream_files.size());
        s_stream_listed.store(true, std::memory_order_release);
}

StreamFile *mods_pick(u32 type, u64 hash64, u32 hash32, void *archive)
{
        StreamFile *everywhere = nullptr;
        StreamFile *here = nullptr;
        std::optional<std::string> scope;
        auto consider = [&](StreamFile *file) {
                if (file->scope.empty()) {
                        everywhere = everywhere ? everywhere : file;
                        return;
                }
                if (!scope) {
                        scope = mods_is_packfile(archive) ? mods_archive_scope((const Packfile *)archive, 0) : std::string();
                }
                if (file->scope == *scope) {
                        here = here ? here : file;
                }
        };
        for (auto [at, end] = s_stream_by_name.equal_range({ type, hash64 }); at != end; ++at) {
                consider(at->second);
        }
        if (!here && !everywhere) {
                for (auto [at, end] = s_stream_by_short_name.equal_range({ type, hash32 }); at != end; ++at) {
                        consider(at->second);
                }
        }
        return here ? here : everywhere;
}

u32 *mods_register(u32 *index, u32 handle)
{
        if (!(handle >> 16)) {
                return s_register_next(index, handle);
        }
        mods_ensure_listed();
        void *archive = s_stream_files.empty() ? nullptr : mods_collection_of(handle);
        if (!archive) {
                return s_register_next(index, handle);
        }
        u32 type = mods_call<u32>(archive, 88, handle);
        u32 use = handle;
        {
                std::lock_guard<std::mutex> lock(s_stream_mu);
                StreamFile *file = mods_pick(type, mods_call<u64>(archive, 87, handle), mods_call<u32>(archive, 86, handle), archive);
                if (file && file->added != 0xFFFFFFFu) {
                        mods_log(false, "%s was added as a new asset before the game registered its own file of that name, so the game uses it", file->path.c_str());
                        *index = file->added;
                        return index;
                }
                u32 version = file ? mods_resource_version(archive, handle) : 0;
                if (file && file->version != version) {
                        mods_log(false, "%s is not used: it is not the same kind and version of file as the game own (%x against %x)", file->path.c_str(), file->version, version);
                        mods_count(COUNT_SKIPPED, file->path);
                } else if (file) {
                        file->used = true;
                        use = file->handle;
                        mods_found("stream", file->path.c_str());
                        mods_uncount(COUNT_SKIPPED, file->path);
                        mods_count(COUNT_REPLACED, file->path);
                }
        }
        return s_register_next(index, use);
}

bool mods_module_has(void *module, u32 hash32, u64 hash64)
{
        struct Key {
                u32 kind;
                u32 pad;
                u64 hash;
        };
        bool wide = mods_call<bool>(module, 25);
        Key key{ 3u + (u32)wide, 0, wide ? hash64 : hash32 };
        u32 slot = 0x3FFFFFu;
        mods_call<void>(module, 2, &slot, &key);
        return (~slot & 0x3FFFFFu) != 0;
}

void mods_stream_files(void)
{
        s_stream_files_next();
        mods_ensure_listed();
        u32 map_types[] = { mods_type_of("zbn"), mods_type_of("zmap") };
        std::vector<StreamFile *> fresh;
        {
                std::lock_guard<std::mutex> lock(s_stream_mu);
                for (StreamFile &file : s_stream_files) {
                        if (file.used || file.added != 0xFFFFFFFu) {
                                continue;
                        }
                        void *module = ((void *(*)(u32))s_stream_module.at)(file.type);
                        if (!module) {
                                continue;
                        }
                        if (mods_module_has(module, file.hash32, file.hash64)) {
                                if (!file.scope.empty()) {
                                        mods_log(false, "%s is not used: the game has a file of that name, but not in %s, the archive its folder names", file.path.c_str(), file.scope.c_str());
                                        mods_count(COUNT_SKIPPED, file.path);
                                }
                                continue;
                        }
                        if (std::find(std::begin(map_types), std::end(map_types), file.type) != std::end(map_types)) {
                                mods_log(false, "%s is not added as a new asset: a loose map file only replaces the game own of that name; a new map comes in an archive (.rpf) that a pack lists", file.path.c_str());
                                mods_count(COUNT_SKIPPED, file.path);
                                continue;
                        }
                        fresh.push_back(&file);
                }
        }
        for (StreamFile *file : fresh) {
                u32 index = 0xFFFFFFFu;
                s_register_next(&index, file->handle);
                if (index == 0xFFFFFFFu) {
                        mods_log(false, "the game refused %s as a new asset (its module rejects this kind or version of file)", file->path.c_str());
                        mods_count(COUNT_BROKEN, file->path);
                        continue;
                }
                {
                        std::lock_guard<std::mutex> lock(s_stream_mu);
                        file->added = index;
                }
                mods_log(false, "added %s as a new asset", file->path.c_str());
                mods_count(COUNT_ADDED, file->path);
        }
}

std::vector<std::string> mods_names(const char *list)
{
        std::vector<std::string> out;
        char name[128];
        while (ini_next(&list, name, sizeof name)) {
                out.emplace_back(name);
        }
        return out;
}

}


namespace {

struct LoadedDll {
        ULONG flags;
        const void *full_name;
        const void *base_name;
        void *base;
        ULONG size;
};

std::mutex s_start_mu;
bool s_started;
void *s_watch_cookie;

bool mods_start(uintptr_t base, bool settled, bool wait)
{
        std::unique_lock<std::mutex> lock(s_start_mu, std::defer_lock);
        if (wait) {
                lock.lock();
        } else if (!lock.try_lock()) {
                return false;
        }
        if (s_started) {
                return true;
        }
        if (!base) {
                return false;
        }
        s_base = base;
        ModsSignature *required[] = { &s_game_device, &s_local_device, &s_archive_header, &s_archive_open };
        for (ModsSignature *signature : required) {
                if (mods_matches(signature)) {
                        continue;
                }
                if (!settled) {
                        return false;
                }
                s_started = true;
                mods_log(false, "the game %s isn't the code build 930.048.020 has, so mods are not loaded", signature->name);
                return true;
        }
        s_started = true;
        s_stubs = (u8 *)client_page_near((const u8 *)base);
        if (!s_stubs) {
                mods_log(false, "no memory near the game code was free, so mods are not loaded");
                return true;
        }
        s_keys.iv = (const u8 *)(base + 0x62FD470);
        s_keys.blob_table = (const u8 *)(base + 0x66E5900);
        for (int direction = 0; direction < 2; direction++) {
                s_keys.initial[direction] = (const u8 *)(base + 0x6036F30 + (uintptr_t)direction * 0xA000);
                s_keys.tables[direction] = (const u32 (*)[256])(base + 0x6037F30 + (uintptr_t)direction * 0xA000);
        }
        const u8 *outer = mods_blob(s_keys, 0x10000001u);
        if (!outer || mods_read<u32>(outer, 0) != 0x4E3B9B8Eu) {
                mods_log(false, "the game archive keys were not found, so mods are not loaded");
                return true;
        }
        uintptr_t vtable = mods_rip(s_game_device.at + 7);
        s_open_bulk_next = mods_swap(vtable + 5 * 8, &mods_open_bulk);
        s_file_time_next = mods_swap(vtable + 33 * 8, &mods_file_time);
        s_file_size_next = mods_swap(vtable + 31 * 8, &mods_file_size);
        s_file_attributes_next = mods_swap(vtable + 45 * 8, &mods_file_attributes);
        s_read_header_next = mods_hook(s_archive_header.at, 14, &mods_read_header);
        s_archive_open_next = mods_hook(s_archive_open.at, 17, &mods_archive_open);
        std::string extras;
        std::string skipped;
        auto optional = [&](const char *name, bool wanted, std::initializer_list<ModsSignature *> needed, auto install) {
                if (!wanted) {
                        return;
                }
                for (ModsSignature *signature : needed) {
                        if (!signature->at && !mods_matches(signature)) {
                                skipped += std::string(" (") + name + " not found in this build)";
                                return;
                        }
                }
                install();
                extras += std::string(", ") + name + " on";
        };
        optional("edited archives", true, { &s_archive_check, &s_inner_check }, [] {
                s_signature_next = mods_redirect(s_archive_check.at + 28, &mods_signature);
                s_archive_finish_next = mods_hook(s_inner_check.at, 17, &mods_archive_finish);
        });
        optional("mods folder devices", s_settings.devices, { &s_mount_point, &s_device_mount, &s_device_unmount, &s_device_path, &s_device_for, &s_relative_device }, [] {
                s_mount_point_next = mods_hook(s_mount_point.at, 16, &mods_mount_point);
        });
        optional("mod packs", s_settings.packs, { &s_runtime_mount, &s_pack_lookup, &s_content_action, &s_pack_activation, &s_map_changes, &s_device_mount, &s_device_path, &s_device_for, &s_relative_device }, [] {
                s_runtime_mount_next = mods_hook(s_runtime_mount.at, 16, &mods_runtime_mount);
                s_content_action_next = mods_hook(s_content_action.at, 19, &mods_content_action);
        });
        optional("loose streamed files", s_settings.streams, { &s_stream_register, &s_loose_register, &s_file_type, &s_stream_module, &s_streaming_files, &s_device_mount, &s_device_path, &s_device_for, &s_relative_device }, [] {
                s_register_next = mods_hook(s_stream_register.at, 16, &mods_register);
                s_stream_files_next = mods_hook(s_streaming_files.at, 19, &mods_stream_files);
        });
        mods_log(false, "ready, the game reads %s first%s%s", s_settings.mods.c_str(), extras.c_str(), skipped.c_str());
        return true;
}

void NTAPI mods_loaded(ULONG reason, const void *data, void *context)
{
        (void)context;
        if (reason == 1) {
                mods_start((uintptr_t)((const LoadedDll *)data)->base, false, false);
        }
}

DWORD WINAPI mods_watch(void *unused)
{
        (void)unused;
        u64 began = GetTickCount64();
        u64 seen = 0;
        for (u64 now = began; now - began < 600000; now = GetTickCount64()) {
                uintptr_t base = client_find_game();
                if (base && !seen) {
                        seen = now;
                }
                if (mods_start(base, base && now - seen >= 5000, true)) {
                        ((LONG (NTAPI *)(void *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrUnregisterDllNotification"))(s_watch_cookie);
                        return 0;
                }
                Sleep(5);
        }
        mods_log(false, "the game never appeared, so mods are not loaded");
        return 0;
}

}

extern "C" void mods_begin(void)
{
        wchar_t path[520];
        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\mods", client_folder);
        DWORD attributes = GetFileAttributesW(path);
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
                return;
        }
        char folder[2080];
        WideCharToMultiByte(CP_UTF8, 0, path, -1, folder, sizeof folder, NULL, NULL);
        s_settings.mods = folder;
        std::replace(s_settings.mods.begin(), s_settings.mods.end(), '\\', '/');
        s_settings.merged = s_settings.mods.substr(0, s_settings.mods.size() - 4) + "merged";
        std::error_code error;
        std::filesystem::remove_all(std::filesystem::path(std::u8string((const char8_t *)s_settings.merged.data(), s_settings.merged.size())), error);
        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\mods\\mods.ini", client_folder);
        char *text = NULL;
        size_t size = 0;
        if (client_read_file(path, 1u << 20, &text, &size)) {
                char value[4096];
                if (ini_find(text, "mods", "verbose", value, sizeof value)) {
                        s_settings.verbose = atoi(value) != 0;
                }
                if (ini_find(text, "mods", "devices", value, sizeof value)) {
                        s_settings.devices = atoi(value) != 0;
                }
                if (ini_find(text, "mods", "streams", value, sizeof value)) {
                        s_settings.streams = atoi(value) != 0;
                }
                if (ini_find(text, "mods", "packs", value, sizeof value)) {
                        s_settings.packs = atoi(value) != 0;
                }
                if (ini_find(text, "mods", "order", value, sizeof value)) {
                        s_settings.order = mods_names(value);
                }
                if (ini_find(text, "mods", "disable", value, sizeof value)) {
                        s_settings.disable = mods_names(value);
                }
                free(text);
        }
        if (mods_start(client_find_game(), false, true)) {
                return;
        }
        ((LONG (NTAPI *)(ULONG, void *, void *, void **))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"))(0, (void *)&mods_loaded, NULL, &s_watch_cookie);
        HANDLE thread = CreateThread(NULL, 0, mods_watch, NULL, 0, NULL);
        if (thread) {
                CloseHandle(thread);
        }
}
