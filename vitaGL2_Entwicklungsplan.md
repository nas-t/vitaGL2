# vitaGL2 -- Entwicklungsplan

**Projektziel:** Eine modulare, performante und kompatible
OpenGL-Implementierung für PlayStation Vita, die PC- und
Android-Spieleports erleichtert.

**Zentrale Architekturentscheidung:** `vita-shaderc` ist der
eigenständige Shader-Compiler von vitaGL2 und die maßgebliche
Shader-Toolchain. vitaGL2 soll keine parallele GLSL-zu-Cg-Compilerlogik
aufbauen.

**Zielplattform:** PS Vita / PS TV (PowerVR SGX543MP4+)\
**Primäres Grafikbackend:** Sony `sceGxm`\
**Shader-Compiler:** vorhandenes Projekt `vita-shaderc`

------------------------------------------------------------------------

## 1. Vision und Nicht-Ziele

vitaGL2 baut auf den Stärken des bestehenden vitaGL auf und verbessert
gezielt Kompatibilität, Performance, Wartbarkeit und Portierbarkeit.

Ziele:

1.  Hohe Kompatibilität mit Desktop OpenGL 1.x/2.x und OpenGL ES
    1.x/2.0.
2.  Ausgewählte, auf der Vita sinnvoll abbildbare GLES-3.x-Funktionen.
3.  `vita-shaderc` als zentrale, unabhängig testbare Shader-Toolchain.
4.  Vorhersagbare Performance und geringe CPU-/Treiber-Overheads.
5.  Robuste Ressourcenverwaltung und gute Diagnosewerkzeuge.
6.  Rückwärtskompatibilität für bestehende vitaGL-Anwendungen, soweit
    technisch möglich.

### Nicht-Ziele

-   Keine vollständige Implementierung von OpenGL 4.x, Vulkan oder
    WebGPU.
-   Keine vollständige Emulation von Compute-, Geometry- oder
    Tessellation-Shadern.
-   Keine Zusage, moderne GPU-Funktionen ohne Leistungsverlust auf der
    Vita abzubilden.
-   Kein Ersatz für `sceGxm` oder Sonys Systembibliotheken.
-   Keine zweite Shader-Compiler-Pipeline innerhalb von vitaGL2.

**Leitprinzip:** Eine kleinere, korrekt und schnell implementierte API
ist wertvoller als eine große Feature-Liste mit ineffizienter Emulation.

------------------------------------------------------------------------

## 2. Bestehende Projekte und Verantwortlichkeiten

Die Projekte erhalten klar abgegrenzte Zuständigkeiten.

### vitaGL2

Verantwortlich für:

-   OpenGL-/GLES-Frontend und API-Semantik.
-   GL-State-Verwaltung und Validierung.
-   Ressourcenverwaltung.
-   Render-Targets und Framebuffer.
-   Draw- und Clear-Kommandos.
-   Backend-Abstraktion.
-   Laufzeitintegration von Shader-Programmen.
-   GL-Fehlerbehandlung, Debugging und Capability-Abfragen.

### vita-shaderc

Verantwortlich für:

-   Shader-Quelltext-Einlesen und Preprocessing.
-   GLSL-Parsing und semantische Validierung.
-   Shader-Zwischenrepräsentation (IR), sofern im Compiler vorhanden
    bzw. vorgesehen.
-   Vita-spezifische Shader-Lowering- und Optimierungsschritte.
-   Codegenerierung für das von der Vita benötigte Shaderformat.
-   Compilerdiagnostik.
-   Offline-Kompilierung.
-   Optional: Reflection-Metadaten für Uniforms, Attribute und
    Shader-Schnittstellen.

vitaGL2 soll `vita-shaderc` über eine klar definierte Schnittstelle
verwenden. Compilerinterne Parser-, Optimierungs- oder
Codegenerierungslogik wird nicht in vitaGL2 dupliziert.

### sceGxm-Backend

Verantwortlich für:

-   Laden und Erzeugen nativer Shader-Programme.
-   GXM-Program- und Vertex-Program-Parameter.
-   Buffer- und Texture-Anbindung.
-   Render-Target- und Surface-Verwaltung.
-   Draw Calls und GPU-Synchronisation.
-   Hardware- und speicherbezogene Einschränkungen.

### Optionales PVR_PSP2-Backend

