#!/usr/bin/env python3
"""Validate one schedbench boot per UART log and export metrics and evidence."""

import argparse
import csv
import re
import sys
from collections import defaultdict
from pathlib import Path
from statistics import mean

POLICIES = {"RR_scheduler": "rr", "FIFO_scheduler": "fifo", "SJF_scheduler": "sjf"}
CASES = {
    "mixed": ("medium", "short", "long"),
    "long_first": ("long", "short1", "short2"),
    "staggered": ("long", "short1", "short2"),
}
ROSTER = [(case, job) for case, jobs in CASES.items() for job in jobs]
TICK_MS = 10
DEFAULT_ESTIMATE = 5
SCHEMA = {
    "SB_BEGIN": "version parent",
    "SB_JOB": "case job pid iters segment_iters segments plan_ms release_ms start_ms status",
    "SB_FAIL": "case job op code",
    "SB_END": "ok jobs expected",
    "SB_TRACE_BEGIN": "policy events overflow error parent",
    "SB_TRACE_END": "policy events overflow error parent",
    "SB_EVT": "seq kind tick pid",
}
METRICS = ("response_ticks", "turnaround_ticks", "ready_wait_ticks")


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def number(fields, key, minimum=0):
    token = fields[key]
    require(re.fullmatch(r"-?[0-9]+", token), f"invalid {key}={token!r}")
    value = int(token)
    require(value >= minimum, f"invalid {key}={token} (minimum {minimum})")
    return value


def records(path):
    with path.open(encoding="utf-8-sig", errors="replace") as source:
        for line_no, line in enumerate(source, 1):
            line = line.strip()
            if not line.startswith("SB_"):
                continue
            try:
                tag, *tokens = line.split()
                require(tag in SCHEMA, f"unknown record type {tag!r}")
                fields = {}
                for token in tokens:
                    key, sep, value = token.partition("=")
                    require(sep and value and key not in fields, f"invalid field {token!r}")
                    fields[key] = value
                keys = set(SCHEMA[tag].split())
                if tag == "SB_EVT" and "estimate" in fields:
                    keys.add("estimate")
                require(fields.keys() == keys, f"{tag} missing {sorted(keys - fields.keys())}, "
                        f"unexpected {sorted(fields.keys() - keys)}")
            except ValueError as exc:
                raise ValueError(f"line {line_no}: {exc}") from exc
            yield line_no, tag, fields


def checksum(iterations):
    """Apply the workload's affine recurrence in O(log iterations)."""
    mask = 0xffffffff
    value, mul, add = 1, 1664525, 1013904223
    while iterations:
        if iterations & 1:
            value = (mul * value + add) & mask
        mul, add = mul * mul & mask, (mul + 1) * add & mask
        iterations >>= 1
    return value & 0x3fffffff


def read_log(path):
    phase = "start"
    parent = 0
    jobs, events = {}, []
    header = None
    for line, tag, fields in records(path):
        try:
            if tag == "SB_FAIL":
                raise ValueError(f"workload failed: {fields}")
            if phase == "start" and tag == "SB_BEGIN":
                require(number(fields, "version") == 1, "unsupported workload version")
                parent = number(fields, "parent", 1)
                phase = "jobs"
            elif phase == "jobs" and tag == "SB_JOB":
                label = (fields["case"], fields["job"])
                require(len(jobs) < len(ROSTER) and label == ROSTER[len(jobs)],
                        f"unexpected, duplicate or out-of-order task {label}")
                pid = number(fields, "pid", 1)
                require(pid != parent and pid not in jobs, f"duplicate/controller PID {pid}")
                job = dict(zip(("case", "job"), label))
                for key in ("iters", "segment_iters", "segments", "plan_ms", "release_ms", "start_ms"):
                    job[key] = number(fields, key, int(key in ("iters", "segment_iters", "segments")))
                require(job["iters"] == job["segment_iters"] * job["segments"], "iteration count mismatch")
                require(job["plan_ms"] <= job["release_ms"] < (1 << 32)
                        and job["start_ms"] < (1 << 32), "invalid release clock values")
                job["status"] = number(fields, "status", -(1 << 31))
                require(job["status"] == checksum(job["iters"]), f"{label} PID {pid} checksum mismatch: "
                        f"got {job['status']}, expected {checksum(job['iters'])}")
                jobs[pid] = job
            elif phase == "jobs" and tag == "SB_END":
                require(number(fields, "ok") == 1, "workload marked failed")
                require(number(fields, "jobs") == number(fields, "expected") == len(jobs) == len(ROSTER),
                        "incomplete workload task set")
                phase = "trace_start"
            elif phase == "trace_start" and tag == "SB_TRACE_BEGIN":
                require(fields["policy"] in POLICIES, f"unknown policy {fields['policy']!r}")
                require(number(fields, "overflow") == 0, "kernel event buffer overflow")
                require(fields["error"] == "none", f"kernel trace error: {fields['error']}")
                require(number(fields, "parent", 1) == parent, "kernel and user parent PIDs differ")
                count = number(fields, "events", 1)
                header = fields
                phase = "events"
            elif phase == "events" and tag == "SB_EVT":
                seq = number(fields, "seq", 1)
                require(seq == len(events) + 1 and seq <= count, f"duplicate or out-of-order sequence {seq}")
                kind, tick, pid = fields["kind"], number(fields, "tick"), number(fields, "pid", 1)
                require(kind in ("READY", "RUN", "DONE"), f"unknown event kind {kind!r}")
                require(not events or tick >= events[-1][2], f"tick moved backwards at seq {seq}")
                require(pid in jobs, f"unmapped PID {pid} at seq {seq}")
                needs_estimate = header["policy"] == "SJF_scheduler" and kind == "RUN"
                require(needs_estimate == ("estimate" in fields), f"invalid estimate field at seq {seq}")
                estimate = number(fields, "estimate", 1) if needs_estimate else None
                events.append((seq, kind, tick, pid, estimate))
            elif phase == "events" and tag == "SB_TRACE_END":
                require(fields == header and len(events) == count, "trace footer or event count mismatch")
                phase = "finished"
            else:
                raise ValueError(f"unexpected {tag} in phase {phase}")
        except ValueError as exc:
            raise ValueError(f"line {line}: {exc}") from exc
    require(phase == "finished", f"missing completion or trace marker (stopped in {phase})")
    return POLICIES[header["policy"]], parent, jobs, events


