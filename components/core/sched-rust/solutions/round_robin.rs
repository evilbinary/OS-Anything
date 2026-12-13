// OS-Anything
// Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
// SPDX-License-Identifier: Apache-2.0
// Date: 2026-12-10

use std::sync::atomic::{AtomicI32, Ordering};
use std::sync::Mutex;

#[derive(Clone, Copy)]
pub struct Task {
    pub id: i32,
    pub arrival: i32,
    pub work: i32,
    pub remaining: i32,
    pub started: bool,
    pub first_run: i32,
    pub completion: i32,
}

static LAST_ID: AtomicI32 = AtomicI32::new(-1);

pub fn init(_tasks: &mut [Task]) {
    LAST_ID.store(-1, Ordering::Relaxed);
}

pub fn pick_next(tasks: &[Task], now: i32, _current: i32) -> i32 {
    let n = tasks.len() as i32;
    if n == 0 {
        return -1;
    }
    let last = LAST_ID.load(Ordering::Relaxed);
    for k in 1..=n {
        let i = ((last + k).rem_euclid(n)) as usize;
        if tasks[i].arrival <= now && tasks[i].remaining > 0 {
            LAST_ID.store(i as i32, Ordering::Relaxed);
            return i as i32;
        }
    }
    -1
}

pub fn on_spawn(_now: i32, _id: i32) {}
pub fn on_tick(_now: i32, _id: i32) {}
pub fn on_exit(_now: i32, _id: i32) {}

static LAST_PID: Mutex<[i32; 8]> = Mutex::new([-1; 8]);

pub fn reset_pid() {
    if let Ok(mut last) = LAST_PID.lock() {
        *last = [-1; 8];
    }
}

pub fn pick_pid(cpu: i32, pids: &[i32]) -> i32 {
    if cpu < 0 || cpu >= 8 || pids.is_empty() {
        return -1;
    }
    let mut last = match LAST_PID.lock() {
        Ok(last) => last,
        Err(_) => return -1,
    };
    let slot = cpu as usize;
    let previous = last[slot];
    let mut next = -1;
    let mut smallest = i32::MAX;
    for pid in pids {
        if *pid <= 0 {
            continue;
        }
        if *pid < smallest {
            smallest = *pid;
        }
        if *pid > previous && (next < 0 || *pid < next) {
            next = *pid;
        }
    }
    if next < 0 {
        next = if smallest == i32::MAX { -1 } else { smallest };
    }
    last[slot] = next;
    next
}
