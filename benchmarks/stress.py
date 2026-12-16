"""Constrained long-run, cancel and reload checks on the public Phase 4 fixtures."""
import argparse
import ctypes
import ctypes.wintypes as wt
import datetime as dt
import json
from pathlib import Path
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from benchmarks import run, runtime  # noqa: E402


class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD),
                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]


def process_mib(pid):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    psapi = ctypes.WinDLL("psapi", use_last_error=True)
    kernel32.OpenProcess.restype = wt.HANDLE
    handle = kernel32.OpenProcess(0x1000 | 0x0010, False, pid)
    if not handle:
        return {}
    try:
        counters = PROCESS_MEMORY_COUNTERS()
        counters.cb = ctypes.sizeof(counters)
        if not psapi.GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb):
            return {}
        return {"working_set_mib": round(counters.WorkingSetSize / 1048576, 1),
                "private_mib": round(counters.PagefileUsage / 1048576, 1)}
    finally:
        kernel32.CloseHandle(handle)


def process_cpu_seconds(pid):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.restype = wt.HANDLE
    handle = kernel32.OpenProcess(0x1000, False, pid)
    if not handle:
        return None
    try:
        creation, exit_, kernel, user = (wt.FILETIME() for _ in range(4))
        if not kernel32.GetProcessTimes(handle, ctypes.byref(creation), ctypes.byref(exit_),
                                        ctypes.byref(kernel), ctypes.byref(user)):
            return None
        ticks = (kernel.dwHighDateTime << 32 | kernel.dwLowDateTime) + \
                (user.dwHighDateTime << 32 | user.dwLowDateTime)
        return round(ticks / 1e7, 3)
    finally:
        kernel32.CloseHandle(handle)


def gpu_utilization():
    out = subprocess.check_output(["nvidia-smi", "--query-gpu=utilization.gpu", "--format=csv,noheader,nounits"],
                                  creationflags=subprocess.CREATE_NO_WINDOW, timeout=10)
    return int(out.splitlines()[0])


def server_pid(port):
    # Find the llama-server child bound to the random loopback port by command line.
    out = subprocess.check_output(
        ["powershell", "-NoProfile", "-Command",
         "Get-CimInstance Win32_Process -Filter \"Name='llama-server.exe'\" | "
         "Where-Object { $_.CommandLine -match '--port\\s+" + str(port) + "' } | "
         "Select-Object -ExpandProperty ProcessId"],
        creationflags=subprocess.CREATE_NO_WINDOW, text=True, timeout=20)
    pids = [int(x) for x in out.split() if x.strip().isdigit()]
    return pids[0] if pids else None


def sess_measure(model, label, queries, repeat_cancel, idle_s):
    bench_run = run
    report = {"label": label, "queries": [], "cancel": [], "runs": []}
    baseline = []
    for _ in range(6):
        baseline.append(gpu_utilization())
        time.sleep(1)
    report["gpu_util_baseline"] = baseline
    with runtime.launch(model) as (port, token, info):
        report["runtime"] = info
        pid = server_pid(port)
        report["process"] = {"pid": pid, "after_load": process_mib(pid) if pid else {}}
        cases = bench_run.CASES
        started = time.perf_counter()
        for i in range(queries):
            case = cases[i % len(cases)]
            row = bench_run.run(case, "reader-local", "llama", port, 0.2, token=token)
            row["elapsed_s"] = round(time.perf_counter() - started, 2)
            report["queries"].append(row)
            if (i + 1) % 50 == 0:
                print(label, "query", i + 1, "gpu", runtime.gpu_mib(), flush=True)
        report["process"]["after_queries"] = process_mib(pid) if pid else {}
        for j in range(repeat_cancel):
            case = cases[(j * 7) % len(cases)]
            row = bench_run.run(case, "reader-local", "llama", port, 0.2, token=token, cancel=True)
            report["cancel"].append({k: row.get(k) for k in
                                     ("id", "status", "client_cancel_ms", "total_ms", "output_tokens")})
        recovery = bench_run.run(cases[0], "reader-local", "llama", port, 0.2, token=token)
        report["after_cancel"] = {k: recovery.get(k) for k in ("id", "status", "total_ms", "answer")}
        report["process"]["after_cancel"] = process_mib(pid) if pid else {}
        util = []
        cpu_before = process_cpu_seconds(pid) if pid else None
        idle_start = time.perf_counter()
        while time.perf_counter() - idle_start < idle_s:
            util.append(gpu_utilization())
            time.sleep(1)
        cpu_after = process_cpu_seconds(pid) if pid else None
        report["idle"] = {"seconds": round(time.perf_counter() - idle_start, 2),
                          "gpu_util_samples": util,
                          "process_cpu_seconds_delta": round(cpu_after - cpu_before, 3)
                          if (cpu_before is not None and cpu_after is not None) else None,
                          "gpu_mib_before": runtime.gpu_mib(),
                          "process": process_mib(pid) if pid else {},
                          "queries_sent": 0}
        report["process"]["end"] = process_mib(pid) if pid else {}
        report["gpu_after_server"] = info.get("resident_mib")
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--managed", choices=["4b", "9b"], default="4b")
    p.add_argument("--queries", type=int, default=150)
    p.add_argument("--cancel", type=int, default=8)
    p.add_argument("--idle", type=int, default=20)
    p.add_argument("--reload-cycles", type=int, default=3)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    model = runtime.FOUR if a.managed == "4b" else runtime.NINE
    run.CASES = run.load_cases(ROOT / "benchmarks/cases_phase4.json")
    report = {"date": dt.datetime.now().astimezone().isoformat(timespec="seconds"),
              "model": model.name, "prompt": run.revision(), "sessions": [], "reloads": []}
    report["sessions"].append(sess_measure(model, "sustained", a.queries, a.cancel, a.idle))
    for cycle in range(1, a.reload_cycles + 1):
        t = time.perf_counter()
        with runtime.launch(model) as (port, token, info):
            case = run.CASES[0]
            row = run.run(case, "reader-local", "llama", port, 0.2, token=token)
        report["reloads"].append({"cycle": cycle, "load_ms": info.get("load_ms"),
                                  "resident_mib": info.get("resident_mib"),
                                  "after_mib": info.get("after_mib"),
                                  "first_query_status": row.get("status"),
                                  "first_query_ms": row.get("total_ms"),
                                  "wall_ms": round((time.perf_counter() - t) * 1000, 1)})
        print("reload", cycle, report["reloads"][-1], flush=True)
    a.output.parent.mkdir(parents=True, exist_ok=True)
    a.output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    statuses = {}
    for row in report["sessions"][0]["queries"]:
        statuses[row["status"]] = statuses.get(row["status"], 0) + 1
    times = [r["total_ms"] for r in report["sessions"][0]["queries"] if r["status"] == "ok"]
    print("statuses", statuses, "median_ms", round(statistics.median(times), 2),
          "max_ms", max(times), "cancels", [c["status"] for c in report["sessions"][0]["cancel"]])


if __name__ == "__main__":
    main()
