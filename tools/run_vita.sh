#!/usr/bin/env bash
# Build a sample, deploy it to a real PS Vita over vitacompanion FTP/cmd, capture PrincessLog
# and on-device fuelgx logs/screenshots/core dumps, and run the sample's host pixel/log check.
#
#   tools/run_vita.sh [-a <sample>] [-t SECONDS] [-H VITA_HOST] [-P LOG_PORT] [-p POSES] [-c PERFCFG] [-n] [OUTDIR]
#
#   -a APP   sample to build, deploy, and verify (default gxm_smoke). Supported samples:
#              gxm_smoke (FSMK00001), cg_batch (FCGB00001), backend_boot (FBBT00001),
#              backend_draw2d (FBD200001), backend_texture (FBTX00001),
#              backend_quadpool (FBQP00001), backend_targets (FBTG00001),
#              backend_draw3d (FBD300001), backend_shaders (FBSH00001),
#              backend_gameshader (FBGS00001), backend_uniprobe (FBD300008),
#              backend_engine (FBEN00001), backend_dpc (FBDP00001),
#              backend_dpc3d (FBDM00001), fuel_boot (FUEL00001), fuel_ingame (FUELIG001)
#   -t SECS  timeout in seconds while waiting for the sample to finish (default 45)
#   -H HOST  PS Vita IP address (default $VITA_HOST)
#   -P PORT  PrincessLog TCP listen port on this Mac (default ${VITA_LOG_PORT:-9999})
#   -p POSES fuel_ingame only: pose list (format: samples/fuel_ingame/main.cpp) run instead of the automated check; the
#            run ends at "REFVIEW DONE". Pictures (exact 960x544 captures), perf_*.csv and refview_run_*.csv are fetched,
#            then these files, the log, the flags and the run's own core dumps are removed from the console.
#   -c CFG   with -p: perf.cfg for the run (include/fuelgx/perf_probe.h: clocks, 4th core, no vsync, parts left out)
#   -n       skip building (use existing VPK, SELF, and unstripped ELF in build/)
#   -h       show this help and exit
#   OUTDIR   output directory (default $HOME/projects/vita3k/runs/console/<timestamp>-<sample>)
#
# Environment:
#   VITA_HOST      PS Vita IP address; also from tools/local.env or ~/.config/openfuel.env (tools/local.env.example)
#   VITA_LOG_PORT  default PrincessLog TCP listen port on this Mac (9999)
#
# Protocol (vitacompanion 1.12 + PrincessLog net_logging_mgr.skprx):
#   - FTP on HOST:1337 (anonymous login; roots include /ux0: and /ur0:)
#   - Command port on HOST:1338 (screen on, nosleep on, quit, promote, launch)
#   - PrincessLog streams sceClibPrintf lines over TCP to 0.0.0.0:PORT
#   - If /ux0:/data/fuelgx exists before launch, fuelgx_gxm writes log.txt and
#     exact 960x544 24-bit screenshot*.bmp files there.
#
# Deploy behaviour:
#   - If /ux0:/app/<TITLEID>/eboot.bin already exists: fast-update eboot.bin only. But if the VPK has LiveArea
#     files (sce_sys/) that differ from the installed ones: uninstall the title and install the whole VPK.
#   - Otherwise: extract the VPK, upload to /ux0:/temp/install_<TITLEID>, and promote it.
#
# Exit status:
#   0 = ran, no FAIL line (and host check passed if applicable)
#   1 = FAIL line, mixed-frame error, or host screenshot/probe check failed
#   2 = argument, build, deploy, or connection error
#   3 = program never started (no "start" line in program.log)
set -u
export PATH="$HOME/.local/bin:$PATH"

REPO="$(cd "$(dirname "$0")/.." && pwd)"
. "$REPO/tools/local_env.sh"
APPNAME=gxm_smoke
SECS=45
HOST="${VITA_HOST:-}"
LOG_PORT="${VITA_LOG_PORT:-9999}"
BUILD=1
POSES=
PERFCFG=

usage() {
	sed -n '2,41p' "$0"
}

while getopts "a:t:H:P:p:c:nh" o; do
	case "$o" in
		a) APPNAME="$OPTARG" ;;
		t) SECS="$OPTARG" ;;
		H) HOST="$OPTARG" ;;
		P) LOG_PORT="$OPTARG" ;;
		p) POSES="$OPTARG" ;;
		c) PERFCFG="$OPTARG" ;;
		n) BUILD=0 ;;
		h) usage; exit 0 ;;
		*) usage >&2; exit 2 ;;
	esac
