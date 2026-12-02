<p align="center"><img src="docs/images/icon.png" width="112" alt="QuotaTV"></p>

<h1 align="center">QuotaTV</h1>

<p align="center"><b>Your Claude usage on a tiny desk display.</b><br>
Custom firmware for the NMMiner NM-TV-154 (ESP32, 1.54-inch screen, touch key) plus a small companion script for macOS, Linux and Windows.</p>

<p align="center">
  <a href="https://github.com/alpacalabs-de/quota-tv/actions/workflows/release.yml"><img src="https://github.com/alpacalabs-de/quota-tv/actions/workflows/release.yml/badge.svg" alt="Build"></a>
  <a href="https://github.com/alpacalabs-de/quota-tv/releases"><img src="https://img.shields.io/github/v/release/alpacalabs-de/quota-tv" alt="Release"></a>
  <img src="https://img.shields.io/badge/hardware-NM--TV--154%20(ESP32)-D97757" alt="Hardware: NM-TV-154 (ESP32)">
  <img src="https://img.shields.io/badge/companion-macOS%20%7C%20Linux%20%7C%20Windows-41BDF5" alt="Companion: macOS, Linux, Windows">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-PolyForm%20Noncommercial-orange" alt="License: PolyForm Noncommercial"></a>
</p>

<p align="center">
  <a href="https://ko-fi.com/alpacalabs"><img src="docs/images/kofi-button.svg" height="44" alt="Buy us a coffee on Ko-fi"></a>
</p>

<p align="center"><a href="README.de.md">Deutsch</a> · <a href="https://alpacalabs-de.github.io/quota-tv/">Web installer</a> · <a href="https://github.com/alpacalabs-de/quota-tv/releases">Releases</a></p>

<p align="center"><img src="docs/images/hero.png" alt="Usage, sessions and lock screen on the display" width="860"><br><sub>Usage, sessions and the lock screen. Screenshots taken from the device, demo data.</sub></p>

