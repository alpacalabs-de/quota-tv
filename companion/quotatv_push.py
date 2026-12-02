#!/usr/bin/env python3
"""QuotaTV companion (macOS, Linux, Windows): reads your Claude usage (5-hour and weekly limits) and
running Claude Code sessions for one or more accounts and pushes them to the QuotaTV display.

Login source: the Claude Code CLI login of each account –
  macOS:          keychain entry "Claude Code-credentials…" (falls back to the file below)
  Linux/Windows:  <config_dir>/.credentials.json  (default config_dir: ~/.claude)
A second account gets its own login when you use a separate config directory:
    CLAUDE_CONFIG_DIR=~/.claude-private claude      -> /login

Configuration in config.json next to this script (template: config.example.json):
    {"host": "192.168.1.50", "token": "",
     "accounts": [{"name": "Work", "service": "Claude Code-credentials", "config_dir": "~/.claude"},
                  {"name": "Private", "service": "auto", "config_dir": "~/.claude-private"}]}
`--list` shows all logins found, with their plan, so you can map them.
Your login token never leaves the Mac; the display only receives percentages, session names and status.

Usage:  quotatv_push.py [--host IP] [--dry-run] [--force] [--list] [--loop] [--log FILE]
"""
import argparse
import datetime as dt
import json
import os
import re
import ssl
import subprocess
import sys
import time
import urllib.error
import urllib.request

SERVICE_PREFIX = "Claude Code-credentials"
USAGE_URL = "https://api.anthropic.com/api/oauth/usage"  # undocumented, also used by Claude Code
TOKEN_URL = "https://console.anthropic.com/v1/oauth/token"
CLIENT_ID = "9d1c250a-e61b-44d9-88ed-5944d1962f5e"  # public client id of the Claude Code CLI
HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG_FILE = os.path.join(HERE, "config.json")
STATE_DIR = os.path.join(HERE, "state")
USAGE_EVERY = 110  # seconds: ask the usage API about every 2 min; sessions are sent on every run (20 s)
LOOP_EVERY = 20    # seconds between runs in --loop mode
IS_MAC = sys.platform == "darwin"
IS_WIN = os.name == "nt"

# Limit windows of the usage API; the display translates the keys, label is a fallback
WINDOWS = [
    ("five_hour", "5 hours"),
    ("seven_day", "Week"),
    ("seven_day_opus", "Week Opus"),
    ("seven_day_sonnet", "Week Sonnet"),
]


class MeterError(Exception):
    pass


class RateLimited(Exception):
    def __init__(self, wait):
        super().__init__(f"rate limited for {wait} s")
        self.wait = wait


# ---------- Credentials ----------
# A "source" is ("keychain", service) on macOS or ("file", path) everywhere.
def keychain_services():
    """All Claude Code keychain entries (names only, no secrets). macOS only."""
    if not IS_MAC:
        return []
    out = subprocess.run(["security", "dump-keychain"], capture_output=True, text=True).stdout
    return sorted(set(re.findall(r'"svce"<blob>="(%s[^"]*)"' % re.escape(SERVICE_PREFIX), out)))


def credentials_file(config_dir):
    return os.path.join(os.path.expanduser(config_dir or "~/.claude"), ".credentials.json")


def credential_source(acc):
    """Where the login of this account lives."""
    path = credentials_file(acc.get("config_dir"))
    if IS_MAC:
        service = acc.get("service") or SERVICE_PREFIX
        if service == "auto":  # first additional keychain login (e.g. created via CLAUDE_CONFIG_DIR)
            extra = [s for s in keychain_services() if s != SERVICE_PREFIX]
            if extra:
                return ("keychain", extra[0])
        elif service in keychain_services():
            return ("keychain", service)
        if os.path.exists(path):
            return ("file", path)
        return None if service == "auto" else ("keychain", service)
    return ("file", path) if os.path.exists(path) else None


