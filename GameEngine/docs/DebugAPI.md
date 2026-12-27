# Script-Debugging

`context.Debug()` schreibt Meldungen in die Engine-Konsole und zeichnet temporäre Weltgeometrie in der Spielansicht. Aktiviere im Editor **View > Script Debug > Draw in Play** und wähle die sichtbaren Kategorien. Die Anzeige ist standardmäßig aus. Der Filter ist eine Editor-Einstellung, kein Teil der Szene oder des Spielstands.

| Methode | Bedeutung |
|---|---|
| `Log(text)`, `LogInfo(text)`, `LogWarning(text)`, `LogError(text)` | Meldung mit Script-Klassen-ID; die drei neuen Methoden ergänzen eine Stufenkennzeichnung. Fehler erscheinen auch bei Logger-Stufe 0. `context.Log(text)` bleibt kompatibel. |
| `DrawLine(start, end)` | Strecke zwischen zwei Weltpunkten. |
| `DrawRay(origin, direction)` | Strecke bis `origin + direction`. Führt keinen PhysX-RayCast aus. |
| `DrawSphere(center, radius)` | Drei Drahtkreise um die Weltachsen. |
| `DrawBox(center, size, rotation)` | Drahtbox mit vollen Kantenlängen und XYZ-Eulerwinkeln in Grad. |
| `DrawCapsule(center, radius, height)` | Y-aufrechte Drahtkapsel. Die Gesamthöhe enthält beide Halbkugeln und muss mindestens `2 * radius` betragen. |
| `DrawPoint(position)` | Kleines Achsenkreuz. |
| `DrawArrow(start, end)` | Strecke mit Pfeilspitze. |
| `DrawText(position, text)` | Bildschirmbeschriftung an einem Weltpunkt (kein Tiefentest). |

Alle Zeichenmethoden nehmen wahlweise einen abschließenden `ScriptDebugStyle` oder `glm::vec3 color` und optional `float duration` an. RGB wird auf `[0,1]` begrenzt. Ohne Style wird weiß mit Tiefentest gezeichnet. `depthTest = false` zeichnet über der Szene. Kategorien: `Gameplay`, `Physics`, `Navigation`, `AI`.

```cpp
void Example::OnLateUpdate(scripting::ScriptContext& ctx, float) {
    const auto at = ctx.GetActorLocation();
    ctx.Debug().DrawRay(at, ctx.Transform().GetForward() * 3.0f,
        scripting::ScriptDebugStyle{.color = {0, 1, 0}, .duration = 0.5f,
                                    .depthTest = false,
                                    .category = scripting::ScriptDebugCategory::AI});
}
```

`true` bedeutet, dass die Geometrie in die Warteschlange aufgenommen wurde, nicht dass sie auf dem Bildschirm sichtbar ist. Ungültige Eingaben, abgelaufene Callback-Wrapper, Teardown oder ein voller Batch (`128` Befehle) liefern `false`. Dauer `0` gilt für den nächsten Renderdurchlauf. Positive Dauer bis `600` Sekunden beginnt bei der ersten Abfrage durch den Renderer und verwendet die skalierte Spielzeit: In Pause läuft sie nicht ab. Ausgeblendete Kategorien verbrauchen ihre Lebensdauer ebenfalls. Abgeschickte Befehle halten keine Objekt- oder Script-Referenzen; Stop und Runtime-Szenenwechsel leeren den Batch. Aufrufe sind nur auf dem Spielthread innerhalb des gültigen Script-Callbacks zulässig.

Die Darstellung verwendet bestehende Linien-Shader, zwei Tiefenzustände ohne Tiefenschreibzugriff und einen wiederverwendeten Vulkan-Vertex-Puffer. `DrawText` kopiert bis zu 256 Bytes UTF-8 pro Aufruf in denselben Batch. Leere Texte, eingebettete Nullbytes und ungültiges UTF-8 werden abgelehnt. Die Beschriftung verwendet den vorhandenen ImGui-Font und die aktuelle Play-Kameraprojektion. Anker hinter der Kamera oder außerhalb des Spiel-Viewports werden nicht gezeichnet; die Beschriftung wird am Viewport abgeschnitten. Sie verdeckt Szenengeometrie unabhängig von `depthTest`. Die verfügbaren Zeichen hängen vom Font-Atlas ab. GPU-Darstellung und HiDPI wurden nicht interaktiv geprüft. Demo: **Debug Shape Demo** an ein aktives Objekt hängen und die Kategorien Gameplay und Physics einschalten.