PVR_PSP2 bleibt ein separates Forschungs- bzw. Vergleichsprojekt. Eine
Integration ist nur sinnvoll, wenn die Schnittstellen,
Lizenzbedingungen, Wartbarkeit und Performance nachgewiesen sind. Das
Backend darf den stabilen `sceGxm`-Pfad nicht blockieren.

------------------------------------------------------------------------

## 3. Zielarchitektur

``` text
Spiel / Engine / Port
        |
OpenGL- und GLES-Frontend
        |
API-State, Validation und Feature-Caps
        |
Ressourcenverwaltung und Render-Command-Schicht
        |
Shader-Program-Management
        |
vita-shaderc (Build-Time / Tool-Time)
        |
Vita-kompatible Shader-Binaries + Metadaten
        |
Backend-Schnittstelle
        |
  +-----+------------------+
  |                        |
sceGxm-Backend        Optionales Backend
  |                   (z. B. PVR_PSP2)
  |
PS Vita GPU
```

### 3.1 Frontend

Das Frontend bildet die öffentliche GL-/GLES-Semantik ab:

-   Funktionsaufrufe und Zustandsmodell.
-   Fehler- und Parameterprüfung.
-   Feature- und Extension-Abfragen.
-   Abwärtskompatibilität.
-   GL-State-Caching.

Die öffentliche API soll möglichst stabil bleiben. Neue interne Module
müssen nicht automatisch neue öffentliche API voraussetzen.

### 3.2 Shader-Program-Management

vitaGL2 verwaltet Shader- und Program-Objekte, ist aber nicht selbst der
Compiler.

Aufgaben:

-   Shader-Quelltext oder vorcompilierte Artefakte entgegennehmen.
-   Compiler-Aufruf bzw. Laden vorbereiteter Artefakte koordinieren.
-   Compilerdiagnostik in GL-Logs überführen.
-   Shader- und Program-Objekte verwalten.
-   Link- und Interface-Kompatibilität prüfen.
-   Uniform- und Attribut-Metadaten nutzen.
-   Binärdateien und Cache-Versionen validieren.

**Wichtig:** Die genaue Abgrenzung zwischen Compiler-Linking und
GL-Program-Linking muss anhand der vorhandenen
`vita-shaderc`-Fähigkeiten festgelegt werden. OpenGL-Link-Semantik darf
nicht versehentlich durch ein reines Datei-Konkatenationsmodell ersetzt
werden.

### 3.3 Backend-Schnittstelle

Die interne Backend-Schnittstelle kapselt:

-   Initialisierung und Shutdown.
-   Frame-Lifecycle und Präsentation.
-   Buffer- und Texture-Allokation.
-   Shader- und Program-Erstellung.
-   Render-Targets und Framebuffer.
-   Draw- und Clear-Kommandos.
-   Synchronisation, soweit verfügbar.
-   Speicher- und Fehlerdiagnostik.

`sceGxm` ist das erste und verbindliche Produktionsbackend.

### 3.4 Ressourcenverwaltung

Ressourcen erhalten explizite Lebenszyklen:

-   Erzeugt
-   Gebunden / verwendet
-   Zur Löschung vorgemerkt
-   GPU-seitig nicht mehr in Verwendung
-   Freigegeben

CPU- und GPU-Lebensdauer sind getrennt zu behandeln. Speicher darf nicht
freigegeben oder überschrieben werden, solange die GPU ihn noch
verwendet.

------------------------------------------------------------------------

## 4. vita-shaderc: Integrations- und Entwicklungsplan

`vita-shaderc` ist ein eigenständiges Kernprojekt. Die konkreten
Compilerfeatures müssen zunächst anhand des aktuellen Repository-Stands
inventarisiert werden; dieser Plan unterstellt nicht, dass bereits alle
unten genannten Funktionen implementiert sind.

### 4.1 Schnittstelle zwischen vitaGL2 und vita-shaderc

Eine stabile Schnittstelle definieren, zum Beispiel als:

-   Kommandozeilenwerkzeug für Offline-Builds.
-   Bibliothek/API für optionale Runtime-Kompilierung.
-   Definiertes Artefaktformat für Shader-Binaries und Metadaten.

Die erste Integrationsstufe sollte möglichst einfach sein:
`vita-shaderc` erzeugt reproduzierbare Artefakte; vitaGL2 lädt sie zur
Laufzeit.

