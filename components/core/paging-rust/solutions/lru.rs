// OS-Anything
// Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
// SPDX-License-Identifier: Apache-2.0
// Date: 2026-12-10

pub const NO_PAGE: i32 = -1;

#[derive(Clone, Copy)]
pub struct Frame {
    pub page: i32,
    pub last_used: i32,
    pub referenced: bool,
}

pub struct Vm {
    pub frames: Vec<Frame>,
}

impl Vm {
    pub fn new(_n_pages: i32, n_frames: i32) -> Self {
        let n = n_frames.max(1) as usize;
        Vm {
            frames: vec![
                Frame {
                    page: NO_PAGE,
                    last_used: -1,
                    referenced: false,
                };
                n
            ],
        }
    }

    pub fn access(&mut self, page: i32, now: i32) -> bool {
        for f in &mut self.frames {
            if f.page == page {
                f.last_used = now;
                f.referenced = true;
                return true;
            }
        }

        let mut victim = None;
        for (i, f) in self.frames.iter().enumerate() {
            if f.page == NO_PAGE {
                victim = Some(i);
                break;
            }
        }

        let victim = victim.unwrap_or_else(|| {
            let mut v = 0usize;
            for i in 1..self.frames.len() {
                if self.frames[i].last_used < self.frames[v].last_used {
                    v = i;
                }
            }
            v
        });

        let f = &mut self.frames[victim];
        f.page = page;
        f.last_used = now;
        f.referenced = true;
        false
    }
}
