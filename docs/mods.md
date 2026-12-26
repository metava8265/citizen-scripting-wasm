# Mods

Mods are files the game reads instead of its own, these go in `mods/`.

See [ext/examples/mods](../ext/examples/mods) for an example.

### How mods load

1. When the game opens a file, the mod loader checks `mods/` first.
2. Edited archives skip the signature check of the game.
3. Unencrypted archives are encrypted in memory as the game reads them.
4. Loose streamed files are registered with the streaming system of the game.
5. `.merge` files are applied the first time the game asks for their file.

### Layout

`mods/` mirrors the paths of the game:

```
mods/
  common.rpf // replaces the whole common.rpf
  textures.rpf/
    textures/water.rpf // replaces one archive inside textures.rpf
  data.rpf/
    data/somefile.meta // replaces one file inside data.rpf
  stream/
    water.ztd // replaces or adds a streamed asset
  packs/
    mypack/setup2.xml // adds a content pack
```

- `stream/` takes loose streamed files such as `.ztd`, `.zdr` and `.zft`.
- A pack needs a `setup2.xml`.

### Merging

A `.merge` file changes only the entries it lists in a `.meta` or `.xml` file:

```
mods/
  unlimited-sprint/
    common.rpf/
      data/pedhealth.meta.merge
```

```xml
<CEnergyConfigInfos>
  <StaminaConfig>
    <Item key="STAMINA_JOHN">
      <RechargeProperties>
        <BaseRechargeRate value="1000" />
      </RechargeProperties>
    </Item>
  </StaminaConfig>
</CEnergyConfigInfos>
```

List only the elements that lead to what changes. Everything else keeps the game value.

- An element matches the first game element with the same name.
- An `<Item>` matches by its `key`, else by its first child, else by its text.
- A matched element takes the attributes and text of the merge file.
- An element with no match is added.

When mods change the same entry, the mod first in `order` wins.

Merged files are written to `merged/`, which is rebuilt at every start.

### Mod folders

Any other folder in `mods/` is a mod of its own, with the same layout inside:

```
mods/
  unlimited-sprint/
    common.rpf/...
  better-water/
    stream/water.ztd
```

When two mods have the same file, the log names both.

### Settings

`mods/mods.ini`:

```ini
[mods]
order = unlimited-sprint, better-water
disable = old-mod
verbose = 0
devices = 1
streams = 1
packs = 1
```

| Key | Does |
| --- | --- |
| `order` | Load order of mod folders, first wins |
| `disable` | Mod folders or packs to leave out |
| `verbose` | `1` logs every file the game looks up |
| `devices` | `0` turns off archive folders |
| `streams` | `0` turns off loose streamed files |
| `packs` | `0` turns off packs |

Mods not in `order` load after, in alphabetical order.
