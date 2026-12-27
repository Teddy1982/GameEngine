# C++-Scripting pro Spielprojekt

Die Engine verwendet native C++-Komponenten mit `BeginPlay`, `Tick`, `FixedTick` und `EndPlay`, angelehnt an `UActorComponent` aus Unreal Engine 5. Für neue Scripts stellt der Editor zusätzlich `ScriptBehaviour` mit `OnStart`, `OnUpdate`, `OnFixedUpdate` und `OnDestroy` bereit. Der Spielcode liegt nicht im Engine-Projekt, sondern im jeweiligen Spielprojekt:

```text
projects/
  demo/
    Assets/Scripts/RotateActor.cpp
    GameScripts.sln                # über das Tools-Menü generiert
    GameScripts.vcxproj            # von der Engine verwaltet
    GameScripts.vcxproj.filters    # deterministische Filter je Script-Ordner
    GameScripts.props              # optional, benutzergepflegt
    Build/Scripts/                 # DLLs, PDBs, Build-Logs und Erfolgsnachweise
  MeinSpiel/
    Assets/Scripts/
```

## Im Editor

1. Im Fenster **Project** unter **Active Project** einen Ordner direkt unter `projects/` auswählen. Wenn nur ein Projekt vorhanden ist, wird es beim Engine-Start automatisch ausgewählt. Das Durchsuchen seiner Asset-Ordner ändert das aktive Projekt nicht.
2. **Tools > Generate Project Files** erzeugt `GameScripts.sln`, `GameScripts.vcxproj` und `GameScripts.vcxproj.filters` direkt im Spielprojekt. **Open Visual Studio** erzeugt die Solution falls sie fehlt und öffnet die Lösung in Visual Studio 2022. Die Installation und MSBuild werden automatisch mit `vswhere.exe` gefunden.
3. **Tools > Create C++ Script** erzeugt `.h` und `.cpp` in `Assets/Scripts`, aktualisiert das `.vcxproj` und kann die neue Datei in Visual Studio öffnen. Die Vorlagen [`ScriptTemplate.h`](src/scripting/templates/ScriptTemplate.h) und [`ScriptTemplate.cpp.in`](src/scripting/templates/ScriptTemplate.cpp.in) kannst du anpassen. Vorhandene Script-Dateien werden nicht überschrieben.
4. **Compile Game Scripts** regeneriert die Projektdateien und startet MSBuild im Hintergrund. Das Editor-Fenster bleibt bedienbar. Nur Exit-Code `0` erlaubt das Laden; die DLL muss danach auch ABI-Prüfung und Registrierung bestehen. **Reload Game Scripts** prüft und lädt einen bereits erfolgreich erzeugten Build.
5. Wähle ein GameObject und füge die Klasse über **Inspector > Script Components > Add Component** hinzu. Im Projekt `demo` ist **Rotate Actor** vorhanden. Das Kontextmenü eines GameObjects enthält unter **Scripts** dieselben Erstellungs-, Bearbeitungs- und Build-Aktionen sowie die Aktionen für vorhandene Komponenten. **Create and Attach** fügt die Komponente erst nach erfolgreicher Registrierung dem ursprünglich gewählten Objekt als einzelnen Undo-Schritt hinzu. Der Auftrag wird bei Löschung, Szenen-/Projektwechsel oder Build-Fehler verworfen; bereits erzeugte Quelldateien bleiben bestehen. **F8** prüft die Eingaben im Hintergrund und wartet auf einen nötigen Build; **Esc** verwirft den anstehenden Play-Start, ohne den Build abzubrechen.

Du kannst Dateien auch direkt in Visual Studio anlegen: Unter **Add > New Item** als Speicherort `Assets/Scripts` oder einen Unterordner angeben. Falls `GameScripts.vcxproj` danach neu generiert wird, bestätige in Visual Studio **Reload**, wenn die Meldung über externe Änderungen erscheint. Der Generator führt die `.cpp`- und Header-Dateien einzeln per XML auf; die generierte `.vcxproj` ist keine Datei für dauerhafte manuelle Projekteinstellungen. Für einen Build aus Visual Studio wähle dieselbe Konfiguration und Plattform wie bei der Engine (z. B. `Debug | x64`) und nutze danach **Reload Game Scripts**.

### Eigene Projekteinstellungen

