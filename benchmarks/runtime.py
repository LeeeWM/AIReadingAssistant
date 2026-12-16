"""Scope one local llama-server process to a public-fixture evaluation."""
import contextlib
import http.client
import os
from pathlib import Path
import re
import secrets
import socket
import subprocess
import threading
import time

BACKENDS = Path.home()/".lmstudio/extensions/backends"
ENGINE = BACKENDS/"llama.cpp-win-x86_64-nvidia-cuda12-avx2-2.86.1/llama-server.exe"
VENDOR = BACKENDS/"vendor/win-llama-cuda12-vendor-v2"
MODELS = Path("D:/LocalAI/LM-Studio-Models/unsloth")
FOUR = MODELS/"Qwen3.5-4B-GGUF/Qwen3.5-4B-Q5_K_M.gguf"
NINE = MODELS/"Qwen3.5-9B-GGUF/Qwen3.5-9B-Q4_K_M.gguf"
HOST = "127.0.0.1"


def gpu_mib():
    out = subprocess.check_output(["nvidia-smi", "--query-gpu=memory.used", "--format=csv,noheader,nounits"],
                                  creationflags=subprocess.CREATE_NO_WINDOW, timeout=10)
    return int(out.splitlines()[0])


def args(model, port, log_disable=True):
    return [str(ENGINE), "-m", str(model), "--alias", "reader-local", "--host", HOST, "--port", str(port),
            "--offline", "--no-webui", "--no-slots", "--no-mmproj", "--no-context-shift",
            "--cors-origins", "localhost", "--cache-ram", "0", "--reasoning", "off",
            "--device", "CUDA0", "--gpu-layers", "all", "--flash-attn", "on", "-c", "2048",
            "--parallel", "1", "--log-disable" if log_disable else "--verbose"]


def free_port():
    with socket.socket() as s:
        s.bind((HOST, 0))
        return s.getsockname()[1]


def capture_startup(pipe, evidence):
    # Optional diagnostic run reads only numeric runtime information, never saves stdout.
    patterns = {"offload": r"offloaded (\d+/\d+) layers",
                "cuda_weights_mib": r"CUDA0\s+model buffer size\s*=\s*([\d.]+)",
                "cuda_kv_mib": r"CUDA0\s+KV buffer size\s*=\s*([\d.]+)",
                "cuda_compute_mib": r"CUDA0\s+compute buffer size\s*=\s*([\d.]+)",
                "cpu_weights_mib": r"CPU(?:_Mapped)?\s+model buffer size\s*=\s*([\d.]+)",
                "kv_type": r"K \((\w+)\)", "flash": r"flash_attn\s*=\s*(\w+)"}
    for line in pipe:
        line = line.decode(errors="replace")
        for label, pattern in patterns.items():
            m = re.search(pattern, line)
            if m:
                evidence[label] = m[1]


def get(port, path, token=None):
    conn = http.client.HTTPConnection(HOST, port, timeout=1)
    try:
        headers = {"Authorization": "Bearer "+token} if token else {}
        conn.request("GET", path, headers=headers)
        with conn.getresponse() as r:
            return r.status
    finally:
        conn.close()


@contextlib.contextmanager
def launch(model=FOUR, diagnostic=False):
    if not ENGINE.is_file() or not VENDOR.is_dir() or not model.is_file():
        raise FileNotFoundError("Missing tested model or CUDA runtime")
    info = {"before_mib": gpu_mib(), "diagnostic": diagnostic, "file": model.name}
    token, port = secrets.token_hex(32), free_port()
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(("LLAMA_", "GGML_"))}
    env["PATH"] = str(VENDOR)+os.pathsep+env["PATH"]
    env["LLAMA_API_KEY"] = token
    start = time.perf_counter()
    child = subprocess.Popen(args(model, port, not diagnostic), env=env,
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             cwd=ENGINE.parent, creationflags=subprocess.CREATE_NO_WINDOW)
    worker = threading.Thread(target=capture_startup, args=(child.stdout, info), daemon=True)
    worker.start()
    stop = threading.Event()
    def sample():
        while not stop.wait(0.25):
            info["peak_mib"] = max(info.get("peak_mib", 0), gpu_mib())
    poller = threading.Thread(target=sample, daemon=True)
    try:
        while time.perf_counter()-start < 60:
            if child.poll() is not None:
                raise RuntimeError(f"Server exited at load ({child.returncode})")
            try:
                if get(port, "/health", token) == 200:
                    break
            except OSError:
                pass
            time.sleep(0.06)
        else:
            raise TimeoutError("Model load timed out")
        info["load_ms"] = round((time.perf_counter()-start)*1000, 2)
        if get(port, "/v1/models") != 401 or get(port, "/v1/models", token) != 200:
            raise RuntimeError("Unexpected authentication behavior")
        info["resident_mib"] = gpu_mib()
        poller.start()
        yield port, token, info
    finally:
        stop.set()
        if poller.is_alive():
            poller.join()
        if child.poll() is None:
            child.terminate()
        child.wait(timeout=15)
        worker.join(timeout=5)
        child.stdout.close()
        time.sleep(0.75)
        info["after_mib"] = gpu_mib()


if __name__ == "__main__":
    with launch(diagnostic=True) as (_, _, measurements):
        pass
    print(measurements)
