"""Decompile every Lua 5.1 bytecode file from decrypt_data.py into readable Lua.

Usage: python -I decompile_all.py <java.exe> <unluac.jar> <bytecode dir> <output dir>
Runs several unluac processes in parallel. Output is the user's own game data:
keep it local, never commit or ship it.
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    java, jar, src, dst = sys.argv[1:]
    jobs = []
    for root, _, files in os.walk(src):
        for name in files:
            if name.lower().endswith(".lua"):
                path = os.path.join(root, name)
                jobs.append((path, os.path.join(dst, os.path.relpath(path, src))))

    def run(job):
        path, target = job
        r = subprocess.run([java, "-jar", jar, path], capture_output=True)
        if r.returncode or not r.stdout:
            return path, r.stderr.decode(errors="replace").strip().splitlines()[-1:] or ["no output"]
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target, "wb") as f:
            f.write(r.stdout)
        return path, None

    failed = []
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        for i, (path, err) in enumerate(pool.map(run, jobs), 1):
            if err:
                failed.append((os.path.relpath(path, src), err[0]))
            if i % 100 == 0:
                print(f"{i}/{len(jobs)}", flush=True)
    print(f"decompiled {len(jobs) - len(failed)}/{len(jobs)} files, {len(failed)} failed")
    for rel, err in failed[:20]:
        print(f"  FAIL {rel}: {err}")


if __name__ == "__main__":
    main()