`GameScripts.props` im Spielprojekt ist optional und wird nie vom Generator geschrieben. IntelliSense und MSBuild nutzen dieselben Einstellungen; `%(...)` übernimmt die zuvor definierten Metadaten:

```xml
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <!-- Optional, falls GLM nicht aus VULKAN_SDK kommt: -->
  <!-- <PropertyGroup><ScriptGlm>C:/SDKs/glm-include</ScriptGlm></PropertyGroup> -->
  <ItemDefinitionGroup>
    <ClCompile>
      <AdditionalIncludeDirectories>$(ProjectDir)ThirdParty/include;%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
      <AdditionalOptions>/W4 %(AdditionalOptions)</AdditionalOptions>
    </ClCompile>
    <Link>
      <AdditionalLibraryDirectories>$(ProjectDir)ThirdParty/lib/$(Platform)/$(Configuration);%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
      <AdditionalDependencies>MyLibrary.lib;%(AdditionalDependencies)</AdditionalDependencies>
    </Link>
  </ItemDefinitionGroup>
</Project>
```

`ScriptGlm` bzw. `GAMEENGINE_GLM_INCLUDE` bezeichnet den Ordner **über** `glm/glm.hpp`. Ohne explizite Angabe wird `$(VULKAN_SDK)/Include` verwendet. Toolset, Architektur, CRT und Iterator-Debug-Level müssen zum Engine-Prozess passen. Native Abhängigkeits-DLLs können neben die Script-DLL im Build-Ausgabeverzeichnis gelegt werden.

Externe Builds erzeugen `Build/Scripts/<Plattform>/<Konfiguration>/GameScripts.succeeded` mit eigener Build-ID und Inhaltsfingerprints für die DLL, aufgelistete Quellen, SDK-Dateien und erfasste MSBuild-Eingaben. Ein exklusiver projektweiter `Build/Scripts/build.lock` schützt IDE-/Editor-Builds und das Staging. Der Nachweis prüft Aktualität, nicht Vertrauenswürdigkeit. Beliebige transitive externe Build-Abhängigkeiten und abweichende Prozessumgebungen werden nicht vollständig verfolgt; nach solchen Änderungen erneut bauen.

Die `.acfg`-Datei speichert das aktive Projekt sowie die Projektzuordnung der einzelnen Komponenten. Beim Wechsel bleibt die Szene geöffnet; Komponenten aus anderen Projekten bleiben gespeichert, werden aber weder mit gleichnamigen Klassen des neuen Projekts verbunden noch ausgeführt. Beim Öffnen einer gespeicherten Szene wird ihr Projekt wieder ausgewählt. Ältere Szenen ohne Projektfeld verwenden die aktuelle Projektauswahl; das bisherige `Example.RotateActor` bleibt dem Projekt `demo` zugeordnet.

## Visual Studio und Build-Konsole

- Neue Scripts und Doppelklicks auf bestehende Scripts im Project-Fenster werden asynchron verarbeitet. Die Engine sucht in der Windows Running Object Table nach Visual Studio 2022 mit exakt passendem `Solution.FullName`. Fehlt die Instanz, startet sie `devenv.exe` ausschließlich mit dem Solution-Pfad. Datei und Zeile werden danach per DTE geöffnet; es gibt kein verschachteltes `/Command`-Argument.
- Das Project-Fenster meldet separat, ob die Datei bestätigt geöffnet wurde oder nur der Prozess gestartet ist. Bei Timeout IDE-Dialoge schließen und beide Prozesse mit gleicher Berechtigungsstufe betreiben. Build Tools ohne IDE können kompilieren, aber keine Dateien öffnen.
- Unter **Tools > Script Build Console** gibt es Text- und Schweregradfilter sowie **Open build.log**. Doppelklick auf eine Diagnose mit Dateipfad und Zeile springt in die passende Solution. Die Konsole zeigt einen begrenzten Ausschnitt; die vollständige Ausgabe liegt im Build-Log.
- Zustände: `Idle`, `ChangesDetected`, `Compiling`, `BuildSuccessful`, `BuildFailed`, `ReloadRequired`. Projektwechsel, Szenenwechsel und erneute Build-/Reload-Anforderungen sind bei laufender Vorbereitung gesperrt. DLL-Registrierung und Registry-Tausch erfolgen am Frame-Anfang auf dem Engine-Thread. Alte Module bleiben bei Fehlern erhalten; laufende Komponenten halten eine Kopie der DLL-Lebensdauerreferenz.
- **Auto Compile** ist standardmäßig aus; **Auto Reload** ist an. Beide arbeiten nur im Edit-Modus. Der Hintergrundscan erfasst Dateiinhalte und Pfade, Script-SDK-Quellen und relevante MSBuild-Eingaben (`GameScripts.vcxproj`, `GameScripts.props`, `Directory.Build.*`, Build-Konfiguration und ausgewählte Umgebungsvariablen). Nach der letzten erkannten Änderung wartet der Editor mindestens 750 ms. Ein unveränderter fehlerhafter Stand wird nicht laufend erneut gebaut. Keine automatische Verfolgung beliebiger externer Include-/MSBuild-Abhängigkeiten.

