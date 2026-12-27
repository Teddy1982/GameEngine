# Navigation: Wegabfragen im Play-Modus

`context.Navigation().FindPath(start, end, maxVerticalDistance = 1.0f)` berechnet einen Weg auf den begehbaren Dreiecken der geladenen Levelmeshes. Die Abfrage bewegt oder dreht kein GameObject und ist unabhängig vom Legacy-Schalter **Enable Navigation**. Sie benötigt keinen Nav-Agent am aufrufenden Objekt.

| Parameter / Ergebnis | Bedeutung |
|---|---|
| `start`, `end` | Endpunkte in Weltkoordinaten. X/Z müssen über oder unter einer begehbaren Fläche liegen; es gibt kein horizontales Einrasten. Bei übereinanderliegenden Flächen gilt je Endpunkt die vertikal nächste Fläche innerhalb der Toleranz (bei exaktem Gleichstand die erste Fläche in Mesh-Reihenfolge). |
| `maxVerticalDistance` | Maximaler Abstand auf der Y-Achse nach oben oder unten, endlich und zwischen `0` und `100` Welt-Einheiten. |
| Rückgabe | Kopierte `std::vector<glm::vec3>` in Laufrichtung mit projiziertem Start, bei Dreieckswechseln den Kantenmitten und projiziertem Ziel. Identische projizierte Endpunkte im selben Dreieck ergeben einen Wegpunkt. Das Ergebnis ist weder geglättet noch garantiert der geometrisch kürzeste Weg. |
| Leerer Vektor | Ungültige Eingaben, keine geeignete Fläche, kein verbundener Pfad, überschrittenes Limit, kein aktiver Play-Level oder abgelaufener/ungültiger Callback. |

Die Engine verwendet die Einstellung **Max Ground Slope** des Levels, korrigiert die Dreiecksorientierung bei gespiegelten Level-Transformationen und verwirft degenerierte, zu steile und nach unten gerichtete Dreiecke. Ein Übergang benötigt eine vollständige gemeinsame Kante mit identischen Weltkoordinaten und genau zwei entgegengesetzt orientierten begehbaren Kantenbesitzern. Ecken, überlappende Etagen und anders unterteilte oder fast aneinanderliegende Kanten verbinden sich nicht automatisch. Das ist eine Wegabfrage für einen Punkt; sie prüft weder Agentenradius noch Hindernisse, Headroom, Stufenübergänge oder physische Bewegung. Für kinematische Bewegung siehe unten; die Wegabfrage selbst prüft keine Durchgangsbreite.

Die Engine erstellt den CPU-Graphen beim Neuaufbau der Leveldaten. Play hält eine unveränderliche Momentaufnahme; die bestehenden Play-Varianten teilen dieselben Levelmeshes. Beim Szenenwechsel und Stop leert die Runtime den Anfrage-Cache. Abfragen sind synchron und nur im aktuellen aktiven Script-Callback auf dem Game-Thread gültig. Limits: 32.768 Eingabedreiecke für den Graphen (kein partieller Graph), 4.096 expandierte Dreiecke und maximal 256 Wegpunkte pro Abfrage. Bis zu vier Cache-Misses in einem Play-Frame bzw. beim Start eines Szenenskriptsatzes werden ausgeführt. Die letzten 32 ausgeführten Abfragen werden anhand identischer Endpunkte und Toleranz Play-szenenweit wiederverwendet, einschließlich leerer Ergebnisse; Budget-Ablehnungen werden nicht gespeichert. Für bewegte Ziele nur bei relevanten Positionsänderungen erneut abfragen. Die Engine übergibt keine Vulkan-/PhysX-Ressourcen an Scripts.

## Beispiel: Pfad anzeigen

```cpp
void Example::OnStart(scripting::ScriptContext& ctx) {
    const auto path = ctx.Navigation().FindPath(ctx.GetActorLocation(), {10, 0, 5});
    const glm::vec3 offset(0, 0.05f, 0);
    for (std::size_t i = 1; i < path.size(); ++i) {
        ctx.Debug().DrawLine(path[i - 1] + offset, path[i] + offset,
            scripting::ScriptDebugStyle{.color={0.25f,1,0.8f}, .duration=5,
                                        .category=scripting::ScriptDebugCategory::Navigation});
    }
}
```

