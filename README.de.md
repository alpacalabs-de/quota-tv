<p align="center"><img src="docs/images/icon.png" width="112" alt="QuotaTV"></p>

<h1 align="center">QuotaTV</h1>

<p align="center"><b>Dein Claude-Kontingent auf einem kleinen Desktop-Display.</b><br>
Eigene Firmware für den NMMiner NM-TV-154 (ESP32, 1,54-Zoll-Display, Touch-Taste) plus ein kleines Begleitskript für macOS, Linux und Windows.</p>

<p align="center">
  <a href="https://github.com/alpacalabs-de/quota-tv/actions/workflows/release.yml"><img src="https://github.com/alpacalabs-de/quota-tv/actions/workflows/release.yml/badge.svg" alt="Build"></a>
  <a href="https://github.com/alpacalabs-de/quota-tv/releases"><img src="https://img.shields.io/github/v/release/alpacalabs-de/quota-tv" alt="Release"></a>
  <img src="https://img.shields.io/badge/hardware-NM--TV--154%20(ESP32)-D97757" alt="Hardware: NM-TV-154 (ESP32)">
  <img src="https://img.shields.io/badge/companion-macOS%20%7C%20Linux%20%7C%20Windows-41BDF5" alt="Companion: macOS, Linux, Windows">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-PolyForm%20Noncommercial-orange" alt="Lizenz: PolyForm Noncommercial"></a>
</p>

<p align="center">
  <a href="https://ko-fi.com/alpacalabs"><img src="docs/images/kofi-button.svg" height="44" alt="Spendier uns einen Kaffee auf Ko-fi"></a>
</p>

<p align="center"><a href="README.md">English</a> · <a href="https://alpacalabs-de.github.io/quota-tv/">Web-Installer</a> · <a href="https://github.com/alpacalabs-de/quota-tv/releases">Releases</a></p>

<p align="center"><img src="docs/images/hero.png" alt="Nutzung, Sessions und Sperrbildschirm auf dem Display" width="860"><br><sub>Nutzung, Sessions und Sperrbildschirm. Screenshots direkt vom Gerät mit Demo-Daten; die Sprache ist in den Einstellungen auf Deutsch umstellbar.</sub></p>

