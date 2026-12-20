# Audio in GameEngine

## Setup im Inspector

1. Ein GameObject im Edit-Modus auswaehlen und **Inspector > Audio Sources** oeffnen.
2. Einen eindeutigen Namen vergeben (z. B. `greeting`), **Add Source** klicken und unter **Choose Audio File...** eine WAV-, Ogg-Vorbis-, MP3- oder FLAC-Datei zuweisen.
3. Einen Typ waehlen: **3D Sound** fuer Effekte, **3D Dialog** fuer Stimmen aus der Szene, **2D Dialog** fuer positionsunabhaengige Sprache oder **2D Music** fuer Hintergrundmusik. 2D-Quellen behalten ihr Stereo-Signal.
4. **Preview** spielt die Quelle einmal ab. **Play on entering Play mode** startet sie beim Wechsel in den Play-Modus (standardmaessig F8); **Loop** wiederholt sie dort. Die Einstellungen werden mit der Szene gespeichert. Relative Pfade beziehen sich wie andere Assets auf das Arbeitsverzeichnis der Engine.

Die Playlist unter **Music & Sound** verwendet Dateien aus `assets/music`. Musik, Effekte und Dialoge haben eigene Lautstaerkeregler. **Save Config** speichert alle drei Lautstaerken und den im Inspector gewaehlten Titel pro Szene. Beim Laden wird der Titel vorausgewaehlt, aber nicht automatisch abgespielt. Die Playlist wird weiterhin aus `assets/music` gelesen. Musik aus der Playlist und eine als GameObject-Quelle konfigurierte Musik koennen gleichzeitig laufen; normalerweise nur eine davon verwenden.

## Gameplay-Code

`ModelInstanceCamData::micAudioManager` verweist auf den vom Fenster verwalteten `AudioManager`. Auf dem Spielthread mit der `std::shared_ptr<AssimpInstance>` des GameObjects und dem Namen aus dem Inspector arbeiten:

```cpp
#include "AudioManager.h"

if (auto* audio = sceneData.micAudioManager) {
    audio->setSourceVolume(npc, "greeting", 0.8f);
    audio->playSource(npc, "greeting");
}
```

`playSource` reiht den Start fuer den naechsten Szenen-Update ein. Eine erneute Anforderung startet denselben Clip neu; verschiedene benannte Quellen koennen parallel spielen. Mit `stopSource(*npc, "greeting")` stoppen und mit `resetSourceVolume(*npc, "greeting")` zum Inspector-Wert zurueckkehren. Der Laufzeitwert ersetzt den linearen Quellpegel (0 bis 2), nicht aber dessen Entfernungsabfall, die Wanddaempfung oder den Dialogregler.

## 3D-Akustik

Die aktive Kamera ist der Hoerer. Distanzen und Quelloffsets werden als Meter interpretiert. Der volle Distanzpegel gilt bis zur Mindestdistanz, danach wird der Klang leiser und bis zur Maximaldistanz ausgeblendet. Der Doppler-Faktor `0` schaltet die Tonhoehenverschiebung ab. Der Quelloffset liegt in Weltachsen; fuer eine Stimme kann er z. B. auf Kopfhoehe gesetzt werden.

Steam Audio berechnet den direkten Schallpfad mit HRTF (besonders gut ueber Kopfhoerer hoerbar), Luftabsorption und frequenzabhaengiger Wandtransmission. PhysX tastet die Sichtbarkeit mit mehreren Strahlen ab. Levelgeometrie blockiert auch in der Editor-Vorschau; im Spiel koennen zusaetzlich solide Simulations-Collider blockieren. Trigger und reine Abfrageformen sind keine akustischen Waende. Ohne Materialzuordnung nutzt die Transmission ein allgemeines Wandprofil. Wanddicke, Reflexionen und Raumhall sind nicht Teil dieses Audiopfads. PhysX-Wandabfragen sind im x64-Build verfuegbar.

## Ereignisse, Varianten und akustische Levelmaterialien

**Schritte einrichten:** Im GameObject-Inspector unter **Sound Assets (scene)** ein Asset anlegen, z. B. `steps.default`, und mit **Add Variant...** mehrere kurze Samples hinzufügen. Unter **Audio Sources** eine 3D-Quelle anlegen, das Asset zuweisen und das Ereignis `footstep` einstellen. Für getrennte Dateien zwei Quellen mit `footstep.walk` und `footstep.run` anlegen. Ohne Animationsmarker werden beim Gehen/Laufen am Boden Schritte in einem festen Rhythmus ausgelöst. Die bisherige Schrittspur des gesteuerten Charakters dient im Play-Modus als Fallback, wenn keine eigene Schrittbindung existiert.

| Bindung | Auslösung |
| --- | --- |
| `enter.walk`, `leave.run`, `enter.jump`, `enter.punch` usw. | Beginn/Ende eines Bewegungs- oder Aktionszustands |
| **Loop while activity** | Startet beim Eintritt; stoppt beim Verlassen des Zustands |
| `land` | Übergang von der Luft zum Boden |
| `collision.begin`, `collision.object`, `collision.level` | Neuer PhysX-Kontakt, nicht jeden Frame während eines bestehenden Kontakts |
| `trigger.enter`, `trigger.exit` | Überlappungsbeginn/-ende am Trigger-GameObject |
| Beliebiger eigener Name | Animationsmarker oder `audio->emitEvent(instance, "door.open")` |

Unter **Animation Audio Events** Clip, normalisierte Phase (0 = Anfang, 1 = Ende) und Ereignisname einstellen. Marker werden auf dem dominanten Clip ausgewertet; Schrittmarker können den automatischen Schrittrhythmus für den Clip ersetzen. **Trigger Event** löst das Ereignis zum Testen im Editor aus. Ein Event kann mehrere verschiedene benannte Quellen starten. Wird dieselbe Quelle erneut ausgelöst, startet sie neu. Das Sound-Asset legt nur die Dateien fest; Lautstärke, Position, Ereignisse und Wiedergabezustand bleiben pro GameObject-Quelle getrennt. Bei mehreren Varianten wird eine direkte Wiederholung nach Möglichkeit vermieden.

**Oberflächen:** Ein Level in der Hierarchie auswählen. Im Inspector das importierte Material aufklappen, **Configure surface** klicken und ein **Footstep asset** zuweisen. Dieses Asset ersetzt bei automatischen Schritt-Events das Standard-Asset der Quelle. Ist kein Oberflächen-Asset vorhanden, gilt weiterhin die normale Quelle. **Transmission** regelt die Durchlässigkeit für tiefe, mittlere und hohe Frequenzen; Presets für Beton, Holz, Metall, Glas und Stoff sind Startwerte. Die jeweils zuerst getroffene Oberfläche pro Schallstrahl bestimmt die Durchlässigkeit. Der farbige Drahtgitter-Overlay zeigt die konfigurierten Flächen des ausgewählten Levels, ohne ihre sichtbaren Texturen zu verändern. Für importierte Modelle mit nur einem Material gilt das Profil für das gesamte Material; die Zuordnung ist nicht pro einzelnem Dreieck editierbar. Akustische Oberflächen und Assets werden in der Szenen-YAML gespeichert. Reflexionen und Raumhall werden dadurch nicht simuliert.

**Reichweiten:** **Show 3D source ranges** blendet beim ausgewählten GameObject an jeder 3D-Quelle eine grüne Mindestdistanz und eine orange Maximaldistanz ein. Die Kreise verwenden denselben Weltachsen-Offset wie die Klangquelle.