Free for personal use, source available, made by [Alpaca Labs](https://alpacalabs.de). Selling it or using it commercially needs a license – see [License](#license).

- **Usage:** 5-hour and weekly limit with reset time, usage per day for the last 7 days
- **Sessions:** running Claude Code sessions on your computer (working / waiting / idle)
- **Multiple accounts** (e.g. work + private), switch with a tap
- **Codex (experimental):** OpenAI Codex CLI limits and sessions, shown in blue – see [below](#codex-experimental)
- **Lock screen:** when your computer is gone, the display shows a dimmed clock; unlock with a tap PIN or automatically as soon as it is back
- **Settings page** in the browser, English and German, **updates over Wi-Fi**

> Unofficial hobby project, not affiliated with or endorsed by Anthropic. Usage data comes from an **undocumented** endpoint (`/api/oauth/usage`) that Claude Code itself uses – it may change or stop working at any time. "Claude" and the Claude logo are trademarks of Anthropic.

## How it works

```
Computer (every 20 s)                         Display (ESP32)
quotatv_push.py  ── HTTP POST ──▶  /api/usage  → pages, lock screen
  ├─ Claude Code login(s): macOS keychain / ~/.claude*/.credentials.json
  ├─ api.anthropic.com/api/oauth/usage   (about every 2 min)
  └─ ~/.claude*/sessions/*.json           (local sessions)
```

Your login token never leaves your computer. The display only receives percentages, session names and status.

<p align="center"><img src="docs/images/accounts.png" width="560" alt="Second account: usage and sessions"><br><sub>Second account – tap to switch. Screenshots taken from the device, demo data.</sub></p>

## Controls

| Gesture | Action |
|---|---|
| tap | next page (per account "Usage" and/or "Sessions", see settings) |
| hold > 0.8 s | brightness 100 / 50 / 15 % |
| hold for 3 s while plugging in | forget Wi-Fi → setup network |
| on the lock screen | tap the PIN: tap each digit that many times, short pause, next digit |

## Installation

### 1. Back up the original firmware

The miner firmware is licence-bound; a backup is the only way back.

```bash
pip install esptool
esptool --port /dev/cu.usbserial-XXXX -b 230400 read-flash 0 0x400000 backup.bin
```

### 2. Flash QuotaTV

**Easiest:** open the [web installer](https://alpacalabs-de.github.io/quota-tv/) in Chrome or Edge, connect the display via USB and click *Install*.

<p align="center"><img src="docs/images/installer.png" width="420" alt="Web installer"></p>

**Or** download `quotatv-<version>-full.bin` from the [releases](https://github.com/alpacalabs-de/quota-tv/releases):

```bash
esptool --port /dev/cu.usbserial-XXXX -b 230400 write-flash 0 quotatv-<version>-full.bin
```

**Or** build it yourself with [PlatformIO](https://platformio.org/):

```bash
cd firmware
cp secrets.example.ini secrets.ini
pio run -e quotatv -t upload --upload-port /dev/cu.usbserial-XXXX
```

The CH340 USB chip is only reliable up to 230400 baud (already configured).

### 3. Wi-Fi and settings

1. On first boot the display opens the Wi-Fi **QuotaTV-Setup** → join it, open `192.168.4.1`, pick your network.
2. The display then shows its IP. Open `http://<ip>/settings` and set an **admin password** (user `admin`). It is also the password for updates over Wi-Fi.
3. Settings:
   - **General:** language (English/Deutsch), logo (QuotaTV or Claude spark)
   - **Accounts & pages:** display name per account and whether "Usage" and/or "Sessions" are shown
   - **Display:** week overview, brightness, time zone
   - **Lock screen:** on/off, away timeout, PIN, unlock duration
   - **Security:** optional API token, admin password (the device restarts after changing it)

<p align="center"><img src="docs/images/settings.png" width="380" alt="Settings page"></p>

Updates over Wi-Fi: put the admin password and IP into `firmware/secrets.ini`, then `pio run -e ota -t upload`.

### 4. Companion script (macOS, Linux, Windows)

Needs Python 3 (no extra packages).

1. Install Claude Code for the terminal and log in: `claude` → `/login`.
   Second account (optional): log in with its own config directory, e.g.
   macOS/Linux `CLAUDE_CONFIG_DIR=~/.claude-private claude`, Windows PowerShell `$env:CLAUDE_CONFIG_DIR="$HOME\.claude-private"; claude` → `/login`.
2. Configure:
   ```bash
   cd companion
   cp config.example.json config.json   # host = display IP, token = as in the settings (or empty)
   python3 quotatv_push.py --list       # shows the logins found
   python3 quotatv_push.py --dry-run
   ```
   Each account has a `name` (its key; the name shown on the display can be changed in the settings) and a `config_dir`. On macOS `service` picks the keychain entry – `"auto"` uses the first additional login.
3. Run it in the background (starts automatically):

   | System | Install | Remove | Log |
   |---|---|---|---|
   | macOS | `./install-macos.sh` | `./uninstall-macos.sh` | `/tmp/quotatv.log` |
   | Linux | `./install-linux.sh` (systemd user service) | `./uninstall-linux.sh` | `journalctl --user -u quotatv -f` |
   | Windows | `powershell -ExecutionPolicy Bypass -File install-windows.ps1` (task at logon) | `uninstall-windows.ps1` | `%LOCALAPPDATA%\QuotaTV\quotatv.log` |

   Or run `python3 quotatv_push.py --loop` yourself. On Windows use Python from python.org (the Microsoft Store version may not start from scheduled tasks).

## Codex (experimental)

<p align="center"><img src="docs/images/providers.png" alt="A Claude account in orange next to a Codex account in blue" width="860"><br><sub>Claude account (orange) and Codex account (blue). Demo data.</sub></p>

QuotaTV can also show the limits of the **OpenAI Codex CLI** (ChatGPT plan login) – the same 5-hour and weekly windows `/status` shows in Codex. **The author has no Codex account, so this is untested on real data.** It was built from the Codex source code and tested with sample data. If you use Codex, please try it and [open an issue](https://github.com/alpacalabs-de/quota-tv/issues) with what you see – thank you!

Add an account to `companion/config.json`:

```json
{"name": "Codex", "provider": "codex", "config_dir": "~/.codex"}
```

- Login: `~/.codex/auth.json` (or `$CODEX_HOME`). The keyring storage mode of Codex (`cli_auth_credentials_store = "keyring"`) is not supported.
- Usage: `GET https://chatgpt.com/backend-api/wham/usage` with your Codex login – no API key, no cost. Undocumented, like the Claude endpoint.
- **The script never refreshes your Codex login.** Codex rotates its refresh tokens; a refresh from outside could log you out of Codex. If the token has expired, the display says so – just run `codex` once.
- Fallback without network: the rate limits Codex writes into its session logs (`~/.codex/sessions/**/rollout-*.jsonl`).
- Sessions: Codex keeps no process files, so a session counts as running if its log changed in the last 10 minutes (working if within the last minute).

## Details

- **Daily values:** the API only reports the current weekly percentage. The script attributes each increase to the current day (`companion/state/`), so the bars fill up from installation on and only while your computer is running.
- **Sessions:** only sessions on this computer (terminal and desktop app) – no cloud sessions or other machines.
- **Lock screen:** if no push arrives for `awaySec` (default 90 s), the computer is considered away.
- **Rate limits:** if the usage API answers HTTP 429, the script waits as instructed (at least 5 min) and the display keeps the last values.
- **Display fonts** are ASCII only; umlauts are transliterated (ü → ue).
- **Token refresh:** if a login has expired, the script refreshes it and writes it back (keychain or credentials file), like Claude Code does.

### Display API

| Method | Path | |
|---|---|---|
| `POST` | `/api/usage` | `{"account":"Work","provider":"claude","plan":"Team","windows":[{"key":"five_hour","pct":6,"resets":1764091800}],"days":[{"wd":0,"v":3.5}],"sessions":[{"n":"Name","s":"b","t":42}]}` |
| `GET` | `/` | status as JSON |
| `GET` | `/api/wallpaper` | lock screen preview for 60 s |
| `GET` | `/settings` | settings page (basic auth) |

With an API token set, `/api/*` and `/` require the header `X-Token`. Limits: 4 accounts, 3 windows, 7 days, 5 sessions shown. Session status: `b` working, `w` waiting, `i` idle; `wd` is the weekday (0 = Monday).

## Hardware notes (NM-TV-154)

Taken from the original firmware, matching the [NMTech guide](https://www.nmminer.com/2026/03/02/how-to-develop-nm-tv-custom-firmware/):

| | GPIO |
|---|---|
| SPI SCLK / MOSI | 14 / 13 |
| CS / DC / RST | 15 / 2 / – (software reset) |
| Backlight | 19, **active-low** (PWM) |
| GPIO21 | LOW, as in the original |
| Touch | 32, threshold < 90 |

Pitfalls:

- **Use Arduino core 2.0.14** (`espressif32@6.5.0`). With 2.0.17 the panel stayed black with an identical configuration. `test-official/` is a minimal display test.
- **SPI mode 3** is required.
- Wi-Fi with several access points: the firmware scans all channels and joins the strongest AP.
- macOS: launchd agents running their own Python get `No route to host` without the Local Network permission – that's why the script talks to the display through `/usr/bin/curl` there. `.local` names often don't resolve in IoT networks, so use the IP.

## Back to the miner

```bash
esptool --port /dev/cu.usbserial-XXXX -b 230400 write-flash 0 backup.bin
```

## Support

QuotaTV is free. If it is useful to you, you can [buy us a coffee on Ko-fi](https://ko-fi.com/alpacalabs) – thank you!
Bugs and ideas: [open an issue](https://github.com/alpacalabs-de/quota-tv/issues).

## License

QuotaTV is **free for personal and other noncommercial use** under the [PolyForm Noncommercial License 1.0.0](LICENSE): use it, change it, share it, fork it.

**Commercial use needs a separate license** – for example selling displays with QuotaTV pre-installed or building it into a paid product. Write to **support@alpacalabs.de**, see [COMMERCIAL.md](COMMERCIAL.md).

The firmware contains third-party libraries under their own licenses (MIT, FreeBSD, LGPL-2.1, Apache-2.0): see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). Contributions: see [CONTRIBUTING.md](CONTRIBUTING.md). Version 1.0.0 was briefly published under MIT; from 1.0.1 on, the license above applies.