def read_credentials(src):
    kind, where = src
    if kind == "file":
        try:
            with open(where, encoding="utf-8") as f:
                return json.load(f), None
        except OSError:
            raise MeterError("Not logged in (claude /login)")
        except ValueError:
            raise MeterError("Unreadable login file")
    meta = subprocess.run(["security", "find-generic-password", "-s", where], capture_output=True, text=True)
    pw = subprocess.run(["security", "find-generic-password", "-s", where, "-w"], capture_output=True, text=True)
    if meta.returncode != 0 or pw.returncode != 0:
        raise MeterError("Not logged in (claude /login)")
    acct = re.search(r'"acct"<blob>="([^"]*)"', meta.stdout)
    try:
        return json.loads(pw.stdout.strip()), (acct.group(1) if acct else "")
    except ValueError:
        raise MeterError("Unreadable login entry")


def write_credentials(src, account, creds):
    kind, where = src
    if kind == "file":
        tmp = where + ".quotatv.tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(creds, f)
        if not IS_WIN:
            os.chmod(tmp, 0o600)
        os.replace(tmp, where)  # atomic, so Claude Code never sees a half-written file
        return
    # Keychain via `security -i` (stdin) so the token never shows up in the process list
    payload = json.dumps(creds, separators=(",", ":")).replace("\\", "\\\\").replace('"', '\\"')
    cmd = f'add-generic-password -U -a "{account}" -s "{where}" -w "{payload}"\n'
    if subprocess.run(["security", "-i"], input=cmd, capture_output=True, text=True).returncode != 0:
        raise MeterError("Keychain update failed")


# ---------- HTTP ----------
_SSL_CTX = None


def ssl_context():
    """Default CA store; if it is empty (python.org Python without 'Install Certificates'),
    use the root certificates from the macOS keychain."""
    global _SSL_CTX
    if _SSL_CTX is None:
        ctx = ssl.create_default_context()
        if ctx.cert_store_stats().get("x509_ca", 0) == 0:
            pem = subprocess.run(
                ["security", "find-certificate", "-a", "-p",
                 "/System/Library/Keychains/SystemRootCertificates.keychain", "/Library/Keychains/System.keychain"],
                capture_output=True, text=True).stdout
            ctx.load_verify_locations(cadata=pem)
        _SSL_CTX = ctx
    return _SSL_CTX


def http_json(url, data=None, headers=None, timeout=15):
    body = json.dumps(data).encode() if data is not None else None
    req = urllib.request.Request(url, data=body, headers={"User-Agent": "quotatv/1.0", **(headers or {})},
                                 method="POST" if body else "GET")
    if body:
        req.add_header("Content-Type", "application/json")
    with urllib.request.urlopen(req, timeout=timeout, context=ssl_context()) as resp:
        return json.loads(resp.read().decode() or "{}")


class Result:
    def __init__(self, ok, stdout="", stderr=""):
        self.returncode, self.stdout, self.stderr = (0 if ok else 1), stdout, stderr


def send_display(cfg, path, payload=None):
    """GET/POST to the display. On macOS through /usr/bin/curl: launchd agents running their own
    Python get "No route to host" without the Local Network permission. Elsewhere plain urllib."""
    if not IS_MAC:
        headers = {"Content-Type": "application/json"}
        if cfg.get("token"):
            headers["X-Token"] = cfg["token"]
        body = json.dumps(payload).encode() if payload is not None else None
        req = urllib.request.Request(f"http://{cfg['host']}{path}", data=body, headers=headers,
                                     method="POST" if body is not None else "GET")
        try:
            with urllib.request.urlopen(req, timeout=8) as resp:
                return Result(True, resp.read().decode())
        except Exception as e:  # noqa: BLE001
            return Result(False, stderr=str(e))
    cmd = ["/usr/bin/curl", "-sS", "-m", "8"]
    if cfg.get("token"):
        cmd += ["-H", "X-Token: " + cfg["token"]]
    if payload is not None:
        cmd += ["-X", "POST", "-H", "Content-Type: application/json", "--data-binary", "@-"]
    cmd.append(f"http://{cfg['host']}{path}")
    return subprocess.run(cmd, input=json.dumps(payload) if payload is not None else None,
                          capture_output=True, text=True)