done
[ -n "$HOST" ] || { echo "no console address: set VITA_HOST, use -H, or see tools/local.env.example" >&2; exit 2; }
shift $((OPTIND - 1))

case "$APPNAME" in
	gxm_smoke)          TITLEID=FSMK00001 ;;
	cg_batch)           TITLEID=FCGB00001 ;;
	backend_boot)       TITLEID=FBBT00001 ;;
	backend_draw2d)     TITLEID=FBD200001 ;;
	backend_texture)    TITLEID=FBTX00001 ;;
	backend_quadpool)   TITLEID=FBQP00001 ;;
	backend_targets)    TITLEID=FBTG00001 ;;
	backend_draw3d)     TITLEID=FBD300001 ;;
	backend_shaders)    TITLEID=FBSH00001 ;;
	backend_gameshader) TITLEID=FBGS00001 ;;
	backend_uniprobe)   TITLEID=FBD300008 ;;
	backend_engine)     TITLEID=FBEN00001 ;;
	backend_dpc)        TITLEID=FBDP00001 ;;
	backend_dpc3d)      TITLEID=FBDM00001 ;;
	fuel_boot)          TITLEID=FUEL00001 ;;
	fuel_ingame)        TITLEID=FUELIG001 ;;
	*) echo "unknown sample: $APPNAME" >&2; usage >&2; exit 2 ;;
esac

for f in "$POSES" "$PERFCFG"; do
	[ -z "$f" ] || [ -f "$f" ] || { echo "no such file: $f" >&2; exit 2; }
done
[ -z "$POSES" ] || [ "$APPNAME" = fuel_ingame ] || { echo "-p is for fuel_ingame" >&2; exit 2; }

case "$SECS" in
	''|*[!0-9]*|0) echo "invalid timeout -t: $SECS (expected positive integer seconds)" >&2; exit 2 ;;
esac
case "$LOG_PORT" in
	''|*[!0-9]*|0) echo "invalid port -P: $LOG_PORT (expected 1..65535)" >&2; exit 2 ;;
esac
if [ "$LOG_PORT" -gt 65535 ]; then
	echo "invalid port -P: $LOG_PORT (expected 1..65535)" >&2
	exit 2
fi

OUT="${1:-$HOME/projects/vita3k/runs/console/$(date +%Y%m%d-%H%M%S)-$APPNAME}"
mkdir -p "$OUT" || exit 2

SAMPLE_DIR="$REPO/build/samples/$APPNAME"
VPK="$SAMPLE_DIR/$APPNAME.vpk"
SELF="$SAMPLE_DIR/$APPNAME.self"
ELF="$SAMPLE_DIR/$APPNAME"
VITA_PARSE_CORE="$HOME/projects/vitasdk/bin/vita-parse-core"

# 1. Build (unless -n)
if [ "$BUILD" = 1 ]; then
	if [ ! -f "$REPO/build/build.ninja" ]; then
		cmake -S "$REPO" -B "$REPO/build" -G Ninja \
			-DCMAKE_TOOLCHAIN_FILE="$HOME/projects/vitasdk/share/vita.toolchain.cmake" >"$OUT/build.log" 2>&1 || {
			echo "cmake failed, see $OUT/build.log" >&2
			exit 2
		}
	fi
	cmake --build "$REPO/build" >>"$OUT/build.log" 2>&1 || {
		echo "build failed, see $OUT/build.log" >&2
		tail -20 "$OUT/build.log" >&2
		exit 2
	}
fi

for f in "$VPK" "$SELF" "$ELF"; do
	[ -f "$f" ] || { echo "missing build artifact: $f" >&2; exit 2; }
done

# 2. Deploy, launch, capture logs/screenshots/coredumps on the console
python3 -I - "$HOST" "$LOG_PORT" "$APPNAME" "$TITLEID" "$SECS" "$OUT" "$VPK" "$SELF" "$ELF" "$VITA_PARSE_CORE" "$POSES" "$PERFCFG" <<'PY'
import ftplib
import io
import os
import posixpath
import shutil
import socket
import subprocess
import sys
import threading
import time
import zipfile