Ein mögliches Artefaktpaket:

``` text
shader package
  - format/version
  - target GPU / shader profile
  - compiler version
  - shader stage
  - compiled shader binary
  - attribute metadata
  - uniform metadata
  - interface / varying metadata
  - optional debug information
  - content hash
```

Das ist ein Vorschlag für ein Format, keine Vorgabe, falls
`vita-shaderc` bereits ein geeignetes Format besitzt.

### 4.2 Build-Time zuerst, Runtime optional

Priorität:

1.  Offline-Kompilierung für Release-Builds.
2.  Reproduzierbare Compiler-Versionen und Artefakte.
3.  Shader-Cache und Invalidierung.
4.  Gute Fehlerdiagnostik.
5.  Optional Runtime-Kompilierung für Entwicklung und Kompatibilität.

So werden Startzeiten und Laufzeitabhängigkeiten reduziert. Falls
bestimmte Spiele Shader dynamisch erzeugen, braucht es dafür einen
dokumentierten Runtime-Pfad oder einen nachvollziehbaren Fallback.

### 4.3 Compiler-Funktionalität systematisch prüfen

Eine Feature-Matrix für `vita-shaderc` erstellen:

-   Unterstützte GLSL-Versionen und Dialekte.
-   Vertex- und Fragmentshader.
-   Präprozessor, Makros und Includes.
-   Uniforms, Arrays und Structs.
-   Attribute und Varyings.
-   Precision-Qualifiers.
-   Built-in-Variablen und Funktionen.
-   Texturzugriffe und Sampling.
-   Flow Control und Schleifen.
-   Compilerdiagnostik und Quellzeilen-Zuordnung.
-   Optimierungen.
-   Zielprofile und GXP-Kompatibilität.
-   Reflection und Interface-Metadaten.

Jede Funktion erhält Status: unterstützt, teilweise unterstützt, nicht
unterstützt oder unbekannt. Die Matrix wird durch Tests belegt.

### 4.4 Compilerqualität und Optimierung

-   Parser- und Semantic-Tests ausbauen.
-   Fehlermeldungen mit Dateiname und Quellzeile ausgeben.
-   Deterministische Builds ermöglichen.
-   Compiler-Version und Optionen in Artefakten speichern.
-   Optimierungen einzeln zuschaltbar und benchmarkbar machen.
-   Shader-Ausgabe gegen Referenzbilder testen.
-   Regressionstests für zuvor fehlerhafte Shader ergänzen.

Optimierungen wie Konstantenfaltung, Dead-Code-Elimination oder
Vereinfachung von Ausdrücken dürfen nur eingesetzt werden, wenn sie von
`vita-shaderc` unterstützt werden und semantisch korrekt sind.

### 4.5 Gemeinsame Test-Suite

Die Compiler-Tests sollen unabhängig von vitaGL2 ausführbar sein:

-   Shader-Parser-Tests.
-   Positiv- und Negativtests für GLSL.
-   Compiler-Crash- und Grenzfalltests.
-   Binärformat- und Metadaten-Tests.
-   Reproduzierbarkeitstests.
-   Golden Tests für bekannte Shader.
-   Integrationstests mit dem GXM-Backend.

Dadurch lässt sich ein Compilerfehler von einem Fehler in vitaGL2 oder
`sceGxm` unterscheiden.

------------------------------------------------------------------------

## 5. Priorisierte Funktions-Roadmap für vitaGL2

### P0 -- Bestandsaufnahme und Stabilität

-   Upstream-Revision von vitaGL festlegen.
-   Öffentliche API und exportierte Symbole inventarisieren.
-   GL-/GLES-Feature-Matrix erstellen.
-   Build-Flags und Abhängigkeiten dokumentieren.
-   Bestehende Spieleports und Beispielprogramme sammeln.
-   Context-, Resource- und Shutdown-Lebenszyklen testen.
-   Buffer- und Texture-Grenzfälle abdecken.
-   Framebuffer-Vollständigkeit und Attachment-Lebenszyklen prüfen.
-   GL-Fehlercodes und Debug-Ausgaben vereinheitlichen.
-   Speicherlecks und Use-after-free-Fehler suchen.
-   Threading-Annahmen dokumentieren.

**Abnahmekriterium:** Bestehende Referenzprogramme funktionieren
mindestens so zuverlässig wie mit dem eingefrorenen Ausgangsstand.