def measure(run, policy, parent, jobs, events):
    states = {pid: {"wait": 0, "runs": 0} for pid in jobs}
    # Dict insertion order is READY order, including when READYs share a tick.
    ready = {}
    ranks, coverage, evidence = defaultdict(int), defaultdict(set), []
    for seq, kind, tick, pid, estimate in events:
        state, case = states[pid], jobs[pid]["case"]
        previous = state.get("last")
        require(previous in {"READY": (None, "RUN"), "RUN": ("READY",), "DONE": ("RUN",)}[kind],
                f"seq {seq}, PID {pid}: {kind} after {previous or 'start'}")
        state["last"] = kind
        if kind == "READY":
            if previous is None:
                state["first_ready"] = tick
                state["first_ready_seq"] = seq
            ready[pid] = (seq, tick, max(1, tick - state["last_run"]) if previous else DEFAULT_ESTIMATE)
        elif kind == "RUN":
            if policy == "sjf":
                require(estimate == ready[pid][2], f"seq {seq}, PID {pid}: SJF estimate {estimate} "
                        f"does not match inferred {ready[pid][2]}")
            if len(ready) > 1:
                contenders = list(ready)
                reasons = ["multiple_ready"]
                if policy == "sjf":
                    winner = min(contenders, key=lambda p: ready[p][2])
                    if all(states[p]["runs"] == 0 for p in contenders):
                        reasons.append("initial_defaults")
                    if any(states[p]["runs"] > 0 for p in contenders):
                        reasons.append("historical_estimate")
                    if sum(ready[p][2] == ready[winner][2] for p in contenders) > 1:
                        reasons.append("tie_fifo")
                else:
                    winner = contenders[0]
                    reasons.append("queue_head")
                if winner == pid:
                    coverage[case].update(reasons)
                evidence.append({"run": run, "policy": policy, "case": case, "seq": seq, "tick": tick,
                                 "chosen_pid": pid, "chosen_job": jobs[pid]["job"], "expected_pid": winner,
                                 "matches": int(winner == pid), "logged_estimate": estimate,
                                 "ready_order": " ".join(f"{jobs[p]['job']}:{p}@{ready[p][0]}"
                                                         + (f"={ready[p][2]}" if policy == "sjf" else "")
                                                         for p in contenders),
                                 "observations": " ".join(reasons)})
            _, ready_tick, _ = ready.pop(pid)
            state["wait"] += tick - ready_tick
            state["last_run"] = tick
            if state["runs"] == 0:
                ranks[case] += 1
                state.update(first_run=tick, first_rank=ranks[case], first_run_seq=seq)
            state["runs"] += 1
        else:
            state["done"] = tick
            state["done_seq"] = seq

    require(not ready, f"unclosed READY interval for PID(s) {', '.join(map(str, ready))}")
    rows = []
    last_case_done = 0
    for case in CASES:
        pids = [p for p, job in jobs.items() if job["case"] == case]
        for pid in pids:
            require(states[pid].get("last") == "DONE", f"PID {pid}: missing DONE or all events")
        ready_seqs = [states[p]["first_ready_seq"] for p in pids]
        require(ready_seqs == sorted(ready_seqs) and ready_seqs[0] > last_case_done,
                f"{case}: task creation order changed or previous scenario not finished")
        last_case_done = max(states[p]["done_seq"] for p in pids)
        require(len({jobs[p]["start_ms"] for p in pids}) == 1, f"{case}: inconsistent start_ms")
        for order, pid in enumerate(pids, 1):
            job, state = jobs[pid], states[pid]
            arrival_ms = (state["first_ready"] * TICK_MS - job["start_ms"]) & 0xffffffff
            require(arrival_ms >= job["release_ms"], f"PID {pid}: READY predates observed fork release")
            delay_ms = arrival_ms - job["plan_ms"]
            rows.append({"run": run, "policy": policy, "parent": parent, "pid": pid, **job,
                         "creation_order": order, "arrival_tick": state["first_ready"],
                         "arrival_relative_ticks": arrival_ms / TICK_MS,
                         "controller_delay_ms": job["release_ms"] - job["plan_ms"],
                         "arrival_delay_ms": delay_ms, "arrival_delayed": int(delay_ms > 0),
                         "first_run_tick": state["first_run"], "first_run_seq": state["first_run_seq"],
                         "first_selection_order": state["first_rank"], "selections": state["runs"],
                         "done_tick": state["done"], "response_ticks": state["first_run"] - state["first_ready"],
                         "turnaround_ticks": state["done"] - state["first_ready"], "ready_wait_ticks": state["wait"]})
    notes = []
    for case in CASES:
        expected = ("initial_defaults", "historical_estimate", "tie_fifo") if policy == "sjf" else ("queue_head",)
        missing = [item for item in expected if item not in coverage[case]]
        notes.append({"run": run, "policy": policy, "case": case,
                      "observed": " ".join(sorted(coverage[case])), "missing": " ".join(missing),
                      "note": ("no competing work jobs observed" if "multiple_ready" not in coverage[case]
                               and not any(row["case"] == case for row in evidence) else
                               "see contender rows for coverage or mismatches" if missing else
                               "work jobs only; controller and kernel threads are unobserved")})
    return rows, evidence, notes


