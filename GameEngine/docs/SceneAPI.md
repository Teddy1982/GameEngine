# Play-Szenen und Levelmeshes wechseln (Phase 13A–I)

`context.Scene()` kann während einer Play-Sitzung die GameObjects und Kameras austauschen. Die Editor-Szene (`.acfg`) bleibt geöffnet; ihre Hierarchy, Auswahl, Undo/Redo, Instanzen und Kameras werden nicht ersetzt. Szenenvarianten teilen sich die geladene Modell-/Materialbibliothek und die Umgebungseinstellungen. Optional wählen sie eigene Levelsets und ergänzen oder überschreiben benannte Sound-Assets für die Dauer der Szene.

| Methode | Ergebnis und Fehlerverhalten |
|---|---|
| `LoadScene(name)` | `true`: eine registrierte Szene wurde für die nächste sichere Render-Frame-Grenze vorgemerkt. `false`: unbekannter/ungültiger Name, ausgehender Teardown oder bereits eine Anforderung vorgemerkt. Auch die aktuelle Szene kann erneut geladen werden. |
| `LoadSceneAsync(name)` | Merkt eine registrierte Szene (Name oder `SceneReference`) zur schrittweisen Vorbereitung vor. Akzeptiert auch die aktive Szene für einen schrittweisen Neustart. Dieselben Ablehnungsgründe wie `LoadScene`. |
| `GetSceneLoadingProgress()` | Fortschritt der zuletzt angenommenen Anforderung: `0` bei `Idle`, `Queued` oder `Failed`, `0` bis unter `1` bei `Preparing`, `1` nach erfolgreichem Commit. Kein Zeit- oder Bytewert. |
| `ReloadScene()` | Merkt einen Neustart der aktuell aktiven Szene aus ihrer ursprünglichen Play-Kopie vor. Laufzeitänderungen an nicht persistenten Objekten werden nicht übernommen. |
| `SetPersistent(id, persistent = true)` | Markiert ein geeignetes Play-Objekt samt ganzem Teilbaum für Szenenwechsel und Reload. Übergib die Wurzel. `false` als Argument hebt die Markierung auf. Rückgabe `false` bei ungültigem Handle, Teardown oder nicht unterstütztem Objekt. |
| `GetCurrentSceneName()` | Exakter Name der aktiven Szene; `@entry` bezeichnet die beim Play-Start geöffnete Editor-Szene. Außerhalb eines gültigen Kontextes leer. |
| `IsSceneLoaded(name)` | `true` nur für die aktive Szene; eine vorgemerkte Szene ist noch nicht aktiv. |
| `GetSceneLoadState()` | `Idle`, `Queued`, `Preparing`, `Succeeded` oder `Failed` für die zuletzt angenommene Anforderung. Bei `Failed` hat die Vorbereitung die alte Szene nicht abgebaut. Abgelehnte Anforderungen ändern den Status nicht. |

Die Methoden sind wie die anderen API-Wrapper nur auf dem Spielthread innerhalb des aktuellen Callbacks verwendbar. Die bisherige Szene bleibt bis zum Commit aktiv. Beim Commit enden nicht persistente Script-Instanzen (`OnDisable`, `OnDestroy`). Dann werden PhysX-Körper und die Audio-Mitgliedschaft der Szene gewechselt. Die neuen PhysX-Körper sind vor `OnAwake`, `OnEnable` und `OnStart` registriert. Ausgehende GameObject-IDs und Timer werden verworfen, sofern das Objekt nicht persistent ist. Kamera- und UI-IDs, bereits eingereihte Events, Input-Flanken und noch nicht ausgeführte Objektänderungen werden immer verworfen. Geladene Script-DLL, Spielzeit/Zeitskalierung/Pause, In-Memory-`SaveData` und projektweite Audio-Bus-Overrides bleiben in derselben Play-Sitzung erhalten. Ein Szenenauftrag kann auch aus `OnPausedUpdate` kommen; der Wechsel hebt die Pause nicht auf. `OnStart` der neuen Szene darf den nächsten Wechsel vormerken, aber nicht im laufenden Commit ausführen.

```cpp
void Example::OnUpdate(scripting::ScriptContext& ctx, float) {
    if (ctx.Input().IsActionPressed("Restart")) ctx.Scene().ReloadScene();
    if (ctx.Input().IsActionPressed("Continue")) {
        if (!ctx.Scene().LoadScene("Warehouse")) ctx.Debug().Log("Warehouse nicht verfügbar");
    }
}
```

## Laden über mehrere Frames

