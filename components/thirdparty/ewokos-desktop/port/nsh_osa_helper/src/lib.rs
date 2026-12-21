//! OS-Anything platform helper for the upstream NSH runtime.
//!
//! Provides the two capabilities the EwokOS C stack normally supplies from
//! libgraph/fontd: JPEG background decoding + bilinear scaling and TrueType
//! glyph rasterization (metrics match `nsh-platform-ewokos` skrifa layout).

#![allow(unsafe_code)]

use std::collections::HashMap;
use std::ffi::{c_char, CStr};
use std::sync::Mutex;

use skrifa::instance::{LocationRef, Size as SkrifaSize};
use skrifa::outline::{DrawSettings, OutlinePen};
use skrifa::{FontRef, MetadataProvider};

extern "C" {
    fn malloc(size: usize) -> *mut u8;
    fn free(ptr: *mut u8);
}

/* ---- background image decode + bilinear scale ---------------------------- */

fn bilinear_sample(src: &[u8], sw: i32, sh: i32, fx: f32, fy: f32) -> u32 {
    let fx = fx.clamp(0.0, (sw - 1).max(0) as f32);
    let fy = fy.clamp(0.0, (sh - 1).max(0) as f32);
    let x0 = fx as i32;
    let y0 = fy as i32;
    let x1 = if x0 + 1 < sw { x0 + 1 } else { x0 };
    let y1 = if y0 + 1 < sh { y0 + 1 } else { y0 };
    let wx = ((fx - x0 as f32) * 256.0).clamp(0.0, 256.0) as i64;
    let wy = ((fy - y0 as f32) * 256.0).clamp(0.0, 256.0) as i64;
    let idx = |x: i32, y: i32| -> usize { ((y * sw + x) * 4) as usize };
    let p00 = idx(x0, y0);
    let p10 = idx(x1, y0);
    let p01 = idx(x0, y1);
    let p11 = idx(x1, y1);
    let mut chan = [0u32; 3];
    for (out_i, src_ch) in [(2usize, 0usize), (1, 1), (0, 2)] {
        let a = src[p00 + src_ch] as i64;
        let b = src[p10 + src_ch] as i64;
        let c = src[p01 + src_ch] as i64;
        let d = src[p11 + src_ch] as i64;
        let top = a * (256 - wx) + b * wx;
        let bot = c * (256 - wx) + d * wx;
        chan[out_i] = (((top * (256 - wy) + bot * wy) >> 16) & 0xFF) as u32;
    }
    0xFF00_0000u32 | (chan[2] << 16) | (chan[1] << 8) | chan[0]
}

/// Decodes a JPEG/PNG file and returns a malloc'ed ARGB8888 buffer scaled to
/// `dw x dh` (`fit_mode`: 0=cover, 1=contain, 2=fill).  Free with
/// `osa_nsh_free_pixels`.
#[no_mangle]
pub extern "C" fn osa_nsh_load_bg_scaled(
    path: *const c_char,
    dw: i32,
    dh: i32,
    fit_mode: i32,
) -> *mut u32 {
    if path.is_null() || dw <= 0 || dh <= 0 {
        return std::ptr::null_mut();
    }
    let Ok(cpath) = unsafe { CStr::from_ptr(path) }.to_str() else {
        return std::ptr::null_mut();
    };
    let Ok(raw) = std::fs::read(cpath) else {
        return std::ptr::null_mut();
    };
    let Ok(img) = image::load_from_memory(&raw) else {
        return std::ptr::null_mut();
    };
    let img = img.to_rgba8();
    let (iw, ih) = img.dimensions();
    let (sw, sh) = (iw as i32, ih as i32);
    if sw <= 0 || sh <= 0 {
        return std::ptr::null_mut();
    }
    let src = img.into_raw();

    let total = (dw as usize).saturating_mul(dh as usize);
    let bytes = match total.checked_mul(4) {
        Some(b) if b > 0 => b,
        _ => return std::ptr::null_mut(),
    };
    let dst = unsafe { malloc(bytes) as *mut u32 };
    if dst.is_null() {
        return std::ptr::null_mut();
    }

    let mut kx = sw as f32 / dw as f32;
    let mut ky = sh as f32 / dh as f32;
    let mut ox = 0.0f32;
    let mut oy = 0.0f32;
    let (mut rx0, mut ry0, mut rx1, mut ry1) = (0i32, 0i32, dw, dh);
    if fit_mode != 2 {
        let contain = fit_mode == 1;
        let k = if contain {
            kx.max(ky)
        } else {
            kx.min(ky)
        };
        kx = k;
        ky = k;
        ox = (sw as f32 - dw as f32 * k) * 0.5;
        oy = (sh as f32 - dh as f32 * k) * 0.5;
        if contain {
            let cw = (sw as f32 / k) as i32;
            let ch = (sh as f32 / k) as i32;
            rx0 = (dw - cw) / 2;
            ry0 = (dh - ch) / 2;
            rx1 = rx0 + cw;
            ry1 = ry0 + ch;
        }
    }
    for y in 0..dh {
        let fy = oy + (y as f32 + 0.5) * ky - 0.5;
        for x in 0..dw {
            let out_px = if x < rx0 || x >= rx1 || y < ry0 || y >= ry1 {
                0xFF00_0000u32
            } else {
                let fx = ox + (x as f32 + 0.5) * kx - 0.5;
                bilinear_sample(&src, sw, sh, fx, fy)
            };
            unsafe {
                *dst.add((y * dw + x) as usize) = out_px;
            }
        }
    }
    dst
}

