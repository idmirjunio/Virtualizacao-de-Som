"""Disposable PipeWire + WirePlumber + Pulse session. No hardware monitor."""
import array
import math
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time

SINK = "kvirt.sink.676813b1-bb4f-4697-a9d2-09b23dd93ad0"
MIC = "kvirt.source.b11b1873-a666-41a7-9adc-f89971aa2ece"
client = sys.argv[1]
source = Path(__file__).resolve().parents[1]
processes = []


def skip(why):
    print(why)
    sys.exit(77)


def start(*args, **kwargs):
    proc = subprocess.Popen(args, env=env, **kwargs)
    processes.append(proc)
    return proc


def run(*args, **kwargs):
    return subprocess.run(args, env=env, timeout=7, check=True, stdout=subprocess.PIPE, **kwargs).stdout


def stop():
    for proc in reversed(processes):
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
    processes.clear()


def wait_for(path, proc):
    for _ in range(100):
        if proc.poll() is not None:
            raise RuntimeError(f"{proc.args} encerrou antes de criar {path}")
        if path.exists():
            return
        time.sleep(0.03)
    raise TimeoutError(path)


def session():
    wait_for(root / "pipewire-0", start("pipewire"))
    wp = start("wireplumber", "-p", "main-systemwide")
    wait_for(root / "pulse/native", start("pipewire-pulse"))
    for _ in range(80):
        if wp.poll() is not None:
            raise RuntimeError("WirePlumber encerrou")
        if b"kvirt.policy" in run("pw-cli", "ls", "Metadata"):
            return
        time.sleep(0.05)
    raise TimeoutError("Política não carregada")


def signal():
    # The test signal has only a left channel. No physical audio paths.
    args = ["pw-cat", "--raw", "--rate=48000", "--format=s16", "--channels=2"]
    for _ in range(50):
        outs = run("pw-link", "-o").decode().splitlines()
        ins = run("pw-link", "-i").decode().splitlines()
        pairs = [(next((p.strip() for p in outs if p.strip().startswith(SINK+":") and p.endswith(ch)), ""),
                  next((p.strip() for p in ins if p.strip().startswith(MIC+":") and p.endswith(ch)), ""))
                 for ch in ("FL", "FR")]
        if all(a and b for a, b in pairs):
            break
        time.sleep(0.05)
    else:
        raise RuntimeError(f"Portas ausentes: {outs}, {ins}")
    recording = root / "signal.raw"
    with recording.open("wb") as file:
        recorded = start(*args, "--record", "--target", MIC, "-", stdout=file)
    time.sleep(0.45)
    for output, input_port in pairs:
        run("pw-link", output, input_port)
    data = array.array("h")
    for i in range(24000):
        data.extend((int(8000 * math.sin(2 * math.pi * 500 * i / 48000)), 0))
    run(*args, "--playback", "--target", SINK, "-", input=data.tobytes())
    time.sleep(0.15)
    recorded.terminate()
    recorded.wait(timeout=3)
    audio = array.array("h", recording.read_bytes())
    assert len(audio) > 22000 and max(map(abs, audio[0:9600])) < 100, "Sem silêncio inicial"
    assert max(map(abs, audio[::2])) > 500 and max(map(abs, audio[1::2])) < 100, "Sinal ou canais incorretos"


for tool in ["pipewire", "wireplumber", "pipewire-pulse", "pw-cat", "pw-link", "pw-cli", "pactl"]:
    if not shutil.which(tool):
        skip("Ferramenta ausente: " + tool)
with tempfile.TemporaryDirectory(prefix="kvirt-") as folder:
    root = Path(folder)
    try:
        with socket.socket(socket.AF_UNIX) as probe:
            probe.bind(str(root / "socket-test"))
    except PermissionError:
        skip("O ambiente não permite sockets Unix")
    env = {"PATH": os.environ["PATH"], "HOME": folder, "XDG_RUNTIME_DIR": folder,
           "XDG_CONFIG_HOME": folder, "XDG_STATE_HOME": folder, "XDG_DATA_HOME": folder,
           "PIPEWIRE_RUNTIME_DIR": folder, "PULSE_SERVER": "unix:" + folder + "/pulse/native"}
    (root / "kvirt-test-session").touch()
    wpdir = root / "wireplumber"
    (wpdir / "scripts").mkdir(parents=True)
    fragments = wpdir / "wireplumber.conf.d"
    fragments.mkdir()
    shutil.copy(source / "wireplumber/kvirt.lua", wpdir / "scripts")
    shutil.copy(source / "wireplumber/80-kvirt.conf", fragments)
    (fragments / "99-test.conf").write_text("""
wireplumber.profiles = {
  main-systemwide = {
    hardware.audio = disabled
    hardware.bluetooth = disabled
    hardware.video-capture = disabled
  }
}
""")
    try:
        session()
        run(client, "create")
        run(client, "inspect")
        run(client, "create")
        time.sleep(0.35)
        assert SINK.encode() in run("pactl", "list", "short", "sinks")
        assert MIC.encode() in run("pactl", "list", "short", "sources")
        signal()
        stop()
        session()
        run(client, "inspect")
        run(client, "remove")
        run(client, "inspect")
    finally:
        stop()
