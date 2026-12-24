#pragma once

#include "IScriptCore.h"

#ifdef __cplusplus
extern "C" {
#endif

static constexpr uint32_t SCRIPT_PLUGIN_VERSION = 1;

typedef struct IScriptHost
{
        uint32_t version;
        const char * folder;
        bool (*ResourceDescribe)(ScriptResource * resource, ScriptResourceInfo * info);
        void (*Trace)(ScriptResource * resource, ScriptLevel level, const char * text, size_t size);
        void (*ResourceCondemn)(ScriptResource * resource, const char * why);
        void (*ResourceStopLater)(ScriptResource * resource);
        void (*ResourceRestartLater)(ScriptResource * resource);
        int64_t (*ResourceQuotaLeft)(ScriptResource * resource);
        bool (*OpenFile)(ScriptResource * resource, const char * path, ScriptSink sink, void * context);
        bool (*EventSend)(ScriptTarget target, int player, const char * name, size_t nameSize, const char * payload, size_t payloadSize, bool raw, char * why, size_t whySize);
        bool (*EventSendTo)(const char * resource, size_t resourceSize, const char * name, size_t nameSize, const char * payload, size_t payloadSize, bool raw, char * why, size_t whySize);
        bool (*EventEngine)(const char * name, size_t nameSize);
        bool (*EventQueueFull)(void);
        bool (*EventCancel)(void);
        const char * (*ExportCaller)(size_t * size);
        int64_t (*ExportNestedNs)(void);
        bool (*FunctionReference)(const char * resource, size_t resourceSize, const char * name, size_t nameSize, const char * payload, size_t payloadSize, uint32_t * count, ScriptSink sink, void * context);
        bool (*ServiceCall)(const char * name, size_t nameSize, const char * payload, size_t payloadSize, ScriptSink sink, void * context);
        bool (*NativeCall)(const char * space, size_t spaceSize, const char * name, size_t nameSize, const char * payload, size_t payloadSize, ScriptSink sink, void * context, char * why, size_t whySize);
        uint64_t (*Now)(void);
        void (*RefToken)(char token[17]);
        void (*EngineLog)(const char * channel, ScriptLevel level, const char * text, size_t size);
} IScriptHost;

typedef const IScriptRuntime * (*ScriptPluginStartFunction)(const IScriptHost * host);

#ifdef __cplusplus
}
#endif