## Eigene C++-Komponente

Registrierende `.cpp`-Dateien liegen in `Assets/Scripts` oder dessen Unterordnern. `GAMEENGINE_SCRIPT` registriert auch die optionale Quellherkunft für **Edit Script**. Der erste Parameter ist ein C++-Bezeichner, eindeutig innerhalb der Übersetzungseinheit (üblicherweise der Dateiname ohne `.cpp`). Auch `.cpp`-Dateien mit reinen Hilfsfunktionen werden gebaut. Für `LogOnStart.cpp` sieht ein Beispiel so aus:

```cpp
#include "ScriptModule.h"

namespace {
class LogOnStart final : public scripting::ScriptComponent {
public:
    void BeginPlay(scripting::ScriptContext& context) override {
        const auto text = context.GetVariable<std::string>("Message")
            .value_or(context.GetProperty<std::string>("DefaultMessage").value_or("Hallo!"));
        context.Log(text);
    }
};
}

GAMEENGINE_SCRIPT(LogOnStart, LogOnStart, "Game.LogOnStart", "Log On Start",
                  {{"DefaultMessage", std::string("Spiel gestartet")}})
```

Die Klassen-ID (`Game.LogOnStart`) ist innerhalb eines Projekts eindeutig und bleibt nach Zuweisung in einer Szene am besten unverändert. Anzeigename und Klassentyp können unabhängig davon geändert werden. Standardwerte werden im Inspector angezeigt und lassen sich pro Instanz überschreiben. Float-Defaults brauchen das Suffix `f`, Strings `std::string`.

Für Metadaten kann dieselbe Registrierung einen `ScriptPropertyList`-Wrapper verwenden:

```cpp
GAMEENGINE_SCRIPT(LogOnStart, LogOnStart, "Game.LogOnStart", "Log On Start",
    scripting::ScriptPropertyList{{
        SCRIPT_PROPERTY(float, Speed, 5.0f,
            scripting::ScriptPropertyMetadata{.displayName = "Speed", .category = "Movement",
                .tooltip = "Units per second", .minimum = 0.0, .maximum = 10.0, .step = 0.5})
    }})
```

`Speed` bleibt der Serialisierungsschlüssel. `step` ist ein Eingabeschritt, kein Rasterzwang. Mindest- und Höchstwerte gelten einschließlich der Grenzen (bei Vektoren pro Komponente); Inspector und `SetProperty` lehnen ungültige Werte ab. `readOnly` sperrt die Werteingabe im Inspector, nicht Laufzeitschreibzugriffe oder das ausdrückliche Löschen eines Overrides. Alte Overrides mit falschem Typ oder außerhalb der Grenzen bleiben gespeichert, während die Laufzeit den Default verwendet. Unbekannte Einträge bleiben bei einem Reset bekannter Properties erhalten; **Remove Component** entfernt bewusst den ganzen ausgewählten Slot. ABI-Version 61 erfordert einen Neubau alter Script-DLLs.

### Laufzeit-API

Script-Properties, Spielobjektvariablen und Eventwerte unterstützen zusätzlich `double`, `glm::vec2`, `glm::vec4`, `ScriptColor`, `glm::quat` und `ScriptEnum`. Details und Beispiele: [Script-Properties](docs/ScriptProperties.md).

