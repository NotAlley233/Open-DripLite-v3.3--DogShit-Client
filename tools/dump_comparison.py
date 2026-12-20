"""Run approved-image replay and differential checks from a versioned entry.

Only the two approved captures under 1.8.9/ and 1.21.4/ are passed to the
checks. Each case records its exact command, comparison inputs (images,
native binaries, client DLL), return code and skip reason. The historical
110-case list under tests/coverage/ is compared on every run so additions and
losses are explicit.
"""

import argparse
import ast
from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time


ROOT = Path(__file__).resolve().parents[1]
BASELINE = ROOT / "tests" / "coverage" / "dump-comparison-110.txt"
IMAGE_NAMES = ("1.8.9", "1.21.4")
# Preserve the historical baseline and flag accidental removal of the new binding checks.
REQUIRED_BINDING_CASES = {"virtual_table_sample", "outlines_binding_sample"}

# Tests whose trace executable is named differently from "<base>_trace".
OVERRIDES = {
    "aim_assist_turn": "tracked_association_trace",
    "fake_lag_write": "native_write_trace",
    "native_read_wrapper": "native_read_dispatch_trace",
    "anti_bot_radar_id_sources": "hud_player_exclusions_trace",
    "trajectories_steps": "hud_trajectory_trace",
    "hud_glyph_gpu": "hud_glyph_gpu_wgl",
}


def approved_images(root):
    images = [root / name / "driplite-candidate.memory.bin" for name in IMAGE_NAMES]
    missing = [str(path) for path in images if not path.is_file()]
    if missing:
        raise SystemExit("approved image missing: " + ", ".join(missing))
    return images


def target_map(root):
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    targets = {}
    for match in re.finditer(r"add_executable\((\w+)\s+([^)]*)\)", cmake, re.S):
        for source in re.findall(r"tests/[\w/]+\.cpp", match.group(2)):
            targets[Path(source).stem] = match.group(1)
    return targets


def imported_by(root, stem):
    """Return the test scripts that import an entry-point-less helper."""
    used_by = []
    pattern = re.compile(rf"\b(?:import|from)\s+[\w.]*\b{re.escape(stem)}\b")
    for path in sorted((root / "tests").rglob("*.py")):
        if path.stem == stem:
            continue
        if pattern.search(path.read_text(encoding="utf-8-sig", errors="replace")):
            used_by.append(path.relative_to(root).as_posix())
    return used_by