Für die vorhandene Demo-Komponente **Debug Shape Demo** kannst du `PreviewNavigation` aktivieren und `NavigationDestination` einstellen. Platziere das Objekt und sein Ziel über einem zusammenhängenden geladenen Levelmesh, jeweils höchstens eine Einheit von der Oberfläche entfernt. Aktiviere im Editor **View → Script Debug → Draw in Play** und die Kategorie **Navigation**. Der Pfad bleibt fünf Sekunden skalierter Spielzeit sichtbar; die Debug-Zeichenqueue hat ein eigenes Kapazitätslimit. Bei langen Routen daher ggf. weniger Segmente zeichnen. Es ist kein neuer Debug-Renderer erforderlich.

Script-DLLs müssen für die [aktuelle ABI](ScriptingAPI.md#abi-and-lifetime) neu gebaut werden. Die automatisierten Tests führen den Graphen auf CPU-Levelgeometrie und die Beispielkomponente aus einer geladenen DLL aus. Eine interaktive Abnahme des Levelimports und der Pfaddarstellung ist separat erforderlich.

## Kinematischer Pfadfolger (16B)

```cpp
void Example::OnStart(scripting::ScriptContext& ctx) {
    auto nav = ctx.Navigation();
    if (!nav.SetNavigationEnabled(true)) return;
    if (!nav.SetDestination({10, 0, 5})) nav.SetNavigationEnabled(false);
}
```

Voraussetzungen: in Play ein bereits in PhysX registrierter, im Modell **als kinematisch** konfigurierter Körper mit aktivem Box-, Kapsel- oder Kugel-Simulationscollider und aktivierter Level-Kollision. Es muss ein gekochtes PhysX-Level vorhanden sein. Das Objekt darf nicht in einer Hierarchie sein und keine explizite kinematische Pose steuern. Die gesamte Engine hat pro Play-Welt maximal 32 gleichzeitig beanspruchte Pfadfolger. Die vorhandene Collider-Größe, Skalierung, Orientierung und der Collider-Offset werden verwendet; die Körperform wird nicht verändert.

| Methoden | Verhalten |
|---|---|
| `SetNavigationEnabled(true/false)` | Beansprucht bzw. gibt die Bewegungssteuerung frei. Der erste aufrufende aktive Script-Slot besitzt die Steuerung; andere Slots können lesen, aber nicht ändern. Ein erneutes Einschalten im Besitz desselben Slots ist zulässig. Ausschalten verwirft den Weg. |
| `SetDestination(end[, maxVerticalDistance])` | Plant synchron mit dem Budget und der Projektion von `FindPath`. `false` lässt eine vorhandene Route unverändert. Der vertikale Abstand der Objektposition zur projizierten Startfläche bleibt beim Folgen erhalten. |
| `GetDestination`, `GetCurrentPath`, `HasPath` | Ursprünglicher Zielwert, Kopie aller Bodenwegpunkte, bzw. Existenz einer Route. Auch im Zustand `Reached` bleiben diese bis zur Freigabe oder Ersetzung verfügbar. |
| `GetState`, `IsNavigationEnabled`, `HasReachedDestination` | `Disabled`, `Idle`, `Moving`, `Stopped`, `Blocked`, `Reached`. Ein leerer Route-Request oder ein ungültiger Callback startet keine Bewegung. |
| `SetSpeed`, `SetStoppingDistance`, `GetRemainingDistance` | Tempo in Welteinheiten pro skalierter Sekunde `(0,20]`, Standard `3`; Stoppabstand entlang der Route `[0,10]`, Standard `0.05`. Die Restlänge reicht bis zum projizierten Ziel, enthält also auch den beim Anhalten verbleibenden Abstand. Ohne Route leer. |
| `Stop`, `Resume` | Stoppt bzw. setzt den vorhandenen Weg fort. `Resume` ist für `Stopped` oder `Blocked` bestimmt. Das Hindernis wird beim nächsten Schritt erneut geprüft. Kein automatischer Umweg. |

Die Engine prüft vor jedem PhysX-Teilschritt die Bewegung mit einem Sweep des tatsächlichen Colliders. Solide Level- und Objektcollider blockieren. Trigger, reine Query-Formen und ausgeschaltete Simulationsformen blockieren nicht. Initiale Überlappungen können einen Schritt verhindern; das Modell sollte mit etwas Abstand zum Boden platziert sein. Bei einem Treffer wird **kein Teil des Schritts** übernommen. Ohne optionalen `Turn speed` bleibt die Orientierung unverändert. Normale `SetDestination`-Aufrufe prüfen nicht im Voraus, ob die gesamte Route für den Körper breit genug ist. Für die optionale Vorabprüfung siehe unten. Der Pfadfolger ist kein Character Controller. Auch Kollisionen durch unabhängig bewegte Körper nach dem Sweep sind nicht ausgeschlossen.

Solange der Slot die Bewegung besitzt, sind Legacy-Bewegung und -Drehung, Script-Posen/Skalierung, Hierarchieänderungen und Script-Körperbefehle für dieses Objekt gesperrt. `Stop`, `Blocked` und `Reached` behalten den Besitz; `SetNavigationEnabled(false)` gibt ihn frei. Spielpause stoppt die PhysX-Schritte. Deaktivieren des GameObjects oder des steuernden Scripts, Fehler im steuernden Callback, Entfernen, Szenenwechsel und Ende von Play beenden die Steuerung spätestens vor weiterer Navigationsbewegung. Diese Einstellungen werden nicht in die Editor-Szene geschrieben. Es gibt keinen `IsPathPending`-Zustand, da die Planung synchron ist.

### Standardwerte im Inspector (16C)

Unter **Inspector > Script Navigation** kannst du pro GameObject **Speed** und **Stopping distance** einstellen. Eingaben mit Enter bestätigen; **Reset defaults** setzt `3.0` und `0.05` zurück. Die Bearbeitung ist nur im Edit-Modus möglich und unterstützt Undo/Redo. Eine Einstellung startet keine Bewegung: Erst ein berechtigter Slot übernimmt den Körper mit `SetNavigationEnabled(true)` und plant mit `SetDestination(...)`.

Die optionale YAML-Map `script-navigation: {speed: 4.5, stopping-distance: 0.3}` wird in `.acfg`, Play-Szenen und Einzelobjekt-Prefabs unterstützt. Bei fehlenden Feldern gelten die Engine-Standardwerte; eine ungültige Map fällt vollständig auf diese zurück. Defaults werden beim Erwerb der Steuerung kopiert. `SetSpeed` und `SetStoppingDistance` überschreiben nur den laufenden Besitz; nach Freigabe und erneutem Erwerb gelten wieder die gespeicherten Werte. Kein Einfluss auf **Enable Navigation** aus dem Legacy-System. Der tatsächliche PhysX-Collider bestimmt weiterhin Form, Abmessungen und Offset des Sweeps; dies ist kein eigener Radius-/Höhenregler oder eine automatische Hindernisvermeidung. SDK-ABI: 52.

In **Debug Shape Demo** aktiviert `FollowNavigation` den Pfadfolger für `NavigationDestination`; `PreviewNavigation` zeigt die geplante Route unabhängig davon an. Diese Optionen sind standardmäßig aus. Der Demo-Folger verwendet standardmäßig die Inspector-Werte. Interaktive Abnahme im Editor bzw. mit Vulkan steht noch aus.

### Optionale Beschleunigung (16D)

**Inspector > Script Navigation > Acceleration** oder `ctx.Navigation().SetAcceleration(value)` konfiguriert die Anlauframpe: `0` (Standard) bedeutet sofortiges Zieltempo, `[1, 100]` begrenzt den Tempoanstieg in Welteinheiten pro skalierter Sekunde zum Quadrat. Der Script-Aufruf liefert `false` bei ungültigem Wert, ungültigem Callback oder fehlendem Besitz und ändert den gespeicherten Wert nicht. Optionales YAML-Feld: `script-navigation: {speed: 4.5, stopping-distance: 0.3, acceleration: 8}`. Alte Dateien ohne das Feld behalten sofortiges Zieltempo. **Reset defaults** setzt auch Acceleration auf `0`.

Die Engine erhöht das Tempo pro PhysX-Teilschritt bis zum Zieltempo. Ein niedrigeres Zieltempo greift sofort. Die Rampe beginnt nach Routenwechsel, `Stop`, Blockade oder Ankunft wieder bei null; Pause friert sie ein. Der vorhandene Collider-Sweep und die Klemme am Stoppabstand bleiben unverändert. Zur optionalen Drehung siehe unten; automatische Umfahrung bleibt unimplementiert. In **Debug Shape Demo** bleibt `NavigationAccelerationOverride = -1` beim Inspector-Wert; `0` erzwingt sofortiges Tempo, ein Wert von `1` bis `100` demonstriert ein Script-Override.

### Bremsrampe vor dem Ziel (16E)

**Inspector > Script Navigation > Deceleration** oder `ctx.Navigation().SetDeceleration(value)`: `0` (Standard) deaktiviert die Bremsrampe, `[1, 100]` legt den Bremsparameter in Welteinheiten pro skalierter Sekunde zum Quadrat fest. Der Script-Aufruf liefert `false` bei einem ungültigen Wert, abgelaufenen Callback oder fehlendem Besitz. Bei Erfolg gilt der Wert nur für die laufende Steuerung. Optionales YAML-Feld: `script-navigation: {speed: 4.5, stopping-distance: 0.3, acceleration: 8, deceleration: 12}`. In **Debug Shape Demo** verwendet `NavigationDecelerationOverride = -1` den gespeicherten Inspector-Wert, `0` deaktiviert die Bremsrampe.

Vor jedem PhysX-Teilschritt begrenzt die Engine das Tempo anhand der verbleibenden Weglänge bis zum Stoppabstand, nicht anhand der Luftlinie. Die Klemme am nächsten Wegpunkt und der Collider-Sweep bleiben erhalten. Es ist eine Annäherungsrampe, keine globale Garantie für eine maximale Verzögerung: `Stop()`, eine Blockade, ein Routenwechsel oder ein herabgesetztes Zieltempo können die Bewegung unmittelbar abbremsen. Ein aktiver Weg wird bei Pause nicht fortgeschrieben. Es gibt keine Bremsplanung für Kurven und kein Umfahren von Hindernissen.

### Automatisches Drehen (16F)

**Inspector > Script Navigation > Turn speed (deg/s)** oder `ctx.Navigation().SetTurnSpeed(value)`: `0` (Standard) deaktiviert Drehung und behält die aktuelle Orientierung. `[1, 720]` begrenzt die Drehung pro skalierter Sekunde. Optionale YAML-Einstellung: `script-navigation: {turn-speed: 180}`. **Debug Shape Demo** demonstriert den Script-Override mit `NavigationTurnSpeedOverride`; `-1` nutzt den Inspector-Wert.

Voraussetzung ist genau ein Box-, Kugel- oder Kapselcollider an einem aufrechten GameObject; keine Hit Zones oder weiteren Formen. Seitliche und vertikale Collider-Offsets sind zulässig. Bei einem inkompatiblen gespeicherten Wert lehnt `SetNavigationEnabled(true)` die Übernahme ab. Bei einem ungültigen Wert, inkompatiblen Collider, abgelaufenen Callback oder fehlendem Besitz liefert `SetTurnSpeed` `false`; die Einstellung bleibt unverändert. `0` braucht keine Drehfreigabe. Der Script-Override gilt nur für den aktuellen Besitz.

Der Pfadfolger richtet die lokale +Z-Achse auf dem kürzesten Weg zur horizontalen Bewegungsrichtung aus. Er dreht nur bei einem akzeptierten Bewegungsschritt, nicht im Stand oder bei einem blockierten Sweep. Es wird nicht erst gedreht und dann gelaufen; bei Richtungswechseln kann sich das Objekt kurz seitwärts bewegen. Denselben kinematischen Zielzustand verwendet PhysX. Beim Ende von Play wird die ursprüngliche Rotation wiederhergestellt. Bei `0` bleibt die bisherige reine Translation erhalten. Geneigte Körper und mehrere Formen bleiben vom automatischen Drehen ausgeschlossen.

### Collider-geprüfte Routenannahme (16G)

```cpp
if (ctx.Navigation().SetNavigationEnabled(true)) {
    if (!ctx.Navigation().SetClearDestination(goal)) {
        ctx.Debug().LogWarning("No usable candidate route; existing route unchanged.");
    }
}
```

`SetClearDestination(destination[, maxVerticalDistance])` plant denselben Punktpfad wie `SetDestination` und prüft ihn vor der Annahme mit dem tatsächlichen primären Box-, Kapsel- oder Kugelcollider. Die Prüfung berücksichtigt dessen Orientierung, Offset und Skalierung sowie den vertikalen Startabstand zur Bodenfläche. Sie reicht bis zum projizierten Ziel, **auch wenn der konfigurierte Stoppabstand die Bewegung vorher beenden würde**. Feste Level- und Objektcollider blockieren. Trigger und reine Query-Formen nicht. Die Prüfung bewegt das Objekt nicht und ändert weder PhysX-Körper noch Editor-Daten.

Nur der steuernde Slot darf die Methode im aktuellen Game-Thread-Callback ausführen. `false` lässt die bisherige Route unverändert: z. B. bei einem blockierten Kandidaten, fehlendem Pfad, ungültigem Handle oder ausgeschöpftem Budget. Es gelten die vorhandenen Punktabfrage-Limits sowie höchstens 128 Collider-Prüfungen je Play-Frame (bzw. beim Start eines Scriptsatzes) und 256 Welteinheiten je Segment. Collider-Prüfergebnisse werden nicht gecacht. Ein akzeptierter Weg ist nur gegen den **aktuellen PhysX-Zustand** geprüft. Bewegliche Objekte können ihn danach blockieren; der Laufzeit-Sweep hält dann wie bisher an. Die API findet keine alternativen Wege, prüft keine durchgehende Bodenunterstützung und ersetzt keine NavMesh-Planung mit Durchgangsbreite. **Debug Shape Demo** demonstriert den Aufruf mit `RequireClearNavigation`.

### Alternativroute auf dem Levelgraphen (16H)

```cpp
if (ctx.Navigation().SetNavigationEnabled(true)) {
    if (!ctx.Navigation().SetAlternateDestination(goal)) {
        ctx.Debug().LogWarning("No collider-checked route found; existing route unchanged.");
    }
}
```

`SetAlternateDestination(destination[, maxVerticalDistance])` sucht auf den Mittelpunkten vorhandener, gemeinsamer Dreieckskanten. Die Suche verbindet nur Punkte im selben begehbaren Dreieck und verwirft Verbindungen, die der aktuelle primäre Collider im PhysX-Sweep nicht passieren kann. So kann sie z. B. eine niedrige Decke seitlich umgehen, wenn die Level-Triangulierung seitliche Übergänge anbietet. Ein blockierter oder nicht prüfbarer Kandidat ersetzt die aktuelle Route nicht. `FindPath`, `SetDestination` und `SetClearDestination` bleiben unverändert. In **Debug Shape Demo** demonstriert `TryAlternateNavigation` den neuen Aufruf, wenn `FollowNavigation` aktiv ist.

Die Suche läuft synchron im Game-Thread-Callback des steuernden Script-Slots. Sie teilt das Frame-Budget der nicht gecachten Punktabfragen (maximal vier Suchen) und die 128 PhysX-Prüfungen pro Frame mit `SetClearDestination`. Pro Aufruf gelten zusätzlich maximal 96 Collider-Prüfungen, 4.096 expandierte Knoten, 256 Wegpunkte und 256 Welteinheiten je geprüftem Segment. `false` kann auch bedeuten, dass das Budget erschöpft ist oder das grobe Mittelpunktnetz keinen passenden Umweg anbietet. Es gibt keinen Cache für PhysX-Ergebnisse, keine Garantie, dass beliebige Engstellen, Stufen oder Durchgänge gefunden werden. Die Laufzeit-Sweeps bleiben aktiv.

### Einmalige automatische Neuplanung (16I)

```cpp
const auto nav = ctx.Navigation();
if (nav.SetNavigationEnabled(true)) {
    nav.SetReplanOnBlock(true);
    nav.SetAlternateDestination(goal);
}
```

`SetReplanOnBlock(true)` ist standardmäßig aus und gilt nur während der laufenden Steuerung. Der Aufruf liefert `false` bei fehlendem Besitz, fehlendem Levelgraphen oder abgelaufenem Callback. Ein abgelehnter Bewegungsschritt setzt den Zustand auf `Blocked` und merkt höchstens einen automatischen Versuch pro explizit angenommenem Ziel vor. Nach den Script-Updates eines späteren unpausierten Frames sucht die Engine mit der vorhandenen Alternate-Suche zum selben Ziel und mit derselben Projektionstoleranz. Der Versuch läuft auf dem Game-Thread außerhalb der PhysX-Teilschritte. Ist das Framebudget bereits vollständig belegt, bleibt der Versuch vorgemerkt. Schlägt eine ausgeführte Suche fehl, bleibt der bisherige Pfad im Zustand `Blocked` erhalten; es wird nicht in einer Schleife neu gesucht.

`Stop()`, `Resume()`, `SetReplanOnBlock(false)`, Freigabe und ein erfolgreich ersetzter Zielauftrag verwerfen einen wartenden Versuch. Ein erfolgreich explizit gesetztes Ziel erlaubt einen neuen Versuch. Ein deaktivierter oder entfernter Script-Slot erhält keine Neuplanung. Pause verschiebt den Versuch. **Debug Shape Demo** demonstriert den Schalter mit `ReplanNavigationOnBlock`. Die Debug-Pfadlinien zeigen weiterhin nur die beim Start gezeichnete Momentaufnahme.

### Drehprüfung für Boxen und versetzte Collider (16J)

Bei mittig sitzenden Kugeln und aufrechten Kapseln bleibt die bestehende direkte Sweep-Prüfung erhalten. Dreht eine Box oder ein seitlich versetzter Collider, prüft PhysX eine konservative Box-Hülle in mittlerer Schrittausrichtung, die das Volumen während der gesamten Drehung abdeckt. Schlägt die Prüfung fehl, wird weder die Translation noch die Rotation übernommen. Die Hülle kann in engen Passagen einen tatsächlich möglichen Schritt ablehnen. Sie ist keine allgemeine PhysX-Rotationsabfrage. Seit **16K** wird die Hülle je horizontaler Achse aus dem gesamten Winkelintervall berechnet; bei Kugeln und aufrechten Kapseln muss dabei nur der seitliche Offset zusätzlich berücksichtigt werden. Das reduziert Fehlablehnungen gegenüber der bisherigen gleichmäßigen Vergrößerung, hebt sie aber nicht vollständig auf.

Bei `SetClearDestination`, `SetAlternateDestination` und automatischer Neuplanung prüft die Engine für diese Formen mit aktiver Drehung konservativ **alle** Ausrichtungen um die Hochachse, weil die genaue Orientierung entlang der geplanten Route nicht vorab bekannt ist. Ohne Drehung wird wie bisher der reale Collider in seiner aktuellen Ausrichtung geprüft. 16J und 16K haben die Script-ABI nicht geändert.

### Zeitgesteuerte Neuplanung (16L)

`ctx.Navigation().SetReplanInterval(0.5f)` lässt den steuernden Script-Slot blockierte Routen nach jeweils mindestens einer halben skalierten Spielsekunde neu prüfen. Gültig sind `0` (Standard, keine periodischen Versuche) oder `[0.25, 10]` Sekunden. Positive Werte brauchen einen Play-Levelgraphen. Ungültige Werte, fehlender Besitz oder ein abgelaufener Callback ergeben `false`, ohne den Zustand zu ändern. Die Einstellung ist nicht persistent. In **Debug Shape Demo** demonstriert `NavigationReplanInterval` den Aufruf.

Ein positives Intervall hat Vorrang vor `SetReplanOnBlock`. Auch der erste Versuch wartet das Intervall ab. Versuche laufen nach dem Script-Update und nutzen die vorhandenen Framebudgets; es werden keine verpassten Versuche nachgeholt. Bei Fehlschlag bleibt die Route `Blocked` und der nächste Versuch wartet erneut. Pause und eingefrorene Spielzeit halten die Wartezeit an. Stop, Resume, Zielersatz und Freigabe verwerfen wartende Arbeit. Ein neues positives Intervall startet bei `Blocked` die Wartezeit neu; derselbe Wert verändert sie nicht. `0` verwirft den periodischen Auftrag und lässt bei einer späteren Blockade wieder die separat gewählte Einmal-Option gelten, sofern für das Ziel noch kein automatischer Versuch stattgefunden hat. Das ist Neuplanung nach Stillstand, keine lokale Lenkung oder vorausschauende Kollisionsvermeidung.

### Vorausschauendes Bremsen vor Hindernissen (16M)

`ctx.Navigation().SetObstacleLookahead(2.0f)` aktiviert einen zusätzlichen Sweep mit dem primären Collider in seiner aktuellen Ausrichtung. Gültig sind `0` (Standard, aus) oder `[0.25, 4]` Welteinheiten. Nur der steuernde Slot darf die Einstellung im aktuellen Callback ändern. Bei ungültigem Wert liefert der Aufruf `false` und lässt die bisherige Einstellung unverändert. Der Wert gilt bis zur Freigabe und wird nicht gespeichert. **Debug Shape Demo** demonstriert den Aufruf mit `NavigationObstacleLookahead`.

Die Prüfung reicht höchstens bis zum nächsten Wegpunkt bzw. Stoppabstand. Bei einem Treffer begrenzt sie das Tempo anhand des freien Abstands, mit `Deceleration` oder ersatzweise 8 Welteinheiten/s². Bei etwa 0.025 Welteinheiten Restabstand wechselt der Folger zu `Blocked` und kann die vorhandene einmalige oder periodische Neuplanung nutzen. Das Budget umfasst maximal 128 Zusatzprüfungen pro Play-Frame. Ist eine Vorabprüfung nicht möglich, entscheidet der unveränderte Bewegungssweep. Dieser prüft auch weiterhin die tatsächliche Drehung des Schritts. Die Vorabprüfung lenkt nicht seitlich, sieht nicht um Kurven und prognostiziert die Bewegung anderer Körper nicht.

### Seitliche Umwege auf begehbaren Dreiecken (16N–16P)

```cpp
const auto nav = ctx.Navigation();
if (nav.SetNavigationEnabled(true) && nav.SetLocalDetours(true)) {
    nav.SetReplanOnBlock(true); // Optional: nach einer Blockade erneut versuchen.
    nav.SetAlternateDestination(goal);
}
```

`SetLocalDetours(true)` ist standardmäßig aus und gilt nur für den steuernden Script-Slot. Ein aktiver Play-Levelgraph ist Voraussetzung; ohne Besitz, Graph oder gültigen Callback gibt der Aufruf `false` zurück. Der Schalter verändert weder den aktuellen Weg noch die Editor-Szene. **Debug Shape Demo** demonstriert ihn mit `NavigationLocalDetours` und `TryAlternateNavigation`.

Scheitert die normale Alternativsuche, versucht der Planner auf beiden Seiten einen seitlich versetzten Weg mit zwei horizontalen Zwischenpunkten. Er verfolgt jedes Segment auf dem vorhandenen Levelmesh und lässt pro Kandidat höchstens acht Übergänge über gemeinsame begehbare Kanten zu. Die festen seitlichen Versätze betragen 0.5, 1, 2 und 4 Welteinheiten. Kreuzt ein Segment eine Kante, wird es an deren tatsächlicher Höhe geteilt. Fehlende oder mehrdeutige Kantenübergänge werden abgelehnt. Der Endpunkt muss auf der ursprünglich projizierten Zielfläche liegen (oder auf ihrer gemeinsamen Kante mit dem zuletzt betretenen Dreieck). PhysX prüft alle Teilsegmente mit dem primären Collider und dem bisherigen Budget; nur ein vollständig geprüfter Weg ersetzt die aktuelle Route. Das begrenzt die Wegmittellinie auf diese Flächen, garantiert aber keine Bodenunterstützung unter der gesamten Collider-Fläche. Der Fallback gilt auch für die optionale Neuplanung. `FindPath`, `SetDestination` und `SetClearDestination` bleiben unverändert.

Das ist ein diskreter Umweg im Planner, keine seitliche Steuerung pro PhysX-Teilschritt. Umwege jenseits des Kantenlimits, vorausschauende Hindernisbewegungen und nicht erfasste Alternativen werden damit nicht abgedeckt. Der Bewegungssweep bleibt maßgeblich.

### Vorausschauender Umweg während der Fahrt (16Q)

```cpp
const auto nav = ctx.Navigation();
if (nav.SetNavigationEnabled(true)) {
    nav.SetObstacleLookahead(2.0f);
    nav.SetProactiveDetours(true);
    nav.SetLocalDetours(true); // Optionaler seitlicher Fallback.
    nav.SetDestination(goal);
}
```

`SetProactiveDetours(true)` ist standardmäßig aus. Der steuernde Slot braucht einen Play-Levelgraphen; zum Auslösen muss eine positive Hindernisvorschau eingestellt sein. Der Aufruf liefert `false` bei fehlendem Besitz, fehlendem Graphen (beim Einschalten) oder ungültigem Callback. Der Schalter gilt nur für den aktuellen Besitz. In **Debug Shape Demo** demonstriert `NavigationProactiveDetours` die Funktion zusammen mit `NavigationObstacleLookahead`.

Ein Vorschautreffer kann **einen** Umwegversuch pro explizit angenommenem Ziel vormerken, solange der Agent noch `Moving` ist. Nach dem Script-Update und außerhalb des PhysX-Teilschritts nutzt die Engine die bestehende Collider-geprüfte Alternativsuche mit denselben Framebudgets. Ein Erfolg ersetzt die Route zum selben Ziel und behält das aktuelle Rampentempo bei. Ein Fehlschlag lässt die Route und Bremsung unverändert. Pause verschiebt den Versuch; Stop, Blockade, Ankunft, deaktivierter Schalter bzw. Vorschau, Zielersatz und Freigabe verwerfen die Vormerkung. Eine neuere Vorschau ohne Treffer verwirft sie ebenfalls. Die separat einstellbare Neuplanung **nach** `Blocked` bleibt unabhängig. Das ist frühzeitige Routenwahl, keine kontinuierliche lokale Steuerung oder Bewegungsprognose für andere Körper.

### Interaktive Abnahme

1. In einem Projekt mit einem geladenen Levelmesh ein GameObject mit kinematischem Simulationscollider und Level-Kollision platzieren. Die eigentliche Collider-Unterkante muss etwas oberhalb des Bodens liegen; die Objektposition muss im Projektionsbereich von `FindPath` liegen.
2. **Debug Shape Demo** zuweisen, **FollowNavigation** und optional **PreviewNavigation** aktivieren. Ein erreichbares Ziel im gleichen Bereich wählen. Im Inspector Tempo `2` und Stoppabstand `0.5` sowie Beschleunigung `2` und Bremsparameter `2` einstellen; Undo, Redo und Speichern/Neuladen prüfen.
3. Play starten. Den Lauf, Abstand zum Ziel und Stoppen an einem festen Collider prüfen. Mit einer passenden Kugel/Kapsel zusätzlich **Turn speed** `180` und einen Weg mit Richtungswechsel testen. Stop beendet Play und stellt die ursprüngliche Objektpose wieder her. Controls im Inspector dürfen im Play-Modus nicht bearbeitbar sein.