#[no_mangle]
pub extern "C" fn osa_nsh_free_pixels(px: *mut u32) {
    if !px.is_null() {
        unsafe { free(px as *mut u8) };
    }
}

/* ---- TrueType glyph rasterization ---------------------------------------- */

struct CachedGlyph {
    w: i32,
    h: i32,
    left: i32,
    top: i32,
    advance_64: i32,
    ascender_64: i32,
    height_64: i32,
    buf: Vec<u8>,
}

struct FontState {
    data: Vec<u8>,
    glyphs: HashMap<(u16, u32), CachedGlyph>,
}

static FONT: Mutex<Option<FontState>> = Mutex::new(None);
static FONT_SCAN: Mutex<u32> = Mutex::new(0);

fn ensure_font_locked(state: &mut Option<FontState>) -> bool {
    if state.is_some() {
        return true;
    }
    let candidates = [
        "/usr/system/fonts/SarasaMonoSC-Regular.ttf",
        "/usr/system/fonts/system.ttf",
        "/usr/share/fonts/SarasaMonoSC-Regular.ttf",
    ];
    for path in candidates {
        if let Ok(data) = std::fs::read(path) {
            if FontRef::from_index(&data, 0).is_ok() {
                *state = Some(FontState {
                    data,
                    glyphs: HashMap::new(),
                });
                return true;
            }
        }
    }
    false
}

struct PathCollector {
    min_x: f32,
    min_y: f32,
    max_x: f32,
    max_y: f32,
    any: bool,
}

impl PathCollector {
    fn new() -> Self {
        Self {
            min_x: 0.0,
            min_y: 0.0,
            max_x: 0.0,
            max_y: 0.0,
            any: false,
        }
    }
    fn track(&mut self, x: f32, y: f32) {
        if !self.any {
            self.min_x = x;
            self.max_x = x;
            self.min_y = y;
            self.max_y = y;
            self.any = true;
        } else {
            self.min_x = self.min_x.min(x);
            self.max_x = self.max_x.max(x);
            self.min_y = self.min_y.min(y);
            self.max_y = self.max_y.max(y);
        }
    }
}

impl OutlinePen for PathCollector {
    fn move_to(&mut self, x: f32, y: f32) {
        self.track(x, y);
    }
    fn line_to(&mut self, x: f32, y: f32) {
        self.track(x, y);
    }
    fn quad_to(&mut self, cx0: f32, cy0: f32, x: f32, y: f32) {
        self.track(cx0, cy0);
        self.track(x, y);
    }
    fn curve_to(&mut self, cx0: f32, cy0: f32, cx1: f32, cy1: f32, x: f32, y: f32) {
        self.track(cx0, cy0);
        self.track(cx1, cy1);
        self.track(x, y);
    }
    fn close(&mut self) {}
}