Die modularen Zugriffe `Transform()`, `GameObject()`, `Scene()`, `Physics()`, `Input()`, `Audio()`, `Animation()`, `Events()`, `Timer()`, `Time()`, `Camera()`, `SaveData()`, `UI()`, `Rendering()`, `Navigation()` und `Debug()` sind in [ScriptingAPI.md](docs/ScriptingAPI.md) dokumentiert. Bestehende Aufrufe bleiben quellkompatibel. Objektabfragen, persistente Editor-Objekt-IDs, Play-Hierarchie, lokale Transformationen, Klonen und Aktivierung: [GameObjectAPI.md](docs/GameObjectAPI.md). Wiederverwendbare Einzelobjekte, Editor-Drag-and-drop in Hierarchy oder 3D-Viewport, Prefab-Verknüpfungen mit Apply/Revert/Unpack (v1 und v2) sowie Wiederherstellung interner Elternkanten (v2), `Instantiate` und Editor-Export und -Platzierung von v2-Objektbäumen mit gemeinsamem Undo/Redo bei der Platzierung (Play-`Instantiate` unterstützt v1 und v2, inklusive prefab-interner GameObject-Referenzen in v2): [PrefabSystem.md](docs/PrefabSystem.md). Konfigurierbare [Gameplay-Actions und Achsen](docs/InputAPI.md) bleiben von den GLFW-Rohwerten getrennt. [Timer und Spielzeit](docs/TimerAPI.md) verwenden eine Play-Uhr mit eigener Zeitskalierung und Pause. Die [Audio-API](docs/AudioAPI.md) trennt Inspector-Quellen von tempor?ren Projekt-Assets. Der [Script-Lifecycle](docs/Lifecycle.md) dokumentiert Initialisierung, Aktivierung und sp?te Updates. Die [Animations-API](docs/AnimationAPI.md) ergänzt Clip-Namen, Gameplay-Marker und Bone-Abfragen in Weltkoordinaten. Die [Kamera-API](docs/CameraAPI.md) verwendet eigene Play-Kopien und unterstützt weiche Kameraschnitte und visuelles Kamerawackeln. Die [Szenen-API](docs/SceneAPI.md) wechselt zwischen Play-Objekt-/Kameravarianten mit optional vorbereiteten Levelsets, szeneneigenen Sound-Asset-IDs, frameweiser Vorbereitung mit Ladefortschritt und optionaler Übernahme von Runtime-Objekten samt Teilbäumen. [Speicher-Slots](docs/SaveDataAPI.md) persistieren bewusst ausgew?hlte Werte unabh?ngig von der Szene. Die [Debug-API](docs/DebugAPI.md) dokumentiert Log-Stufen, Play-Debug-Geometrie und weltverankerte Bildschirmbeschriftungen. Die [Bestandsaufnahme](docs/GameplayScriptingPlan.md) und die [Liste offener Arbeiten](docs/GameplayScriptingOpenWork.md) trennen fertige Funktionen von ausstehenden Erweiterungen.