# ---------- Usage ----------
def refresh(src, account, creds):
    oauth = creds["claudeAiOauth"]
    new = http_json(TOKEN_URL, {"grant_type": "refresh_token", "refresh_token": oauth["refreshToken"],
                                "client_id": CLIENT_ID})
    oauth["accessToken"] = new["access_token"]
    if new.get("refresh_token"):
        oauth["refreshToken"] = new["refresh_token"]
    if new.get("expires_in"):
        oauth["expiresAt"] = int((time.time() + int(new["expires_in"])) * 1000)
    write_credentials(src, account, creds)
    return creds


def fetch_usage(src):
    creds, account = read_credentials(src)
    oauth = creds.get("claudeAiOauth") or {}
    if not oauth.get("accessToken"):
        raise MeterError("No OAuth login found")
    if oauth.get("expiresAt") and oauth["expiresAt"] / 1000 < time.time() + 60:
        creds = refresh(src, account, creds)
        oauth = creds["claudeAiOauth"]

    def call(token):
        return http_json(USAGE_URL, headers={"Authorization": f"Bearer {token}",
                                             "anthropic-beta": "oauth-2025-04-20", "User-Agent": "quotatv/1.0"})

    try:
        data = call(oauth["accessToken"])
    except urllib.error.HTTPError as e:
        if e.code == 429:  # too many requests: back off as told (at least 5 min)
            try:
                wait = int(e.headers.get("Retry-After") or 0)
            except ValueError:
                wait = 0
            raise RateLimited(max(wait, 300))
        if e.code != 401:
            raise MeterError(f"Usage API HTTP {e.code}")
        creds = refresh(src, account, creds)
        data = call(creds["claudeAiOauth"]["accessToken"])
    return (oauth.get("subscriptionType") or "").capitalize(), data


def to_epoch(iso):
    return int(dt.datetime.fromisoformat(iso.replace("Z", "+00:00")).timestamp()) if iso else 0


def build_windows(data):
    out = []
    for key, label in WINDOWS:
        w = data.get(key)
        if isinstance(w, dict) and w.get("utilization") is not None:
            out.append({"key": key, "label": label, "pct": round(float(w["utilization"]), 1),
                        "resets": to_epoch(w.get("resets_at"))})
    return out[:3]


def state_path(name, ext):
    return os.path.join(STATE_DIR, re.sub(r"[^A-Za-z0-9_-]", "_", name) + ext)


def track_days(name, pct, resets):
    """Week overview: the APIs only report the current weekly %, so attribute the increase since the
    last poll to today (state/<name>.json). Returns the last 7 days, today last."""
    pct = float(pct)
    os.makedirs(STATE_DIR, exist_ok=True)
    path = state_path(name, ".json")
    try:
        with open(path) as f:
            st = json.load(f)
    except (OSError, ValueError):
        st = {"days": {}}
    today = dt.date.today()
    last = st.get("last")
    if last is not None:
        # New week only if the reset time really moved (> 6 h) or the weekly value dropped. The API
        # reports the same reset with jitter in the fractions of a second, so never compare strings.
        def epoch(v):
            try:
                return float(v) if str(v).replace(".", "", 1).isdigit() else to_epoch(str(v))
            except (TypeError, ValueError):
                return None
        old, new = epoch(st.get("resets")), epoch(resets)
        moved = old is not None and new is not None and abs(new - old) > 6 * 3600
        new_week = moved or pct < last - 0.5
        delta = pct if new_week else pct - last
        st["days"][today.isoformat()] = round(st["days"].get(today.isoformat(), 0.0) + max(delta, 0.0), 2)
    st["last"], st["resets"] = pct, resets
    cutoff = (today - dt.timedelta(days=30)).isoformat()
    st["days"] = {k: v for k, v in st["days"].items() if k >= cutoff}
    with open(path, "w") as f:
        json.dump(st, f)
    days = []
    for i in range(6, -1, -1):
        d = today - dt.timedelta(days=i)
        days.append({"wd": d.weekday(), "d": "MTWTFSS"[d.weekday()], "v": round(st["days"].get(d.isoformat(), 0.0), 1)})
    return days


def backing_off(name):
    """Still waiting after an HTTP 429?"""
    try:
        with open(state_path(name, ".backoff")) as f:
            return time.time() < float(f.read().strip() or 0)
    except (OSError, ValueError):
        return False