### P1 -- OpenGL ES 2.0 vervollständigen

-   Verpflichtende GLES-2.0-Funktionen inventarisieren.
-   Vertex-Attribute und Vertex-Array-Zustände prüfen.
-   Buffer Objects und Usage-Hints.
-   Texture-Formate, Upload-Pfade und Pixel-Store-Zustände.
-   Sampler- und Texture-Parameter.
-   Shader-/Program-Linking und Uniform-Semantik.
-   Framebuffer Objects und Renderbuffer.
-   Blend-, Depth-, Stencil- und Culling-Zustände.
-   Viewport, Scissor und Clear-Semantik.
-   `glReadPixels`-Korrektheit und Performance dokumentieren.
-   Version- und Extension-Strings korrekt ausgeben.

**Abnahmekriterium:** Dokumentierte GLES-2.0-Konformitätsmatrix ohne
bekannte kritische Abweichungen. Shader-Unterstützung wird gemeinsam mit
`vita-shaderc` getestet.

### P2 -- vita-shaderc-Integration

-   Compiler-Artefaktformat und Versionierung festlegen.
-   Offline-Build-Pipeline integrieren.
-   Compilerdiagnostik an GL-Logs anbinden.
-   Shader-/Program-Interface-Metadaten integrieren.
-   Cache-Schlüssel und Invalidierung definieren.
-   Runtime-Kompilierung als optionalen Entwicklungsmodus prüfen.
-   Dynamisch generierte Shader in ausgewählten Spielen testen.

**Abnahmekriterium:** Ein Spiel kann seine Shader reproduzierbar
vorcompilieren und auf der Vita laden; Fehler lassen sich eindeutig
Compiler, GL-Frontend oder GXM-Backend zuordnen.

### P3 -- Performance

Jede Optimierung benötigt einen reproduzierbaren Benchmark und einen
Korrektheitstest.

CPU-seitig:

-   GL-State-Caching und Unterdrückung redundanter Calls.
-   Allokationsarme Hot Paths.
-   Vermeidung unnötiger Kopien.
-   Effiziente Ressourcen- und Shader-Lookups.
-   Draw-Call-Overhead messen und reduzieren.
-   Batching nur bei erhaltener OpenGL-Semantik.

GPU- und speicherseitig:

-   Buffer-Allokationsstrategie überprüfen.
-   Häufige Uploads und Synchronisationspunkte messen.
-   Texture-Upload-Pfade optimieren.
-   Render-Target-Wechsel reduzieren.
-   Tile-Based-Rendering-Eigenschaften berücksichtigen.
-   Unnötige Readbacks und Speichertransfers vermeiden.
-   GPU-Heap-Auslastung und Fragmentierung sichtbar machen.

### P4 -- Ausgewählte GLES-3.x-Funktionen

Erst beginnen, wenn P0--P3 stabil sind. Jede Funktion muss konkreten
Portierungsnutzen bieten und sinnvoll auf GXM abbildbar sein.

  -----------------------------------------------------------------------------
  Funktion                                 Priorität Strategie
  --------------------- ---------------------------- --------------------------
  Instanced Drawing                             Hoch Native Abbildung prüfen;
                                                     sonst begrenzte Emulation

  3D Textures                                   Hoch Hardware- und
                                                     Speicherlayout prüfen

  Multiple Render                               Hoch GXM-Limits und Kosten
  Targets                                            dokumentieren

  Uniform Buffer                                Hoch Layout und Upload-Kosten
  Objects                                            messen

  Sampler Objects                             Mittel State-Abbildung prüfen

  Integer Vertex                              Mittel Hardwareunterstützung
  Attributes                                         prüfen

  Transform Feedback                         Niedrig Nur bei konkretem Bedarf

  Sync Objects                                Mittel Vita-taugliche
                                                     Synchronisationssemantik

  Texture Arrays                              Mittel Nur bei tragfähiger
                                                     Abbildung

  Map Buffer Range                            Mittel Vita-spezifische
                                                     Mapping-Semantik

  Compute Shader                       Nicht geplant Keine native passende
                                                     Pipeline

  Geometry Shader                      Nicht geplant Keine native passende
                                                     Pipeline

  Tessellation                         Nicht geplant Keine native passende
                                                     Pipeline
  -----------------------------------------------------------------------------

