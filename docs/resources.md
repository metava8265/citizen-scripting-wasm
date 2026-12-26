# Resources

Resources are written in C, C++, C# or Blood and compiled to WebAssembly *(`.wasm`)*.

They go in `resources/`.

See [ext/examples/resources](../ext/examples/resources) for one example per language.

### How resources run

1. On the first frame, every resource loads in load order and its start runs.
2. Every frame, every resource ticks.
3. Natives run on a game script thread of their own.

### Resource folder

```
resources/
  example/
    resource.ini
    main.wasm
```

`resource.ini` names the module to load:

```ini
[resource]
entry = main.wasm
```

A resource may use 64 MB of memory. Ask for more with `memory`, in MB, up to 4096:

```ini
[resource]
entry = main.wasm
memory = 256
```

Other keys are metadata, such as `version` or `author`.

An empty resource name reads the metadata of the resource asking.

### Building

```powershell
./tools/build.ps1 resources/example/main.cpp
```

This compiles one `.c`, `.cpp`, `.blood` or `.cs` file into a `.wasm` next to it.

On first use it downloads [wasi-sdk](https://github.com/WebAssembly/wasi-sdk) and [Blood](https://github.com/anomalyco/blood) into `build/`.

A `.cs` file also downloads the [.NET SDK](https://dotnet.microsoft.com/) and the wasi-sdk version .NET needs.

To use your own, set `WASI_SDK_PATH` or `BLOOD_PATH`.

### C++

```cpp
#include <scripthook.h>

Resource
{
        engine::log("example started");
        engine::setInterval(5000, [] {
                Vector3 at = ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), 1);
                engine::log("the player is at", at.x, at.y, at.z);
        });
}
```

`<scripthook.h>` brings in the SDK and every native.

The `Resource` block runs once when the resource starts.

| Function | Does |
| --- | --- |
| `engine::log(...)` | Write to the log |
| `engine::warn(...)` | Write a warning |
| `engine::error(...)` | Write an error |
| `engine::notify(text)` | Show a banner |
| `engine::joaat(text)` | The hash of a name, such as a model |
| `engine::getGlobal<T>(script, offset)` | Read a script global, empty if it cannot be read |
| `engine::setGlobal(script, offset, value)` | Write a script global |
| `engine::nowMs()` | A clock in milliseconds |
| `engine::setTimeout(ms, fn)` | Run `fn` once after `ms` |
| `engine::setInterval(ms, fn)` | Run `fn` every `ms` |
| `engine::clearTimer(id)` | Stop a timer |
| `engine::onTick(fn)` | Run `fn` every frame |
| `engine::offTick(id)` | Stop a tick handler |
| `engine::onStop(fn)` | Run `fn` when the resource stops |
| `engine::onKeyDown(fn)` | Run `fn` with the key code when a key goes down |
| `engine::onKeyUp(fn)` | Run `fn` with the key code when a key goes up |
| `engine::isKeyDown(vk)` | Whether a key is held |
| `engine::isKeyJustPressed(vk)` | Whether a key went down this frame |
| `engine::on(name, fn)` | Listen to an event |
| `engine::once(name, fn)` | Listen to the next event only |
| `engine::emit(name, args...)` | Send an event to every resource |
| `engine::emitTo(resource, name, args...)` | Send an event to one resource |
| `engine::addExport(name, fn)` | Let other resources call `fn` |
| `engine::callExport(resource, name, args...)` | Call an export, returns a `Result` |
| `engine::getCurrentResourceName()` | The folder name of this resource |
| `engine::getResourceMetadata(resource, key)` | A `resource.ini` value, empty if missing |
| `engine::getInvokingResource()` | The resource that sent the event |

`on` and `once` return a function that stops listening.

`Result` has `ok`, `value`, and an `error` when `ok` is false.

Handler arguments are converted to the types the handler takes:

```cpp
engine::on("greet", [](std::string who) {
        engine::log("greeted by", who);
});
```

An exception that leaves a handler is logged.

### Blood

```blood
namespace resource

pub struct State { every: u64 }

pub fn start() -> State needs { engine.Host } {
        engine.log("example started")
        State { every: engine.set_interval(5000) }
}

pub fn event(mut s: State, e: engine.Event) needs { engine.Host } {
        match e {
                .Timer { id } => {
                        if id == s.every {
                                let ped = player.player_ped_id()
                                engine.log("the player exists: ${ped.exists()}")
                        }
                }
                _ => {}
        }
}
```

`start` returns the state. `event` gets every event with that state.

Natives are lower case, such as `player.player_ped_id()`.

| Event | When |
| --- | --- |
| `.Tick` | Every frame *(`now`)* |
| `.Timer` | A timer fired *(`id`)* |
| `.Local` | An event arrived *(`name`, `args`)* |
| `.Export` | An export was called *(`name`, `args`, `caller`)* |
| `.KeyDown` | A key went down *(`key`)* |
| `.KeyUp` | A key went up *(`key`)* |
| `.Stop` | The resource is stopping |

Answer an `.Export` event with `engine.answer(value)`.

| Function | Does |
| --- | --- |
| `engine.log(text)` | Write to the log |
| `engine.warn(text)` | Write a warning |
| `engine.error(text)` | Write an error |
| `engine.notify(text)` | Show a banner |
| `engine.joaat(text)` | The hash of a name, such as a model |
| `engine.get_global_int(script, offset)` | Read a script global int |
| `engine.get_global_float(script, offset)` | Read a script global float |
| `engine.set_global_int(script, offset, value)` | Write a script global int |
| `engine.set_global_float(script, offset, value)` | Write a script global float |
| `engine.now_ms()` | A clock in milliseconds |
| `engine.set_timeout(ms)` | A `.Timer` event once after `ms` |
| `engine.set_interval(ms)` | A `.Timer` event every `ms` |
| `engine.clear_timer(id)` | Stop a timer |
| `engine.on(name)` | Listen to an event |
| `engine.once(name)` | Listen to the next event only |
| `engine.off(id)` | Stop listening |
| `engine.is_key_down(key)` | Whether a key is held |
| `engine.is_key_just_pressed(key)` | Whether a key went down this frame |
| `engine.emit(name, args)` | Send an event to every resource |
| `engine.emit_to(resource, name, args)` | Send an event to one resource |
| `engine.add_export(name)` | Let other resources call `name` |
| `engine.call_export(resource, name, args)` | Call an export, returns an `Answer` |
| `engine.get_current_resource_name()` | The folder name of this resource |
| `engine.get_resource_metadata(resource, key)` | A `resource.ini` value, `.None` if missing |
| `engine.get_invoking_resource()` | The resource that sent the event |

`Answer` has `ok`, `value`, and a `code` and `message` when `ok` is false.

Values are `engine.Value`: text, numbers, booleans, arrays, maps, `Vector3` and `Entity`.

### C#

```csharp
public static class Resource {
        public static void Start()
        {
                Engine.Log("example started");
                Engine.SetInterval(5000, () => {
                        Vector3 at = ENTITY.GET_ENTITY_COORDS(PLAYER.PLAYER_PED_ID(), 1);
                        Engine.Log("the player is at", at);
                });
        }
}
```

The SDK and every native are built in. `Resource.Start` runs once when the resource starts.

The functions are the C++ ones in PascalCase, such as `Engine.SetInterval`.

Handler arguments are converted to the types the handler takes:

```csharp
Engine.On("greet", (string who) => Engine.Log("greeted by", who));
Engine.AddExport("hello", (string who) => "hello " + who);
```

`CallExport` returns a `Result` with `Ok`, `Value` and `Error`.

`GetResourceMetadata` and `GetGlobal<T>` return `null` when nothing is there.

An exception that leaves a handler is logged.

### C

A C resource uses the host imports directly:

```c
#include <stdint.h>
#include <string.h>

__attribute__((import_module("engine"), import_name("log"))) void engine_log(int32_t level, const char *text, uint32_t size);

__attribute__((export_name("__engine_start"))) void engine_start(void)
{
        const char *text = "example started";
        engine_log(0, text, (uint32_t)strlen(text));
}

__attribute__((export_name("__engine_tick"))) void engine_tick(int64_t now) { }
```

See [hooktest](../ext/examples/resources/hooktest/main.c) for natives from C.

### Keys

Keys use Windows virtual-key codes, such as `0x74` for F5.

Keys read as up while the F7 console has focus, or the game window is not in front.

### Script globals

Each game script has its own globals, at byte offsets in its data, such as offset `0` of `"shared"`.

A read or write is refused when the script is not loaded, or the offset is past its data.

### Events and exports

Events and exports work across languages.

- An event arrives on the next frame.
- An export call runs at once and returns its answer.
- A resource cannot call its own exports.
- Export calls nest at most 8 deep.

### Hot reload

The scripthook checks resources once a second:

- A changed resource restarts.
- A new resource starts.
- A deleted resource stops.

`restart <folder>` in the in-game console does the same by hand.

### Load order

`resources/resources.ini`:

```ini
[resources]
order = core, example
disable = old
```

Resources not in `order` load after, in alphabetical order.