host = sys.argv[1]
log_port = int(sys.argv[2])
appname = sys.argv[3]
title_id = sys.argv[4]
secs = int(sys.argv[5])
out_dir = sys.argv[6]
vpk_path = sys.argv[7]
self_path = sys.argv[8]
elf_path = sys.argv[9]
vita_parse_core_default = sys.argv[10]
poses_path = sys.argv[11]
perf_cfg_path = sys.argv[12]

FTP_PORT = 1337
CMD_PORT = 1338
FUELGX_DIR = "/ux0:/data/fuelgx"
DATA_DIR = "/ux0:/data"
TEMP_DIR = "/ux0:/temp"
APP_DIR = f"/ux0:/app/{title_id}"


def log(msg):
    print(f"[run_vita] {msg}", flush=True)


def send_cmd(cmd, timeout=5.0):
    payload = (cmd.rstrip("\r\n") + "\n").encode("ascii")
    with socket.create_connection((host, CMD_PORT), timeout=timeout) as sock:
        sock.settimeout(timeout)
        sock.sendall(payload)
        chunks = []
        saw_newline = False
        while True:
            try:
                data = sock.recv(4096)
            except socket.timeout:
                break
            if not data:
                break
            chunks.append(data)
            if not saw_newline and b"\n" in data:
                saw_newline = True
                sock.settimeout(0.25)
        resp = b"".join(chunks).decode("utf-8", errors="replace").strip()
    log(f"cmd {cmd!r} -> {resp!r}")
    return resp


def ftp_connect(timeout=15.0):
    ftp = ftplib.FTP()
    ftp.connect(host, FTP_PORT, timeout=timeout)
    ftp.login()
    return ftp


def ftp_close(ftp):
    try:
        ftp.quit()
    except Exception:
        try:
            ftp.close()
        except Exception:
            pass


def ftp_ensure_dir(ftp, path):
    try:
        ftp.cwd(path)
        return
    except ftplib.error_perm:
        pass
    try:
        ftp.mkd(path)
    except ftplib.error_perm:
        pass
    ftp.cwd(path)


def ftp_list_names(ftp, path):
    try:
        ftp.cwd(path)
    except ftplib.error_perm:
        return []
    try:
        raw = ftp.nlst()
    except ftplib.error_perm:
        return []
    names = []
    for entry in raw:
        name = entry.rstrip("/").split("/")[-1]
        if name and name not in (".", ".."):
            names.append(name)
    return names


def ftp_list_entries(ftp, path):
    """Return list of (name, is_dir) for entries directly under path."""
    try:
        ftp.cwd(path)
    except ftplib.error_perm:
        return []
    lines = []
    try:
        ftp.retrlines("LIST", lines.append)
    except ftplib.error_perm:
        lines = []
    entries = []
    parsed_ok = True
    for line in lines:
        parts = line.split(None, 8)
        if len(parts) == 9 and len(parts[0]) >= 10 and parts[0][0] in "dl-bcps":
            name = parts[8].rstrip("/").split("/")[-1]
            if name in ("", ".", ".."):
                continue
            entries.append((name, parts[0][0] == "d"))
        else:
            parsed_ok = False
            break
    if lines and parsed_ok:
        return entries
    # Fallback: probe each NLST entry with cwd.
    for name in ftp_list_names(ftp, path):
        child = posixpath.join(path, name)
        is_dir = False
        try:
            ftp.cwd(child)
            is_dir = True
        except ftplib.error_perm:
            is_dir = False
        ftp.cwd(path)
        entries.append((name, is_dir))
    return entries


def ftp_rmtree(ftp, path):
    try:
        ftp.cwd(path)
    except ftplib.error_perm:
        return
    for name, is_dir in ftp_list_entries(ftp, path):
        child = posixpath.join(path, name)
        if is_dir:
            ftp_rmtree(ftp, child)
        else:
            try:
                ftp.delete(child)
            except ftplib.error_perm:
                pass
    try:
        ftp.cwd("/")
    except Exception:
        pass
    try:
        ftp.rmd(path)
    except ftplib.error_perm:
        pass


def ftp_app_installed(ftp):
    try:
        ftp.cwd(APP_DIR)
    except ftplib.error_perm:
        return False
    names = ftp_list_names(ftp, APP_DIR)
    return any(n.lower() == "eboot.bin" for n in names)