Eine GLES-3.x-Version darf nur gemeldet werden, wenn die verpflichtenden
Semantiken erfüllt sind. Einzelne Features können stattdessen über
Extensions angeboten werden.

### P5 -- Portierungs-Kompatibilität

-   Repräsentative Open-Source-Spiele auswählen.
-   Häufige Engine-Aufrufmuster dokumentieren.
-   Fehlende Extensions anhand konkreter Projekte priorisieren.
-   GL-Trace-Replay für reproduzierbare Fehlerfälle entwickeln.
-   Kompatibilitätsberichte pro Spiel generieren.
-   Workarounds zentral dokumentieren.
-   Engine-spezifische Profile nur mit Tests einführen.

------------------------------------------------------------------------

## 6. Test- und Benchmark-Strategie

### Testebenen

1.  **Compiler-Unit-Tests:** Parser, Semantik, Optimierung,
    Artefaktformat.
2.  **vitaGL2-Unit-Tests:** Ressourcenverwaltung, Zustandslogik,
    Fehlerbehandlung.
3.  **API-Tests:** einzelne GL-/GLES-Funktionen und Fehlerfälle.
4.  **Rendering-Tests:** Referenzbilder definierter Szenen.
5.  **Stress-Tests:** viele Ressourcen, häufige Allokationen, lange
    Laufzeit.
6.  **Game-Tests:** reale Ports und reproduzierbare Spielabschnitte.
7.  **Performance-Tests:** feste Szenen, feste Auflösung, gleiche
    Einstellungen.

### Benchmark-Szenen

-   Viele kleine Draw Calls.
-   Wenige große Draw Calls.
-   Hohe Vertex-Last.
-   Hohe Fragment-/Overdraw-Last.
-   Viele Texturen und Texture-Binds.
-   Alpha-Blending und Partikel.
-   FBO-Wechsel und Postprocessing.
-   Häufige Buffer-Updates.
-   Shader mit hoher ALU-Last.

### Vergleichssysteme

Wo möglich, vergleichen:

-   Ausgangsversion vitaGL.
-   vitaGL2.
-   PVR_PSP2 bei identischer GLES-Anwendung.
-   Desktop-Referenzrenderer.
-   `vita-shaderc`-Versionen bei identischem Shader-Testkorpus.

Vergleiche müssen dieselbe Szene, Auflösung, Shader-Logik und
Bildqualität verwenden. Compiler-Benchmarks und GPU-Rendering-Benchmarks
getrennt ausweisen.

### Messwerte

-   CPU-Zeit pro Frame.
-   GPU-Zeit, soweit zuverlässig messbar.
-   Draw Calls und State Changes pro Frame.
-   Texture-/Buffer-Upload-Bytes.
-   Anzahl und Kosten von Synchronisationspunkten.
-   Speicherverbrauch und Allokationszahl.
-   Durchschnitts-FPS und Frame-Time-Verteilung.

------------------------------------------------------------------------

## 7. Entwicklerwerkzeuge

-   Capability-Ausgabe mit nativ/emuliert/nicht unterstützt.
-   Debug-Modus mit GL-Aufruf- und Fehlerprotokoll.
-   `vita-shaderc`-Compilerlog mit Quelltextbezug.
-   Shader-Artefakt-Inspektion.
-   Shader-Cache-Inspektion und Cache-Löschung.
-   Resource-Leak-Report beim Shutdown.
-   GL-State-Dump für Fehlerberichte.
-   Frame-Statistiken und CPU-/GPU-Timing.
-   GL-Trace-Recorder und Replay-Runner.
-   Automatisierte Screenshot- und Bildvergleichstests.

Werkzeuge sollen auf der Vita selbst nutzbar sein; umfangreiche Analyse
darf zusätzlich auf dem PC stattfinden.

------------------------------------------------------------------------

## 8. Build, Distribution und Kompatibilität

-   Reproduzierbare Builds mit dokumentierter VitaSDK-Version.
-   Debug- und Release-Konfiguration.
-   Optionale Features über klar benannte Build-Optionen.
-   Experimentelle Features standardmäßig deaktivieren.
-   Öffentliche und interne Header trennen.
-   Exportierte Symbole und ABI dokumentieren.
-   Beispielprojekte für C und C++ bereitstellen.
-   Migrationshinweise für bestehende vitaGL-Anwendungen.
-   `vita-shaderc`-Version und Compileroptionen fest an Build-Artefakte
    binden.
