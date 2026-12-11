// OS-Anything
// Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
// SPDX-License-Identifier: Apache-2.0
// Date: 2026-12-10

use std::sync::atomic::{AtomicI32, Ordering};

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