def usage_due(name):
    if backing_off(name):
        return False
    path = state_path(name, ".last")
    try:
        if time.time() - os.path.getmtime(path) < USAGE_EVERY:
            return False
    except OSError:
        pass
    os.makedirs(STATE_DIR, exist_ok=True)
    with open(path, "w") as f:
        f.write(str(int(time.time())))
    return True


class ClaudeProvider:
    """Claude Code login (macOS keychain or <config_dir>/.credentials.json)."""
    name = "claude"

    def logged_in(self, acc):
        return credential_source(acc) is not None

    def usage(self, acc):
        """-> (plan, windows, (week_pct, week_resets) or None)"""
        plan, data = fetch_usage(credential_source(acc))
        week = data.get("seven_day")
        weekly = (week["utilization"], week.get("resets_at")) if isinstance(week, dict) and week.get("utilization") is not None else None
        return plan, build_windows(data), weekly

    def sessions(self, acc):
        return read_sessions(acc["config_dir"]) if acc.get("config_dir") else None


# ---------- Sessions ----------
def pid_alive(pid):
    """Is the process still running? Never use os.kill(pid, 0) on Windows – it terminates the process."""
    if IS_WIN:
        import ctypes
        k32 = ctypes.windll.kernel32
        h = k32.OpenProcess(0x1000, False, int(pid))  # PROCESS_QUERY_LIMITED_INFORMATION
        if not h:
            return False
        code = ctypes.c_ulong()
        ok = k32.GetExitCodeProcess(h, ctypes.byref(code))
        k32.CloseHandle(h)
        return bool(ok) and code.value == 259  # STILL_ACTIVE
    try:
        os.kill(int(pid), 0)
        return True
    except PermissionError:
        return True
    except OSError:
        return False


def ascii_text(s):
    """Display fonts are ASCII only: transliterate umlauts, drop the rest."""
    for k, v in {"ä": "ae", "ö": "oe", "ü": "ue", "Ä": "Ae", "Ö": "Oe", "Ü": "Ue", "ß": "ss", "–": "-", "—": "-"}.items():
        s = s.replace(k, v)
    return s.encode("ascii", "ignore").decode()


def read_sessions(config_dir):
    """Running Claude Code sessions of one account from <config_dir>/sessions/<pid>.json
    (written by Claude Code for CLI and desktop sessions). Only name, status and age are sent."""
    d = os.path.join(os.path.expanduser(config_dir), "sessions")
    out, now = [], time.time()
    for fn in os.listdir(d) if os.path.isdir(d) else []:
        if not fn.endswith(".json"):
            continue
        try:
            with open(os.path.join(d, fn), encoding="utf-8") as f:
                s = json.load(f)
            if not pid_alive(s["pid"]):
                continue
        except (OSError, ValueError, KeyError, TypeError):
            continue
        status = str(s.get("status") or "")
        if status == "busy":
            st = "b"
        elif any(w in status for w in ("wait", "permission", "input", "block", "attention")):
            st = "w"
        else:
            st = "i"
        name = s.get("name") or os.path.basename(s.get("cwd") or "") or "Session"
        changed = (s.get("statusUpdatedAt") or s.get("updatedAt") or s.get("startedAt") or now * 1000) / 1000
        out.append({"n": ascii_text(name)[:40], "s": st, "t": max(0, int(now - changed))})
    out.sort(key=lambda x: ("bwi".index(x["s"]), x["t"]))
    return out[:12]