-   Compiler nicht stillschweigend zur Laufzeit voraussetzen, wenn
    Offline-Artefakte verwendet werden.

### Kompatibilitätsstrategie

-   Bestehende vitaGL-Funktionen möglichst unverändert lassen.
-   Neue Funktionen über Extensions oder neue interne Schnittstellen
    einführen.
-   Breaking Changes nur in klar gekennzeichneten Major-Versionen.
-   Alte und neue Version mit denselben Testprogrammen prüfen.
-   Compiler- und Runtime-Kompatibilität über ein versioniertes
    Artefaktformat absichern.

------------------------------------------------------------------------

## 9. Projektphasen und Meilensteine

Grobe Planungswerte für ein kleines, erfahrenes Team; keine Zusage.

  ------------------------------------------------------------------------------------------
  Phase            Inhalt                               Grobe Dauer Ergebnis
  ---------------- -------------------------- --------------------- ------------------------
  0                vitaGL- und                          1--2 Wochen Bestandsaufnahme und
                   vita-shaderc-Audit                               Schnittstellen

  1                Tests, Debugging,                    2--4 Wochen Verlässliche Basis
                   Stabilität                                       

  2                GLES-2.0-Lücken schließen            4--8 Wochen Kompatibilitätsrelease

  3                vita-shaderc-Integration             2--6 Wochen Reproduzierbare
                                                                    Shader-Pipeline

  4                Performance-Profiling und            4--8 Wochen Benchmark-Release
                   Optimierung                                      

  5                Ausgewählte                          fortlaufend Erweiterte
                   GLES-3.x-Funktionen                              Feature-Abdeckung

  6                Portierungsprofile und               fortlaufend Entwicklerfreundliches
                   Release-Prozess                                  SDK
  ------------------------------------------------------------------------------------------

### Release-Kriterien

-   Kritische Regressionstests bestehen.
-   Keine bekannten kritischen Speicherfehler offen.
-   Build und Installation sind reproduzierbar.
-   GL-Versionen und Extensions werden korrekt gemeldet.
-   Shader-Artefakte sind mit dokumentierten Compiler-Versionen erzeugt.
-   Performance-Vergleiche mit dem letzten stabilen Release liegen vor.
-   Bekannte Einschränkungen sind veröffentlicht.

------------------------------------------------------------------------

## 10. Risiken und Gegenmaßnahmen

  -----------------------------------------------------------------------
  Risiko                              Gegenmaßnahme
  ----------------------------------- -----------------------------------
  Zu großer Scope                     GLES 2.0 und reale Portierungsfälle
                                      priorisieren

  Regressionen in bestehenden Ports   Golden Tests und Referenzspiele

  Compiler-/Runtime-Mismatch          Versionierte Shader-Artefakte und
                                      klare ABI

  Doppelte Compilerlogik              Compilerverantwortung
                                      ausschließlich bei vita-shaderc

  Shader-Compiler-Limits              Feature-Matrix, Diagnose und
                                      Regressionstests

  Speicherfragmentierung              Heap-Telemetrie und Langzeittests

  Unklare GPU-Synchronisation         Ressourcen-Lebenszyklen und
                                      Stress-Tests

  Hardwaregrenzen werden überschätzt  Nativ/Emuliert/Nicht unterstützt
                                      kennzeichnen

  Proprietäre                         Voraussetzungen dokumentieren und
  Toolchain-Abhängigkeiten            Build-Modi trennen

  Fork-Wartungsaufwand                Upstream-Änderungen regelmäßig
                                      integrieren

  PVR_PSP2-Integration verkompliziert Als optionales Backend behandeln
  das Projekt                         
  -----------------------------------------------------------------------

------------------------------------------------------------------------

## 11. Konkrete erste 30 Tage

### Woche 1 -- Bestandsaufnahme

-   vitaGL-Upstream-Revision festlegen.
-   vitaGL mit aktueller VitaSDK-Toolchain bauen.
-   `vita-shaderc`-Repository, Build und aktuelle Fähigkeiten
    dokumentieren.
-   Öffentliche GL-Funktionen und Extensions inventarisieren.
-   Compiler-Eingabe, Ausgabeformat und Runtime-Anforderungen erfassen.
-   Drei bis fünf repräsentative Ports auswählen.