def write_csv(path, fields, rows):
    with path.open("w", newline="", encoding="utf-8") as dest:
        writer = csv.DictWriter(dest, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)


def summarize(rows):
    groups = defaultdict(list)
    for row in rows:
        groups[row["policy"], row["case"]].append(row)
    result = []
    for (policy, case), group in sorted(groups.items()):
        summary = {"policy": policy, "case": case, "tasks": len(group),
                   "runs": len({row["run"] for row in group}),
                   "delayed_arrivals": sum(row["arrival_delayed"] for row in group),
                   "max_arrival_delay_ms": max(row["arrival_delay_ms"] for row in group)}
        for metric in METRICS:
            values = [row[metric] for row in group]
            summary[f"mean_{metric}"] = mean(values)
            summary[f"max_{metric}"] = max(values)
        result.append(summary)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path, help="one complete boot per serial log")
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    tasks, evidence, notes = [], [], []
    baseline = None
    seen = set()
    for path in args.logs:
        try:
            run = str(path.resolve())
            require(run not in seen, "same log supplied twice")
            seen.add(run)
            policy, parent, jobs, events = read_log(path)
            signature = [(job["case"], job["job"], job["segment_iters"], job["segments"], job["plan_ms"], job["status"])
                         for job in jobs.values()]
            if baseline is not None:
                require(signature == baseline[1], f"planned workload or checksums differ from {baseline[0]}")
            else:
                baseline = (path, signature)
            rows, selections, coverage = measure(run, policy, parent, jobs, events)
            tasks.extend(rows)
            evidence.extend(selections)
            notes.extend(coverage)
        except (OSError, ValueError) as exc:
            print(f"{path}: {exc}", file=sys.stderr)
            return 1

    summary = summarize(tasks)
    try:
        args.output_dir.mkdir(parents=True, exist_ok=True)
        write_csv(args.output_dir / "tasks.csv", list(tasks[0]), tasks)
        write_csv(args.output_dir / "summary.csv", list(summary[0]), summary)
        write_csv(args.output_dir / "selection_evidence.csv", "run policy case seq tick chosen_pid chosen_job "
                  "expected_pid matches logged_estimate ready_order observations".split(), evidence)
        write_csv(args.output_dir / "evidence_coverage.csv", list(notes[0]), notes)
    except OSError as exc:
        print(f"{args.output_dir}: {exc}", file=sys.stderr)
        return 1
    print(f"Validated {len(seen)} log(s), {len(tasks)} tasks; CSVs: {args.output_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