# ---------- Codex (EXPERIMENTAL – untested by the author, reports welcome) ----------
class CodexProvider:
    """OpenAI Codex CLI with a ChatGPT login. Same endpoint `/status` uses in Codex:
    GET https://chatgpt.com/backend-api/wham/usage. Reads $CODEX_HOME/auth.json but NEVER refreshes the
    token itself: Codex rotates refresh tokens, a refresh from here could log you out of Codex.
    If the token has expired, just run `codex` once. Falls back to the rate limits Codex writes into
    its session logs ($CODEX_HOME/sessions/**/rollout-*.jsonl) when the request fails."""
    name = "codex"
    USAGE_URL = "https://chatgpt.com/backend-api/wham/usage"

    def home(self, acc):
        return os.path.expanduser(acc.get("config_dir") or os.environ.get("CODEX_HOME") or "~/.codex")

    def auth(self, acc):
        try:
            with open(os.path.join(self.home(acc), "auth.json"), encoding="utf-8") as f:
                a = json.load(f)
        except (OSError, ValueError):
            return None
        tokens = a.get("tokens") or {}
        return a if tokens.get("access_token") else None

    def logged_in(self, acc):
        return self.auth(acc) is not None

    @staticmethod
    def jwt_claims(token):
        import base64
        try:
            part = token.split(".")[1]
            return json.loads(base64.urlsafe_b64decode(part + "=" * (-len(part) % 4)))
        except (IndexError, ValueError):
            return {}

    @staticmethod
    def window(minutes, pct, resets):
        """Map a Codex window to the display's keys by its length, not by primary/secondary."""
        if minutes and abs(minutes - 300) <= 30:
            key, label = "five_hour", "5 hours"
        elif minutes and abs(minutes - 10080) <= 720:
            key, label = "seven_day", "Week"
        elif not minutes:
            key, label = "", "Limit"
        else:
            key = ""
            label = f"{round(minutes / 60)}h" if minutes < 2880 else f"{round(minutes / 1440)} days"
        return {"key": key, "label": label, "pct": round(float(pct), 1), "resets": int(resets or 0)}

    def usage(self, acc):
        a = self.auth(acc)
        if a is None:
            raise MeterError("Not logged in (codex login)")
        tokens = a["tokens"]
        claims = self.jwt_claims(tokens.get("id_token", "")).get("https://api.openai.com/auth", {})
        account_id = tokens.get("account_id") or claims.get("chatgpt_account_id")
        exp = self.jwt_claims(tokens["access_token"]).get("exp")
        try:
            if exp and exp < time.time():
                raise MeterError("Token expired - run codex once")
            headers = {"Authorization": f"Bearer {tokens['access_token']}", "Accept": "application/json"}
            if account_id:
                headers["ChatGPT-Account-Id"] = account_id
            try:
                data = http_json(self.USAGE_URL, headers=headers)
            except urllib.error.HTTPError as e:
                if e.code == 429:
                    raise RateLimited(300)
                if e.code in (401, 403):
                    raise MeterError("Token expired - run codex once")
                raise MeterError(f"Codex usage HTTP {e.code}")
            return self.parse_usage(data)
        except (MeterError, urllib.error.URLError) as err:
            local = self.from_session_logs(acc)  # offline fallback
            if local:
                return local
            raise err if isinstance(err, MeterError) else MeterError(str(err))

    def parse_usage(self, data):
        now = time.time()
        rl = data.get("rate_limit") or {}
        windows = []
        for w in (rl.get("primary_window"), rl.get("secondary_window")):
            if isinstance(w, dict) and w.get("used_percent") is not None:
                resets = w.get("reset_at") or (now + w["reset_after_seconds"] if w.get("reset_after_seconds") is not None else 0)
                windows.append(self.window((w.get("limit_window_seconds") or 0) / 60, w["used_percent"], resets))
        plan = "Codex " + str(data.get("plan_type") or "").capitalize()
        return plan.strip(), windows, self.weekly(windows)

    @staticmethod
    def weekly(windows):
        w = next((w for w in windows if w["key"] == "seven_day"), None)
        return (w["pct"], str(w["resets"])) if w else None

    def rollouts(self, acc, days=2):
        """Rollout logs of the last few days, newest first (compressed .zst files are skipped)."""
        base = os.path.join(self.home(acc), "sessions")
        files = []
        for i in range(days):
            d = dt.date.today() - dt.timedelta(days=i)
            folder = os.path.join(base, f"{d.year:04d}", f"{d.month:02d}", f"{d.day:02d}")
            if os.path.isdir(folder):
                files += [os.path.join(folder, f) for f in os.listdir(folder) if f.startswith("rollout-") and f.endswith(".jsonl")]
        return sorted(files, key=os.path.getmtime, reverse=True)

    @staticmethod
    def parse_resets(w, now):
        r = w.get("resets_at")
        if isinstance(r, (int, float)):
            return r
        if isinstance(r, str):
            try:
                return to_epoch(r)
            except ValueError:
                pass
        if w.get("resets_in_seconds") is not None:  # Codex 0.41-0.47
            return now + w["resets_in_seconds"]
        return 0

    def from_session_logs(self, acc):
        """Latest rate-limit snapshot from the session logs (all known formats)."""
        for path in self.rollouts(acc, days=8):
            snap, plan = None, ""
            try:
                with open(path, encoding="utf-8") as f:
                    for line in f:
                        if '"rate_limits"' not in line and '"primary_used_percent"' not in line:
                            continue
                        try:
                            ev = json.loads(line)
                        except ValueError:
                            continue
                        p = ev.get("payload") or ev.get("msg") or ev
                        rl = p.get("rate_limits") if isinstance(p, dict) else None
                        if isinstance(rl, dict) and rl.get("limit_id") in (None, "codex"):
                            snap, ts = rl, ev.get("timestamp")
                            plan = rl.get("plan_type") or plan
                        elif isinstance(p, dict) and "primary_used_percent" in p:  # Codex <= 0.40
                            snap, ts = {"primary": {"used_percent": p["primary_used_percent"], "window_minutes": p.get("primary_window_minutes")},
                                        "secondary": {"used_percent": p.get("secondary_used_percent"), "window_minutes": p.get("secondary_window_minutes")}}, ev.get("timestamp")
            except OSError:
                continue
            if snap:
                logged = to_epoch(ts) if isinstance(ts, str) else time.time()
                windows = [self.window(w.get("window_minutes"), w["used_percent"], self.parse_resets(w, logged))
                           for w in (snap.get("primary"), snap.get("secondary"))
                           if isinstance(w, dict) and w.get("used_percent") is not None]
                if windows:
                    return ("Codex " + str(plan).capitalize()).strip(), windows, self.weekly(windows)
        return None

    def sessions(self, acc):
        """Codex writes no pid files: a session counts as running if its log changed in the last 10 min
        (working if within the last minute)."""
        out, now = [], time.time()
        for path in self.rollouts(acc, days=2):
            age = now - os.path.getmtime(path)
            if age > 600:
                break
            name = "Codex session"
            try:
                with open(path, encoding="utf-8") as f:
                    first = json.loads(f.readline() or "{}")
                cwd = (first.get("payload") or {}).get("cwd") or ""
                if cwd:
                    name = os.path.basename(cwd.rstrip("/\\")) or name
            except (OSError, ValueError):
                pass
            out.append({"n": ascii_text(name)[:40], "s": "b" if age < 60 else "i", "t": int(age)})
        return out[:12]