### Woche 2 -- Gemeinsame Testbasis

-   Compiler-Testkorpus für `vita-shaderc` erstellen.
-   Minimalen vitaGL2-Test-Harness erstellen.
-   Shader-, Program- und Framebuffer-Tests hinzufügen.
-   Buffer-/Texture-Stress-Tests hinzufügen.
-   Screenshot-Vergleich etablieren.
-   Performance-Baseline erfassen.

### Woche 3 -- Schnittstellen festlegen

-   Verantwortungsgrenze zwischen vitaGL2 und `vita-shaderc` definieren.
-   Shader-Artefaktformat und Versionsstrategie festlegen bzw.
    vorhandenes Format übernehmen.
-   Compilerdiagnostik in GL-Logs integrieren.
-   Frontend, Ressourcenverwaltung und GXM-Aufrufe voneinander
    abgrenzen.
-   Kritische Speicher- und Synchronisationspfade untersuchen.

### Woche 4 -- Erster vitaGL2-Prototyp

-   Interne Backend-Schnittstelle definieren.
-   Bestehendes GXM-Backend hinter die Schnittstelle ziehen, ohne das
    Verhalten unnötig zu ändern.
-   `vita-shaderc`-Offline-Pipeline integrieren.
-   Capability- und Debug-Ausgaben implementieren.
-   Regressionstests gegen die Baseline ausführen.
-   Ergebnisse und nächste Prioritäten veröffentlichen.

**Erstes realistisches Ergebnis:** Ein kompatibler vitaGL-Fork mit
reproduzierbarem Build, klarer Compiler-/Runtime-Grenze, Testbasis und
messbarer Performance-Baseline -- noch keine neue GL-Version.

------------------------------------------------------------------------

## 12. Erfolgskriterien

vitaGL2 ist erfolgreich, wenn es:

1.  Bestehende vitaGL-Ports ohne größere Anpassungen ausführen kann.
2.  Mehr reale GLES-2.0- und Desktop-GL-Portierungen ermöglicht.
3.  `vita-shaderc` reproduzierbar und unabhängig testbar integriert.
4.  Shader-Probleme schneller und nachvollziehbarer diagnostiziert.
5.  In festgelegten Benchmarks keine Performance-Regressionen einführt.
6.  Speicher- und Synchronisationsfehler besser erkennt.
7.  Neue Features ehrlich über Capability-Abfragen meldet.
8.  Von weiteren Entwicklern reproduzierbar gebaut und erweitert werden
    kann.

Nicht die Anzahl unterstützter Extensions ist die wichtigste Kennzahl,
sondern die Zahl zusätzlicher Spiele, die korrekt und mit brauchbarer
Performance laufen.

------------------------------------------------------------------------

## 13. Referenzen und Ausgangspunkte

-   [vitaGL -- Upstream
    Repository](https://github.com/Rinnegatamante/vitaGL)
-   [PS Vita Porting Wiki -- Grafiktreiber und
    APIs](https://metalsyntax.github.io/psvita-porting-wiki/14-base-guide-gl33ntwine/)
-   [PVR_PSP2 -- Treiber und
    Tests](https://github.com/GrapheneCt/PVR_PSP2)
-   [VitaSDK](https://github.com/vitasdk)

------------------------------------------------------------------------

## Abschließende Architekturentscheidung

**Empfohlener Weg:** vitaGL2 als kompatiblen Fork mit sauberer interner
Modularisierung entwickeln. `sceGxm` bleibt das primäre Backend.
`vita-shaderc` ist die einzige maßgebliche
Shader-Compiler-Implementierung und wird über versionierte Artefakte
sowie eine klar definierte Schnittstelle integriert.

Zuerst werden Bestandsaufnahme, Testbasis, GLES-2.0-Korrektheit,
Compilerintegration und Performance verbessert. Danach folgen
ausgewählte GLES-3.x-Funktionen mit konkretem Portierungsnutzen.

Ein alternatives PVR_PSP2-Backend bleibt ein optionales Experiment. Es
darf weder die erste Entwicklungsphase blockieren noch die
Standardinstallation komplizierter machen.

So entsteht ein Grafikstack, der vorhandene Compilerarbeit nutzt und
tatsächlich mehr Spiele auf die PS Vita bringt.