- `OnStart`/`BeginPlay` läuft einmal je gestarteter Komponente. `OnFixedUpdate`/`FixedTick` (60 Hz, höchstens vier Schritte je Frame) und `OnUpdate`/`Tick` laufen vor PhysX. Erst danach werden `OnContact`/`Contact`-Ein- und -Austritte aus dem Kontakt-/Triggerzustand zugestellt. Danach folgen `OnCollisionEnter/Stay/Exit` und `OnTriggerEnter/Stay/Exit`, vor der Gameplay-Event-Queue. Kein Script-Callback läuft innerhalb von PhysX. `OnDestroy`/`EndPlay` und Destruktoren laufen vor Host- und DLL-Abbau.
- `GetVariable<T>` / `SetVariable<T>` greifen auf GameObject-Variablen zu; `GetProperty<T>` / `SetProperty<T>` auf die Werte der jeweiligen Komponente. Bei fehlenden Werten oder falschem Typ liefern die Getter `std::nullopt`, die Setter `false`. Laufzeitwerte werden beim Stoppen verworfen.
- `Self`, `FindGameObject`, `Exists` und die `GetVariable`-/`SetVariable`-Überladungen mit ID arbeiten mit Handles einer Play-Generation. Bei mehrfach vorhandenem Namen liefert `FindGameObject` den ersten lebenden Treffer. IDs nicht serialisieren oder zwischen Play-Sitzungen behalten.
- `Spawn` akzeptiert den Namen oder Pfad eines bereits geladenen Modells und reserviert sofort eine ID. Die Befehle werden in Reihenfolge an der nächsten sicheren Frame-Grenze ausgeführt; ein fehlgeschlagener Spawn wird nie auflösbar. Ein neuer Callback beginnt nach Einfügung und Aktualisierung der PhysX-Mitgliedschaft. `Destroy` macht das Handle sofort ungültig. Ursprüngliche Objekte werden nur für Play ausgeblendet und beim Stoppen wiederhergestellt. Edit-Hierarchie und Undo-Historie bleiben unverändert.
- Position und `Translate` arbeiten in Weltkoordinaten. `Rotate` addiert XYZ-Eulerwinkel in Grad (Y nach oben), keine lokale Quaternionrotation. Scale ist ein positiver einheitlicher Faktor. Direkte Änderungen sind für dynamische PhysX-Körper nicht erlaubt; Script-Transformationen werden beim Stoppen zurückgesetzt.
- `Raycast` und `OnContact` arbeiten wie bisher. `Physics()` bietet zusätzlich Impulse, Drehmoment für dynamische Boxen, Masse/Dämpfung/Gravitation je Körper, Sleep/Wake, Instanzschalter für Kinematik und Kollisionsbeteiligung, eine Level-Bodenabfrage, Teleport, kinematische Bewegung sowie gefilterte Strahl-, Form- und Überlappungsabfragen. Aufrufregeln, Rückgabewerte und die Demos **Moving Platform** und **Trigger Relay** stehen in [PhysicsAPI.md](docs/PhysicsAPI.md).
- `IsKeyDown`/`IsKeyPressed`/`IsKeyReleased` verwenden GLFW-Tastencodes ohne einen Window-Pointer zu exportieren. Die Play-Eingabe gilt nur bei fokussiertem, nicht minimiertem Fenster. Die erste feste Aktualisierung erhält gesammelte Flanken und Cursor-Delta, weitere Schritte desselben Frames nur den gehaltenen Zustand und die Position. Der Frame-Callback sieht die Flanken und das Delta seines Frames.
- `PlaySound`, `StopSound` und `SetSoundVolume` verwenden vorhandene Audioquellen des GameObjects. `EmitAudioEvent` sendet ein Ereignis an passende Quellen. `GetAnimationState` liefert Clip, Zeit, Speed-Multiplikator und Pause. `PlayAnimation` übernimmt die Ausgabe des Idle/Walk/Run-/Action-Mixers bis zum Ende der Play-Sitzung. `StopAnimation` friert die aktuelle Pose ein; ein nicht wiederholter Clip hält an seinem Ende. Keine generische Blend-/Transition-API. `Log` schreibt in die Engine-Konsole. Die `ScriptContext`-Referenz ist nur während des Callbacks gültig.

Im Play-Modus blendet `context.Rendering().SetVisible(id, false)` nur das Modell einer einzelnen Instanz aus. Das GameObject bleibt aktiv; Physik, Audio und Animation laufen weiter. `SetMaterialColor(id, rgb)` multipliziert die vorhandene Modellfarbe pro Instanz mit einem linearen RGB-Tint; `(1, 1, 1)` stellt das Original wieder her. Nebel und Umgebungslicht lassen sich f?rs laufende Spiel ?ber `SetEnvironmentOverrides` steuern. Siehe [Rendering API](docs/RenderingAPI.md).

