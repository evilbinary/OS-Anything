// OS-Anything
// Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
// SPDX-License-Identifier: Apache-2.0
// Date: 2026-12-14
//
// C ABI provider for vm.paging.v1.  The teaching binary keeps its own Vm;
// this module lets a C/Rust kernel link the same LRU/frame-pool semantics.

use std::sync::Mutex;

pub const OA_MAX_FRAMES: usize = 1024;
const NO_PAGE: i32 = -1;

#[repr(C)]
pub struct OaFault {
    pub owner: u64,
    pub vaddr: u64,
    pub write: i32,
    pub now: i32,
}

#[derive(Clone, Copy)]
struct Frame {
    owner: u64,
    page: i32,
    last_used: i32,
    dirty: bool,
}

struct State {
    frames: Vec<Frame>,
    evict: bool,
    victim_owner: u64,
    victim_page: i32,
    has_victim: bool,
}

impl State {
    fn new(frames: i32) -> Self {
        let n = if frames < 1 {
            1
        } else if frames as usize > OA_MAX_FRAMES {
            OA_MAX_FRAMES
        } else {
            frames as usize
        };
        State {
            frames: vec![
                Frame {
                    owner: 0,
                    page: NO_PAGE,
                    last_used: -1,
                    dirty: false,
                };
                n
            ],
            evict: true,
            victim_owner: 0,
            victim_page: NO_PAGE,
            has_victim: false,
        }
    }

    fn find(&self, owner: u64, page: i32) -> Option<usize> {
        self.frames
            .iter()
            .position(|f| f.owner == owner && f.page == page)
    }

    fn choose(&mut self) -> Option<usize> {
        if let Some(index) = self.frames.iter().position(|f| f.page == NO_PAGE) {
            return Some(index);
        }
        if !self.evict {
            return None;
        }
        let mut victim: Option<usize> = None;
        for (index, frame) in self.frames.iter().enumerate() {
            if frame.dirty {
                continue;
            }
            victim = match victim {
                None => Some(index),
                Some(current) => {
                    if frame.last_used < self.frames[current].last_used {
                        Some(index)
                    } else {
                        Some(current)
                    }
                }
            };
        }
        victim
    }

    fn map_page(&mut self, owner: u64, page: i32, now: i32, write: bool) -> i32 {
        if let Some(index) = self.find(owner, page) {
            let frame = &mut self.frames[index];
            frame.last_used = now;
            if write {
                frame.dirty = true;
            }
            return index as i32;
        }
        let index = match self.choose() {
            Some(index) => index,
            None => return -1,
        };
        if self.frames[index].page != NO_PAGE {
            self.victim_owner = self.frames[index].owner;
            self.victim_page = self.frames[index].page;
            self.has_victim = true;
        }
        let frame = &mut self.frames[index];
        frame.owner = owner;
        frame.page = page;
        frame.last_used = now;
        frame.dirty = write;
        index as i32
    }
}

static STATE: Mutex<Option<State>> = Mutex::new(None);

fn with_state<T>(f: impl FnOnce(&mut State) -> T) -> Option<T> {
    let mut guard = STATE.lock().ok()?;
    guard.as_mut().map(f)
}

#[no_mangle]
pub extern "C" fn vm_init(frames: i32) {
    if let Ok(mut guard) = STATE.lock() {
        *guard = Some(State::new(frames));
    }
}

#[no_mangle]
pub extern "C" fn vm_set_eviction(enabled: i32) {
    with_state(|state| state.evict = enabled != 0);
}

#[no_mangle]
pub extern "C" fn vm_release_frame(frame: i32) {
    with_state(|state| {
        if frame < 0 || frame as usize >= state.frames.len() {
            return;
        }
        let slot = &mut state.frames[frame as usize];
        slot.owner = 0;
        slot.page = NO_PAGE;
        slot.last_used = -1;
        slot.dirty = false;
    });
}

#[no_mangle]
pub unsafe extern "C" fn vm_handle_page_fault(fault: *mut OaFault) -> i32 {
    if fault.is_null() {
        return -22;
    }
    let fault = &*fault;
    with_state(|state| {
        state.map_page(
            fault.owner,
            (fault.vaddr >> 12) as i32,
            fault.now,
            fault.write != 0,
        )
    })
    .unwrap_or(-22)
}

#[no_mangle]
pub extern "C" fn vm_on_access(owner: u64, vaddr: u64, now: i32) {
    with_state(|state| {
        if let Some(index) = state.find(owner, (vaddr >> 12) as i32) {
            state.frames[index].last_used = now;
        }
    });
}

#[no_mangle]
pub unsafe extern "C" fn vm_take_evicted(owner: *mut u64, vaddr: *mut u64) -> i32 {
    with_state(|state| {
        if !state.has_victim {
            return 0;
        }
        if !owner.is_null() {
            *owner = state.victim_owner;
        }
        if !vaddr.is_null() {
            *vaddr = (state.victim_page as u64) << 12;
        }
        state.has_victim = false;
        1
    })
    .unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn fault(owner: u64, vaddr: u64, write: i32, now: i32) -> i32 {
        let mut f = OaFault {
            owner,
            vaddr,
            write,
            now,
        };
        unsafe { vm_handle_page_fault(&mut f) }
    }

    #[test]
    fn paging_abi() {
        vm_init(2);
        vm_set_eviction(1);
        assert_eq!(fault(1, 0x1000, 0, 1), 0);
        assert_eq!(fault(1, 0x2000, 0, 2), 1);
        vm_on_access(1, 0x1000, 3);
        assert_eq!(fault(1, 0x3000, 0, 4), 1);

        let mut owner = 0u64;
        let mut vaddr = 0u64;
        assert_eq!(unsafe { vm_take_evicted(&mut owner, &mut vaddr) }, 1);
        assert_eq!(owner, 1);
        assert_eq!(vaddr, 0x2000);

        vm_init(1);
        vm_set_eviction(1);
        assert_eq!(fault(2, 0x1000, 1, 1), 0);
        assert_eq!(fault(2, 0x2000, 0, 2), -1);
        assert_eq!(unsafe { vm_take_evicted(&mut owner, &mut vaddr) }, 0);

        vm_init(1);
        vm_set_eviction(0);
        assert_eq!(fault(3, 0x1000, 0, 1), 0);
        assert_eq!(fault(3, 0x2000, 0, 2), -1);
        vm_release_frame(0);
        assert_eq!(fault(3, 0x2000, 0, 2), 0);
    }
}