`LoadSceneAsync()` blockiert den aufrufenden Script-Callback nicht. Am ersten sicheren Frame-Zeitpunkt wird der Auftrag eingerichtet. Weitere Frames bereiten je bis zu 16 GameObjects vor; die Fertigstellung und Übernahme folgen an einer eigenen Frame-Grenze. Währenddessen läuft die bisherige Szene weiter und kann den Ladefortschritt anzeigen. Vorbereitung und Commit laufen auch bei pausiertem Spiel, solange Render-Frames stattfinden. Stop, Projektwechsel und Shutdown verwerfen unvollständige Aufträge. Es ist immer nur ein Auftrag gleichzeitig möglich. Wird er abgelehnt, bleiben Status und Fortschritt des vorherigen Auftrags unverändert.

Die Methode startet **keinen Hintergrund-Thread** und importiert zur Laufzeit keine Modelle, Levels, Audio- oder Vulkan-Ressourcen. Sie baut auf den beim Play-Start vorbereiteten Szenen und Assets auf. Hierarchie- und Kamerafinalisierung, Vulkan-/PhysX-sicherer Commit und Script-Initialisierung bleiben auf dem Spielthread und können einen Frame verlängern. Das bisherige `LoadScene()` und `ReloadScene()` bleiben quellkompatibel und bereiten die Zielszene weiterhin in einem Frame vor. Script-DLLs müssen für die [aktuelle ABI](ScriptingAPI.md#abi-and-lifetime) neu gebaut werden.

```cpp
const auto scene = context.Scene();
const auto state = scene.GetSceneLoadState();
const bool loading = state == scripting::ScriptSceneLoadState::Queued ||
                     state == scripting::ScriptSceneLoadState::Preparing;
if (const auto bar = context.UI().Find("SceneLoadingBar")) {
    context.UI().SetUIProgressBarMax(bar, 1.0f);
    context.UI().SetUIProgressBarValue(bar, scene.GetSceneLoadingProgress());
    context.UI().SetUIVisible(bar, loading);
}
```

## GameObjects über Szenenwechsel behalten

```cpp
// Erst nachdem ein per Spawn, Clone oder Instantiate angefordertes Objekt existiert:
if (context.GameObject().Exists(managerId)) {
    if (!context.Scene().SetPersistent(managerId, true)) {
        context.Debug().LogWarning("Spielmanager konnte nicht persistent werden.");
    }
}
```

- Höchstens 32 markierte Objekte pro Play-Sitzung, einschließlich aller Nachfahren. Übergib die unparentete Wurzel eines zur Laufzeit erzeugten Teilbaums. Alle Knoten müssen die Voraussetzungen erfüllen: keine direkt in der Szene platzierten Objekte, keine Legacy-Graphen oder Navigation. Für PhysX und Audio gelten die Regeln unten. Ein ungeeigneter Knoten oder ein bereits vorgemerkter Hierarchie-Eingriff lehnt die gesamte Markierung ab.
- Elternkanten, lokale Posen und prefab-interne Referenzen auf übernommene Objekte bleiben erhalten. Markierte Knoten lassen sich nicht umhängen oder als neue Eltern verwenden. `SetPersistent(root, false)` hebt die Markierung für den aktuellen Teilbaum auf. `Destroy` bleibt davon unabhängig: Wird ein Knoten gelöscht, werden seine direkten Kinder wie bisher gelöst und bleiben markiert. Verweist eine Referenz auf einen gelöschten oder nicht übernommenen Knoten, löst sie nicht mehr auf. Kollisionen zwischen einer beibehaltenen Prefab-ID und der Zielszene lehnen den Wechsel vor dem Teardown ab.
- Das Objekt behält seine `GameObjectId`, Weltpose, Script-Instanzen, Variablen, Property-Werte, Timer und Aktivierung. Beim Wechsel laufen für bereits gestartete Komponenten keine erneuten `OnAwake`, `OnEnable` oder `OnStart` und keine Teardown-Callbacks. Andere Szenenobjekte, Kamera- und UI-Handles sowie UI-Abonnements sind nach dem Wechsel nicht mehr gültig. UI-Referenzen neu auflösen und abonnieren. Verzögertes `Destroy` bleibt erhalten.
- Die Entscheidung, welche Objekte mitkommen, fällt unmittelbar vor dem Commit; das gilt auch bei `LoadSceneAsync()`. Kann der Host ein markiertes Objekt nicht übernehmen, scheitert der Wechsel und die alte Szene bleibt aktiv. Entfernt `SetPersistent(id, false)` die Markierung, bleibt das Handle bis zur Löschung oder zum nächsten erfolgreichen Wechsel gültig. Stop beendet alle persistenten Instanzen regulär; es wird nichts im Editor oder in einem Spielstand gespeichert.

### PhysX auf persistenten Objekten

Aktive persistente Objekte behalten beim Szenenwechsel ihre bereits registrierten PhysX-Körper und Formen. Weltpose, Geschwindigkeit und Einstellungen am Körper wie Masse, Dämpfung, Schwerkraft-Override und Kollisionsschalter werden nicht auf die Modellwerte zurückgesetzt. Schlafende Körper werden nicht neu erzeugt, können aber durch geänderte Kontakte aufwachen. Inaktive Objekte behalten ihre Script-Instanz, aber keinen Körper; beim Aktivieren gilt der normale Aufbau aus der Modellkonfiguration. Körper, die ohnehin wegen einer geänderten Form oder Skalierung neu aufgebaut werden müssen, folgen ebenfalls den bestehenden Regeln.

Die PhysX-Szene wird nicht neu erzeugt. Entfernte Körper und ausgetauschte Levelgeometrie verlieren ihre Kontaktpaare ohne nachträgliche Exit-Meldungen an die Zielszene. Fortbestehende Objektpaare behalten ihre Historie; neue Kontakte entstehen beim nächsten PhysX-Schritt. Für das alte `OnContact` werden Levelkontakte beim Wechsel neu erfasst. Ein Körper wird nicht automatisch an eine sichere Position im neuen Level versetzt; platziere ihn bei Bedarf nach dem Wechsel explizit mit `Physics().Teleport()`.

**Manuelle PhysX-Abnahme:** Ein zur Laufzeit erzeugtes Objekt mit dynamischem Box-Collider markieren, per Script die Schwerkraft abschalten und ihm eine sichtbare Geschwindigkeit geben. Von `LevelDust` nach `LevelZone` wechseln: Das Objekt soll ohne Rücksprung weiterlaufen, während Raycasts bereits die Zielgeometrie treffen. Anschließend Play beenden und prüfen, dass das Runtime-Objekt nicht im Editor erscheint.

### Audio auf persistenten Objekten

Alle konfigurierten Quellen eines persistenten Objekts müssen direkte Dateien verwenden (`file`, ohne `asset`). Erlaubt sind `dialog-2d` und `music-2d`, ohne `event` oder `state-loop`. Eine inkompatible Quelle verhindert die Markierung des gesamten Objekts.

Ein aktiver, übernommener Emitter behält laufende, pausierte oder vorgemerkte benannte Stimmen samt Abspielposition und Laufzeit-Overrides. Er wechselt nicht auf die Sound-ID-Tabelle der Zielszene. Nicht übernommene und inaktive Emitter sowie temporäre `PlayOneShot`-/`PlayAtLocation`-Stimmen werden beim Wechsel freigegeben. Stop beendet auch die persistenten Stimmen. Die Regeln gelten für `LoadScene()`, `LoadSceneAsync()` und `ReloadScene()`.

**Manuelle Audio-Abnahme:** Ein zur Laufzeit instanziiertes Prefab mit einem längeren, projektlokalen `dialog-2d`-Clip und `play-on-start: true` markieren. Während der Wiedergabe die Szene wechseln und prüfen, dass der Clip ohne Neustart weiterläuft. Anschließend den Test mit pausierter Stimme wiederholen und erst in der Zielszene fortsetzen. Beim Stoppen von Play muss die Stimme enden. Der Offline-Test prüft diese Zustände und das Clip-Ende, ersetzt aber keine Prüfung mit Audiogerät.

## Szenen-Assets

Lege `Warehouse.scene.yml` unter `projects/<Projekt>/Assets/Scenes/` ab. `Warehouse` ist der case-sensitive Name (ASCII-Bezeichner, maximal 64 Zeichen). Das Verzeichnis wird beim Play-Start eingelesen. In Callbacks und beim Wechsel wird keine Szenendatei gelesen. Änderungen auf der Festplatte werden erst bei einem neuen Play-Start berücksichtigt.

```yaml
scene-version: 1
objects:
  - model-file: Models/Crate.glb
    object-name: Crate
    position: [0, 0, 0]
    rotation: [0, 0, 0]
    scale: 1
    swap-axes: false
    1st-anim-clip-number: 0
    2nd-anim-clip-number: 0
    anim-clip-speed: 1
    anim-blend-factor: 0
    gameplay: {tag: Collectible, layer: 0, active: true}
    scripting:
      variables:
        Health: {type: int, value: 100}
      components:
        - class: Example.Health
```

- `objects` ist erforderlich, darf aber leer sein. Jeder Eintrag verwendet den vorhandenen Instanz-Codec; `model-file` ist relativ zu `Assets/`. Modelle müssen im Editor **vor dem Play-Start** geladen sein. Benannte Audioquellen können projektlokale Dateien referenzieren oder Sound-Asset-IDs der Play-Variante bzw. der Editor-Szene verwenden. Collider und Materialien kommen von den geladenen Modellen.
- `controlled-object` ist die 1-basierte Position in `objects` (0 oder fehlend bedeutet keine Figur). `active-camera` ist ein 0-basierter Index in der optionalen Liste `cameras`. Ohne Kameraeinträge gibt es eine freie `FreeCam`. Kameras verwenden den vorhandenen Camera-Codec (`camera-name`, `position`, `view-azimuth`, `view-elevation`, optionale Typ-/Projektionseinstellungen sowie `play-visibility-mask` für [Modell-Layer](CameraAPI.md#model-visibility-by-layer)). Mit `target-of-cameras: [CameraName]` auf einem Objekt lässt sich ein Folgeziel zuweisen.
- Die Runtime unterstützt flache Szenen-Assets mit bis zu 512 Objekten, 32 Kameras und 512 KiB pro Datei. Bei mehr als 128 Verzeichniseinträgen wird der Katalog nicht geladen. Ungültige Dateien und Einträge mit fehlenden Resident-Assets sind nicht auswählbar. `.acfg`-Dateien bleiben unverändert und werden nicht als Runtime-Szenen geladen.
## Levelmeshes auswählen

```yaml
scene-version: 1
objects: []
levels: [Levels/de_dust.glb]
```

- Ohne `levels` nutzt die Szene immer das Levelset von `@entry`, auch wenn zuvor ein anderes Set aktiv war. `levels: []` entfernt alle Levelmeshes und ihre Kollisionen aus dieser Play-Szene. Die Liste enthält bis zu acht unterschiedliche projektlokale Referenzen unter `Assets/Levels/`.
- Bereits über **Load Level…** geladene Level werden mit ihren Editor-Transformationen und Audio-Oberflächen wiederverwendet. Fehlt ein referenziertes `.glb`-Level im Editor, importiert Play es beim Start mit der Standard-Levelpose (ohne zusätzliche Editor-Transformation oder Audio-Oberflächen-Overrides). Das importierte Level erscheint nicht im Editor und seine Vulkan-Ressourcen werden nach Stop am sicheren Render-Zeitpunkt freigegeben. GameObject-Modelle müssen weiterhin vorher geladen sein.
- Das automatische Vorladen läuft synchron auf dem Render-Thread: maximal acht Importversuche, bis zu 32 MiB pro GLB und 64 MiB Gesamtbudget für die GLB-Dateien. Die Vorbereitung akzeptiert höchstens vier explizite Levelsets und begrenzt jedes Set auf 500.000 Vertices und 500.000 Dreiecke; Script-Navigation hat ein separates, kleineres Flächenlimit. Fehlgeschlagene oder zu große Levelsets werden nicht registriert. Beim Aufruf von `LoadScene()` werden weder Dateien importiert noch PhysX-Meshes neu berechnet.
- Nach dem Wechsel sehen Rendering, PhysX-Abfragen, Audio-Oberflächen und, sofern vorbereitet, Script-Navigation das gewählte Set. Die Editor-Wireframe-/Ground-Vorschau, Minimap und Legacy-Pfadverfolgung werden für explizite Sets nicht neu aufgebaut. `@entry` bzw. Stop stellt die ursprünglichen Leveldaten wieder her. GPU-Ressourcen der geladenen Level bleiben resident. Globale Musik und projektweite Einstellungen bleiben unabhängig vom Wechsel.
- Noch offen: automatischer Import weiterer Ressourcentypen, paralleler Asset-Import zur Laufzeit, additive Szenen und `UnloadScene` sowie ein eigener Editor für `.scene.yml`. Die interaktive Vulkan-Abnahme ist separat von den Headless-Tests.

## Szeneneigene Sound-Assets

Der optionale Block `sound-assets` registriert Varianten für Audioquellen dieser Szene. Ergänze im selben `.scene.yml` z. B.:

```yaml
sound-assets:
  ArrivalCue: [Audio/Sounds/ArrivalA.wav, Audio/Sounds/ArrivalB.wav]
```

Ein Objekt verwendet die ID über `audio-sources: {Arrival: {asset: ArrivalCue, type: sound-3d}}`. `context.Audio().Play("Arrival")` verwendet den **Quellennamen** `Arrival`, nicht die ID `ArrivalCue`. `PlayOneShot("Audio/Sounds/ArrivalA.wav")` bleibt ein separater dateibasierter Aufruf. Szenenübergreifend nutzbare Prefabs müssen beim Aufbau ihres Play-Katalogs weiterhin gültige Editor-Sound-IDs oder direkte Dateien mitbringen.

- IDs sind case-sensitive ASCII-Bezeichner (max. 64 Zeichen). Pro Szene sind bis zu 64 IDs mit je 1–8 verschiedenen vorhandenen `.wav`-, `.ogg`-, `.flac`- oder `.mp3`-Dateien unter `Assets/Audio/` erlaubt. Ungültige Referenzen, doppelte IDs oder Varianten machen die Szene nicht auswählbar. Ein fehlender oder leerer Block verhält sich wie bisher.
- Lokale IDs haben Vorrang vor gleichnamigen IDs in der `.acfg`. Anders benannte Editor-Assets bleiben verfügbar. Der Wechsel löscht ausgehende objektgebundene Stimmen und setzt die Ziel-Tabelle vor den neuen Script-Callbacks. Reload verwendet die ursprüngliche Ziel-Tabelle; Rückkehr nach `@entry` und Stop entfernen lokale Overrides. Editor-Daten, globale Musik und bei einem Szenenwechsel die Play-Bus-Overrides bleiben unverändert.
- Beim Play-Start werden Pfade, nicht Audio-Inhalte validiert. Decoder und Stimmen werden wie bisher beim Start der Wiedergabe initialisiert. Eine beschädigte Datei meldet `LoadFailed` über `Audio().GetSoundState()`; sie verhindert nicht den Szenenwechsel. Für die Sound-Tabelle selbst gibt es keinen neuen Hintergrund-Lader und keine zusätzliche ABI-Änderung.

## Demo

Projekt `demo` auswählen, `projects/demo/Assets/Models/Voxel/Voxel.glb` in den Editor laden und **Scene Switch** an ein aktives Objekt hängen. **F8** startet Play, **F6** öffnet `SceneCheckpoint`, erneut **F6** bereitet `@entry` schrittweise vor, **Esc** stellt die Editor-Ansicht wieder her. Setzt man `Destination` auf die aktuelle Szene, startet dieselbe Taste die Szene schrittweise neu.

Für Levelwechsel im **Scene Switch** der Einstiegsszene `Destination` auf `LevelDust` setzen. Die beiden GLB-Level lädt Play bei Bedarf automatisch. Wenn du deren Platzierung im Editor anpassen möchtest, kannst du sie stattdessen vorher über **Load Level…** laden. **F6** schaltet dann `@entry → LevelDust → LevelZone → @entry`. `LevelDust` spielt beim Eintritt eine der beiden lokalen `SandSteps`-Varianten ab; die Definition ist in `LevelZone` und `@entry` nicht aktiv. Beim Wechsel aus `LevelDust` zeigt eine Game-UI-Fortschrittsleiste den Zustand der Vorbereitung. Bei einem geladenen Voxel-Modell erzeugt `LevelDust` zusätzlich einen `PersistentSceneMarker`, der beim Weiterwechsel bestehen bleibt. Für einen Teilbaum im **Scene Switch** `SpawnPersistentMarker` und `UsePersistentPrefabTree` aktivieren. Dann bleibt das `VoxelGroup.prefab` samt Kindern und internem `Anchor` erhalten; das geladene Voxel-Modell muss kompatibel mit der vorhandenen Parenting-API sein. Die Beispielkameras und die Level-Positionen lassen sich an die geladenen Editor-Transformationen anpassen.

**Manuelle Abnahme:** In `LevelDust` mit **F6** den Wechsel zu `LevelZone` starten und die Leiste beobachten. Bei den kleinen Demo-Szenen ist sie nur wenige Frames sichtbar. Für eine längere Prüfung eine Zielszene mit mehr als 16 Instanzen eines bereits geladenen Modells verwenden. Die alte Szene muss bis zum Wechsel sichtbar bleiben; danach müssen Zielkameras und Levelkollisionen gemeinsam aktiv sein. Den Wechsel erneut auslösen und vor dem Commit mit **Esc** stoppen: Nach erneutem Play darf der alte Auftrag nicht ausgeführt werden. Diese interaktive Vulkan-Prüfung wurde nicht automatisiert.
