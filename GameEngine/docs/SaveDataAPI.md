# Project save data

`context.SaveData()` is an explicit key/value store shared by the scripts in one Play session. It does not automatically capture a scene, variables, component properties, GameObject handles, physics or audio state. The map starts empty when Play begins, survives [Runtime scene changes](SceneAPI.md) within that session, and is discarded at Stop; a slot must be loaded explicitly. With no valid project directory, mutations and slot operations return `false`.

```cpp
const auto data = context.SaveData();
data.Set<int>("Coins", 250);
data.Set<glm::vec3>("PlayerPosition", context.GetActorLocation());
if (!data.Save("Slot01")) context.Log("Could not save Slot01");
```

- Types: `bool`, `int`, `float`, `double`, `std::string` (UTF-8), `glm::vec2`, `glm::vec3`, `glm::vec4`. `Get<T>` returns an empty optional if the key is absent or stored under another type. `Set<T>` replaces any existing type under the key.
- `Exists`, `Remove`, and `Clear` change or query the in-memory map only. `Save(slot)` replaces that slot with the current map. `Load(slot)` first validates the entire file and then replaces the map; a failed load preserves the current map. `DeleteSave(slot)` removes the file without changing the map. `GetSaveSlots()` lists recognized filenames in sorted order, not a guarantee of valid contents.
- Keys are case-sensitive identifiers of up to 96 bytes. Slots are identifiers of up to 64 bytes, normalized to lowercase on Windows. Device names, paths, alternate streams, symlinks and junctions below the selected project root are not supported. Data is stored as version 1 YAML at `projects/<project>/Saves/<slot>.save.yml`. At most 256 keys, 4096 bytes per UTF-8 string and 4 MiB per file are accepted. Nonfinite numeric values are rejected.
- The store stages and flushes data to a new file beside the old slot before replacing it. A staging or replacement failure leaves the existing slot alone. This is local synchronous I/O on the game thread, not cloud sync, encryption, or a concurrent multi-writer merge; do not call it every frame.

In `demo`, attach **Save Position** to an object. Press **K** to save and **L** to load. It restores via `Physics().Teleport` when available, otherwise by `Transform().SetPosition`. The default slot can be changed through the component's `Slot` property.