PROVIDERS = {"claude": ClaudeProvider(), "codex": CodexProvider()}


# ---------- Main ----------
def load_config():
    cfg = {"host": None, "token": "",
           "accounts": [{"name": "Claude", "service": SERVICE_PREFIX, "config_dir": "~/.claude"}]}
    if os.path.exists(CONFIG_FILE):
        with open(CONFIG_FILE) as f:
            cfg.update(json.load(f))
    return cfg


def list_logins():
    found = False
    for s in keychain_services():
        found = True
        try:
            plan = (read_credentials(("keychain", s))[0].get("claudeAiOauth") or {}).get("subscriptionType") or "?"
        except Exception as e:  # noqa: BLE001
            plan = f"error: {e}"
        print(f"keychain  {s!r:45}  plan: {plan}")
    home = os.path.expanduser("~")
    for d in sorted(os.listdir(home)):
        path = os.path.join(home, d, ".credentials.json")
        if d.startswith(".claude") and os.path.exists(path):
            found = True
            try:
                plan = (read_credentials(("file", path))[0].get("claudeAiOauth") or {}).get("subscriptionType") or "?"
            except Exception as e:  # noqa: BLE001
                plan = f"error: {e}"
            print(f"file      {'~/' + d:45}  plan: {plan}   -> \"config_dir\": \"~/{d}\"")
    codex_auth = os.path.join(os.path.expanduser(os.environ.get("CODEX_HOME") or "~/.codex"), "auth.json")
    if os.path.exists(codex_auth):
        found = True
        print(f"codex     {codex_auth!r:45}  (experimental)  -> \"provider\": \"codex\"")
    if not found:
        print("No Claude Code logins found. Run `claude` and /login first.")


