#include "core.h"
#include <string.h>
#include <windows.h>

#define WINMM_EXPORTS(X) X(winmm, CloseDriver) X(winmm, DefDriverProc) X(winmm, DriverCallback) X(winmm, DrvGetModuleHandle) X(winmm, GetDriverModuleHandle) X(winmm, OpenDriver) X(winmm, PlaySound) X(winmm, PlaySoundA) X(winmm, PlaySoundW) X(winmm, SendDriverMessage) X(winmm, WOWAppExit) X(winmm, auxGetDevCapsA) X(winmm, auxGetDevCapsW) X(winmm, auxGetNumDevs) X(winmm, auxGetVolume) X(winmm, auxOutMessage) X(winmm, auxSetVolume) X(winmm, joyConfigChanged) X(winmm, joyGetDevCapsA) X(winmm, joyGetDevCapsW) X(winmm, joyGetNumDevs) X(winmm, joyGetPos) X(winmm, joyGetPosEx) X(winmm, joyGetThreshold) X(winmm, joyReleaseCapture) X(winmm, joySetCapture) X(winmm, joySetThreshold) X(winmm, mciDriverNotify) X(winmm, mciDriverYield) X(winmm, mciExecute) X(winmm, mciFreeCommandResource) X(winmm, mciGetCreatorTask) X(winmm, mciGetDeviceIDA) X(winmm, mciGetDeviceIDFromElementIDA) X(winmm, mciGetDeviceIDFromElementIDW) X(winmm, mciGetDeviceIDW) X(winmm, mciGetDriverData) X(winmm, mciGetErrorStringA) X(winmm, mciGetErrorStringW) X(winmm, mciGetYieldProc) X(winmm, mciLoadCommandResource) X(winmm, mciSendCommandA) X(winmm, mciSendCommandW) X(winmm, mciSendStringA) X(winmm, mciSendStringW) X(winmm, mciSetDriverData) X(winmm, mciSetYieldProc) X(winmm, midiConnect) X(winmm, midiDisconnect) X(winmm, midiInAddBuffer) X(winmm, midiInClose) X(winmm, midiInGetDevCapsA) X(winmm, midiInGetDevCapsW) X(winmm, midiInGetErrorTextA) X(winmm, midiInGetErrorTextW) X(winmm, midiInGetID) X(winmm, midiInGetNumDevs) X(winmm, midiInMessage) X(winmm, midiInOpen) X(winmm, midiInPrepareHeader) X(winmm, midiInReset) X(winmm, midiInStart) X(winmm, midiInStop) X(winmm, midiInUnprepareHeader) X(winmm, midiOutCacheDrumPatches) X(winmm, midiOutCachePatches) X(winmm, midiOutClose) X(winmm, midiOutGetDevCapsA) X(winmm, midiOutGetDevCapsW) X(winmm, midiOutGetErrorTextA) X(winmm, midiOutGetErrorTextW) X(winmm, midiOutGetID) X(winmm, midiOutGetNumDevs) X(winmm, midiOutGetVolume) X(winmm, midiOutLongMsg) X(winmm, midiOutMessage) X(winmm, midiOutOpen) X(winmm, midiOutPrepareHeader) X(winmm, midiOutReset) X(winmm, midiOutSetVolume) X(winmm, midiOutShortMsg) X(winmm, midiOutUnprepareHeader) X(winmm, midiStreamClose) X(winmm, midiStreamOpen) X(winmm, midiStreamOut) X(winmm, midiStreamPause) X(winmm, midiStreamPosition) X(winmm, midiStreamProperty) X(winmm, midiStreamRestart) X(winmm, midiStreamStop) X(winmm, mixerClose) X(winmm, mixerGetControlDetailsA) X(winmm, mixerGetControlDetailsW) X(winmm, mixerGetDevCapsA) X(winmm, mixerGetDevCapsW) X(winmm, mixerGetID) X(winmm, mixerGetLineControlsA) X(winmm, mixerGetLineControlsW) X(winmm, mixerGetLineInfoA) X(winmm, mixerGetLineInfoW) X(winmm, mixerGetNumDevs) X(winmm, mixerMessage) X(winmm, mixerOpen) X(winmm, mixerSetControlDetails) X(winmm, mmDrvInstall) X(winmm, mmGetCurrentTask) X(winmm, mmTaskBlock) X(winmm, mmTaskCreate) X(winmm, mmTaskSignal) X(winmm, mmTaskYield) X(winmm, mmioAdvance) X(winmm, mmioAscend) X(winmm, mmioClose) X(winmm, mmioCreateChunk) X(winmm, mmioDescend) X(winmm, mmioFlush) X(winmm, mmioGetInfo) X(winmm, mmioInstallIOProcA) X(winmm, mmioInstallIOProcW) X(winmm, mmioOpenA) X(winmm, mmioOpenW) X(winmm, mmioRead) X(winmm, mmioRenameA) X(winmm, mmioRenameW) X(winmm, mmioSeek) X(winmm, mmioSendMessage) X(winmm, mmioSetBuffer) X(winmm, mmioSetInfo) X(winmm, mmioStringToFOURCCA) X(winmm, mmioStringToFOURCCW) X(winmm, mmioWrite) X(winmm, mmsystemGetVersion) X(winmm, sndPlaySoundA) X(winmm, sndPlaySoundW) X(winmm, timeBeginPeriod) X(winmm, timeEndPeriod) X(winmm, timeGetDevCaps) X(winmm, timeGetSystemTime) X(winmm, timeGetTime) X(winmm, timeKillEvent) X(winmm, timeSetEvent) X(winmm, waveInAddBuffer) X(winmm, waveInClose) X(winmm, waveInGetDevCapsA) X(winmm, waveInGetDevCapsW) X(winmm, waveInGetErrorTextA) X(winmm, waveInGetErrorTextW) X(winmm, waveInGetID) X(winmm, waveInGetNumDevs) X(winmm, waveInGetPosition) X(winmm, waveInMessage) X(winmm, waveInOpen) X(winmm, waveInPrepareHeader) X(winmm, waveInReset) X(winmm, waveInStart) X(winmm, waveInStop) X(winmm, waveInUnprepareHeader) X(winmm, waveOutBreakLoop) X(winmm, waveOutClose) X(winmm, waveOutGetDevCapsA) X(winmm, waveOutGetDevCapsW) X(winmm, waveOutGetErrorTextA) X(winmm, waveOutGetErrorTextW) X(winmm, waveOutGetID) X(winmm, waveOutGetNumDevs) X(winmm, waveOutGetPitch) X(winmm, waveOutGetPlaybackRate) X(winmm, waveOutGetPosition) X(winmm, waveOutGetVolume) X(winmm, waveOutMessage) X(winmm, waveOutOpen) X(winmm, waveOutPause) X(winmm, waveOutPrepareHeader) X(winmm, waveOutReset) X(winmm, waveOutRestart) X(winmm, waveOutSetPitch) X(winmm, waveOutSetPlaybackRate) X(winmm, waveOutSetVolume) X(winmm, waveOutUnprepareHeader) X(winmm, waveOutWrite)
#define VERSION_EXPORTS(X) X(version, GetFileVersionInfoA) X(version, GetFileVersionInfoByHandle) X(version, GetFileVersionInfoExA) X(version, GetFileVersionInfoExW) X(version, GetFileVersionInfoSizeA) X(version, GetFileVersionInfoSizeExA) X(version, GetFileVersionInfoSizeExW) X(version, GetFileVersionInfoSizeW) X(version, GetFileVersionInfoW) X(version, VerFindFileA) X(version, VerFindFileW) X(version, VerInstallFileA) X(version, VerInstallFileW) X(version, VerLanguageNameA) X(version, VerLanguageNameW) X(version, VerQueryValueA) X(version, VerQueryValueW)
#define DINPUT8_EXPORTS(X) X(dinput8, DirectInput8Create) X(dinput8, DllCanUnloadNow) X(dinput8, DllGetClassObject) X(dinput8, DllRegisterServer) X(dinput8, DllUnregisterServer) X(dinput8, GetdfDIJoystick)
#define XINPUT1_4_EXPORTS(X) X(xinput1_4, XInputGetState) X(xinput1_4, XInputSetState) X(xinput1_4, XInputGetCapabilities) X(xinput1_4, XInputEnable) X(xinput1_4, XInputGetBatteryInformation) X(xinput1_4, XInputGetKeystroke) X(xinput1_4, XInputGetAudioDeviceIds)
#define XINPUT1_4_ORDINALS(X) X(xinput1_4, 100) X(xinput1_4, 101) X(xinput1_4, 102) X(xinput1_4, 103) X(xinput1_4, 104) X(xinput1_4, 108) X(xinput1_4, 109)
#define PROXY_EXPORTS(X) WINMM_EXPORTS(X) VERSION_EXPORTS(X) DINPUT8_EXPORTS(X) XINPUT1_4_EXPORTS(X)
#define PROXY_STUB(group, name) ".globl " #name "\n" #name ":\n\tjmp *scripthook_" #group "_" #name "(%rip)\n"
#define PROXY_SLOT(group, name) ".globl scripthook_" #group "_" #name "\nscripthook_" #group "_" #name ":\n\t.quad 0\n"
#define PROXY_EXPORT(group, name) " -export:" #name
#define PROXY_DECLARE(group, name) extern void *scripthook_##group##_##name;
#define PROXY_FORWARD(group, name) { #name, &scripthook_##group##_##name },
#define PROXY_ORDINAL_STUB(group, ordinal) ".globl " #group "_" #ordinal "\n" #group "_" #ordinal ":\n\tjmp *scripthook_" #group "_" #ordinal "(%rip)\n"
#define PROXY_ORDINAL_SLOT(group, ordinal) ".globl scripthook_" #group "_" #ordinal "\nscripthook_" #group "_" #ordinal ":\n\t.quad 0\n"
#define PROXY_ORDINAL_EXPORT(group, ordinal) " -export:" #group "_" #ordinal ",@" #ordinal ",NONAME"
#define PROXY_ORDINAL_DECLARE(group, ordinal) extern void *scripthook_##group##_##ordinal;
#define PROXY_ORDINAL_FORWARD(group, ordinal) { (const char *)(uintptr_t)ordinal, &scripthook_##group##_##ordinal },

