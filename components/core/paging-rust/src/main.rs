// OS-Anything
// Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
// SPDX-License-Identifier: Apache-2.0
// Date: 2026-12-10

mod vm;

use std::env;

use vm::Vm;

struct Workload {
    pages: i32,
    frames: i32,
    refs: Vec<i32>,
}

fn build_workload(name: &str, seed: u32) -> Option<Workload> {
    let mut w = Workload {
        pages: 8,
        frames: 8,
        refs: Vec::new(),
    };
    let mut rng = seed;

    match name {
        "sequential" => {
            for _ in 0..3 {
                for p in 0..w.pages {
                    w.refs.push(p);
                }
            }
        }
        "hot-cold" => {
            w.pages = 32;
            for round in 0..10 {
                for p in 0..6 {
                    w.refs.push(p);
                }
                w.refs.push(6 + round);
            }
        }
        "random" => {
            w.pages = 6;
            for _ in 0..120 {
                rng = rng.wrapping_mul(1664525).wrapping_add(1013904223);
                w.refs.push((rng % (w.pages as u32)) as i32);
            }
        }
        _ => return None,
    }

    Some(w)
}

fn usage() {
    println!("usage: paging-rust [--workload NAME] [--seed N] [--json]");
    println!("workloads: sequential, hot-cold, random");
}

fn main() {
    let args: Vec<String> = env::args().collect();
    let mut workload = "sequential".to_string();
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

    let w = match build_workload(&workload, seed) {
        Some(w) => w,
        None => {
            println!(
                "{{\"ok\":false,\"error\":\"unknown workload\",\"workload\":\"{}\"}}",
                workload
            );
            std::process::exit(2);
        }
    };

    let mut vm = Vm::new(w.pages, w.frames);
    let mut hits = 0usize;
    for (i, page) in w.refs.iter().enumerate() {
        if vm.access(*page, i as i32) {
            hits += 1;
        }
    }

    let accesses = w.refs.len();
    let faults = accesses - hits;
    let fault_rate = if accesses > 0 {
        faults as f64 / accesses as f64
    } else {
        0.0
    };

    println!(
        "{{\"ok\":true,\"workload\":\"{}\",\"seed\":{},\"pages\":{},\"frames\":{},\
         \"accesses\":{},\"hits\":{},\"faults\":{},\"fault_rate\":{:.4}}}",
        workload, seed, w.pages, w.frames, accesses, hits, faults, fault_rate
    );
}
