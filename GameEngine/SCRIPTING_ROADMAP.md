# Scripting: Abnahme-Checkliste für Phasen 4 bis 9

Die native DLL, `GAMEENGINE_SCRIPT`, `ScriptRegistry`, `ScriptContext` und die aktuelle Szenenstruktur bleiben die Grundlage. Die Punkte unten dokumentieren die ursprünglichen Ziele der Phasen 4–9. Implementierungsstand, API-Verträge und tatsächlich geprüfte Kombinationen stehen in [SCRIPTING.md](SCRIPTING.md#voraussetzungen-und-tests). Die Checkliste ist kein Nachweis für interaktive Tests.

## 4. Visual-Studio-Projekt

- Die XmlLite-Generierung um `.vcxproj.filters` mit deterministischen GUIDs je relativen Scriptordner erweitern. Objektdateien aus einem stabilen, kollisionsgeprüften Schlüssel des relativen Quellpfads ableiten statt von der Listenposition.
- Ein optionales, ausdrücklich benutzergepflegtes Props-File für Include-Pfade, Bibliotheken und Compiler-/Linkeroptionen importieren; nur generierte Dateien aktualisieren. Debuggerprofil separat und nur auf Wunsch erzeugen. Debug/Release und x64/Win32 unabhängig testen. Vulkan-Fallback durch `VULKAN_SDK` oder eine explizite SDK-Option ersetzen und fehlende GLM-Header früh melden.
- IntelliSense und echte Builds auf dieselben Props stützen. Für externe IDE-Builds eine Eingabe-/Ausgabe-Identität im Erfolgsnachweis und einen gemeinsamen Prozess-Lock prüfen, statt allein Zeitstempel auszuwerten.

## 5. Script-Inspector

- Script-Quellpfad bei der Registrierung als optionale Herkunft erfassen; Editor-Aktionen an die sichere DTE-Schnittstelle anbinden. Erstellen, Editieren, Kompilieren sowie Komponentenaktionen im bestehenden Kontextmenü anbieten.
- `Create and Attach`: Auftrag mit Projekt, Szenengeneration, stabiler Objekt-ID und Klassen-ID merken. Erst nach gültiger Registrierung am Frame-Anfang erneut auflösen und über den bestehenden Undo-/Redo-Weg hinzufügen. Bei Wechsel, Löschung oder Build-Fehler abbrechen, ohne bestehende Slots oder Overrides zu verändern.
- Reihenfolge, Enabled, Property-Reset und Entfernen als einzelne reversible Änderungen testen. Reset löscht nur ausgewählte Overrides, nicht unbekannte serialisierte Properties anderer Slots.

## 6. Property-Metadaten

- `ScriptClass::defaults`/`ScriptRegistry` um Deskriptoren für Anzeigename, Kategorie, Tooltip, Min/Max/Step und ReadOnly erweitern. `GAMEENGINE_SCRIPT` mit bisherigen Initializerlisten weiter unterstützen; optionales Hilfsmakro/Builder hält den vorhandenen Namen als Serialisierungsschlüssel. `ScriptContext` liest weiterhin aus denselben Properties.
- Numerische Grenzen im Editor und an der vereinbarten Setter-Grenze prüfen; alte Szenen und unbekannte Overrides unverändert speichern. ABI-Version anheben, sobald Datenlayout oder Callback-Tabelle geändert wird.

## 7. ScriptContext in kleinen Schritten

1. `AssimpInstance` liefert bereits Position, Rotation und Skalierung. Skalierung zuerst über den Host-Adapter anbieten; `Translate`/`Rotate` darauf aufbauen, Welt-/Lokalraum und PhysX-Ownership explizit definieren.
2. Szenenweit stabile IDs mit Generation statt Vektorindizes/roher Pointer einführen; zunächst Self/Find/Lookup und typisierten Variablenzugriff. `Spawn`/`Destroy` als geordnete Befehlswarteschlange nach Script-Dispatch. Erst nach Entkopplung von Renderer-/Hierarchy-Updates freigeben, einschließlich Spawn-Fehler, verzögertem Begin und Löschung während eines Callbacks.
3. GLFW-Zustand einmal je Frame abgreifen (Down/Pressed/Released, Cursor/Delta), Editor-Fokus und FixedTick-Wiederholung definieren. Keine Window-Pointer exportieren.
4. PhysX-Raycast und vorhandene Kontakt-/Trigger-Sets zunächst über ID-basierte Ergebnisse anbinden; Eintritt/Austritt nach PhysX ableiten und erst außerhalb des PhysX-Schritts zustellen. Kraft/Geschwindigkeit benötigen neue kontrollierte Methoden in `PhysXWorld` mit gültigem Actor und Body-Type; derzeit keine öffentliche generische Kraft-/Velocity-API annehmen.
5. `AudioManager::playSource`, `stopSource`, `setSourceVolume` und `emitEvent` über Namen vorhandener Quellen anbinden. Für Animation zunächst vorhandenen Status/Speed aus `AssimpInstance` zugänglich machen; erst danach generische Play/Stop-Semantik mit dem bestehenden Idle/Walk/Run- und Action-Mixer definieren.

## 8. Lifecycle und Debugging

- Reihenfolge mit Integrationstests festschreiben: Start einmal, fester Script-Takt und Frame-Update vor PhysX, spätere PhysX-Events nach dem Update; End/Destruktor vor Szenen-/Dienstabbau und DLL-Freigabe. Stop, Delete, Projekt-/Szenenwechsel und Engine-Exit abdecken. Keine laufenden Instanzen live austauschen.
- Debug-Symbole bewusst konfigurieren. PDB mit der Shadow-DLL verknüpfen bzw. passenden Suchpfad dokumentieren; Attach to Process, Breakpoints und Symbolauflösung mit realem VS testen. Native Zugriffsverletzungen bleiben Prozessfehler, keine Sandbox.

## 9. Abnahme

- Windows-Integration separat opt-in testen: VS nicht gestartet; passende Solution offen; zwei Instanzen mit gleichem Solution-Dateinamen; Umlaute/Unicode; temporär beschäftigte IDE; kein VS; nur Build Tools; Klick auf Compilerdiagnose. Keine Testläufe dürfen ungefragt laufende IDE-Sessions schließen.
- Headless-Tests für Vorlagen, Build-Erfolg/-Fehler, Abbruch, falsche ABI/DLL, Debounce, Property-Roundtrip, Szenen-/Projektwechsel und Lebensdauer. Danach `tests/RunScriptingTests.cmd` und Engine-MSBuild pro unterstützter Konfiguration ausführen. Ungetestete Fälle in der Dokumentation markieren.