def livearea_changed(ftp):
    """True if a LiveArea file of the VPK is not the installed one; eboot.bin alone would not bring it over."""
    with zipfile.ZipFile(vpk_path, "r") as zf:
        for name in zf.namelist():
            if not name.startswith("sce_sys/") or name.endswith("/") or name == "sce_sys/param.sfo":
                continue
            try:
                installed = ftp_download_bytes(ftp, f"{APP_DIR}/{name}")
            except ftplib.error_perm:
                log(f"{name} is not installed")
                return True
            if installed != zf.read(name):
                log(f"{name} differs from the installed one")
                return True
    return False


def ftp_upload_file(ftp, local_path, remote_path):
    with open(local_path, "rb") as f:
        ftp.storbinary(f"STOR {remote_path}", f)


def ftp_download_bytes(ftp, remote_path):
    buf = io.BytesIO()
    ftp.retrbinary(f"RETR {remote_path}", buf.write)
    return buf.getvalue()


def ftp_download_file(ftp, remote_path, local_path):
    data = ftp_download_bytes(ftp, remote_path)
    with open(local_path, "wb") as f:
        f.write(data)
    return len(data)


def ftp_upload_tree(ftp, local_root, remote_root):
    ftp_ensure_dir(ftp, remote_root)
    count = 0
    for dirpath, dirnames, filenames in os.walk(local_root):
        rel = os.path.relpath(dirpath, local_root)
        remote_dir = remote_root if rel == "." else posixpath.join(remote_root, rel.replace(os.sep, "/"))
        ftp_ensure_dir(ftp, remote_dir)
        for d in sorted(dirnames):
            ftp_ensure_dir(ftp, posixpath.join(remote_dir, d))
        for fname in sorted(filenames):
            local_file = os.path.join(dirpath, fname)
            remote_file = posixpath.join(remote_dir, fname)
            ftp_upload_file(ftp, local_file, remote_file)
            count += 1
    return count


class PrincessLogServer:
    def __init__(self, port, dest_path):
        self.port = port
        self.dest_path = dest_path
        self.stop_event = threading.Event()
        self.ready_event = threading.Event()
        self.bind_error = None
        self.lock = threading.Lock()
        self.buf = bytearray()
        self.fh = None
        self.server_sock = None
        self.clients = set()
        self.client_threads = []
        self.thread = threading.Thread(target=self._run, daemon=True)

    def start(self):
        self.fh = open(self.dest_path, "wb")
        self.thread.start()
        self.ready_event.wait(timeout=3.0)
        if self.bind_error is not None:
            self.fh.close()
            self.fh = None
            raise self.bind_error

    def get_text(self):
        with self.lock:
            return bytes(self.buf).decode("utf-8", errors="replace").replace("\r\n", "\n")

    def _handle_client(self, conn, addr):
        conn.settimeout(0.5)
        try:
            while not self.stop_event.is_set():
                try:
                    data = conn.recv(4096)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if not data:
                    break
                with self.lock:
                    self.buf.extend(data)
                    if self.fh is not None:
                        self.fh.write(data)
                        self.fh.flush()
        finally:
            with self.lock:
                self.clients.discard(conn)
            try:
                conn.close()
            except OSError:
                pass

    def _run(self):
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            srv.bind(("0.0.0.0", self.port))
            srv.listen(8)
            srv.settimeout(0.5)
            self.server_sock = srv
        except OSError as exc:
            self.bind_error = exc
            self.ready_event.set()
            try:
                srv.close()
            except OSError:
                pass
            return

        self.ready_event.set()
        try:
            while not self.stop_event.is_set():
                try:
                    conn, addr = srv.accept()
                except socket.timeout:
                    continue
                except OSError:
                    break
                with self.lock:
                    self.clients.add(conn)
                t = threading.Thread(target=self._handle_client, args=(conn, addr), daemon=True)
                t.start()
                self.client_threads.append(t)
        finally:
            try:
                srv.close()
            except OSError:
                pass

    def stop(self):
        self.stop_event.set()
        if self.server_sock is not None:
            try:
                self.server_sock.close()
            except OSError:
                pass
        with self.lock:
            open_clients = list(self.clients)
        for conn in open_clients:
            try:
                conn.close()
            except OSError:
                pass
        self.thread.join(timeout=1.5)
        for t in self.client_threads:
            t.join(timeout=0.5)
        with self.lock:
            if self.fh is not None:
                try:
                    self.fh.flush()
                    self.fh.close()
                except OSError:
                    pass
                self.fh = None