Für private Nutzung kostenlos, Quellcode offen, gemacht von [Alpaca Labs](https://alpacalabs.de). Verkaufen oder kommerziell nutzen nur mit Lizenz – siehe [Lizenz](#lizenz).

- **Nutzung:** 5-Stunden- und Wochenlimit mit Reset-Zeit, Verbrauch pro Tag der letzten 7 Tage
- **Sessions:** laufende Claude-Code-Sessions auf deinem Rechner (arbeitet / wartet / bereit)
- **Mehrere Accounts** (z. B. Arbeit + Privat), per Tipp umschaltbar
- **Codex (experimentell):** Limits und Sessions des OpenAI Codex CLI, in Blau – siehe [unten](#codex-experimentell)
- **Sperrbildschirm:** Ist dein Rechner weg, zeigt das Display eine gedimmte Uhr; entsperren per Tipp-PIN oder automatisch, sobald er wieder da ist
- **Einstellungsseite** im Browser, Englisch und Deutsch, **Updates übers WLAN**

> Inoffizielles Hobbyprojekt, nicht mit Anthropic verbunden. Die Nutzungsdaten kommen von einem **nicht dokumentierten** Endpunkt (`/api/oauth/usage`), den auch Claude Code nutzt – er kann sich jederzeit ändern oder wegfallen. „Claude“ und das Claude-Logo sind Marken von Anthropic.

## So funktioniert es

```
Rechner (alle 20 s)                           Display (ESP32)
quotatv_push.py  ── HTTP POST ──▶  /api/usage  → Seiten, Sperrbildschirm
  ├─ Claude-Code-Login(s): macOS-Keychain / ~/.claude*/.credentials.json
  ├─ api.anthropic.com/api/oauth/usage   (etwa alle 2 min)
  └─ ~/.claude*/sessions/*.json           (lokale Sessions)
```

Dein Login-Token verlässt deinen Rechner nie. Ans Display gehen nur Prozentwerte, Session-Namen und Status.

## Bedienung

| Geste | Wirkung |
|---|---|
| tippen | nächste Seite (je Account „Nutzung“ und/oder „Sessions“, siehe Einstellungen) |
| halten > 0,8 s | Helligkeit 100 / 50 / 15 % |
| beim Einstecken 3 s halten | WLAN vergessen → Einrichtungs-WLAN |
| auf dem Sperrbildschirm | PIN tippen: je Ziffer so oft tippen, kurze Pause, nächste Ziffer |

## Installation

### 1. Original-Firmware sichern

Die Miner-Firmware ist lizenzgebunden; nur mit Backup kommst du zurück.

```bash
pip install esptool
esptool --port /dev/cu.usbserial-XXXX -b 230400 read-flash 0 0x400000 backup.bin
```

### 2. QuotaTV flashen

**Am einfachsten:** den [Web-Installer](https://alpacalabs-de.github.io/quota-tv/) in Chrome oder Edge öffnen, Display per USB anschließen, *Install* klicken.

**Oder** `quotatv-<version>-full.bin` aus den [Releases](https://github.com/alpacalabs-de/quota-tv/releases) laden:

```bash
esptool --port /dev/cu.usbserial-XXXX -b 230400 write-flash 0 quotatv-<version>-full.bin
```

**Oder** selbst bauen mit [PlatformIO](https://platformio.org/):

```bash
cd firmware
cp secrets.example.ini secrets.ini
pio run -e quotatv -t upload --upload-port /dev/cu.usbserial-XXXX
```

Der CH340-USB-Chip schafft nur bis 230400 Baud zuverlässig (ist so eingestellt).

### 3. WLAN und Einstellungen

1. Beim ersten Start öffnet das Display das WLAN **QuotaTV-Setup** → verbinden, `192.168.4.1` öffnen, dein Netz wählen.
2. Danach zeigt das Display seine IP. `http://<ip>/settings` öffnen und ein **Admin-Passwort** festlegen (Benutzer `admin`). Es ist zugleich das Passwort für Updates übers WLAN.
3. Einstellungen:
   - **Allgemein:** Sprache (English/Deutsch), Logo (QuotaTV oder Claude-Stern)
   - **Accounts & Seiten:** Anzeigename je Account und ob „Nutzung“ und/oder „Sessions“ erscheinen
   - **Anzeige:** Wochenübersicht, Helligkeit, Zeitzone
   - **Sperre:** an/aus, Abwesenheitszeit, PIN, Entsperrdauer
   - **Sicherheit:** optionales API-Token, Admin-Passwort (nach Änderung startet das Gerät neu)

<p align="center"><img src="docs/images/settings.png" width="380" alt="Einstellungsseite"></p>

Updates übers WLAN: Admin-Passwort und IP in `firmware/secrets.ini` eintragen, dann `pio run -e ota -t upload`.

### 4. Begleitskript (macOS, Linux, Windows)

Braucht Python 3 (keine weiteren Pakete).

1. Claude Code fürs Terminal installieren und einloggen: `claude` → `/login`.
   Zweiter Account (optional): mit eigenem Konfigurationsordner einloggen, z. B.
   macOS/Linux `CLAUDE_CONFIG_DIR=~/.claude-private claude`, Windows-PowerShell `$env:CLAUDE_CONFIG_DIR="$HOME\.claude-private"; claude` → `/login`.
2. Konfigurieren:
   ```bash
   cd companion
   cp config.example.json config.json   # host = IP des Displays, token = wie in den Einstellungen (oder leer)
   python3 quotatv_push.py --list       # zeigt gefundene Logins
   python3 quotatv_push.py --dry-run
   ```
   Jeder Account hat einen `name` (Kennung; den angezeigten Namen änderst du in den Einstellungen) und einen `config_dir`. Auf dem Mac wählt `service` den Keychain-Eintrag – `"auto"` nimmt den ersten zusätzlichen Login.
3. Im Hintergrund laufen lassen (startet automatisch):

   | System | Installieren | Entfernen | Log |
   |---|---|---|---|
   | macOS | `./install-macos.sh` | `./uninstall-macos.sh` | `/tmp/quotatv.log` |
   | Linux | `./install-linux.sh` (systemd-Benutzerdienst) | `./uninstall-linux.sh` | `journalctl --user -u quotatv -f` |
   | Windows | `powershell -ExecutionPolicy Bypass -File install-windows.ps1` (Aufgabe bei Anmeldung) | `uninstall-windows.ps1` | `%LOCALAPPDATA%\QuotaTV\quotatv.log` |

   Oder selbst `python3 quotatv_push.py --loop` starten. Unter Windows Python von python.org nehmen (die Microsoft-Store-Version startet aus der Aufgabenplanung oft nicht).

## Codex (experimentell)

<p align="center"><img src="docs/images/providers.png" alt="Ein Claude-Account in Orange neben einem Codex-Account in Blau" width="860"><br><sub>Claude-Account (orange) und Codex-Account (blau). Demo-Daten.</sub></p>

QuotaTV kann auch die Limits des **OpenAI Codex CLI** (Login mit ChatGPT-Abo) anzeigen – dieselben 5-Stunden- und Wochenfenster wie `/status` in Codex. **Der Autor hat keinen Codex-Account, das ist also nicht mit echten Daten getestet.** Gebaut nach dem Codex-Quellcode und mit Beispieldaten geprüft. Wenn du Codex nutzt: Probier es gern aus und [melde in einem Issue](https://github.com/alpacalabs-de/quota-tv/issues), was du siehst – danke!

Account in `companion/config.json` ergänzen:

```json
{"name": "Codex", "provider": "codex", "config_dir": "~/.codex"}
```

- Login: `~/.codex/auth.json` (oder `$CODEX_HOME`). Der Keyring-Modus von Codex (`cli_auth_credentials_store = "keyring"`) wird nicht unterstützt.
- Nutzung: `GET https://chatgpt.com/backend-api/wham/usage` mit deinem Codex-Login – kein API-Key, keine Kosten. Nicht dokumentiert, wie bei Claude.
- **Das Skript erneuert deinen Codex-Login nie.** Codex tauscht seine Erneuerungs-Tokens aus; eine Erneuerung von außen könnte dich aus Codex ausloggen. Ist der Token abgelaufen, zeigt das Display das an – einfach einmal `codex` starten.
- Ohne Netz: Rückfall auf die Limits, die Codex in seine Session-Logs schreibt (`~/.codex/sessions/**/rollout-*.jsonl`).
- Sessions: Codex legt keine Prozessdateien an; eine Session gilt als laufend, wenn ihr Log in den letzten 10 Minuten geschrieben wurde (arbeitet, wenn in der letzten Minute).

## Details

- **Tageswerte:** Die API liefert nur den aktuellen Wochenstand. Das Skript schreibt jeden Zuwachs dem aktuellen Tag zu (`companion/state/`); die Balken füllen sich also ab Installation und nur, solange der Rechner läuft.
- **Sessions:** nur Sessions auf diesem Rechner (Terminal und Desktop-App) – keine Cloud-Sessions, keine anderen Rechner.
- **Sperre:** Kommt `awaySec` lang (Standard 90 s) kein Push, gilt der Rechner als weg.
- **Rate-Limits:** Antwortet die Usage-API mit HTTP 429, wartet das Skript wie vorgegeben (mindestens 5 min); das Display zeigt so lange die letzten Werte.
- **Display-Schrift** kann nur ASCII; Umlaute werden umgeschrieben (ü → ue).
- **Token-Erneuerung:** Ist ein Login abgelaufen, erneuert das Skript ihn und schreibt ihn zurück (Keychain oder Login-Datei), wie Claude Code es auch tut.

Die Display-API und Hardware-Notizen stehen in der [englischen README](README.md#display-api).

## Zurück zum Miner

```bash
esptool --port /dev/cu.usbserial-XXXX -b 230400 write-flash 0 backup.bin
```

## Unterstützen

QuotaTV ist kostenlos. Wenn es dir nützt, kannst du uns [auf Ko-fi einen Kaffee spendieren](https://ko-fi.com/alpacalabs) – danke!
Fehler und Ideen: [Issue anlegen](https://github.com/alpacalabs-de/quota-tv/issues).

## Lizenz

QuotaTV ist **für private und andere nicht-kommerzielle Nutzung kostenlos**, unter der [PolyForm Noncommercial License 1.0.0](LICENSE): nutzen, ändern, weitergeben, forken.

**Kommerzielle Nutzung braucht eine eigene Lizenz** – z. B. Displays mit vorinstalliertem QuotaTV verkaufen oder es in ein bezahltes Produkt einbauen. Anfragen an **support@alpacalabs.de**, siehe [COMMERCIAL.md](COMMERCIAL.md).

Die Firmware enthält Bibliotheken unter ihren eigenen Lizenzen (MIT, FreeBSD, LGPL-2.1, Apache-2.0): siehe [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). Beiträge: siehe [CONTRIBUTING.md](CONTRIBUTING.md). Version 1.0.0 war kurz unter MIT veröffentlicht; ab 1.0.1 gilt die Lizenz oben.