fn face_metrics(font: &FontRef<'_>, px: i32) -> (i32, i32) {
    let m = font.metrics(SkrifaSize::new(px as f32), LocationRef::default());
    let pxf = px as f32;
    let ascent = m.ascent.max(pxf * 0.7);
    let descent = (-m.descent).max(pxf * 0.15);
    let height = (ascent + descent + m.leading.max(0.0)).max(pxf);
    (
        (ascent * 64.0 + 0.5) as i32,
        (height * 64.0 + 0.5) as i32,
    )
}

fn build_glyph(data: &[u8], px: i32, cp: u32) -> CachedGlyph {
    let default_adv = ((px as f32 * 0.52) * 64.0 + 0.5) as i32;
    let mut out = CachedGlyph {
        w: 0,
        h: 0,
        left: 0,
        top: 0,
        advance_64: default_adv,
        ascender_64: px * 64,
        height_64: (px as f32 * 1.33 * 64.0 + 0.5) as i32,
        buf: Vec::new(),
    };
    let Ok(font) = FontRef::from_index(data, 0) else {
        return out;
    };
    let (asc, hgt) = face_metrics(&font, px);
    out.ascender_64 = asc;
    out.height_64 = hgt;
    let ch = char::from_u32(cp).unwrap_or('\u{FFFD}');
    let gm = font.glyph_metrics(SkrifaSize::new(px as f32), LocationRef::default());
    let Some(gid) = font.charmap().map(ch) else {
        return out;
    };
    if let Some(adv) = gm.advance_width(gid) {
        if adv > 0.0 {
            out.advance_64 = (adv * 64.0 + 0.5) as i32;
        }
    }
    if ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || cp == 0 {
        return out;
    }
    let outlines = font.outline_glyphs();
    let Some(outline) = outlines.get(gid) else {
        return out;
    };
    let settings = DrawSettings::unhinted(SkrifaSize::new(px as f32), LocationRef::default());
    let mut pen = PathCollector::new();
    if outline.draw(settings, &mut pen).is_err() || !pen.any {
        return out;
    }
    // Leave 1px of padding so anti-aliased edges are never clipped.
    let left = pen.min_x.floor() as i32 - 1;
    let right = pen.max_x.ceil() as i32 + 1;
    let bottom = pen.min_y.floor() as i32 - 1;
    let top = pen.max_y.ceil() as i32 + 1;
    let w = (right - left).clamp(1, 512);
    let h = (top - bottom).clamp(1, 512);
    let Some(mut pixmap) = tiny_skia::Pixmap::new(w as u32, h as u32) else {
        return out;
    };
    let mut shifted = tiny_skia::PathBuilder::new();
    // Rebuild in pixmap coordinates: x' = x - left, y' = top - y (flip y).
    // The collected path isalready in glyph coordinates; re-run outline into a
    // coordinate-transformed builder using a tiny wrapper.
    struct RemapPen<'a> {
        b: &'a mut tiny_skia::PathBuilder,
        left: f32,
        top: f32,
    }
    impl OutlinePen for RemapPen<'_> {
        fn move_to(&mut self, x: f32, y: f32) {
            self.b.move_to(x - self.left, self.top - y);
        }
        fn line_to(&mut self, x: f32, y: f32) {
            self.b.line_to(x - self.left, self.top - y);
        }
        fn quad_to(&mut self, cx0: f32, cy0: f32, x: f32, y: f32) {
            self.b.quad_to(cx0 - self.left, self.top - cy0, x - self.left, self.top - y);
        }
        fn curve_to(
            &mut self,
            cx0: f32,
            cy0: f32,
            cx1: f32,
            cy1: f32,
            x: f32,
            y: f32,
        ) {
            self.b.cubic_to(
                cx0 - self.left,
                self.top - cy0,
                cx1 - self.left,
                self.top - cy1,
                x - self.left,
                self.top - y,
            );
        }
        fn close(&mut self) {
            self.b.close();
        }
    }
    let mut remap = RemapPen {
        b: &mut shifted,
        left: left as f32,
        top: top as f32,
    };
    let settings2 = DrawSettings::unhinted(SkrifaSize::new(px as f32), LocationRef::default());
    if outline.draw(settings2, &mut remap).is_err() {
        return out;
    }
    let Some(tpath) = shifted.finish() else {
        return out;
    };
    let mut paint = tiny_skia::Paint::default();
    paint.set_color_rgba8(255, 255, 255, 255);
    paint.anti_alias = true;
    pixmap.fill_path(
        &tpath,
        &paint,
        tiny_skia::FillRule::Winding,
        tiny_skia::Transform::identity(),
        None,
    );
    let mut buf = Vec::with_capacity((w * h) as usize);
    for px4 in pixmap.data().chunks_exact(4) {
        buf.push(px4[3]);
    }
    out.w = w;
    out.h = h;
    out.left = left;
    out.top = top;
    out.buf = buf;
    out
}