def is_complete(text):
    norm = text.replace("\r\n", "\n")
    if poses_path:
        return ("REFVIEW DONE" in norm), 3.0
    if appname == "gxm_smoke":
        if "FAIL " in norm:
            return True, 1.0
        has_step5 = ("STEP 5 PASS" in norm) or ("STEP 5 FAIL" in norm)
        has_end = ("captured ux0:/data/fuelgx/screenshot.bmp" in norm) or ("frame 60 readback" in norm)
        if has_step5 and has_end:
            return True, 1.0
        return False, 0.0
    if (
        f"[{appname}] done" in norm
        or "\ndone\n" in norm
        or norm.startswith("done\n")
        or norm.endswith("\ndone")
    ):
        return True, 0.8
    return False, 0.0


def poll_fallback_log():
    ftp = None
    try:
        ftp = ftp_connect(timeout=3.0)
        raw = ftp_download_bytes(ftp, f"{FUELGX_DIR}/log.txt")
        return raw.decode("utf-8", errors="replace").replace("\r\n", "\n")
    except Exception:
        return ""
    finally:
        if ftp is not None:
            ftp_close(ftp)


def main():
    # 1. Wake screen, prevent sleep, stop any running app
    try:
        send_cmd("screen on", timeout=5.0)
        send_cmd("nosleep on", timeout=5.0)
        send_cmd(f"quit {title_id}", timeout=5.0)  # never "all": the owner may have something else open
    except OSError as exc:
        log(f"ERROR: failed to reach vitacompanion command port {host}:{CMD_PORT}: {exc}")
        return 2
    time.sleep(1.0)

    # 2. Prepare device folders, record prior dumps, deploy binary/VPK
    try:
        ftp = ftp_connect(timeout=15.0)
    except ftplib.all_errors as exc:
        log(f"ERROR: failed to connect to FTP {host}:{FTP_PORT}: {exc}")
        return 2

    pre_dumps = set()
    try:
        ftp_ensure_dir(ftp, DATA_DIR)
        ftp_ensure_dir(ftp, FUELGX_DIR)

        # Clean prior fuelgx log and screenshots, and ensure console_run.flag is set
        for name in ftp_list_names(ftp, FUELGX_DIR):
            low = name.lower()
            if (low in ("log.txt", "refviews.txt", "perf.cfg") or (low.startswith("screenshot") and low.endswith(".bmp"))
                    or (low.startswith(("perf_", "refview_")) and not low.endswith("/"))):
                try:
                    ftp.delete(posixpath.join(FUELGX_DIR, name))
                except ftplib.error_perm:
                    pass
        ftp.storbinary(f"STOR {FUELGX_DIR}/console_run.flag", io.BytesIO(b"1\n"))
        if poses_path:
            ftp_upload_file(ftp, poses_path, f"{FUELGX_DIR}/refviews.txt")
        if perf_cfg_path:
            ftp_upload_file(ftp, perf_cfg_path, f"{FUELGX_DIR}/perf.cfg")

        # Record pre-existing core dumps
        pre_dumps = {
            n for n in ftp_list_names(ftp, DATA_DIR)
            if n.startswith("psp2core-") and n.endswith(".psp2dmp")
        }
        if pre_dumps:
            log(f"pre-existing core dumps in {DATA_DIR}: {len(pre_dumps)}")

        installed = ftp_app_installed(ftp)
        if installed and livearea_changed(ftp):
            # LiveArea takes new pictures and a new name from a fresh install. The saves are under ux0:/data.
            send_cmd(f"uninstall {title_id}", timeout=20.0)
            ftp_close(ftp)
            ftp = ftp_connect(timeout=15.0)
            installed = False
        if installed:
            log(f"fast update: uploading {os.path.basename(self_path)} -> {APP_DIR}/eboot.bin")
            ftp_upload_file(ftp, self_path, f"{APP_DIR}/eboot.bin")
        else:
            log(f"full install of {title_id}: staging VPK")
            stage_local = os.path.join(out_dir, "vpk_stage")
            if os.path.exists(stage_local):
                shutil.rmtree(stage_local)
            os.makedirs(stage_local, exist_ok=True)
            with zipfile.ZipFile(vpk_path, "r") as zf:
                zf.extractall(stage_local)

            ftp_ensure_dir(ftp, TEMP_DIR)
            stage_remote = f"{TEMP_DIR}/install_{title_id}"
            ftp_rmtree(ftp, stage_remote)
            uploaded = ftp_upload_tree(ftp, stage_local, stage_remote)
            log(f"uploaded {uploaded} files to {stage_remote}")

            resp = send_cmd(f"promote ux0:/temp/install_{title_id}", timeout=20.0)
            if "error" in resp.lower():
                log("retrying promote with leading slash")
                resp = send_cmd(f"promote /ux0:/temp/install_{title_id}", timeout=20.0)
            if "error" in resp.lower():
                log(f"ERROR: promote failed: {resp!r}")
                return 2

            # Verify installed eboot.bin (reconnect FTP in case promote took a while)
            try:
                ok = ftp_app_installed(ftp)
            except ftplib.all_errors:
                ftp_close(ftp)
                ftp = ftp_connect(timeout=15.0)
                ok = ftp_app_installed(ftp)
            if not ok:
                log(f"ERROR: {APP_DIR}/eboot.bin not found after promote")
                return 2
            log(f"verified {APP_DIR}/eboot.bin after promote")
    except (OSError, zipfile.BadZipFile, *ftplib.all_errors) as exc:
        log(f"ERROR: deploy failed: {exc}")
        return 2
    finally:
        ftp_close(ftp)

    # 3. Start PrincessLog listener
    plog_path = os.path.join(out_dir, "princesslog.log")
    server = PrincessLogServer(log_port, plog_path)
    try:
        server.start()
        log(f"listening for PrincessLog on 0.0.0.0:{log_port}")
    except OSError as exc:
        log(f"ERROR: cannot bind PrincessLog port {log_port}: {exc}")
        return 2

    # 4. Launch app and wait for completion or timeout
    completed = False
    try:
        try:
            resp = send_cmd(f"launch {title_id}", timeout=5.0)
        except OSError as exc:
            log(f"ERROR: launch command failed: {exc}")
            return 2
        if resp.lstrip().lower().startswith("error"):
            log(f"ERROR: launch rejected: {resp!r}")
            return 2

        start = time.monotonic()
        deadline = start + secs
        last_ftp_poll = start
        fallback_text = ""

        while time.monotonic() < deadline:
            now = time.monotonic()
            if now - last_ftp_poll >= 2.5:
                polled = poll_fallback_log()
                if polled:
                    fallback_text = polled
                last_ftp_poll = time.monotonic()

            combined = server.get_text()
            if fallback_text:
                combined = combined + "\n" + fallback_text
            done, post_wait = is_complete(combined)
            if done:
                log(f"completion detected after {time.monotonic() - start:.1f}s; waiting {post_wait:.1f}s")
                time.sleep(post_wait)
                completed = True
                break
            time.sleep(0.25)

        if not completed:
            log(f"timed out after {secs}s waiting for {appname} completion")

        # 5. Stop app cleanly
        try:
            send_cmd(f"quit {title_id}", timeout=5.0)
        except OSError as exc:
            log(f"warning: quit {title_id} failed: {exc}")
        time.sleep(1.0)
    finally:
        server.stop()

    # 6. Fetch device log, screenshots, and any new core dump
    try:
        ftp = ftp_connect(timeout=15.0)
    except ftplib.all_errors as exc:
        log(f"warning: post-run FTP connect failed: {exc}")
        return 0

    try:
        fuelgx_files = ftp_list_names(ftp, FUELGX_DIR)
        if any(n.lower() == "log.txt" for n in fuelgx_files):
            dst = os.path.join(out_dir, "device_log.txt")
            try:
                sz = ftp_download_file(ftp, f"{FUELGX_DIR}/log.txt", dst)
                log(f"fetched device_log.txt ({sz} bytes)")
            except ftplib.all_errors as exc:
                log(f"warning: failed to fetch log.txt: {exc}")

        for name in fuelgx_files:
            if name.endswith(".csv") and name.startswith(("perf_", "refview_run_")):
                try:
                    ftp_download_file(ftp, f"{FUELGX_DIR}/{name}", os.path.join(out_dir, name))
                except ftplib.all_errors as exc:
                    log(f"warning: failed to fetch {name}: {exc}")

        bmps = sorted(
            n for n in fuelgx_files
            if n.lower().startswith("screenshot") and n.lower().endswith(".bmp")
        )
        if bmps:
            from PIL import Image
            for name in bmps:
                bmp_path = os.path.join(out_dir, name)
                png_name = os.path.splitext(name)[0] + ".png"
                png_path = os.path.join(out_dir, png_name)
                try:
                    ftp_download_file(ftp, f"{FUELGX_DIR}/{name}", bmp_path)
                    with Image.open(bmp_path) as img:
                        img.save(png_path)
                    log(f"fetched {name} -> {png_name}")
                except ftplib.all_errors as exc:
                    log(f"warning: failed to fetch/convert {name}: {exc}")

        post_dumps = sorted(
            n for n in ftp_list_names(ftp, DATA_DIR)
            if n.startswith("psp2core-") and n.endswith(".psp2dmp") and n not in pre_dumps
        )
        if post_dumps:
            log(f"detected {len(post_dumps)} new core dump(s): {', '.join(post_dumps)}")
            parse_core = vita_parse_core_default if os.access(vita_parse_core_default, os.X_OK) else shutil.which("vita-parse-core")
            coredump_txt = os.path.join(out_dir, "coredump.txt")
            decoded_parts = []
            for dname in post_dumps:
                dmp_path = os.path.join(out_dir, dname)
                try:
                    sz = ftp_download_file(ftp, f"{DATA_DIR}/{dname}", dmp_path)
                    log(f"fetched {dname} ({sz} bytes)")
                except ftplib.all_errors as exc:
                    log(f"warning: failed to fetch {dname}: {exc}")
                    continue
                if parse_core:
                    proc = subprocess.run(
                        [parse_core, dmp_path, elf_path],
                        stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT,
                        text=True,
                        errors="replace",
                    )
                    decoded_parts.append(f"=== {dname} ===\n{proc.stdout}")
                else:
                    log(f"warning: vita-parse-core not found ({vita_parse_core_default}); saved raw {dmp_path}")
            if decoded_parts:
                full_decoded = "\n".join(decoded_parts)
                with open(coredump_txt, "w", encoding="utf-8") as cf:
                    cf.write(full_decoded)
                log(f"core dump decoded to {coredump_txt}; last 40 lines:")
                for line in full_decoded.splitlines()[-40:]:
                    print(f"  {line}", flush=True)
        if poses_path:
            removed = 0
            for name in ftp_list_names(ftp, FUELGX_DIR):
                low = name.lower()
                if (low in ("log.txt", "refviews.txt", "perf.cfg", "console_run.flag")
                        or (low.startswith(("screenshot", "perf_", "refview_")) and low.endswith((".bmp", ".csv")))):
                    try:
                        ftp.delete(f"{FUELGX_DIR}/{name}")
                        removed += 1
                    except ftplib.error_perm:
                        pass
            for name in post_dumps:
                if os.path.exists(os.path.join(out_dir, name)):
                    try:
                        ftp.delete(f"{DATA_DIR}/{name}")
                        removed += 1
                    except ftplib.error_perm:
                        pass
            log(f"removed {removed} run files from the console")
    finally:
        ftp_close(ftp)

    return 0


