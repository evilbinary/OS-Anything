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
    next_frame: usize,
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
            next_frame: 0,
        }
    }

    pub fn access(&mut self, page: i32, now: i32) -> bool {
        for f in &mut self.frames {
            if f.page == page {
                f.referenced = true;
                f.last_used = now;
                return true;
            }
        }

        let idx = self.next_frame;
        self.next_frame = (idx + 1) % self.frames.len();
        let f = &mut self.frames[idx];
        f.page = page;
        f.last_used = now;
        f.referenced = true;
        false
    }
}