/// Returns face ascender/height in 26.6 fixed point at `px`.
#[no_mangle]
pub extern "C" fn osa_nsh_font_face_metrics_64(
    px: i32,
    ascender_64: *mut i32,
    height_64: *mut i32,
) -> i32 {
    let px = px.clamp(8, 128);
    let mut guard = FONT.lock().unwrap();
    if !ensure_font_locked(&mut guard) {
        if !ascender_64.is_null() {
            unsafe { *ascender_64 = px * 64 };
        }
        if !height_64.is_null() {
            unsafe { *height_64 = (px as f32 * 1.33 * 64.0 + 0.5) as i32 };
        }
        return 0;
    }
    let state = guard.as_ref().unwrap();
    if let Ok(font) = FontRef::from_index(&state.data, 0) {
        let (a, h) = face_metrics(&font, px);
        if !ascender_64.is_null() {
            unsafe { *ascender_64 = a };
        }
        if !height_64.is_null() {
            unsafe { *height_64 = h };
        }
        return 1;
    }
    0
}

/// Looks up (or rasterizes) one glyph.  Writes its metrics and returns a
/// pointer to cached coverage bytes (`w*h`), or NULL if blank/unavailable.
#[no_mangle]
pub extern "C" fn osa_nsh_font_glyph(
    px: i32,
    cp: u32,
    advance_64: *mut i32,
    left: *mut i32,
    top: *mut i32,
    w: *mut i32,
    h: *mut i32,
    ascender_64: *mut i32,
    height_64: *mut i32,
) -> *const u8 {
    let px = px.clamp(8, 128);
    let mut guard = FONT.lock().unwrap();
    if !ensure_font_locked(&mut guard) {
        let fallback_adv = if cp > 0x2E80 {
            px * 64
        } else {
            ((px as f32 * 0.52) * 64.0 + 0.5) as i32
        };
        if !advance_64.is_null() {
            unsafe { *advance_64 = fallback_adv };
        }
        if !left.is_null() {
            unsafe { *left = 0 };
        }
        if !top.is_null() {
            unsafe { *top = 0 };
        }
        if !w.is_null() {
            unsafe { *w = 0 };
        }
        if !h.is_null() {
            unsafe { *h = 0 };
        }
        if !ascender_64.is_null() {
            unsafe { *ascender_64 = px * 64 };
        }
        if !height_64.is_null() {
            unsafe { *height_64 = (px as f32 * 1.33 * 64.0 + 0.5) as i32 };
        }
        return std::ptr::null();
    }
    let state = guard.as_mut().unwrap();
    let key = (px as u16, cp);
    if !state.glyphs.contains_key(&key) {
        let glyph = build_glyph(&state.data, px, cp);
        state.glyphs.insert(key, glyph);
    }
    let glyph = state.glyphs.get(&key).unwrap();
    if !advance_64.is_null() {
        unsafe { *advance_64 = glyph.advance_64 };
    }
    if !left.is_null() {
        unsafe { *left = glyph.left };
    }
    if !top.is_null() {
        unsafe { *top = glyph.top };
    }
    if !w.is_null() {
        unsafe { *w = glyph.w };
    }
    if !h.is_null() {
        unsafe { *h = glyph.h };
    }
    if !ascender_64.is_null() {
        unsafe { *ascender_64 = glyph.ascender_64 };
    }
    if !height_64.is_null() {
        unsafe { *height_64 = glyph.height_64 };
    }
    if glyph.buf.is_empty() {
        std::ptr::null()
    } else {
        glyph.buf.as_ptr()
    }
}