sys.exit(main())
PY
RC=$?
if [ "$RC" -ne 0 ]; then
	exit "$RC"
fi

# 3. Extract program.log and run host verification (mirrors tools/run_vita3k.sh Step 7)
RAWLOG="$OUT/princesslog.log"
if [ -s "$OUT/device_log.txt" ] && grep -aq "\[$APPNAME\]" "$OUT/device_log.txt"; then
	RAWLOG="$OUT/device_log.txt"
fi
[ -f "$RAWLOG" ] || : >"$RAWLOG"

LC_ALL=C grep -aE "\[($APPNAME|fuelgx)\]" "$RAWLOG" | LC_ALL=C tr -d '\r' | LC_ALL=C sed -E "s/^.*\[$APPNAME\] //; s/^.*\[fuelgx\] /fuelgx: /" | LC_ALL=C grep -v '^$' >"$OUT/program.log"

echo "output in $OUT (raw: $(basename "$RAWLOG"), program.log)"
echo "steps:"; grep -E '^STEP [0-9]' "$OUT/program.log" | sed 's/^/  /'
if [ -n "$POSES" ]; then
	grep -aE 'REFVIEW (STATS|CATS|RUN|SLOW|RACE)|PERF' "$OUT/program.log" >"$OUT/stats.txt"
	cat "$OUT/stats.txt"
	grep -a 'FAIL' "$OUT/program.log"
	grep -q 'REFVIEW DONE' "$OUT/program.log" || { echo "RESULT: the pose list did not finish"; exit 1; }
	echo "RESULT: pose list finished"
	exit 0
