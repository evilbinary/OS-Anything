// OS-Anything
// Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
// SPDX-License-Identifier: Apache-2.0
// Date: 2026-12-10

mod sched;

use std::env;

use sched::{init, on_exit, on_spawn, on_tick, pick_next, Task};

struct Metrics {
    tasks: usize,
    completed: usize,
    makespan: usize,
    throughput: f64,
    avg_latency: f64,
    p99_latency: f64,
    max_wait: f64,
    max_wait_short: f64,
    fairness: f64,
}

fn add(v: &mut Vec<Task>, arrival: i32, work: i32) {
    let id = v.len() as i32;
    v.push(Task {
        id,
        arrival,
        work,
        remaining: work,
        started: false,
        first_run: -1,
        completion: -1,
    });
}

fn build_workload(name: &str, _seed: u32) -> Option<Vec<Task>> {
    let mut v = Vec::new();
    match name {
        "two-tasks" => {
            add(&mut v, 0, 20);
            add(&mut v, 1, 5);
        }
        "bursty" => {
            add(&mut v, 0, 30);
            for _ in 0..3 {
                add(&mut v, 0, 1);
            }
            for _ in 0..4 {
                add(&mut v, 5, 1);
            }
        }
        "mixed" => {
            add(&mut v, 0, 20);
            for i in 0..7 {
                add(&mut v, i, 1);
            }
        }
        _ => return None,
    }
    Some(v)
}

fn simulate(tasks: &mut [Task]) -> Metrics {
    let n = tasks.len();
    init(tasks);

    let mut current: i32 = -1;
    let mut completed = 0usize;
    let mut t = 0usize;

    while t < 1_000_000 {
        for i in 0..n {
            if tasks[i].arrival == t as i32 {
                on_spawn(t as i32, i as i32);
            }
        }

        let mut next = pick_next(tasks, t as i32, current);
        if next < 0 || next as usize >= n {
            next = -1;
        } else {
            let idx = next as usize;
            if tasks[idx].remaining <= 0 || tasks[idx].arrival > t as i32 {
                next = -1;
            }
        }

        if next >= 0 {
            let idx = next as usize;
            if !tasks[idx].started {
                tasks[idx].started = true;
                tasks[idx].first_run = t as i32;
            }
            tasks[idx].remaining -= 1;
            on_tick(t as i32, next);

            if tasks[idx].remaining == 0 {
                tasks[idx].completion = (t + 1) as i32;
                completed += 1;
                on_exit((t + 1) as i32, next);
                if next == current {
                    current = -1;
                }
            } else {
                current = next;
            }
        }

        if completed == n {
            t += 1;
            break;
        }
        t += 1;
    }

    let mut latencies = vec![0.0f64; n];
    let mut waits = vec![0.0f64; n];
    let mut sum_latency = 0.0;

    for i in 0..n {
        if tasks[i].completion < 0 {
            latencies[i] = 1e9;
            waits[i] = 1e9;
        } else {
            latencies[i] = (tasks[i].completion - tasks[i].arrival) as f64;
            waits[i] = (latencies[i] - tasks[i].work as f64).max(0.0);
        }
        sum_latency += latencies[i];
    }

    let max_wait = waits.iter().cloned().fold(0.0, f64::max);
    let max_wait_short = waits
        .iter()
        .enumerate()
        .filter(|(i, _)| tasks[*i].work <= 8)
        .map(|(_, w)| *w)
        .fold(0.0, f64::max);

    latencies.sort_by(|a, b| a.partial_cmp(b).unwrap_or(std::cmp::Ordering::Equal));
    let p99_index = (((0.99 * n as f64) as usize).min(n.saturating_sub(1))) as usize;
    let p99_latency = latencies.get(p99_index).copied().unwrap_or(0.0);

    let mut jain_sum = 0.0;
    let mut jain_sq = 0.0;
    for w in &waits {
        let x = *w + 1.0;
        jain_sum += x;
        jain_sq += x * x;
    }
    let fairness = if jain_sq > 0.0 {
        (jain_sum * jain_sum) / (n as f64 * jain_sq)
    } else {
        0.0
    };

    Metrics {
        tasks: n,
        completed,
        makespan: t,
        throughput: completed as f64 * 1000.0 / (t.max(1) as f64),
        avg_latency: if n > 0 { sum_latency / n as f64 } else { 0.0 },
        p99_latency,
        max_wait,
        max_wait_short,
        fairness,
    }
}

fn usage() {
    println!("usage: sched-rust [--workload NAME] [--seed N] [--json]");
    println!("workloads: two-tasks, bursty, mixed");
}

fn main() {
    let args: Vec<String> = env::args().collect();
    let mut workload = "two-tasks".to_string();
    let mut seed: u32 = 1;

    let mut i = 1;
    while i < args.len() {
        match args[i].as_str() {
            "--workload" => {
                i += 1;
                if i >= args.len() {
                    eprintln!("missing value for --workload");
                    std::process::exit(2);
                }
                workload = args[i].clone();
            }
            "--seed" => {
                i += 1;
                if i >= args.len() {
                    eprintln!("missing value for --seed");
                    std::process::exit(2);
                }
                seed = args[i].parse().unwrap_or(1);
            }
            "--json" => {}
            "--help" | "-h" => {
                usage();
                return;
            }
            other => {
                eprintln!("unknown argument: {}", other);
                usage();
                std::process::exit(2);
            }
        }
        i += 1;
    }

    let mut tasks = match build_workload(&workload, seed) {
        Some(t) => t,
        None => {
            println!(
                "{{\"ok\":false,\"error\":\"unknown workload\",\"workload\":\"{}\"}}",
                workload
            );
            std::process::exit(2);
        }
    };

    let m = simulate(&mut tasks);
    let ok = if m.completed == m.tasks { "true" } else { "false" };

    println!(
        "{{\"ok\":{},\"workload\":\"{}\",\"seed\":{},\"tasks\":{},\"completed\":{},\
         \"makespan\":{},\"throughput\":{:.3},\"avg_latency_ms\":{:.3},\
         \"p99_latency_ms\":{:.3},\"max_wait_ms\":{:.3},\
         \"max_wait_short_ms\":{:.3},\"fairness\":{:.4}}}",
        ok,
        workload,
        seed,
        m.tasks,
        m.completed,
        m.makespan,
        m.throughput,
        m.avg_latency,
        m.p99_latency,
        m.max_wait,
        m.max_wait_short,
        m.fairness
    );

    if m.completed != m.tasks {
        std::process::exit(1);
    }
}
