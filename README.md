# ACARS.APP – ACARS-Empfang als ICAP-App für den IC-705

Eine App für das [Icom App SDK (ICAP)](https://github.com/sq6emm/icap-sdk) von SQ6EMM, die
**VHF-ACARS** (ARINC 618, 2400 Bit/s MSK im Flugfunkband, AM) direkt im IC-705 dekodiert.
Funktional orientiert sich die App am ACARS-Empfang der Firmware
[BI1BIF/IC-705-Firmware](https://github.com/BI1BIF/IC-705-Firmware) (v1.7/v1.8): Empfang in AM auf
dem Flugfunkband, Liste der gehörten Flüge mit Kennung und Empfangszeit, Nachrichtentext, Erkennung
von Positionsmeldungen (ADS-C, Positionstexte in Labels wie H1/16) mit **Entfernung und Peilung**
zum eigenen Standort, OOOI-Meldungen (Q-Labels) mit Abflug-/Zielflughafen.

Der Unterschied: BI1BIF patcht die Firmware direkt. Diese App nutzt ausschließlich die öffentliche
ICAP-Schnittstelle (`icap.h`) und läuft auf der Custom-Firmware von SQ6EMM als normale `*.APP`
neben den anderen Apps. Firmware-Adressen werden nicht verwendet.

> **Status:** Der Decoder ist mit echten ACARS-Aufnahmen und synthetischen Signalen getestet, die
> ganze App im Host-Emulator (x86 und ARM Cortex-A9 unter QEMU). **Auf einem echten IC-705 lief sie
> noch nicht.** Bitte zuerst ausprobieren und Rückmeldung geben.

## Voraussetzungen

- **IC-705** (E oder J) mit der ICAP-Custom-Firmware von SQ6EMM, ab Release **20261119v14**
  (Loader mit ABI 3 und 8-kHz-Empfangsaudio). Firmware-Image und Laufzeitdateien im App-Ordner
  gehören zusammen und müssen aus demselben Release stammen.
- Für die Übergabe an die **RX History** des Funkgeräts: Release **20261204v17** oder neuer
  (`@RADIO`, `@MYPOS`, `@DVHDR`, `@DVSD`). Ältere Firmware: Die App läuft, nur ohne diese Funktion.
- Der IC-9700 wird nicht unterstützt, weil er das Flugfunkband nicht empfängt.

## Installation

1. `ACARS.APP` in den App-Ordner der SD-Karte kopieren (dort, wo auch `FT8.APP` usw. liegen).
2. Optional: `ACARS.CFG` (siehe unten) in denselben Ordner.
3. Starten über **MENU › SET › Apps › ACARS**.
   Für Autostart `ACARS.APP` in die erste Zeile von `AUTORUN.CFG` schreiben.

Die App ist mit `--background` gepackt: **EXIT** blendet das Fenster nur aus, der Empfang läuft
weiter. Erneutes Antippen im Apps-Menü zeigt das Fenster wieder; **STOP** beendet die App.

## Bedienung am Funkgerät

1. Betriebsart **AM**, eine ACARS-Frequenz einstellen (Angaben ohne Gewähr):

   | Region | Frequenzen (MHz) |
   |---|---|
   | Europa | **131.725**, 131.525, 131.825 |
   | Nordamerika | **131.550**, 130.025, 130.450, 131.125 |
   | Japan, China | **131.450** |

2. **Breites AM-Filter** (FIL1, 9 kHz oder mindestens 6 kHz) – die ACARS-Töne liegen bei 1200 und
   2400 Hz im NF-Band. Ein 3-kHz-AM-Filter schneidet den 2400-Hz-Ton ab.
3. **NR (Rauschminderung) aus**, ebenso NB und Notch – sie verzerren die MSK-Töne
   (dieselbe Empfehlung gilt für `APRS.APP`).
4. Squelch offen oder niedrig, damit auch der Anfang eines Bursts ankommt.
5. Die Lautstärke spielt für den Decoder keine Rolle (er normiert den Pegel selbst).

ACARS-Bursts dauern nur Bruchteile einer Sekunde; Flugzeuge in der Nähe sind auch mit der
Gummiantenne gut zu hören, weiter entfernte brauchen eine Außenantenne.

## Anzeige

Das App-Fenster hat 8 Zeilen:

```
131.725 OK 12/15 AC 8 L-10           Frequenz, dekodiert/erkannte Bursts, Flugzeuge, Pegel
1412 LH0400 D-AIXA  DE    1km 005    Zeit (Funkuhr), Flug, Kennzeichen, Land, dann
1411 LH0480 D-ABYC  DE   11km 316    Entfernung + Peilung (wenn eine Position kam und die
1411 AF7728 F-GTAE  FR LFPG>EDDF     eigene bekannt ist), sonst Route, sonst Anzahl (x3)
1410 LX0016 HB-JNA  CH 1194km 279
1409 -      G-EUUA  GB x1
1412 LH0400 D-AIXA H1 D3 M01A (FMS   Kopf der letzten Nachricht
POSN50038E008341,TOBAK,123456,350,   ihr Text, läuft alle 2 s weiter durch die ganze Nachricht
```

In der Statuszeile steht `OK 12/15` für 12 fehlerfrei dekodierte Blöcke von 15 erkannten
Bursts (Synchronisation `SYN SYN SOH` gefunden). Erscheint `GAP n`, gingen n-mal
Audio-Abtastwerte verloren (Überlauf), `REC` zeigt eine laufende Audioaufnahme (siehe unten).

**Land:** Aus dem Kennzeichen (ICAO-Nationalitätszeichen: `D-` Deutschland, `F-` Frankreich,
`N…` USA, `B-H…` Hongkong usw., rund 130 Länder) bestimmt die App das Registrierungsland und zeigt
es als ISO-Kürzel (`DE`, `FR`, `CH` …) in der Liste, im Popup (mit Landesname), auf dem
DECODE-Bildschirm und im Log. Echte Flaggenbilder sind nicht möglich: Die ICAP-Schnittstelle kann
nur Text ausgeben, keine Grafik. Mit `emoji=1` setzt die App zusätzlich das Unicode-Flaggen-Emoji
(z. B. 🇩🇪) in Popups und DECODE-Zeilen – ob es erscheint, hängt davon ab, ob die Schrift des
Funkgeräts diese Zeichen enthält (eher nicht; dann bitte wieder `emoji=0`).

**Popup:** Bei jedem neu gehörten Flugzeug, dessen Nachricht Text, Route oder Position enthält,
öffnet die App das Meldungsfenster des Funkgeräts (7 Zeilen × 31 Zeichen, Taste CLOSE):

```
LH0400  D-AIXA  DE
Germany  14:12:05
Label H1 FMS/CMC/printer
50.063N 8.568E FL350
11 km  316 deg
POSN50038E008341,TOBAK,123456,3
50,ROBEN,124500,,M45,24010,190
```

Solange ein Popup offen ist, wartet das nächste (es wird immer das neueste gezeigt). Mit `popup=`
lässt sich das einstellen (siehe unten).

**DECODE-Bildschirm:** Jede Nachricht geht per `icap_decode_out()` dorthin, als Kopfzeile
`HHMMSS DE D-AIXA LH0400 H1 …` mit dem Text in Zeilen zu 40 Zeichen darunter. Sichtbar ist dieser
Bildschirm nur, wenn die App als **Decoder-Modus** läuft. Dafür meldet sich `ACARS.APP` als Modus
**ACAR** an (`--mode ACAR:keep`): Auf dem MODE-Bildschirm schaltet die RTTY-Taste dann
RTTY → RTTY-R → ACAR → RTTY. Mit `:keep` soll der Loader die Betriebsart des Funkgeräts nicht
ändern. **Ungeklärt und am Gerät auszuprobieren:** ob das Gerät dabei in AM bleibt und ob der
DECODE-Bildschirm aufgeht – das SDK beschreibt nur Modi, die auf USB-D umschalten, und ein
Moduswechsel beendet eine so gestartete App. Klappt es nicht, startet man ACARS wie bisher über
das Apps-Menü (Fenster + Popups). Wer den zusätzlichen Eintrag auf der RTTY-Taste nicht will, baut
mit `ACARS_MODE="" sh build.sh`.

**RX History (ab 20261204v17, nur mit `rxhist=1`):** Jedes neu gehörte Flugzeug wird wie bei `APRS.APP` über den
D-STAR-Empfangspfad an die RX History des Funkgeräts übergeben (Rufzeichenfeld = Flugnummer bzw.
Kennzeichen ohne Bindestrich, Notiz `ACRS`). Enthält eine Nachricht eine Position, folgt eine
D-PRS-Zeile (APRS-Symbol Großflugzeug, Höhe als `/A=`) – die RX History zeigt dann Entfernung und
Peilung wie bei einer D-PRS-Station. Solange MAIN in DV ist, wird nichts übergeben.

**Log:** `ACARS.TXT` im App-Ordner enthält alle Nachrichten mit Datum, Uhrzeit, Frequenz, Pegel,
Text, Route und Position (die neuesten ca. 24 KB; das SDK kennt kein Anhängen, die Datei wird
deshalb aus dem RAM neu geschrieben – höchstens alle 30 s und nie, während ein Block hereinkommt).

```
2026-12-09 12:34:29 131.725 L-10 D-AIXA LH0400 H1 D3 M01A (FMS/CMC/printer)
  POSN50038E008341,TOBAK,123456,350,ROBEN,124500,,M45,24010,190
  pos 50.0633 8.5683 (POS) 1 km 005 deg
```

## Einstellungen – `ACARS.CFG`

Optional, eine Zeile `schlüssel=wert` je Einstellung:

| Schlüssel | Standard | Bedeutung |
|---|---|---|
| `rxhist=` | `0` | Übergabe an die RX History ein/aus (experimentell) |
| `rec=` | `0` | die ersten *n* Sekunden des Empfangsaudios als `ACREC.WAV` (8 kHz, mono) aufnehmen, höchstens 600 – zur Fehlersuche |
| `decode=` | `1` | Ausgabe auf dem DECODE-Bildschirm ein/aus |
| `popup=` | `1` | Popup: `0` aus, `1` neues Flugzeug, `2` zusätzlich jede Position, `3` jede Nachricht |
| `emoji=` | `0` | Flaggen-Emoji in Popups und DECODE-Zeilen (nur wenn die Schrift des Geräts sie hat) |
| `empty=` | `1` | auch Blöcke ohne Text (Quittungen `_d`, Linktests) anzeigen |
| `lat=` `lon=` | – | eigene Position in Dezimalgrad (z. B. `lat=50.05` `lon=8.57`), wenn das Gerät keine hat; sonst kommt sie aus GPS/manueller Position (`@MYPOS`) |

## Fehlersuche

**Es kommen Bursts an, aber wenige werden dekodiert.** Die Statuszeile zeigt, wo es hakt:

- `OK` deutlich kleiner als die zweite Zahl: Bursts werden gefunden, aber die Prüfsumme stimmt
  nicht. Das Signal ist zu schwach oder verzerrt: breites AM-Filter (FIL1), NR/NB/Notch aus,
  AGC ausprobieren, bessere Antenne.
- Beide Zahlen bleiben klein, obwohl man Bursts hört: Die Synchronisation scheitert. Meist ist
  das NF-Band zu schmal (2400-Hz-Ton fehlt) oder der Squelch schneidet den Burst-Anfang ab.
- `GAP` zählt hoch: Audio geht verloren. Dann helfen die Werte unten nicht, bitte melden.

Am meisten hilft eine Aufnahme: `rec=120` in `ACARS.CFG` schreiben, App starten, zwei Minuten
laufen lassen, danach `ACREC.WAV` aus dem App-Ordner schicken (ca. 1,9 MB). Sie lässt sich am PC
mit `test/rxtest` dekodieren und zeigt genau, was im 8-kHz-Audio des Funkgeräts ankommt.

**Nach STOP zeigt der Stopp-Button „Stop APRS“.** Das kommt vom Loader der Firmware, nicht von
dieser App: Steht **MENU › SET › GPS › GPS TX Mode** auf **APRS**, startet der Loader `APRS.APP`
automatisch, sobald keine andere App läuft – also direkt nach dem Beenden von ACARS. Wer APRS
nicht braucht, stellt GPS TX Mode auf OFF. Die RX-History-Übergabe dieser App nutzt denselben
D-STAR-Pfad wie `APRS.APP` und ist deshalb ab v1.1 standardmäßig aus (`rxhist=0`).

## Was dekodiert wird

- Alle ACARS-Blöcke (Up- und Downlink) mit Modus, Kennzeichen, Label, Block-ID, Nachrichtennummer,
  Flugnummer und Text; ETB-Folgeblöcke sind mit `+` markiert.
- Klartextnamen für gängige Labels (`H1`, `_d`, `Q0`, `QA`…`QT`, `B6`, `AA/BA`, `SA`, `SQ`, …).
- **Route** aus OOOI-Meldungen (`QA`…`QT`, `Q1`): Abflug-/Zielflughafen als ICAO-Code.
- **Positionen:**
  - ADS-C-Basisbericht (Label `B6`, ARINC 745): Breite, Länge, Höhe;
  - Textpositionen wie `POSN50038E008341` (Grad, Minuten, Zehntel – z. B. H1-Positionsreports);
  - Dezimalgrad wie `N 50.123,E  8.456` (z. B. Label `16`).

## Technik

- **Demodulator** (`src/acars_rx.c`): kohärenter MSK-Empfänger für 8000 Hz Eingangsrate (3,33
  Abtastwerte pro Bit): Träger-PLL bei 1800 Hz mit Tabellen-NCO, Bittakt aus der Trägerphase
  (ein Bit = ¾ Periode von 1800 Hz), Halbkosinus-Matched-Filter mit 12-fach interpolierter
  Taktphase. Das Prinzip stammt aus *acarsdec* von Thierry Leconte und wurde für 8 kHz neu umgesetzt.
- **Synchronisation:** Die Rastpunkte der Träger-PLL liegen 90° auseinander, was ⅓ Bit Taktversatz
  entspricht; der gleichmäßige Vorlaufton kann sie nicht unterscheiden. Deshalb laufen **vier
  Empfänger mit um ¼ Bit versetzten Takten** parallel, und jeder sucht `SYN SYN` in allen vier
  I/Q-/Vorzeichen-Zuordnungen. Von mehreren Kopien desselben Blocks wird die mit den wenigsten
  Korrekturen weitergegeben.
- **Fehlerkorrektur:** ungerade Parität je Zeichen und CRC-16 (CCITT, reflektiert). Bis zu zwei
  Zeichen mit Paritätsfehler werden über Syndrome repariert (CRC muss danach exakt stimmen), ohne
  Paritätsfehler ein Doppelbitfehler in einem Zeichen bzw. ein Einzelbitfehler im CRC.
- **Ressourcen:** ca. 29 KB Code + 22 KB BSS + 8 KB Stack im App-Fenster (80 KB beim IC-705), das
  Log im Heap des Loaders; Rechenlast ca. 1 MFLOP/s, kein Speicher wird dynamisch angelegt.
- Freestanding C ohne libc, nur gegen `icap.h` gebaut.

### Testergebnisse (Host, `test/run_tests.sh`)

| Testsignal | Ergebnis |
|---|---|
| 4 echte ACARS-Aufnahmen (acarsdec `test.wav`, auf 8 kHz umgerechnet) | 7 von 7 Nachrichten, CRC fehlerfrei |
| synthetisch, 8–20 dB SNR (3 kHz), NF-Bandpass 300–2700 / 3000 / 3400 Hz, 0 und 300 ppm Taktfehler | 537 von 540 Blöcken |
| synthetisch, 6 dB SNR | 36 von 40 |
| 10 min reines Rauschen | 0 Fehldekodierungen |
| ARM-Build (Cortex-A9, Hard-Float) unter QEMU | identische Ergebnisse |

## Bauen

Benötigt `arm-none-eabi-gcc` und Python 3.

```bash
sh build.sh
```

Ergebnis: `ACARS.APP` (ABI 3, nur IC-705, Hintergrund-App, Decoder-Modus `ACAR`). Die benötigten SDK-Dateien
(`icap.h`, `app.ld`, `icap_start.S`, `mkapp.py`, MIT-Lizenz) liegen in `sdk/`
(Stand icap-sdk `a955722`).

### Tests am PC

```bash
pip install numpy scipy
sh test/run_tests.sh /pfad/zu/acarsdec/test.wav
```

- `test/gen_acars.py` erzeugt ACARS-Testaudio (8 kHz WAV) mit Rauschen, Bandpass und Taktfehler.
- `test/rxtest.c` dekodiert eine WAV-Datei und gibt alle Nachrichten aus.
- `test/emu.c` ist ein Ersatz-Loader: Er führt `app_main()` der echten App am PC aus (virtuelle Uhr,
  Audio aus WAV, virtuelle Dateien `@FREQ`, `@MYPOS`, `@RADIO`, `@DVHDR`, `@DVSD`) und zeigt
  Fensterzeilen, DECODE-Zeilen und RX-History-Übergaben. `-old` simuliert Firmware ohne v17-Dateien,
  `-nopos` ein Gerät ohne Position, `-mode` den Start als Decoder-Modus, `-v` jede Fensteränderung;
  Popups werden ebenfalls ausgegeben.

## Offene Punkte

- Test am echten IC-705 (Pegel und NF-Bandbreite des 8-kHz-Empfangsaudios in AM, Laufzeit).
- RX-History-Übergabe: Die `@DVHDR`-/`@DVSD`-Schnittstelle ist laut SDK bisher nur im Emulator
  getestet; die D-PRS-Prüfsumme (CRC-CCITT über den Text nach dem Komma inkl. CR) ist nach der
  üblichen D-PRS-Konvention berechnet und am Gerät noch zu bestätigen. Deshalb ist sie standardmäßig aus.
- Mehrblock-Nachrichten (ETB) werden blockweise angezeigt, nicht zusammengesetzt.
- Keine Touch-Bedienung: Das ICAP-App-Fenster bietet keine Eingaben; eine Detailansicht wie bei
  BI1BIF ersetzt hier der durchlaufende Text in Zeile 7, der DECODE-Bildschirm und das Log.

## Rechtliches

Den Empfang und vor allem die Weitergabe von Flugfunk-Datennachrichten regeln die Länder
unterschiedlich. In Deutschland dürfen Nachrichten, die nicht für die Allgemeinheit bestimmt sind,
weder aufgezeichnet noch weitergegeben werden. Die Verantwortung liegt beim Nutzer.

*Icom* und *IC-705* sind Marken von Icom Inc. Dieses Projekt steht in keiner Verbindung zu Icom,
SQ6EMM oder BI1BIF.

## Lizenz

GPL-3.0-or-later (siehe [`LICENSE`](LICENSE)). Die Dateien in `sdk/` stehen unter der MIT-Lizenz
von Dawid SQ6EMM ([`sdk/LICENSE`](sdk/LICENSE)). Der Demodulator folgt dem in *acarsdec*
(Thierry Leconte, LGPL-2) beschriebenen Verfahren.
