# Information

gtaviscripthook is a scripthook and mod loader for Grand Theft Auto VI.

It provides:
1. Sandboxed resources through [wasmtime](https://wasmtime.dev/).
2. Direct native calls from every language.
3. Events and exports between resources.
4. Hot reload of resources while the game runs.
5. A mod loader for archives, loose files, streamed assets, packs and `.merge` files.

### How it works

The scripthook has three parts: the mod loader, the resource runtime and the overlay.

1. The game loads `winmm.dll` as one of its Windows dlls.
2. The scripthook waits for the game and checks its build.
3. The mod loader hooks the file code of the game. See [mods.md](mods.md).
4. The resource runtime runs on a game script thread of its own. See [resources.md](resources.md).
5. The overlay draws the in-game console and notification banners.

### Notes

- Resources are sandboxed, no file, network or process access.
- A resource call that runs longer than about half a second is stopped.
- A fault in one resource stops only that resource.
- A game crash writes a small dump to `crashes/` and logs where it happened.
- Natives are found by their hashes in `ext/natives/hashes-1.0.2.1.txt`.
- Up to 4096 events are delivered per frame.
- The scripthook also loads the other `.asi` plugins next to it.

### Limitations

- One game build only *(`930.048.020`)*.
- Mods are read at start-up, so changed mods need a game restart.
- `.merge` files only work inside archive folders such as `common.rpf/`.
- `.merge` files can change and add entries, not remove them.