def discover(root, build, images, verify=True):
    targets = target_map(root)
    jobs, exclusions = [], []
    for path in sorted((root / "tests").rglob("*.py")):
        if not any(part in path.stem for part in ("_sample", "_differential", "_replay")):
            continue
        script = path.relative_to(root).as_posix()
        if path.stem == "reflective_entry_sample":
            exclusions.append({
                "script": script,
                "reason": "requires a third archive input outside the two approved images",
            })
            continue
        tree = ast.parse(path.read_text(encoding="utf-8-sig"))
        arguments = []
        for node in ast.walk(tree):
            if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) and \
                    node.func.attr == "add_argument":
                arguments.append(node.args[0].value)
        if not arguments:
            exclusions.append({
                "script": script,
                "reason": "imported helper without a command-line entry point",
                "used_by": imported_by(root, path.stem),
            })
            continue
        base = re.sub(r"_(sample|differential|replay)$", "", path.stem)
        target = OVERRIDES.get(base, targets.get(base + "_trace"))
        command = [sys.executable, "-B", str(path)]
        native_inputs = []
        dll = None

        def executable(name):
            if not name:
                raise RuntimeError(f"No native target for {path.name}")
            value = build / (name + ".exe")
            if verify and not value.exists():
                raise RuntimeError(f"Native target unavailable: {value}")
            native_inputs.append(value)
            return str(value)

        for name in arguments:
            if name.startswith("-"):
                if name in ("--native", "--trace"):
                    command += [name, executable(target)]
                elif name == "--notice-trace":
                    command += [name, executable("hud_notice_queue_trace")]
                elif name == "--rows-trace":
                    command += [name, executable("hud_notice_rows_trace")]
                elif name == "--keys-trace":
                    command += [name, executable("hud_module_list_rows_trace")]
                elif name == "--layout-exe":
                    layout = "bed_label_layout_trace" if base == "bed_plates" else "dropped_item_labels_trace"
                    command += [name, executable(layout)]
                elif name == "--gpu-trace":
                    gpu = "player_tag_background_wgl" if base == "name_tags_background" else "player_skeleton_gpu_trace"
                    command += [name, executable(gpu)]
                elif name == "--wgl":
                    command += [name, executable("world_glyph_gpu_wgl")]
                elif name == "--fragment-wgl":
                    command += [name, executable("world_glyph_fragment_wgl")]
                elif name == "--block-bloom-wgl":
                    command += [name, executable("gl_blur_work_wgl")]
                elif name == "--installer":
                    command += [name]
                continue
            if name in ("images", "image", "captures"):
                command += [str(image) for image in images]
            elif name == "legacy":
                command.append(str(images[0]))
            elif name == "modern":
                command.append(str(images[1]))
            elif name in ("trace", "native", "executable"):
                command.append(executable(target))
            elif name == "dll":
                dll = build / "libdrip_lite.dll"
                if verify and not dll.exists():
                    raise RuntimeError(f"Client DLL unavailable: {dll}")
                command.append(str(dll))
            elif name == "paths":
                command += [executable(target), *map(str, images)]
            else:
                raise RuntimeError(f"Unexpected positional argument {name} in {path.name}")

        if dll:
            kind = "client DLL and native differential" if native_inputs else "client DLL differential"
        else:
            kind = "native differential" if native_inputs else "original image replay"
        job = {
            "name": path.stem,
            "script": script,
            "kind": kind,
            "command": command,
            "comparison": {
                "images": [str(image) for image in images],
                "native": [str(value) for value in native_inputs],
                "client_dll": str(dll) if dll else None,
            },
        }
        jobs.append(job)
        if base == "world_glyph_sort":
            jobs.append({
                **job,
                "name": path.stem + "_screen",
                "command": [*command, "--screen"],
                "comparison": {**job["comparison"], "variant": "screen"},
            })
    return jobs, exclusions


def coverage(names):
    baseline = [line.strip() for line in BASELINE.read_text(encoding="utf-8").splitlines() if line.strip()]
    known = set(baseline)
    discovered = set(names)
    return baseline, sorted(discovered - known), sorted((known | REQUIRED_BINDING_CASES) - discovered)


def skip_reason(content):
    for line in reversed(content.splitlines()):
        text = line.strip()
        if text and re.search(r"skip|unavailable|foreground|focus", text, re.I):
            return text
    for line in reversed(content.splitlines()):
        if line.strip():
            return line.strip()
    return ""