def main():
    ap = argparse.ArgumentParser(description="Push Claude usage and sessions to a QuotaTV display")
    ap.add_argument("--host", help="IP of the display (default: from config.json)")
    ap.add_argument("--dry-run", action="store_true", help="print what would be sent, send nothing")
    ap.add_argument("--list", action="store_true", help="list Claude Code logins found in the keychain")
    ap.add_argument("--force", action="store_true", help="query the usage API now, even if < 2 min ago")
    ap.add_argument("--loop", action="store_true", help=f"keep running, push every {LOOP_EVERY} s (Linux/Windows service)")
    ap.add_argument("--log", help="append output and errors to this file")
    args = ap.parse_args()
    if args.log:
        sys.stdout = sys.stderr = open(os.path.expanduser(args.log), "a", buffering=1, encoding="utf-8")
    if args.list:
        list_logins()
        return 0
    if not args.loop:
        return run_once(args)
    while True:  # service mode: never die, just log and try again
        started = time.time()
        try:
            run_once(args, quiet=True)
        except Exception as e:  # noqa: BLE001
            print(f"{time.strftime('%Y-%m-%d %H:%M:%S')} error: {e}", file=sys.stderr)
        time.sleep(max(1.0, LOOP_EVERY - (time.time() - started)))


def run_once(args, quiet=False):
    cfg = load_config()
    if args.host:
        cfg["host"] = args.host
    if not cfg.get("host") and not args.dry_run:
        print("No display configured: set host in config.json or pass --host", file=sys.stderr)
        return 2

    # If the display has no values (e.g. after a restart/update), fetch usage now instead of waiting
    missing, known = set(), None
    if cfg.get("host"):
        try:
            accs = json.loads(send_display(cfg, "/").stdout).get("accounts", [])
            known = {a.get("account") for a in accs}
            missing = {a.get("account") for a in accs if a.get("ageSec", -1) < 0}
        except ValueError:
            pass

    rc = 0
    for acc in cfg["accounts"]:
        if known is not None and acc["name"] not in known:
            missing.add(acc["name"])
        prov = PROVIDERS.get(acc.get("provider", "claude"))
        if prov is None:
            print(f"{acc['name']}: unknown provider {acc.get('provider')!r}", file=sys.stderr)
            continue
        if not prov.logged_in(acc):
            continue  # this account is not logged in yet -> skip it
        payload = {"account": acc["name"], "provider": prov.name}
        sessions = prov.sessions(acc)
        if sessions is not None:
            payload["sessions"] = sessions
        if args.dry_run or args.force or (acc["name"] in missing and not backing_off(acc["name"])) or usage_due(acc["name"]):
            try:
                plan, windows, weekly = prov.usage(acc)
                payload["plan"], payload["windows"] = plan, windows
                if weekly and not args.dry_run:
                    payload["days"] = track_days(acc["name"], *weekly)
                if not windows:
                    raise MeterError("Response without limits")
            except RateLimited as e:
                # keep showing the last values (the display shows their age) instead of an error
                os.makedirs(STATE_DIR, exist_ok=True)
                with open(state_path(acc["name"], ".backoff"), "w") as f:
                    f.write(str(time.time() + e.wait))
                payload.pop("plan", None)
                payload.pop("windows", None)
                print(f"{time.strftime('%Y-%m-%d %H:%M:%S')} {acc['name']}: usage API {e}", file=sys.stderr)
            except (MeterError, urllib.error.URLError, KeyError, ValueError, TypeError) as e:
                payload.update({"error": str(e)[:40], "windows": []})

        if not quiet or args.dry_run:
            print(json.dumps(payload, ensure_ascii=False))
        if args.dry_run:
            continue
        r = send_display(cfg, "/api/usage", payload)
        if r.returncode != 0:
            print(f"{time.strftime('%Y-%m-%d %H:%M:%S')} display not reachable ({cfg['host']}): {r.stderr.strip()}",
                  file=sys.stderr)
            rc = 1
    return rc


if __name__ == "__main__":
    sys.exit(main())
