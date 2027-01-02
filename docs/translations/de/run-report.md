# Laufbericht

`anyps5-report.json` ist eine strukturierte Zusammenfassung eines Laufs. [`run-report.schema.json`](https://github.com/boykopovar/AnyPS5/blob/main/docs/run-report.schema.json) ist die einzige maßgebliche Quelle für seine Struktur; die Beispielberichte in [`run-report-fixtures/`](https://github.com/boykopovar/AnyPS5/tree/main/docs/run-report-fixtures) sind alle dagegen gültig. Dies ist Version 1. Ein hinzugefügtes Feld behält Version 1 bei; das Umbenennen oder Entfernen eines Felds oder eine Änderung seiner Bedeutung ergibt Version 2.

Gib eine lesbare Zusammenfassung eines Berichts so aus:

```sh
python3 tools/run_report_summary.py path/to/anyps5-report.json
```

Die Zusammenfassung enthält das Ergebnis des Laufs, die am weitesten beobachtete Stufe, Zählwerte zum Rendering, Systemangaben und vorhandene Diagnosen zu fehlenden Funktionen und Shadern. Sie gibt an, wenn ein Abschnitt nicht gesammelt oder eine Liste gekürzt wurde. Das Werkzeug schreibt UTF-8 auf stdout. Es liest den lokalen Bericht und lädt ihn nicht hoch.

Der Befehl endet mit 0, wenn er eine Zusammenfassung ausgibt, auch wenn der im Bericht aufgezeichnete Lauf fehlgeschlagen ist. Er endet mit 2, wenn er den Bericht nicht lesen oder auswerten kann. Prüfe anhand der Zeile `Result` der Zusammenfassung oder des Felds `run.exit` im JSON-Bericht, wie die App geendet hat.

Windows PowerShell 5.1 schreibt standardmäßig UTF-16LE, wenn du einen Befehl mit `>` umleitest. Um die Zusammenfassung als UTF-8 zu speichern, lass `cmd` die Ausgabe umleiten.

```powershell
cmd /d /c 'python tools/run_report_summary.py "path to/anyps5-report.json" > summary.txt'
```

Die Datei bleibt auf deinem Rechner. Es wird nichts hochgeladen, solange du sie nicht teilst.

Die Textzusammenfassung zeigt eine Vorschau der ersten fünf Zeilen jeder Liste fehlender Funktionen oder nicht unterstützter Shader. Eine Meldung,
dass der vollständige Bericht weitere Zeilen enthält, bezieht sich auf Einträge, die im JSON noch vorhanden sind. Eine Anzahl ausgelassener Einträge
bezieht sich auf Beobachtungen, die die Laufzeitumgebung nicht in das JSON aufgenommen hat.

## Mehrere Berichte auswerten

Übergib die Berichtsdateien an `--triage`, um eine JSON-Übersicht auszugeben, ohne eine App zu starten:

```sh
python3 tools/run_report_summary.py --triage run-a/anyps5-report.json run-b/anyps5-report.json
```

Die Ausgabe `anyps5-run-triage` in Version 1 enthält die Anzahl der Eingabedateien, eindeutige Läufe, doppelte Berichte und Gruppen nach Title-ID, Inhaltsversion, Build-Commit, Release und Änderungsstatus. Ein unbekannter Wert bleibt `null`. Diese Gruppen beschreiben die übergebenen Berichte. Sie belegen nicht, dass die Läufe identische Hardware oder Einstellungen verwendet haben.

Jede Gruppe zählt aufgezeichnete Exit-Arten, Stufen und Stoppgründe. Ihre Liste fehlender Funktionen zählt die Läufe, die jede Funktion beobachtet haben, und die Gesamtzahl der aufgezeichneten Aufrufe. Die Abdeckung fehlender Funktionen unterscheidet vollständige Listen, Teillisten und Läufe, die die Daten nicht gesammelt haben. Ein wiederhergestellter oder unvollständiger Lauf oder ein Lauf, der fehlende Funktionen weggelassen hat, hat bei eingeschalteter Sammlung eine teilweise Abdeckung. Nur eine vollständige leere Liste wird in `complete_without_observations` gezählt. Ein fehlender Bericht liefert keine Belege.

Das Array `missing_functions` gruppiert nach dem Paar aus `library` und `name`. Eine Bibliothek mit dem Wert null bleibt getrennt
von einer bekannten Bibliothek mit demselben Funktionsnamen. Drei Aufrufe in einem Lauf und ein Aufruf
in einem anderen ergeben zum Beispiel `observed_calls: 4` und `runs: 2` für dasselbe Paar. Berücksichtige beim Vergleich von Gruppen
neben diesen Summen auch die Abdeckungszahlen.

Kopien mit derselben Lauf-ID und übereinstimmenden Triage-Daten zählen einmal. Widersprechen sich zwei Berichte bei den Triage-Daten eines Laufs, endet der Befehl mit 2 und nennt die widersprüchliche Eingabedatei anhand ihrer Position. Ein Bericht, den er nicht lesen oder auswerten kann, führt ebenfalls zu Exit 2, ohne teilweise Zusammenfassung. Die Übersicht lässt Lauf-IDs, Dateipfade, Systemangaben und frei formulierte Stoppmeldungen weg.

## Abschalten

Der Bericht wird standardmäßig geschrieben. Schalte ihn mit dem Startparameter `--aps5-report=off` oder der Umgebungsvariable `APS5_REPORT=0` ab. Der Parameter hat Vorrang vor der Umgebungsvariable, und die Umgebungsvariable hat Vorrang vor dem Standard (an). Es gibt keine INI-Einstellung. Der Parameter erfordert eine App, die mit einem ausreichend neuen Relinker konvertiert wurde; die Umgebungsvariable funktioniert auch mit älteren Konvertierungen. Die Laufzeitumgebung liest den Parameter aus der Befehlszeile und entfernt ihn nicht, sodass die App `--aps5-report=...` in ihren Argumenten sehen kann. Startet sich die App selbst neu, wird die Wahl über `APS5_REPORT` weitergegeben.

## Wo er gespeichert wird

`anyps5-report.json` wird neben die Programmdatei der App geschrieben. Kann der Bericht dort nicht geschrieben werden, sieh unter `reports/<run id>/` im AnyPS5-Datenordner deines Betriebssystems nach.

- Windows verwendet `%LOCALAPPDATA%\AnyPS5`.
- Linux verwendet `$XDG_DATA_HOME/AnyPS5`, wenn `XDG_DATA_HOME` ein absoluter Pfad ist, sonst `$HOME/.local/share/AnyPS5`.
- macOS verwendet `~/Library/Application Support/AnyPS5`.

Bei einem sauberen Ende zeigt die Erfolgsmeldung nur den Dateinamen des Berichts. Der Name des Ausweichordners ist die `run.id` des Berichts, eine zufällige Zeichenfolge aus 32 Hexadezimalzeichen in Kleinschreibung.

Der Bericht wird einmal geschrieben, wenn der Lauf über `exit` oder `_exit` des Gasts endet, unter Linux und macOS außerdem, wenn der Einstiegspunkt zurückkehrt oder der Host `std::exit` aufruft. Unter Windows schreiben nur `exit` und `_exit` einen Bericht: Eine Rückkehr aus dem Einstiegspunkt schreibt keinen, weil Exit-Handler einer DLL innerhalb des Loader-Locks laufen. Der Code für Windows und macOS und der Junction-Test wurden nicht ausgeführt. Ein Lauf, der an einer Ausnahme stoppt, die nichts abfängt (`std::terminate`), etwa beim Aufruf einer nicht implementierten Funktion, schreibt den Bericht mit Exit `abort`, bevor der Terminate-Handler läuft, oder danach, wenn die App einen eigenen Handler installiert hat. Ein Lauf, der zwangsweise beendet wird oder abstürzt, schreibt keinen Bericht.

## Was `anyps5.modified` bedeutet

`true` bedeutet, dass der Git-Baum des Builds Änderungen an versionierten Dateien, nicht ignorierte unversionierte Dateien oder ein geändertes Submodul hatte. Wird die Herkunft der Bibliotheken geprüft, setzt auch eine registrierte Bibliothek, die aus einem anderen Commit oder einem geänderten Baum gebaut wurde, den Wert auf `true`. `false` bedeutet, dass der Build und alle geprüften Bibliotheken unverändert waren und übereinstimmten. Der Wert ist `null`, wenn der Git-Zustand des Builds unbekannt ist oder wenn ein sonst unveränderter Build eine benötigte Bibliothek nicht prüfen kann.

## Unbekannt ist null

Ein Wert, den die Laufzeitumgebung nicht kennen kann, ist `null`, nie eine Schätzung. Das gilt für `anyps5.*`, jedes Feld unter `game.*` und `system.*`, das ganze Objekt `system.gpu`, `run.exitCode`, `stop.source` und Angaben zu Instruktionen. Lies null als „unbekannt“, nicht als false oder 0.

Jeder Textwert im Bericht durchläuft denselben Filter für Benutzernamen, Hostnamen, Adressen und Kontonummern. Eine Version aus vier durch Punkte getrennten Zahlen (`1.2.3.4`) sieht wie eine IPv4-Adresse aus und wird daher weggelassen (null), statt zu riskieren, eine Adresse zu schreiben; Versionen aus drei Zahlen (`01.002.000`) und Release-Tags (`v0.1.3`) bleiben erhalten.

Lauf-ID und Commit werden nur anhand ihrer Hexadezimalmuster geprüft. Der Bericht enthält immer `run.id`. Der Build-Commit `anyps5.commit` kann `null` sein. Ist er bekannt, hat er im Bericht 40 Hexadezimalzeichen, und die Zusammenfassung zeigt die ersten 12. Sind Commit, Release und Änderungsstatus alle unbekannt, wie in `missing-metadata-gpu.json`, hat die Zusammenfassung keine Zeile `Build`.

`game.titleId` wird nur übernommen, wenn sie dem Muster von `PPSA` oder `CUSA` entspricht (vier Großbuchstaben und fünf Ziffern); sonst ist sie null.

## Lauf

Die Zusammenfassung stellt die am weitesten fortgeschrittene Stufe neben die gesamte Laufzeit. In `stop-none.json` bedeutet `Progress: presents after 312.4 seconds`, dass der Lauf 312,4 Sekunden dauerte. Der erste Frame wurde nach 9,3 Sekunden dargestellt (`milestones.firstPresent`), und das Fenster zur Berechnung der durchschnittlichen FPS dauerte 303,1 Sekunden (`fpsWindowSeconds`).

Dasselbe Beispiel zeigt `Rendering: 12580 frames, 41.50 average FPS` ohne Zeile `Frame times`. Die Felder `frameMs` und `longestFrameMs` sind in Version 1 optional. Die Zusammenfassung zeigt alle verfügbaren Messwerte und lässt die Zeile weg, wenn beide Felder fehlen oder `null` sind.

| Feld | Bedeutung |
|---|---|
| `seconds` | Gesamte seit Beginn des Laufs verstrichene Zeit in Sekunden. |
| `stage` | Der am weitesten fortgeschrittene Meilenstein, den die Laufzeitumgebung beobachtet hat. `unknown` ist der Startwert. Die Laufzeitumgebung meldet nie `converts`: Die Konvertierung findet im Konverter statt. |
| `loads` | Die Einstiegsbrücke hat ihre Startübergabe erreicht. Unter Windows ist das nach dem Laden der Startbibliotheken und dem Auflösen der sofort benötigten Importe. Importe können weiterhin später geladen werden. |
| `starts` | Die Einstiegsbrücke hat den Aufruf des Haupteinstiegspunkts der App erreicht. |
| `first-draw` | Die App hat einen Draw oder Dispatch an die GPU übergeben. |
| `presents` | Die GPU hat einen Frame der App zur Anzeige angenommen. Das belegt nicht, dass der Frame sichtbar oder nicht schwarz war. |
| `milestones` | Sekunden seit dem Start für jeden beobachteten Meilenstein. |
| `exit` | Das Schema akzeptiert `clean`, `crash`, `abort` oder `killed`. Ein Exit-Code der App ungleich 0 ist nicht automatisch ein Absturz. |
| `exitCode` | Der Exit-Code des Prozesses, wenn bekannt, sonst null. |
| `averageFps`, `fpsWindowSeconds` | Bilder pro Sekunde, gemessen vom ersten bis zum letzten dargestellten Frame, und die Länge dieses Zeitfensters in Sekunden. Beide sind null bei weniger als zwei dargestellten Frames. |
| `frameMs` | Perzentile der Frame-Zeit in Millisekunden: `p50`, `p90` und `p99` der Intervalle zwischen dargestellten Frames, über die letzten 2048 Intervalle. Null bei weniger als zwei dargestellten Frames oder wenn Meilensteine nicht abgedeckt sind. Für `n` sortierte Intervalle ist das Perzentil `p` der Wert an der nullbasierten Position `floor(p * n)` oder der letzte Wert, wenn diese Position hinter dem Ende liegt. Das ist dieselbe Rechnung, die der optionale Leistungs-Trace verwendet. Es ist nicht Nearest-Rank: Bei 10 Intervallen ist `p50` der 6. Wert und `p90` der 10., wo Nearest-Rank den 5. und den 9. ergibt. `tools/presentmon_compare.py` meldet Nearest-Rank, daher kann sein `p99` für dieselben Frames einen Rang niedriger liegen als dieses. |
| `longestFrameMs` | Der längste Abstand zwischen zwei präsentierten Frames über den gesamten Lauf, in Millisekunden. Ein Frame, der den größten Teil des Laufs auf dem Bildschirm bleibt, weil die App eingefroren ist oder auf einem Bildschirm stand, der nicht neu zeichnet, ist hier sichtbar, auch wenn `averageFps` und `frameMs` gewöhnlich aussehen. Null bei weniger als zwei präsentierten Frames oder wenn Meilensteine nicht abgedeckt sind. Berichte von Builds vor diesem Feld haben kein `longestFrameMs`. |
| `redZone` | Zählwerte zum Red-Zone-Framing, unter Windows aus dem Abschnitt `.rzframe` der ausführbaren Datei gelesen: `leaves` (gefundene Red-Zone-Leaf-Funktionen), `unframed` (Leaf-Funktionen, die ohne Frame blieben) und `imagesWithoutBounds` (Images ohne `.eh_frame`-Grenzen). Fehlt auf anderen Plattformen oder wenn die ausführbare Datei keinen Abschnitt `.rzframe` hat. |
| `recovered` | True für einen Bericht, der rekonstruiert wurde, nachdem der Lauf endete, ohne einen zu schreiben. In diesem Fall verlangt das Schema in Version 1, dass `exit` gleich `killed`, `exitCode` gleich `null` und `stop.reason` gleich `unclean-unknown` ist. |
| `incomplete` | Die Laufzeitumgebung setzt dieses Flag, wenn sie eine Beobachtung verwirft. Das Schema verlangt außerdem, dass es für jeden wiederhergestellten Bericht true ist. |

Die aktuelle Laufzeitumgebung schreibt keinen Bericht, wenn ein Lauf zwangsweise beendet wird oder abstürzt. Das synthetische Beispiel `killed-recovered.json` veranschaulicht einen wiederhergestellten Bericht, den das Schema in Version 1 akzeptiert. Das Zusammenfassungswerkzeug liest dieses Beispiel und gibt `Result: killed` sowie eine Wiederherstellungswarnung aus.

## Laufrezept

Nach dem Schreiben von `anyps5-report.json` versucht die Laufzeitumgebung, `anyps5-recipe.json` daneben zu schreiben. Das Rezept enthält `run.id`, `anyps5.commit` (den Build-Commit oder null), `argv` (die Prozessargumente) und `environment` (die `ANYPS5_*`-Variablen, die beim Start des Prozesses gesetzt waren und den Namensfilter passieren; Werte aus der [Einstellungsdatei](USAGE.md#einstellungsdatei) gehören nicht dazu, diese nennt das Log). `configFiles` enthält den Dateinamen aus `ANYPS5_INPUT_CONFIG`, sofern angegeben. Standard-Eingabebelegungen oder Profile pro Spiel ermittelt die Laufzeitumgebung für diese Liste nicht.

`input` hält fest, woher die Controller-Eingaben kamen. `recording` ist `anyps5-pad.txt`, wenn die Laufzeitumgebung die Eingaben des Laufs neben den Bericht geschrieben hat (siehe unten), sonst null, und `recordingTruncated` ist true, wenn diese Datei an ihrer Größengrenze aufgehört hat. `script`, `replay` und `record` sind die in `APS5_PAD_SCRIPT`, `APS5_PAD_REPLAY` und `APS5_PAD_RECORD` angegebenen Dateinamen ohne Ordner oder null; `scriptLoopMs` ist `APS5_PAD_SCRIPT_LOOP_MS`, wenn ein Skript in einer Schleife läuft. `live` ist true, wenn `APS5_PAD_INPUT_FILE` oder `APS5_PAD_SCRIPT_LIVE` gesetzt war, also einige Eingaben ankamen, während die App lief, und nur eine Aufzeichnung sie enthält. `keyboardIgnored` ist true, wenn `APS5_NO_PAD_INPUT` gesetzt war.

Wenn der Bericht an und `APS5_PAD_RECORD` nicht gesetzt ist, hält die Laufzeitumgebung jede Änderung der Tasten, Sticks und analogen Trigger fest, die die App von Controller-Port 0 liest, gleich woher sie kam (von einem Controller, der Tastatur, einem Pad-Skript oder `APS5_PAD_INPUT_FILE`), und schreibt sie als `anyps5-pad.txt` neben den Bericht, in dem Format, das `APS5_PAD_RECORD` schreibt. Starte die App mit `APS5_PAD_REPLAY=anyps5-pad.txt`, um ab ihrem ersten Lesen des Controllers dieselben Tasten zu denselben Zeiten zu drücken. Die Datei enthält höchstens 4 MiB; spätere Änderungen werden weggelassen, und die Wiedergabe hält den letzten festgehaltenen Zustand. Ein Lauf, in dem die App den Controller nie gelesen hat, schreibt keine Datei, und eine ältere `anyps5-pad.txt` im Ordner wird entfernt, sodass die Datei neben einem Bericht immer aus diesem Lauf stammt. Ein Lauf, der endet, ohne seinen Bericht zu schreiben, etwa durch einen Absturz, schreibt auch keine Eingabedatei.

Werte durchlaufen denselben Textfilter wie der Bericht, sodass ein Pfad oder ein Benutzername als `[redacted]` erscheint. Eine Variable, deren Name `TOKEN`, `KEY`, `PASSWORD` oder `SECRET` enthält, wird nie geschrieben, unabhängig von ihrem Wert. Schlägt das Schreiben des Rezepts fehl, ist der Bericht trotzdem verfügbar.

## Ende

`stop.kind` ist `none` und `stop.reason` ist `guest-exit` bei einem Lauf, der über den Exit-Pfad geendet hat. Hat der Host die App zuvor zum Beenden aufgefordert, ist `stop.reason` `quit-requested`: Die Meldung lautet `The window was closed.`, wenn das Fenster geschlossen wurde, und besagt, dass der Lauf zum Beenden aufgefordert wurde, ohne dass sein Fenster geschlossen wurde, wenn die Aufforderung auf anderem Weg kam, etwa als SIGTERM von `timeout`, Strg+C oder ein Quit-Befehl. Ein Lauf, der in `std::terminate` geendet hat, hat `stop.reason` `runtime-stop`: `stop.kind` ist `missing-function` mit der Funktion und ihrer `source`, wenn eine nicht implementierte Funktion eine Ausnahme ausgelöst hat, sonst `other` mit dem Text der Ausnahme als Meldung. Das Schema führt die übrigen Arten und Gründe auf; dieser Build schreibt nur diese.

## Was `system` enthält

`system.osVersion` ist Name und Version des Betriebssystems (unter Linux `NAME` und `VERSION_ID` der Distribution aus `os-release` und die ersten drei Zahlen des Kernel-Release, zum Beispiel `Ubuntu 24.04 (kernel 5.15.153)`; was der Hersteller oder der Benutzer an das Kernel-Release angehängt hat, wird weggelassen), `system.cpu` ist der Modellname der CPU (ohne nachgestellte Taktfrequenz wie ` @ 3.50GHz`), `system.ramGiB` ist der installierte Arbeitsspeicher in ganzen GiB, und `system.gpu` ist das Grafikgerät, das die Laufzeitumgebung ausgewählt hat: `vendor` (aus der PCI-Hersteller-ID: `AMD`, `NVIDIA`, `Intel`, `Apple` oder `Other`), `name`, `driver` (der eigene Name und Versionstext des Treibers) und `vulkan` (die API-Version des Geräts). `gpu` wird gesetzt, wenn das Gerät ausgewählt wird, und ist daher im Bericht eines Laufs, der vorher gestoppt hat, null. Dies sollen Modell- und Versionsnamen sein, und sie werden wie jeder andere Text gefiltert: Eine Zeichenfolge, die deinen Anmeldenamen, den Namen deines Home-Ordners, eine Adresse, eine Kontonummer, eine UUID, einen Pfad, eine E-Mail-Adresse oder ein seriennummerähnliches Token enthält, wird aus dem Bericht weggelassen (dieses Feld wird null). Dein Hostname wird ebenfalls verglichen, mit einer Ausnahme: Nur in `system.osVersion` ist ein Hostname erlaubt, wenn er dem Bezeichner einer öffentlichen Distribution aus einer festen Liste im Quellcode entspricht (`ubuntu`, `debian`, `fedora`, `arch`, `cachyos`, `manjaro`, `nixos` usw.) und die `ID` in `os-release` des Rechners derselbe Eintrag ist (ein Rechner namens `cachyos` mit CachyOS behält `CachyOS`). Die `ID` ist Text, den ihr Besitzer bearbeiten kann, daher zählt sie nur, wenn sie sich parsen lässt (passende Anführungszeichen oder keine) und auf der Liste steht; `NAME` und `ID_LIKE` zählen nie. Ein Host, der nach einer Distribution benannt ist, die nicht auf der Liste steht, oder dessen `os-release` etwas anderes angibt, verliert den Betriebssystemnamen in `system.osVersion`. Ein `os-release`-Wert mit einem nicht geschlossenen Anführungszeichen wird nicht verwendet, und die Betriebssystemversion fällt dann auf den Rest zurück (zum Beispiel `Linux (kernel 6.8.0)`). In `cpu`, `gpu.name` und `gpu.driver` wird jeder Name verglichen. Ein Anmeldename erhält diese Ausnahme nie, daher macht ein Anmeldename, der einem Wort des Distributionsnamens entspricht (`arch` unter Arch Linux), `system.osVersion` zu null. Jede Rechner-Zeichenfolge, die deinen Anmeldenamen enthält, wird vollständig geleert, daher leert ein Anmeldename `arc` auch `Intel Arc`. Die Regel für seriennummerähnliche Werte (zwölf oder mehr Buchstaben und Ziffern, mit beidem) verwirft auch eine Treiber-Zeichenfolge mit einem langen Git-Hash, wie sie Entwicklungs-Builds von Mesa enthalten.

## Welche Meilensteine ein System aufzeichnet

| System | `loaded`, `started` | `firstDraw`, `firstPresent` | `stage`, `framesPresented`, Bildrate |
|---|---|---|---|
| Linux | nie aufgezeichnet | aufgezeichnet | aufgezeichnet |
| Windows | aufgezeichnet mit einem aktuellen Relinker und einer Laufzeitumgebung, die den Berichts-Hook unterstützt | aufgezeichnet | aufgezeichnet |
| macOS | aufgezeichnet | aufgezeichnet | aufgezeichnet |

Die aktuelle Laufzeitumgebung setzt `coverage.milestones` auf jedem System in der Tabelle auf true. Ein fehlender Meilenstein kann bedeuten, dass der Lauf vorher endete oder dass das System oder die Konvertierung ihn nicht unterstützt. Läufe unter Linux und mit älteren Windows-Konvertierungen können `first-draw` oder `presents` ohne `loaded` oder `started` erreichen. Insbesondere `firstDraw` wird nicht durch Compute-Arbeit gesetzt, die einzeln übergeben und abgewartet wird.

Prüfe `coverage.milestones`, bevor du eine Null in `run.framesPresented` interpretierst. Ist die Abdeckung false, wie in `missing-metadata-gpu.json`, ist die Stufe `unknown`, die Meilensteine sind leer und die Null ist ein Platzhalter. Die Zusammenfassung meldet `Rendering: milestone data was not collected`. Bei aktivierter Abdeckung hält `zero-present.json` eine gemessene Null fest und die Zusammenfassung meldet `Rendering: 0 frames`.

## Was die Laufzeitumgebung zählt

- `milestones.firstDraw` wird gesetzt, wenn ein Batch mit einem aufgezeichneten Draw oder Dispatch des Gasts von der GPU-Queue angenommen wurde. Ein Draw des Gasts zählt in beiden Arten von Batches, die die Laufzeitumgebung übergibt; ein Compute-Dispatch des Gasts zählt nur, wenn er im Haupt-Batch der Laufzeitumgebung aufgezeichnet ist (ein Dispatch, der einzeln übergeben und abgewartet wird, setzt den Meilenstein nicht). `firstPresent` und `framesPresented` zählen Anzeigepuffer des Gasts, die die Swapchain-Queue angenommen hat (auch einen suboptimalen); interne Clears, Testpixel und abgelehnte Presents werden nicht gezählt. Unter Windows wird `loaded` aufgezeichnet, bevor die Start-Initialisierer des Gasts laufen oder die Argumente des Haupteinstiegspunkts vorbereitet werden. `started` wird unmittelbar vor der Übergabe der Kontrolle an diesen Einstiegspunkt aufgezeichnet.
- `missing.functions` zählt Aufrufe einer Funktion, die die Laufzeitumgebung nicht implementiert. Die Bibliothek ist der Ordner, in dem der Stub kompiliert wird; ein Aufruf aus älterem Code, der nicht angibt, wo er erfolgt, hat als Bibliothek null. Der Name ist der exportierte Name ohne das Suffix der Laufzeitumgebung; ein Name, der nicht zum Schema passt, wird nicht aufgeführt und in `truncated.functions` gezählt.
- `shaders.compiled` und `failed` zählen Kompilierungen dort, wo sie stattfinden (einmal pro Variante); die Wiederverwendung einer Variante, im Speicher oder aus dem Disk-Cache, zählt als Cache-Treffer.
- `shaders.compileMs` ist die gesamte in diesen Kompilierungen verbrachte reale Zeit in Millisekunden, fehlgeschlagene eingeschlossen. `shaders.slowCompiles` zählt Kompilierungen, die länger als 100 ms gedauert haben. Beide fehlen, wenn die Shader-Abdeckung aus ist. Sie werden auf dem Rechner gemessen, auf dem die App lief; vergleiche sie daher nur auf demselben Rechner.
- `shaders.unsupported` führt Instruktionen auf, die der Recompiler nicht übersetzen konnte, nach Kodierungsfamilie und numerischem Opcode (der Name ist null). Es führt auch Instruktionen aus Shadern auf, die vorbereitet und nie verwendet wurden, sodass ein Eintrag für sich nicht bedeutet, dass der Lauf daran gestoppt hat; das geben die Stopp-Angaben an.
- `shaders.imageFormats` zählt Formatabfragen des Gasts, ausgenommen die Prüfung der Gerätefunktionen beim Start, mit der Verwendung `other`, sowie die Formate, die die Laufzeitumgebung abgelehnt hat. Es misst, wie oft ein Format abgefragt wurde, nicht wie viele Bilder es verwendet haben. `shaders.descriptors` zählt die Bindings von Shadern, wie sie für einen Draw vorbereitet wurden; die Zahl misst Nutzung, nicht verschiedene Shader.
- `truncated` zählt verworfene Einträge (eine Funktion, eine Instruktion, ein Format, eine Binding-Art), jeden einmal, gleich wie viele Aufrufe er hatte. Musste ein Hook eine Beobachtung aufgeben, weil der Collector belegt war, ist der zugehörige Zähler mindestens 1 und der Bericht ist als `incomplete` markiert.
- Nichts in dieser Liste wird gesammelt, gezählt oder durchsucht, wenn der Bericht aus ist.

## Grafikwarnungen

`graphics.warnings` zählt Ereignisse, nach denen ein Bild falsch sein kann, obwohl der Lauf weitergeht. Schau zuerst hier nach, wenn ein Titel läuft und etwas Falsches zeigt. Ein Eintrag ist ein Hinweis, kein Beweis: Manche Titel überschreiben Ergebnisse absichtlich und sehen trotzdem richtig aus.

| `id` | Was passiert ist |
|---|---|
| `image-results-dropped` | In den Speicher eines Bildes wurde geschrieben, während das Bild für denselben Block oder dieselbe Seite noch Ergebnisse der GPU hielt. Die geschriebenen Bytes blieben erhalten, und die Ergebnisse dieses Blocks oder dieser Seite wurden verworfen. Das ist normal, wenn ein Titel alles überschreibt. Ergebnisse, die die Laufzeitumgebung vergleichen konnte, werden nur in den 16 Bytes um einen Schreibzugriff verworfen, und diese werden nicht gezählt. |
| `image-destroyed-with-results` | Ein Bild wurde freigegeben, bevor seine Ergebnisse den Speicher der App erreichten. Ganz am Ende eines Laufs ist das normal. |
| `shadow-results-lost` | Ergebnisse, die die Laufzeitumgebung neben importiertem Speicher hielt, gingen verloren, als der Import endete oder sich änderte. |
| `multisample-target-not-published` | Ein Multisample-Farbziel konnte nicht in den Speicher geschrieben werden, bevor die GPU es dort las. |
| `write-back-failed` | Ein Schritt nach dem Ende der GPU-Arbeit schlug fehl, sodass dessen Ergebnisse im Speicher der App fehlen können. |
| `labels-dropped` | Das Aufzeichnen von Labels, auf die die App möglicherweise wartet, schlug fehl. Einige davon wurden womöglich nicht geschrieben. |
| `occlusion-samples-lost` | Gezählte Samples einer Occlusion-Abfrage gingen mit verworfener Arbeit verloren. |
| `snapshot-changed` | Konstanten oder Deskriptoren änderten sich, nachdem der Draw oder Dispatch, der sie liest, vorbereitet worden war. |
| `draw-skipped`, `dispatch-skipped` | Ein Schalter wie `APS5_SKIP_REFUSED_DRAWS`, `APS5_SKIP_REFUSED_DISPATCHES` oder `APS5_SKIP_SHADER` hat einen Draw oder Dispatch ausgelassen. |
| `draw-not-compiled`, `dispatch-not-compiled` | Ein Draw oder Dispatch wurde ausgelassen, weil sein Shader noch kompiliert wurde. |
| `viewport-index-ignored`, `layer-export-ignored` | Ein Shader kann einen Viewport oder Layer auswählen, dem der Draw nicht folgt. |
| `mip-dcc-keys-ignored` | Kompressionsmetadaten eines Array- oder 3D-Farbziels mit Mipmaps werden nicht gelesen. |

`count` gibt an, wie oft es passiert ist, und `firstSeconds` die Zeit seit dem Start, zu der es zum ersten Mal passierte. Die letzten drei IDs sind Einstellungen: Ihr `count` sagt, wie oft die Einstellung dekodiert wurde, nicht, wie viele Draws sie verändert hat. Die Liste ist leer, wenn nichts vermerkt wurde. `graphics` fehlt, wenn die App keine Grafikbibliothek geladen hat, und in Berichten älterer Builds.

## Listen, Abdeckung und Kürzung

- `missing.functions[]`: `library` kann null sein. `calls` zählt Aufrufe, die die fehlende Funktion erreicht haben. Der erste beendet meist den Lauf, daher ist 1 häufig; dies ist keine Liste von allem, was nicht implementiert ist.
- Ist `coverage.shaders` true, zählen `shaders.compiled` und `failed` Kompilierungen ohne Cache-Treffer. In `missing-metadata-gpu.json` zeigt die Zusammenfassung `Shaders: 0 compiled, 0 failures`, obwohl die optionalen Felder `cacheHits`, `compileMs` und `slowCompiles` fehlen. Ist die Abdeckung false, sind beide Zähler Platzhalter mit dem Wert null, und die Zusammenfassung meldet `Shaders: compilation data was not collected`.
- `shaders.unsupported[]` hat `encoding`, `opcode` (Name) und `modifiers`, jeweils null, wenn sich der Fehler nicht einer einzelnen Instruktion des Gasts zuordnen lässt. Ein unbekannter numerischer Opcode behält seine Zahl in `opcodeValue`, mit `opcode` null.
- `shaders.imageFormats[]` und `descriptors[]` haben `status` (`accepted`, `rejected` oder `unknown`), `usage` und `count`. `count` zählt Prüfungen, nicht Pixel. „accepted“ belegt nicht, dass jede Verwendung funktioniert.
  - `usage` eines Bildformats: `sampled`, `storage`, `color-target`, `depth-target`, `transfer`, `other`.
  - `usage` eines Deskriptors ist der Zugriff: `read`, `write`, `atomic`, `other`.
- `coverage` gibt an, welche Abschnitte die Laufzeitumgebung für diesen Lauf gesammelt hat. Eine Liste kann leer sein, weil nichts passiert ist oder weil dieser Build sie nicht sammelt. Ist die Abdeckung eines Abschnitts aus, lies seine leere Liste nicht als „nichts fehlt“.
- `truncated` zählt die aus jeder begrenzten Liste verworfenen Einträge, sodass eine begrenzte Liste nie vollständig wirkt.

Listen sind nach Anzahl sortiert, höchste zuerst. Sie enthalten höchstens 200 Einträge (`missing.functions`, `shaders.unsupported`) oder 100 (`imageFormats`, `descriptors`); Zeichenfolgen sind höchstens 300 Zeichen lang. Die ganze Datei umfasst höchstens 65536 Byte UTF-8. Wäre sie größer, entfernt die Laufzeitumgebung den letzten Eintrag aus der Liste mit den meisten Einträgen und erhöht den Zähler `truncated` dieser Liste. Das wiederholt sich, bis der Bericht passt. Überschreitet er das Limit auch mit leeren Listen, schreibt die Laufzeitumgebung den Bericht nicht.

## Datenschutz

Nur bekannte, strukturierte Werte werden übernommen. Frei formulierter Text, für den die Laufzeitumgebung nicht bürgen kann, wird weggelassen (null). Die Datei enthält keine Benutzernamen, Home-Pfade, Hostnamen, IP- oder MAC-Adressen, Seriennummern, Konto-IDs, Spielstände oder Screenshots. Pfade sind relativ zum AnyPS5-Quellbaum.