fi
if grep -q '^fuelgx: perf:' "$OUT/program.log"; then
	echo "perf:"; grep -E '^fuelgx: perf:' "$OUT/program.log" | sed 's/^/  /'
fi
[ "$APPNAME" = backend_boot ] && { echo "stub summary:"; grep -E '^fuelgx: +(stub|STUB)' "$OUT/program.log" | sed 's/^/  /'; }

if [ -s "$OUT/coredump.txt" ]; then
	echo "NOTE: new core dump decoded in $OUT/coredump.txt"
fi

if ! grep -q '^start' "$OUT/program.log"; then
	echo "RESULT: program never started"
	[ -s "$OUT/coredump.txt" ] && echo "core dump decoded in $OUT/coredump.txt"
	tail -5 "$RAWLOG" >&2
	exit 3
fi
if grep -q 'FAIL' "$OUT/program.log"; then
	echo "RESULT: FAIL"
	grep 'FAIL' "$OUT/program.log"
	[ -s "$OUT/coredump.txt" ] && echo "core dump decoded in $OUT/coredump.txt"
	exit 1
fi

if [ "$APPNAME" = backend_draw2d ]; then
	echo "host check of the console capture (2D scene):"
	python3 -I "$REPO/tools/check_backend_draw2d.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_targets ]; then
	echo "host check of the console capture (targets, viewport, queue, depth):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/device_log.txt" "$OUT/princesslog.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_targets.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_draw3d ]; then
	echo "host check of the console captures (3D scene, one per phase):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/device_log.txt" "$OUT/princesslog.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_draw3d.py" "$OUT/program.log" "$OUT" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: 3D screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_quadpool ]; then
	echo "host check of the console capture (quad pool scene):"
	python3 -I "$REPO/tools/check_backend_quadpool.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_boot ]; then
	echo "host check of the console captures (clear colours):"
	python3 -I "$REPO/tools/check_backend_boot.py" "$OUT/screenshot_phase1.png" green "$OUT/screenshot.png" yellow | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot colour check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_gameshader ]; then
	echo "host check of the console captures (translated game shaders, one per phase):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/device_log.txt" "$OUT/princesslog.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_gameshader.py" "$OUT/program.log" "$OUT" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: game shader screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_engine ]; then
	echo "host check of the console capture (engine bitmap, handle resolver, default material/bitmap, font):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/device_log.txt" "$OUT/princesslog.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_engine.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: engine path screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = fuel_boot ]; then
	echo "host check of the console capture (Zouna boot spine dashboard):"
	python3 -I "$REPO/tools/check_fuel_boot.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: fuel_boot screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = fuel_ingame ]; then
	echo "host check of the console captures (Menu -> In-Game 3D world, terrain, road, vehicle, HUD):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/device_log.txt" "$OUT/princesslog.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_fuel_ingame.py" "$OUT/program.log" "$OUT" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: fuel_ingame screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_dpc ]; then
	echo "host check of the console capture (retail DPC archives, handle resolver, bitmaps, fonts):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/device_log.txt" "$OUT/princesslog.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_dpc.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: retail DPC screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_dpc3d ]; then
	echo "host check of the console capture (retail DPC 3D meshes, materials, bitmaps):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/device_log.txt" "$OUT/princesslog.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_dpc3d.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: retail DPC 3D screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_uniprobe ]; then
	echo "host check of the console capture (vertex uniform operator forms):"
	python3 -I "$REPO/tools/check_backend_uniprobe.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: uniform probe check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_texture ]; then
	echo "host check of the console capture (texture probes):"
	python3 -I "$REPO/tools/check_backend_texture.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: texture probe check FAILED"; exit 1; }
elif [ -f "$OUT/screenshot.png" ]; then
	echo "host check of the console capture (step-5 pixels):"
	python3 -I "$REPO/tools/check_screenshot.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot pixel check FAILED"; exit 1; }
fi
echo "RESULT: no FAIL line ($(wc -l <"$OUT/program.log") program lines)"
exit 0
