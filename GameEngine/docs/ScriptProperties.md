# Script-Properties, Variablen und Ereigniswerte

Das gemeinsame `ScriptValue` unterstützt `bool`, `int`, `float`, `std::string`, `glm::vec3`, `double`, `glm::vec2` und `glm::vec4`. Phase 21A ergänzte die letzten drei numerischen Typen; Phase 21B fügt `scripting::ScriptColor`, `glm::quat` und `scripting::ScriptEnum` hinzu (siehe unten). Die bisherigen YAML-Tokens bleiben erhalten; neu sind `double`, `vec2` und `vec4`. Vektoren werden als Sequenz mit exakt der passenden Komponentenzahl gespeichert. Die bisherigen Szenen brauchen keine Migration. Alte DLLs müssen für die aktuelle Engine-ABI neu gebaut werden (siehe [Scripting API](ScriptingAPI.md#abi-and-lifetime)).

```cpp
scripting::ScriptPropertyList{{
    SCRIPT_PROPERTY(double, Duration, 2.0,
        (scripting::ScriptPropertyMetadata{.minimum=0.0, .maximum=600.0})),
    SCRIPT_PROPERTY(glm::vec2, Offset, glm::vec2(1.0f, 0.0f)),
    SCRIPT_PROPERTY(glm::vec4, Tint, glm::vec4(1.0f))
}}
```

- **Properties:** `GetProperty<T>(name)` liefert bei unbekanntem Namen oder falschem Typ ein leeres `optional`. `SetProperty<T>(name, value)` liefert bei solchen Fehlern oder bei nicht endlichen Werten bzw. Werten außerhalb deklarierter Grenzen `false`. Grenzen gelten für jede Vektorkomponente. Runtime-Schreibzugriffe ändern keine gespeicherten Overrides.
- **Variablen:** `GetVariable<T>` und `SetVariable<T>` arbeiten mit bereits deklarierten Variablen und verlangen exakte Typübereinstimmung. `double` wird nicht still in `float` umgewandelt. Nicht endliche Werte werden abgelehnt.
- **Events:** `Send`, `Emit` und `SendToTag` übernehmen dieselben Werttypen. `event.GetValue<T>()` liefert einen Wert nur beim exakt passenden Typ. Der bestehende Dispatch und seine Lebensdauerregeln ändern sich nicht.
- **Inspector:** `double` hat ein eigenes Zahlenfeld; `vec2` und `vec4` verwenden Komponentenfelder. Der bestehende Commit-/Undo-Pfad gilt auch für die neuen Typen. `vec4` ist ein allgemeiner Vektor, kein eigener Farbtyp oder Color Picker.

Diese Runtime-Methoden sind für den Spielthread innerhalb des gültigen Script-Callbacks bestimmt. Sie speichern keinen Spielstand. `SaveData()` bleibt ein separater Speicher.

**Demo:** Hänge im Demo-Projekt **Numeric Properties** an ein aktives Objekt und aktiviere **View > Script Debug > Draw in Play**. Beim Start zeichnet das Script für `Duration` Sekunden ein Achsenkreuz mit der RGB-Farbe aus `Tint` und der X/Z-Verschiebung aus `Offset`.

## Strukturierte Werte (Phase 21B)

| C++-Typ | YAML-Token und Wert | Validierung und Inspector |
|---|---|---|
| `scripting::ScriptColor` | `color`, `[r, g, b, a]` | Lineare RGBA-Kanäle in `[0,1]`; Color Picker. |
| `glm::quat` | `quat`, `[x, y, z, w]` | Einheitsquaternion (Toleranz `1e-4` auf der quadrierten Länge); der Inspector normalisiert gültige Eingaben. Der GLM-Konstruktor nimmt dagegen `(w,x,y,z)`. |
| `scripting::ScriptEnum` | `enum`, ganzzahliger Code | `ScriptPropertyMetadata::enumLabels` bildet erlaubte Codes auf Anzeigetexte ab. Ohne Tabelle zeigt der Inspector ein Ganzzahlfeld. |

Die Typen sind auch für Variablen und Eventwerte verwendbar. Die Enum-Tabelle gilt nur für die Property, für die sie deklariert wurde. Szenen speichern den Code, nicht den Anzeigetext: Labels dürfen umbenannt werden, vorhandene Codes sollten nicht neu vergeben werden. Ein nicht mehr erlaubter Override bleibt gespeichert, zur Laufzeit gilt stattdessen der Default.

```cpp
SCRIPT_PROPERTY(scripting::ScriptEnum, Mode, (scripting::ScriptEnum{10}),
    (scripting::ScriptPropertyMetadata{.enumLabels={{10, "Arrow"}, {20, "Point"}}}))
```

Das Demo-Script **Structured Properties** zeichnet je nach `Mode` einen farbigen Pfeil oder Punkt. `Orientation` dreht den Pfeil. Die Debug-Visualisierung nutzt nur RGB; der Alpha-Wert bleibt im Property erhalten.

**Offen:** Material- und Textur-Referenzen sowie die interaktive Inspector-Abnahme.

## Szenenlokale GameObject-Referenzen (Phase 21C)

```cpp
SCRIPT_PROPERTY(scripting::GameObjectReference, Target, scripting::GameObjectReference{})

// Im Callback:
if (const auto target = context.GetProperty<scripting::GameObjectReference>("Target")) {
    if (const auto id = context.GameObject().Resolve(*target)) {
        // id gilt nur in der aktuellen Play-Szene.
        const auto position = context.GameObject().GetLocation(id);
    }
}
```

Im Inspector zeigt die Auswahlliste die Namen der GameObjects. **(none)** leert die Referenz; **(missing)** zeigt an, dass die gespeicherte ID derzeit kein Ziel hat. Umbenennen und Umsortieren ändern die Referenz nicht. Du kannst alternativ ein Objekt aus der **Hierarchy** direkt auf das Referenzfeld ziehen. Auswahlliste und Drag-and-drop unterstützen Undo/Redo. Schreibgeschützte Felder akzeptieren keinen Drop. Nach einem Szenen- oder Projektwechsel wird ein noch laufender Drag verworfen. Der YAML-Wert ist ein kanonischer kleingeschriebener GUID-String (`type: gameobject-ref`); ein leerer String steht für unbelegt. Alte Typ-Tokens bleiben unverändert.

`Resolve` liefert im gültigen Script-Callback ein Play-Handle, auch für ein inaktives Ziel. Fehlende, mehrdeutige oder zur Löschung vorgemerkte Ziele liefern ein leeres Handle. Nach einem Szenenwechsel die Referenz erneut auflösen, statt ein altes Handle zu behalten. Modell-Spawns und Klone übernehmen keine Szenen-ID; kopierte Properties verweisen weiterhin auf dasselbe Ziel. V2-Prefab-Bäume bilden interne Referenzen dagegen pro Platzierung auf die neue Kopie ab. Im Editor entstehen neue Szenen-IDs, in Play nur temporäre Referenzschlüssel. Details und Grenzen: [PrefabSystem.md](PrefabSystem.md). Die Referenz kann auch als Variable oder Eventwert verwendet werden; sie ist kein `SaveData`-Typ.

Im Demo **Structured Properties** platziert `Anchor` die Debug-Zeichnung an einem ausgewählten Objekt. Ohne auflösbares Ziel zeichnet das Script am eigenen Objekt. Script-DLLs für die aktuelle ABI neu bauen.

## Typisierte Prefab-, Szenen- und Audio-Referenzen (Phase 21E)

| C++-Typ | YAML-Token | Gespeicherter Schlüssel | API |
|---|---|---|---|
| `PrefabReference` | `prefab-ref` | `path`, relativ zu `Assets/Prefabs`, z. B. `Props/Crate.prefab` | `context.Scene().Instantiate(ref[, position, rotation, parent])` |
| `SceneReference` | `scene-ref` | `name`, z. B. `Arena` für `Assets/Scenes/Arena.scene.yml` | `context.Scene().LoadScene(ref)` |
| `AudioAssetReference` | `audio-ref` | `path`, relativ zu `Assets`, z. B. `Audio/Sounds/Beep.wav` | `context.Audio().PlayOneShot(ref)` / `PlayAtLocation(ref, position)` |

Die YAML-Werte sind Strings; leer bedeutet unbelegt. Im Inspector kannst du den Schlüssel mit Enter übernehmen oder eine passende Datei aus **Project** auf das Feld ziehen. Drag-and-drop prüft Projekt, Dateityp und Projektpfad. Manuell eingegebene Schlüssel werden syntaktisch geprüft, dürfen aber auf noch nicht vorhandene Assets verweisen. Die Werte speichern weder absolute Pfade noch Projekt- oder Runtime-Handles. Beim Umbenennen oder Verschieben einer Datei muss die Referenz angepasst werden.

```cpp
SCRIPT_PROPERTY(scripting::PrefabReference, Prefab, (scripting::PrefabReference{"Target.prefab"}))

// Im Callback:
if (const auto prefab = context.GetProperty<scripting::PrefabReference>("Prefab")) {
    context.Scene().Instantiate(*prefab, context.GetActorLocation());
}
```

Die typisierten Aufrufe verwenden dieselben Play-Kataloge und Fehlerregeln wie die Text-APIs. Ein fehlender oder leerer Schlüssel liefert `false` oder ein leeres Handle; ein reserviertes Prefab-Handle kann beim späteren Commit noch scheitern. Ein leerer Szenenwert ist kein Reload, und `@entry` bleibt der Text-API vorbehalten. Audio-Referenzen sind für One-Shots (`wav`, `ogg`, `flac`, `mp3`), nicht für benannte Inspector-Quellen. Es gibt keinen automatischen Import und keinen zusätzlichen Dateizugriff im Script-Callback.

Die Demo **Prefab Spawner** hat die typisierte Property `Prefab`; **Audio Cue** nutzt `CueAsset`, wenn gesetzt, und behält die frühere `Cue`-Property als Fallback. Alte YAML-Tokens bleiben erhalten. Script-DLLs für die aktuelle ABI neu bauen.

## Typisierte Modellreferenzen (Phase 21F)

`ModelAssetReference` speichert unter `type: model-ref` einen Pfad relativ zu `Assets`, zum Beispiel `Models/voxel/Voxel.glb`. Im Inspector kannst du ihn eingeben oder eine Modelldatei aus **Project** auf das Feld ziehen. Ein leerer Pfad ist unbelegt. Die Typprüfung unterstützt GLTF, GLB, FBX, OBJ, DAE, BLEND, 3DS, PLY und STL; ob ein konkretes Modell importierbar ist, entscheidet weiterhin Assimp.

```cpp
SCRIPT_PROPERTY(scripting::ModelAssetReference, ProjectileModel, scripting::ModelAssetReference{})

// Im Callback:
if (const auto model = context.GetProperty<scripting::ModelAssetReference>("ProjectileModel")) {
    const auto pending = context.Scene().Spawn(*model, context.GetActorLocation());
    // Erst nach dem Commit kann pending auf ein existierendes Objekt verweisen.
}
```

Das Modell muss vor Play geladen sein. Die Engine verwendet den exakten projektbezogenen Pfad aus dem beim Play-Start aufgebauten Index; sie lädt keine Dateien im Callback und fällt nicht auf die Suche per Dateiname zurück. Syntaktisch ungültige oder leere Referenzen liefern sofort ein leeres Handle. Ein syntaktisch gültiges, aber nicht geladenes Modell kann ein reserviertes Handle liefern, das beim Commit nicht gültig wird. `Spawn` erzeugt eine reine Modellinstanz, keine Kopie eines bestehenden GameObjects und kein Prefab. Der Renderer verwaltet Modellgruppen weiterhin nach Dateinamen; verwende deshalb für gleichzeitig geladene Modelle unterschiedliche Dateinamen. Die Text-API bleibt unverändert. **Prefab Spawner** verwendet optional `ModelOverride`; bleibt es leer, wird wie bisher das konfigurierte Prefab verwendet. Script-DLLs für die aktuelle ABI neu bauen.

## Typisierte Texturreferenzen (Phase 21G)

`TextureAssetReference` speichert einen PNG-/JPEG-Pfad relativ zu `Assets` (`type: texture-ref`), z. B. `Textures/GameUI/hud-diamond.png`. Gib den Pfad im Inspector ein oder ziehe das Bild aus **Project** auf das Feld. Das Format der Pfade und das Verhalten bei manuell eingegebenen fehlenden Assets entsprechen den übrigen Referenz-Properties. Eine Referenz ist kein GPU-Handle und lädt beim Setzen einer Property keine Datei.

```cpp
SCRIPT_PROPERTY(scripting::TextureAssetReference, HudIconTexture, scripting::TextureAssetReference{})

// Im OnStart-Callback; ohne Override bleibt das authored Bild bestehen.
if (const auto texture = ctx.GetProperty<scripting::TextureAssetReference>("HudIconTexture");
    texture && !texture->path.empty()) {
    const bool applied = ctx.UI().SetImage(ctx.UI().Find("HudIcon"), *texture);
    if (!applied) ctx.Debug().LogWarning("HUD icon unavailable");
}
```

`SetImage(id, ref)` liefert `false` für ungültige Pfade, fehlende oder nicht geladene Bilder, andere Knotentypen sowie ungültige oder abgelaufene UI-IDs bzw. Callback-Views. Im Fehlerfall bleibt das gezeigte Bild unverändert. Eine ausdrücklich an `SetImage` übergebene leere Referenz entfernt das Bild. `SetUIImage(id, text)` bleibt quellkompatibel. Die Engine bereitet den begrenzten, groß-/kleinschreibungssensitiven UI-Bildkatalog vor den Callbacks aus den Image-Knoten der Startszene und der vorbereiteten Play-Szenen vor. Eine Property allein nimmt keine Textur in den Katalog auf. `Game UI Demo` verwendet `HudIconTexture` optional; zum Ausprobieren eignet sich die bereits in der Demo vorhandene `Textures/GameUI/hud-diamond.png`. Modelltexturen und Materialreferenzen sind nicht Teil dieses Checkpoints. Wegen der aktuellen Script-ABI müssen Script-DLLs neu gebaut werden.