def run_case(job, root, results, timeout):
    started = time.monotonic()
    log_path = results / (job["name"] + ".log")
    environment = dict(os.environ, OPENDRIP_AUTOSTART="0", PYTHONIOENCODING="utf-8")
    # The replay scripts rely on assertions for comparisons and some fixture calls.
    environment.pop("PYTHONOPTIMIZE", None)
    content = ""
    code = None
    try:
        completed = subprocess.run(
            job["command"], cwd=root, env=environment, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=timeout, check=False)
        content = completed.stdout.decode("utf-8", errors="replace")
        code = completed.returncode
        status = "passed" if code == 0 else "skipped" if code == 77 else "failed"
    except subprocess.TimeoutExpired as error:
        content = (error.stdout or b"").decode("utf-8", errors="replace")
        content += f"\nTIMEOUT after {timeout:g} seconds\n"
        status = "timeout"
    log_path.write_text(content, encoding="utf-8")
    record = {
        **job,
        "status": status,
        "returncode": code,
        "seconds": round(time.monotonic() - started, 2),
        "log": log_path.relative_to(results).as_posix(),
    }
    if status in ("skipped", "timeout"):
        record["skip_reason"] = skip_reason(content) or status
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, help="build directory with native targets and libdrip_lite.dll")
    parser.add_argument("--results", type=Path, help="directory for plan.json, results.json and per-case logs")
    parser.add_argument("--jobs", type=int, default=3, help="parallel cases (default 3)")
    parser.add_argument("--timeout", type=float, default=300, help="per-case timeout in seconds (default 300)")
    parser.add_argument("--only", action="append", default=[], metavar="NAME", help="run only the named case")
    parser.add_argument("--list", action="store_true", help="list cases and exclusions without running")
    parser.add_argument("--plan-only", action="store_true", help="write plan.json and coverage without running")
    parser.add_argument("--allow-missing", action="store_true", help="do not fail when a baseline case is missing")
    args = parser.parse_args()

    if not __debug__:
        parser.error("Replay checks need Python assertions enabled. Remove -O/-OO and unset PYTHONOPTIMIZE.")

    root = ROOT
    images = approved_images(root)
    build = args.build.resolve() if args.build else None
    if not args.list and build is None:
        parser.error("--build is required unless --list is used")
    if build is not None and not build.is_dir():
        parser.error(f"build directory does not exist: {build}")

    try:
        jobs, exclusions = discover(root, build or Path("."), images, verify=not args.list)
    except RuntimeError as error:
        parser.error(str(error))
    discovered = len(jobs)
    baseline, added, missing = coverage(job["name"] for job in jobs)
    only = set(args.only)
    if only:
        unknown = only - {job["name"] for job in jobs}
        if unknown:
            parser.error("unknown case: " + ", ".join(sorted(unknown)))
        jobs = [job for job in jobs if job["name"] in only]

    print(f"Approved images: {images[0]}, {images[1]}")
    if baseline is not None:
        print(f"Coverage: baseline {len(baseline)}, discovered {discovered}, added {len(added)}, missing {len(missing)}")
        for name in added:
            print(f"  added: {name}")
        for name in missing:
            print(f"  missing: {name}")
    print(f"Cases: {len(jobs)}; excluded: {len(exclusions)}")
    kinds = Counter(job["kind"] for job in jobs)
    for kind, count in sorted(kinds.items()):
        print(f"  {kind}: {count}")
    for exclusion in exclusions:
        print(f"  excluded {exclusion['script']}: {exclusion['reason']}")

    if args.list:
        for job in jobs:
            print(f"  {job['name']} ({job['kind']})")
        return 1 if missing and not args.allow_missing else 0

    results = args.results.resolve() if args.results else None
    if results is None:
        parser.error("--results is required unless --list is used")
    results.mkdir(parents=True, exist_ok=True)
    plan = {
        "root": str(root),
        "build": str(build),
        "results": str(results),
        "images": [str(image) for image in images],
        "coverage": {
            "baseline": len(baseline) if baseline is not None else None,
            "discovered": discovered,
            "selected": len(jobs),
            "selected_by_kind": dict(kinds),
            "added": added,
            "missing": missing,
        },
        "jobs": jobs,
        "excluded": exclusions,
    }
    (results / "plan.json").write_text(json.dumps(plan, ensure_ascii=False, indent=2), encoding="utf-8")
    if args.plan_only:
        print(f"Wrote {results / 'plan.json'}")
        return 1 if missing and not args.allow_missing else 0

    print(f"Running {len(jobs)} cases with {args.jobs} workers -> {results}", flush=True)
    records = []
    started = time.monotonic()
    with (results / "progress.jsonl").open("w", encoding="utf-8") as progress, \
            ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = [pool.submit(run_case, job, root, results, args.timeout) for job in jobs]
        for future in as_completed(futures):
            record = future.result()
            records.append(record)
            progress.write(json.dumps(record, ensure_ascii=False) + "\n")
            progress.flush()
            detail = record.get("skip_reason")
            suffix = f" ({detail})" if detail else ""
            print(f"{len(records)}/{len(jobs)} {record['status']}: {record['name']} "
                  f"({record['seconds']}s){suffix}", flush=True)
    records.sort(key=lambda row: row["name"])
    summary = {
        "root": str(root),
        "build": str(build),
        "results": str(results),
        "images": [str(image) for image in images],
        "coverage": plan["coverage"],
        "excluded": exclusions,
        "results": records,
        "seconds": round(time.monotonic() - started, 2),
    }
    (results / "results.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
    for status in ("passed", "failed", "skipped", "timeout"):
        print(status, sum(row["status"] == status for row in records), flush=True)
    failed = any(row["status"] in ("failed", "timeout") for row in records)
    return 1 if failed or (missing and not args.allow_missing) else 0


if __name__ == "__main__":
    raise SystemExit(main())
