# RailControl unter Windows (Cygwin)

## Einrichten

1. Cygwin (64 Bit) von https://cygwin.com/install.html mit diesen Paketen installieren:

   ```powershell
   .\setup-x86_64.exe -q -P gcc-g++,make,libsqlite3-devel,zlib-devel,sqlite3,curl,python3
   ```

2. Repository klonen (Git for Windows), z.B. nach `C:\RailControl\railcontrol`:

   ```powershell
   git clone https://github.com/Zasig/railcontrol.git C:\RailControl\railcontrol
   ```

3. Bauen (beim ersten Mal ca. 20 Minuten):

   ```powershell
   C:\RailControl\railcontrol\tools\windows\wdp-test.ps1 -Build
   ```

## Starten

```powershell
C:\RailControl\railcontrol\tools\windows\wdp-test.ps1
```

Die Instanz liegt in `wdp-test` neben dem Repository (hier `C:\RailControl\wdp-test`), die
Weboberflaeche unter http://localhost:8082/. Beenden mit `-Stop`.

Eine gesicherte Datenbank uebernehmen: Instanz beenden, die Datei als `wdp-test\railcontrol.sqlite`
ablegen und wieder starten.

## Intellibox II (LocoNet, LISSY)

Der USB-Adapter braucht den Treiber CP210x (Silicon Labs). Im Geraete-Manager steht der COM-Port;
in Cygwin heisst COMn `/dev/ttyS(n-1)`, also COM5 = `/dev/ttyS4`. Frische Datenbank mit Intellibox:

```powershell
C:\RailControl\railcontrol\tools\windows\wdp-test.ps1 -Reset -Serial /dev/ttyS4
```

Die alte Datenbank wird vorher als `wdp-test\backup-<Datum>-<Zeit>.sqlite` gesichert.

## Win-Digipet-Import

Button "Win-Digipet Projekt importieren" in der Weboberflaeche. Eine Anlage aus zwei Win-Digipet-Projekten:
erst Projekt 1 auf Ebene 1 importieren, dann eine neue Ebene anlegen und Projekt 2 auf diese Ebene
importieren ("gemeinsame Artikel" ankreuzen). Ohne Namenspraefix bekommen nur die Artikel, deren Name
schon vergeben ist, den Projektnamen vorangestellt.

Ohne echte Anlage: `-Zip C:\...\Projekt.zip` baut eine frische Instanz mit virtueller Zentrale und
importiert das Projekt (die Datenbank wird dabei ohne Sicherung geloescht).

## LISSY ohne Intellibox testen

`fake_intellibox.py` spielt eine Intellibox an einem Pseudo-Terminal (Cygwin python3):

```sh
python3 tools/windows/fake_intellibox.py /tmp/pty.txt /tmp/cmds &
```

Den Geraetenamen aus `/tmp/pty.txt` (z.B. `/dev/pty3`) als Schnittstelle der Intellibox eintragen und
RailControl starten. Jede Datei `/tmp/cmds/*.cmd` wird einmal ausgefuehrt, Zeilen:

```
lissy 28 31 2          LISSY-Empfaenger 28 meldet Lok-Adresse 31, Kategorie 2
lissy 12 77 3 south    dasselbe in Fahrtrichtung Sued
sensor 12 1            Rueckmelder 12 belegt (0 = frei)
sleep 2
```