Die [Game UI](docs/GameUI.md) ist ein eigenständiges Vulkan-Overlay mit Editor und Play-Demo. `context.UI()` verwendet szenengebundene Handles und stellt Button-Klicks sowie Checkbox- und Slider-Änderungen über `OnEvent` zu, auch in Pause. `GetChecked`/`SetChecked` und `GetSliderValue`/`SetSliderValue` arbeiten auf der Play-Kopie; Script-Schreibzugriffe bleiben stumm. `SubscribeValueChanged` liefert `bool` für Checkboxen, `float` für Slider und `std::string` für Textfelder. `SubscribeSubmit(id)` liefert für Textfelder `UI.Submit` mit dem aktuellen UTF-8-Text, auch in Pause. `GetUIText`/`SetUIText` lesen und ändern den Play-Wert (maximal 256 Bytes, einzeilig); Script-Schreibzugriffe bleiben stumm. Tab/Shift+Tab, Tastaturbedienung und `UI().SetFocus(id)` sind in Play verfügbar; von der UI übernommene Tasten erreichen die Gameplay-Eingabe nicht. Modale Spielmenüs unterstützen zudem Steuerkreuz und A am Gamepad. `SubscribePointer(id)` meldet Maus-Hover-Wechsel auf Buttons, Checkboxen, Slidern und Textfeldern als `UI.PointerEnter` und `UI.PointerExit` über `OnEvent`, auch in Pause. Dabei bleiben Klick- und Wertabonnements unabhängig. `UI().SetImage(id, ref)` übernimmt eine typisierte PNG-/JPEG-Referenz aus dem vorhandenen Play-UI-Katalog; Details und Beispiel: [Script-Properties](docs/ScriptProperties.md#typisierte-texturreferenzen-phase-21g).

Unter **Project > Project Settings > Layer Collisions** lassen sich Kontakte und Trigger zwischen zwei Layern im Play-Modus abschalten. Die Einstellung ist symmetrisch und gilt auch für zwei Objekte desselben Layers. Alte Projekte erlauben alle Paare. Levelmesh, PhysX-Abfragen und Editor bleiben unverändert. Details zum verzögerten `SetLayer` und ein manueller Prüfablauf stehen in der [Physik-Dokumentation](docs/PhysicsAPI.md#project-layer-collisions).

Play-Kameras können Modellinstanzen nach Gameplay-Layer filtern: `context.Camera().SetVisibilityMask(scripting::LayerBit(0) | scripting::LayerBit(31))`. Die Maske wird pro Play-Kamera gehalten und zusätzlich zum Modell-Draw-Flag ausgewertet. Script-Overrides verändern weder Physik noch den gespeicherten Szenenzustand. Die Ausgangsmaske pro Kamera lässt sich im Inspector unter **Camera: Play Model Layers** speichern. Details und Demo: [Kamera-API](docs/CameraAPI.md#model-visibility-by-layer).

Die [Navigations-API](docs/NavigationAPI.md) bietet begrenzte, lesende Wegabfragen auf den begehbaren Dreiecken des Play-Levels. Optional folgt ein passender kinematischer PhysX-Körper der Route mit Collider-Sweeps. `SetClearDestination(...)` prüft einen Kandidaten vor Bewegungsbeginn; `SetAlternateDestination(...)` sucht bei blockierten Segmenten auf den vorhandenen Dreiecksübergängen weiter. Mit `SetReplanOnBlock(true)` ist ein automatischer Versuch pro Ziel möglich; `SetReplanInterval(...)` erlaubt zeitgesteuerte Wiederholungen. `SetObstacleLookahead(...)` kann vor einem Hindernis auf dem nächsten geraden Wegabschnitt bremsen. `SetLocalDetours(true)` erlaubt der Alternativsuche einen seitlichen Umweg über bis zu acht gemeinsam genutzte begehbare Kanten. Mit `SetProactiveDetours(true)` kann ein Vorschautreffer schon während der Fahrt eine Umwegsuche auslösen. **Debug Shape Demo** kann Wege zeichnen und die kinematische Bewegung demonstrieren. Unter **Inspector > Script Navigation** lassen sich Tempo, Stoppabstand, Anfahr- und Bremsrampen sowie die optionale Drehgeschwindigkeit pro Objekt voreinstellen.

### Demo: Schaden als Gameplay-Ereignis

Im Projekt `demo` **Event Health** an einem Objekt mit Tag `Target` und einer Integer-Variable `Health` (z. B. `100`) anbringen. **Damage Dealer** einem zweiten Objekt zuweisen. Im Play-Modus sendet `G` den Wert `25` als `TakeDamage` an das erste passende Objekt. `EventHealth` verarbeitet den typisierten Wert und sendet beim Erreichen von null `ActorDied`. Der Zustand bleibt auf die Play-Sitzung beschränkt. Die Beispiele werden in der Headless-DLL-Matrix mitgebaut; der Editor-Workflow wurde nicht interaktiv geprüft.

### Demo: Prefab instanziieren

Im Projekt `demo` zuerst `Voxel.glb` in die Szene laden. **Prefab Spawner** an ein anderes Objekt h?ngen und im Play-Modus **P** dr?cken. Das Script instanziiert `Target.prefab` zwei Einheiten vor dem Objekt. Die Editor-Bedienung sowie die Grenzen des Formats stehen in [PrefabSystem.md](docs/PrefabSystem.md).

### Debugger

Debug und Release erzeugen DLL-Symbole. **Tools > Generate Script Debugger Profile** erzeugt auf Wunsch eine lokale `.vcxproj.user` für das aktuell laufende Engine-Executable. Eine vorhandene Benutzerdatei wird nicht geändert. Alternativ die passende `GameScripts.sln` öffnen, **Debug > Attach to Process…** mit Code-Typ **Native** auf den Engine-Prozess anwenden und die Play-Sitzung starten. In **Debug > Windows > Modules** die aktive `GameScripts.loaded.<PID>.<Generation>.dll` wählen und bei Bedarf **Load Symbols** mit `GameScripts.loaded.<PID>.<Generation>.symbols/GameScripts.pdb` verwenden. Der PDB-Name bleibt unverändert, auch wenn ein neuer Build das PDB im normalen Ausgabeverzeichnis ersetzt. Native Zugriffsverletzungen bleiben Prozessfehler.

### Cursor-Bearbeitung in Game-UI-Textfeldern

Spieler können in einem fokussierten TextInput mit Pfeiltasten sowie Pos1/Ende navigieren und mit Rücktaste/Entf vor bzw. hinter dem Cursor löschen. Die Bearbeitung verwendet UTF-8-Skalargrenzen. Nur geänderte Werte erzeugen `UI.ValueChanged`; Enter liefert weiterhin `UI.Submit`, auch bei Spielpause. Umschalt plus Navigation erweitert die Auswahl; Strg+A markiert alles, Strg+C kopiert, Strg+X schneidet bei erfolgreichem Zwischenablage-Zugriff aus, Strg+V fügt ein. Ungültiger oder zu langer Zwischenablagetext wird komplett abgewiesen. `SetUIText` bleibt stumm: Ein neuer Wert setzt den Cursor ans Ende und verwirft die Auswahl; ein identischer Wert erhält beides. Kein ABI- oder Szenenformatwechsel. Bedienung und Grenzen: [GameUI.md](docs/GameUI.md).

### Dropdown in der Game UI

Mit `UI().GetDropdownOption(id)` und `UI().SetDropdownOption(id, index)` lesen oder setzen Scripts den nullbasierten Index. Programmatische Schreibzugriffe sind stumm. Eine geänderte Benutzerauswahl liefert `UI.ValueChanged` mit einem `int`, auch bei Spielpause. Bestehende Szenen bleiben lesbar; Script-DLLs müssen für ABI 61 neu gebaut werden. Bedienung und Beispiel: [GameUI.md](docs/GameUI.md).

### Scroll View in der Game UI

Im Editor lassen sich Scrollbereiche mit sichtbarer Größe, Inhaltshöhe und optionaler Inhaltsbreite anlegen. Bei horizontalem Überlauf ist der untere Scrollbalken ziehbar; die Script-API steuert weiterhin die vertikale Achse. Mausrad und Ziehen des Scrollbalkens funktionieren auch in Pause, und abgeschnittene Controls sind nicht per Maus oder Tab aktivierbar, soweit sie vollständig außerhalb des sichtbaren Bereichs liegen. Scripts lesen Position und Obergrenze mit `UI().GetScrollY(id)` und `UI().GetScrollMaxY(id)` und setzen die Position stumm mit `UI().SetScrollY(id, offset)`. Voraussetzung ist ein sichtbarer Play-Layoutbereich. Scrollpositionen werden nicht gespeichert; vorhandene DLLs für ABI 61 neu bauen. Details und Demo: [GameUI.md](docs/GameUI.md).

## Voraussetzungen und Tests

Benötigt werden **Visual Studio 2022** bzw. für reine Builds die **Build Tools**, das **C++-Toolset v143**, ein Windows SDK und die GLM-Header aus dem Vulkan SDK (`VULKAN_SDK`). CMake und eine manuelle Angabe des Visual-Studio-Pfads sind nicht mehr nötig. Die Engine verwendet denselben Arbeitsordner wie für ihre Assets (`GameEngine`, mit `projects/` und `src/`).

Scripts sind nativer Code und laufen ohne Sandbox im Editorprozess. Nur Projekte bauen und starten, deren Code du vertraust. Rebuild und Projektwechsel finden außerhalb von Play statt; laufende Komponenten werden nicht live ausgetauscht.

In einer **x64 Native Tools Command Prompt for VS 2022** aus dem Ordner `GameEngine` ausführen:

```bat
tests\RunScriptingTests.cmd
```

Der Headless-Lauf startet auch eine echte PhysX-Szene ohne Renderer (Impulse, Drehung, Schlafzustand, Teleport, Bodenabfrage und kinematisches Ziel sowie Strahl-, Shape-, Overlap-, Collision- und Trigger-Tests mit Box, Kapsel, Kugel und Levelmesh über die Produktionsbindung). Die gebündelten PhysX-Debug-DLLs werden dafür aus `libs/physx` verwendet. Er prüft außerdem die Erzeugung von Projekten und Vorlagen, Build-Erfolg und -Fehler, Abbruch, falsche ABI und DLL, externen Build-Lock, Debounce, Property-Roundtrip, die echte Instanz-Undo-/Redo-Historie und die Lifecycle-Reihenfolge mit einem Test-Host. Dazu kommen abgelaufene API-Wrapper, Runtime-Aktivierung und Clone/Destroy, Projektkatalog und Layer-Raycast-Weiterleitung, Play-Hierarchie und Transformationsmathematik, Prefab-Dateien und Queue-Lifecycle sowie Gameplay-Events. Schadensablauf, Prefab-Anforderung, Trigger-Weiterleitung, Action Jump, Timed Prefab Spawner, Third Person Camera, Save Position, Audio Cue und Animation Cue werden mit echten Demo-Komponenten in einer geladenen DLL getestet. Separate Headless-Tests decken Eingabeflanken, Timer, Zeitsteuerung mit echter PhysX-Szene, Play-Kamera-Isolation und die atomare Slot-Ersetzung ab. Der Audio-Headless-Test mischt echte Miniaudio-PCM-Daten ohne Ger?t und verwendet einen lokal erzeugten WAV-Ton. Die Szenentests prüfen Assetvalidierung, den sicheren Wechsel und Reload, veraltete Handles, PhysX-Neuregistrierung und die echte Demo-DLL mit **Scene Switch**. Die Debug-Tests decken Geometrie, Kategorien, Dauer, Batch-Limits, Szenenwechsel und die geladene Demo-Komponente **Debug Shape Demo** ab. Der Testlauf startet keine IDE.

| Abnahme | Status |
| --- | --- |
| Script-DLLs: Debug/Release × x64/Win32 | Alle vier gebaut, jeweils mit PDB; nur die zum Test-Host passende Debug-x64-DLL wurde geladen. |
| Engine: Debug/Release x64 | Beide per VS-2022-MSBuild gebaut. |
| Engine: Debug/Release Win32 | Beide aufgerufen; nicht linkbar mit den mitgelieferten x64-Bibliotheken. Für Win32 müssen `EngineGlfwLibDir`, `EngineAssimpLibDir`, `EngineYamlLibDir` und `VulkanLibraryDir` auf entsprechende x86-Bibliotheken zeigen. |
| Kein VS / nur Build Tools | Kontrollierte Discovery-Ergebnisse im Headless-Test; nicht durch Deinstallation geprüft. |
| Interaktives VS / ImGui / Debugger / echter PhysX-, Audio- und Animations-Spielbetrieb | In diesem Lauf nicht interaktiv geprüft. |

Opt-in: `tests\RunScriptingTests.cmd --visual-studio` öffnet zwei temporäre Solutions mit gleichem Dateinamen, springt anhand einer absichtlich erzeugten Compilerdiagnose zu einer Unicode-Datei und Zeile und verwendet anschließend die erste Solution erneut. Der Test lässt alle IDE-Fenster offen. Für die manuelle Abnahme zusätzlich mit einer nicht gestarteten IDE beginnen, eine passende bereits offene Solution verwenden, eine temporär beschäftigte IDE testen (Dialog öffnen, wieder freigeben), den Doppelklick in der echten Script Build Console und native Breakpoints samt Symbolauflösung prüfen. Diese Schritte nicht gegen laufende IDE-Sessions erzwingen.

Siehe auch [Abnahme-Checkliste für Phasen 4 bis 9](SCRIPTING_ROADMAP.md).