__asm__(".text\n" PROXY_EXPORTS(PROXY_STUB) XINPUT1_4_ORDINALS(PROXY_ORDINAL_STUB) ".data\n.balign 8\n" PROXY_EXPORTS(PROXY_SLOT) XINPUT1_4_ORDINALS(PROXY_ORDINAL_SLOT) ".section .drectve\n.ascii \"" PROXY_EXPORTS(PROXY_EXPORT) XINPUT1_4_ORDINALS(PROXY_ORDINAL_EXPORT) "\"\n.text\n");

PROXY_EXPORTS(PROXY_DECLARE)
XINPUT1_4_ORDINALS(PROXY_ORDINAL_DECLARE)

typedef struct ProxyForward {
        const char *name;
        void **slot;
} ProxyForward;

typedef struct Proxy {
        const wchar_t *name;
        const ProxyForward *exports;
        size_t count;
} Proxy;

static const ProxyForward PROXY_WINMM[] = { WINMM_EXPORTS(PROXY_FORWARD) };
static const ProxyForward PROXY_VERSION[] = { VERSION_EXPORTS(PROXY_FORWARD) };
static const ProxyForward PROXY_DINPUT8[] = { DINPUT8_EXPORTS(PROXY_FORWARD) };
static const ProxyForward PROXY_XINPUT1_4[] = { XINPUT1_4_EXPORTS(PROXY_FORWARD) XINPUT1_4_ORDINALS(PROXY_ORDINAL_FORWARD) };
static const Proxy PROXIES[] = { { L"winmm.dll", PROXY_WINMM, sizeof PROXY_WINMM / sizeof PROXY_WINMM[0] }, { L"version.dll", PROXY_VERSION, sizeof PROXY_VERSION / sizeof PROXY_VERSION[0] }, { L"dinput8.dll", PROXY_DINPUT8, sizeof PROXY_DINPUT8 / sizeof PROXY_DINPUT8[0] }, { L"xinput1_4.dll", PROXY_XINPUT1_4, sizeof PROXY_XINPUT1_4 / sizeof PROXY_XINPUT1_4[0] } };

const wchar_t *proxy_attach(const wchar_t *module)
{
        const wchar_t *file = wcsrchr(module, L'\\');
        file = file ? file + 1 : module;
        for (size_t i = 0; i < sizeof PROXIES / sizeof PROXIES[0]; i++) {
                if (_wcsicmp(file, PROXIES[i].name) != 0) {
                        continue;
                }
                wchar_t system[520];
                wchar_t path[520];
                UINT length = GetSystemDirectoryW(system, sizeof system / sizeof *system);
                _snwprintf(path, sizeof path / sizeof *path, L"%ls\\%ls", length ? system : L"C:\\Windows\\System32", PROXIES[i].name);
                HMODULE real = LoadLibraryW(path);
                bool complete = real != NULL;
                for (size_t k = 0; complete && k < PROXIES[i].count; k++) {
                        *PROXIES[i].exports[k].slot = (void *)GetProcAddress(real, PROXIES[i].exports[k].name);
                        complete = *PROXIES[i].exports[k].slot != NULL;
                }
                return complete ? PROXIES[i].name : NULL;
        }
        return L"";
}
