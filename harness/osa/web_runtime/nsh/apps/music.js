import * as rt from "nsh:rt";
import { append, bindProp, component, element, insert, prop, setup, text } from "nsh:rt";
import { effect, host, mount, signal } from "nsh";
import { Button, Slider } from "nsh/base";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.music\",\"name\":\"Music\",\"version\":null,\"build\":null,\"development\":false}");

//#endregion
//#region shared/responsive.ts
function classifyWidth(w) {
	if (w < 640) return "compact";
	if (w < 960) return "medium";
	return "regular";
}
function createResponsive(opts) {
	const initW = opts?.defaultWidth ?? 820;
	const initH = opts?.defaultHeight ?? 520;
	const sizeSig = signal({
		width: initW,
		height: initH
	});
	const scaleSig = signal(1);
	let hasExactWindowSize = false;
	const update = (rawW, rawH, exact) => {
		const w = Math.round(rawW);
		const h = Math.round(rawH);
		if (!Number.isFinite(w) || !Number.isFinite(h) || w < 80 || h < 80) return;
		if (exact) hasExactWindowSize = true;
		const prev = sizeSig();
		if (prev.width === w && prev.height === h) return;
		sizeSig.set({
			width: w,
			height: h
		});
		opts?.onChange?.(w, h);
	};
	host.on("ewok.window.resized", (ev) => {
		const d = ev;
		if (!d) return;
		if (typeof d.scale === "number" && d.scale > 0) scaleSig.set(d.scale);
		if (typeof d.width === "number" && typeof d.height === "number") update(d.width, d.height, true);
	});
	host.on("ewok.connected", (ev) => {
		const raw = ev;
		if (!raw) return;
		const d = raw.display ?? raw;
		if (typeof d.scale === "number" && d.scale > 0) scaleSig.set(d.scale);
		if (!hasExactWindowSize && typeof d.width === "number" && typeof d.height === "number") {
			if (d.width < initW || d.height < initH) update(Math.min(initW, d.width), Math.min(initH, d.height), false);
		}
	});
	const onLayout = (e) => {
		const w = e?.bounds?.size?.width;
		const h = e?.bounds?.size?.height;
		if (typeof w === "number" && typeof h === "number") update(w, h, true);
	};
	const width = () => sizeSig().width;
	const height = () => sizeSig().height;
	const sizeClass = () => classifyWidth(width());
	return {
		size: () => sizeSig(),
		width,
		height,
		scale: () => scaleSig(),
		sizeClass,
		isCompact: () => width() < 640,
		isMedium: () => width() >= 640 && width() < 960,
		isWide: () => width() >= 960,
		isPortrait: () => height() > width(),
		onLayout
	};
}

//#endregion
//#region shared/state.ts
/**
* Connects an NSH app to the runtime's deep background hibernation protocol:
* - Restores state synchronously from `ewok.state.restored` (before first paint)
*   or asynchronously via `ewok.state.load` fallback.
* - Captures latest state immediately when `ewok.lifecycle.willHibernate` fires.
* - Returns `saveNow()` for optional proactive checkpointing.
*/
function setupAppState(opts) {
	let restoredOnce = false;
	const applyOnce = (raw) => {
		if (restoredOnce || raw == null || typeof raw !== "object") return;
		restoredOnce = true;
		try {
			opts.restore(raw);
		} catch {}
	};
	const saveNow = () => {
		if (!host.available()) return;
		try {
			const state = opts.capture();
			host.call("ewok.state.save", { state }).catch(() => {});
		} catch {}
	};
	if (host.available()) {
		host.on("ewok.state.restored", (data) => {
			const st = data?.state;
			applyOnce(st);
		});
		host.on("ewok.lifecycle.willHibernate", () => {
			saveNow();
		});
	}
	return saveNow;
}
/**
* Tells the NSH runtime whether this app is currently executing active
* background work (e.g. playing audio or video). While `true`, deep background
* process hibernation is deferred so playback is never interrupted.
*/
function setBackgroundKeepAlive(active) {
	if (!host.available()) return;
	try {
		const p = host.call("ewok.lifecycle.setKeepAlive", { active });
		if (p && typeof p.catch === "function") p.catch(() => {});
	} catch {}
}

//#endregion
//#region shared/theme.ts
const DEFAULT_AR_TINT = "#00FF00";
const GLASS_TINTS = [
	{
		id: "obsidian",
		label: "Obsidian",
		argb: "0x580B101B",
		swatch: "#162033",
		shellBg: "#0B101B24"
	},
	{
		id: "glacier",
		label: "Glacier",
		argb: "0x4C122A44",
		swatch: "#2563EB",
		shellBg: "#0E223A20"
	},
	{
		id: "aurora",
		label: "Aurora",
		argb: "0x4C102E2B",
		swatch: "#10B981",
		shellBg: "#0B242120"
	},
	{
		id: "nebula",
		label: "Nebula",
		argb: "0x5423123A",
		swatch: "#8B5CF6",
		shellBg: "#1E103224"
	},
	{
		id: "clear",
		label: "Clear",
		argb: "0x180F172A",
		swatch: "#64748B",
		shellBg: "#0B101B12"
	}
];
const DEFAULT_THEME_PREFS = {
	theme: "macos-dark",
	accent: "#0a84ff",
	arTint: DEFAULT_AR_TINT,
	glassStyle: "acrylic",
	glassRadius: 12,
	glassTint: "obsidian"
};
const WIN_METRICS = {
	"--win-radius": 10,
	"--win-titlebar-h": 28,
	"--win-border-w": 1,
	"--win-pad-x": 16,
	"--win-pad-y": 14,
	"--traffic-size": 12,
	"--traffic-gap": 8,
	"--radius-card": 10,
	"--radius-control": 8,
	"--radius-pill": 10
};
function glassTintById(id) {
	return GLASS_TINTS.find((t) => t.id === id) ?? GLASS_TINTS[0];
}
function resolveAccent(theme, accent) {
	if (theme === "ar-green") return "#00FF41";
	if (accent && /^#[0-9a-fA-F]{6}$/.test(accent)) return accent;
	if (theme === "apple-light") return "#007aff";
	if (theme === "midnight-ocean" || theme === "prism-glass") return "#38bdf8";
	if (theme === "emerald-noir") return "#34d399";
	return "#0a84ff";
}
function hexWithAlpha(hex, aa) {
	const clean = hex.startsWith("#") ? hex.slice(1) : hex;
	if (clean.length === 6) return `#${clean}${aa}`;
	return hex;
}
function resolveTokens(prefs) {
	const theme = prefs.theme ?? DEFAULT_THEME_PREFS.theme;
	const accent = resolveAccent(theme, prefs.accent);
	const accentSoft = hexWithAlpha(accent, "28");
	if (theme === "ar-green") return {
		...WIN_METRICS,
		"--is-light": false,
		"--is-glass": false,
		"--is-pixel": true,
		"--bg-window": "#020804",
		"--bg-titlebar": "#041409",
		"--bg-sidebar": "#030F07",
		"--bg-inspector": "#030D06",
		"--bg-card": "#061A0C",
		"--bg-surface": "#0A2613",
		"--bg-control": "#0E331A",
		"--bg-control-hover": "#144724",
		"--bg-control-active": "#1B5C30",
		"--bg-field": "#041108",
		"--bg-zebra": "#00FF410A",
		"--bg-hover": "#00FF4118",
		"--bg-active": "#00FF412B",
		"--bg-stage": "#010502",
		"--border-outer": "#00FF4180",
		"--border-inner": "#00FF4133",
		"--border-hairline": "#00FF4129",
		"--border-control": "#00FF4152",
		"--text-primary": "#4DFF78",
		"--text-secondary": "#1FD44E",
		"--text-muted": "#108A32",
		"--text-disabled": "#0A4F1E",
		"--text-on-accent": "#020A04",
		"--color-accent": "#00FF41",
		"--color-accent-soft": "#00FF412B",
		"--color-success": "#39FF6A",
		"--color-success-soft": "#00FF4124",
		"--color-warning": "#80FF9E",
		"--color-warning-soft": "#80FF9E22",
		"--color-danger": "#00CC36",
		"--color-danger-soft": "#00CC3624",
		"--color-icon": "#39FF6A",
		"--backdrop-style": "none",
		"--backdrop-radius": 0,
		"--backdrop-tint": "0x00000000"
	};
	if (theme === "prism-glass") {
		const gt = glassTintById(prefs.glassTint);
		const bStyle = prefs.glassStyle === "blur" ? "blur" : "acrylic";
		const bRad = typeof prefs.glassRadius === "number" && prefs.glassRadius >= 4 ? prefs.glassRadius : 18;
		return {
			...WIN_METRICS,
			"--is-light": false,
			"--is-glass": true,
			"--is-pixel": false,
			"--bg-window": gt.shellBg,
			"--bg-titlebar": "#0B101C94",
			"--bg-sidebar": "#0B101C78",
			"--bg-inspector": "#0B101C6E",
			"--bg-card": "#0B12206E",
			"--bg-surface": "#FFFFFF14",
			"--bg-control": "#FFFFFF1A",
			"--bg-control-hover": "#FFFFFF2A",
			"--bg-control-active": "#FFFFFF38",
			"--bg-field": "#090E1A8A",
			"--bg-zebra": "#FFFFFF08",
			"--bg-hover": "#FFFFFF12",
			"--bg-active": accentSoft,
			"--bg-stage": "#070B1344",
			"--border-outer": "#00000078",
			"--border-inner": "#FFFFFF34",
			"--border-hairline": "#FFFFFF20",
			"--border-control": "#FFFFFF2A",
			"--text-primary": "#F8FAFC",
			"--text-secondary": "#CBD5E1",
			"--text-muted": "#94A3B8",
			"--text-disabled": "#64748B",
			"--text-on-accent": "#FFFFFF",
			"--color-accent": accent,
			"--color-accent-soft": accentSoft,
			"--color-success": "#34D399",
			"--color-success-soft": "#34D39926",
			"--color-warning": "#FBBF24",
			"--color-warning-soft": "#FBBF2426",
			"--color-danger": "#FB7185",
			"--color-danger-soft": "#FB718526",
			"--color-icon": "#E2E8F0",
			"--backdrop-style": bStyle,
			"--backdrop-radius": bRad,
			"--backdrop-tint": gt.argb
		};
	}
	if (theme === "apple-light") return {
		...WIN_METRICS,
		"--is-light": true,
		"--is-glass": false,
		"--is-pixel": false,
		"--bg-window": "#F2F3F7",
		"--bg-titlebar": "#E9EBF0",
		"--bg-sidebar": "#E7E9EF",
		"--bg-inspector": "#ECEEF3",
		"--bg-card": "#FFFFFF",
		"--bg-surface": "#E5E7EE",
		"--bg-control": "#DFE2EA",
		"--bg-control-hover": "#D4D8E2",
		"--bg-control-active": "#C8CDD9",
		"--bg-field": "#FFFFFF",
		"--bg-zebra": "#00000006",
		"--bg-hover": "#0000000A",
		"--bg-active": accentSoft,
		"--bg-stage": "#0D1017",
		"--border-outer": "#00000028",
		"--border-inner": "#FFFFFFA0",
		"--border-hairline": "#D6D8E0",
		"--border-control": "#C9CDD8",
		"--text-primary": "#1D1D1F",
		"--text-secondary": "#515154",
		"--text-muted": "#7C7C84",
		"--text-disabled": "#A1A1AA",
		"--text-on-accent": "#FFFFFF",
		"--color-accent": accent,
		"--color-accent-soft": accentSoft,
		"--color-success": "#248A3D",
		"--color-success-soft": "#248A3D1F",
		"--color-warning": "#C96A00",
		"--color-warning-soft": "#C96A001F",
		"--color-danger": "#D70015",
		"--color-danger-soft": "#D700151F",
		"--color-icon": "#3A3A3C",
		"--backdrop-style": "none",
		"--backdrop-radius": 0,
		"--backdrop-tint": "0x00000000"
	};
	if (theme === "midnight-ocean") return {
		...WIN_METRICS,
		"--is-light": false,
		"--is-glass": false,
		"--is-pixel": false,
		"--bg-window": "#0D1526",
		"--bg-titlebar": "#14213B",
		"--bg-sidebar": "#111C33",
		"--bg-inspector": "#101A2F",
		"--bg-card": "#162440",
		"--bg-surface": "#1D2F52",
		"--bg-control": "#243963",
		"--bg-control-hover": "#2E487A",
		"--bg-control-active": "#36548D",
		"--bg-field": "#0F1A30",
		"--bg-zebra": "#FFFFFF06",
		"--bg-hover": "#FFFFFF0E",
		"--bg-active": accentSoft,
		"--bg-stage": "#080E1B",
		"--border-outer": "#020617AA",
		"--border-inner": "#38BDF824",
		"--border-hairline": "#233659",
		"--border-control": "#2F4670",
		"--text-primary": "#F0F7FF",
		"--text-secondary": "#94ACC9",
		"--text-muted": "#657D9E",
		"--text-disabled": "#475E7E",
		"--text-on-accent": "#FFFFFF",
		"--color-accent": accent,
		"--color-accent-soft": accentSoft,
		"--color-success": "#34D399",
		"--color-success-soft": "#34D39924",
		"--color-warning": "#FBBF24",
		"--color-warning-soft": "#FBBF2424",
		"--color-danger": "#FB7185",
		"--color-danger-soft": "#FB718524",
		"--color-icon": "#CBD5E1",
		"--backdrop-style": "none",
		"--backdrop-radius": 0,
		"--backdrop-tint": "0x00000000"
	};
	if (theme === "emerald-noir") return {
		...WIN_METRICS,
		"--is-light": false,
		"--is-glass": false,
		"--is-pixel": false,
		"--bg-window": "#0C1714",
		"--bg-titlebar": "#132621",
		"--bg-sidebar": "#10201C",
		"--bg-inspector": "#0F1D19",
		"--bg-card": "#152924",
		"--bg-surface": "#1C362F",
		"--bg-control": "#224239",
		"--bg-control-hover": "#2B5247",
		"--bg-control-active": "#346356",
		"--bg-field": "#0E1C18",
		"--bg-zebra": "#FFFFFF06",
		"--bg-hover": "#FFFFFF0E",
		"--bg-active": accentSoft,
		"--bg-stage": "#070F0D",
		"--border-outer": "#020D0AAA",
		"--border-inner": "#34D39924",
		"--border-hairline": "#203B34",
		"--border-control": "#2C4F45",
		"--text-primary": "#ECFDF5",
		"--text-secondary": "#90B5A8",
		"--text-muted": "#608578",
		"--text-disabled": "#436459",
		"--text-on-accent": "#FFFFFF",
		"--color-accent": accent,
		"--color-accent-soft": accentSoft,
		"--color-success": "#34D399",
		"--color-success-soft": "#34D39924",
		"--color-warning": "#FBBF24",
		"--color-warning-soft": "#FBBF2424",
		"--color-danger": "#FB7185",
		"--color-danger-soft": "#FB718524",
		"--color-icon": "#D1FAE5",
		"--backdrop-style": "none",
		"--backdrop-radius": 0,
		"--backdrop-tint": "0x00000000"
	};
	return {
		...WIN_METRICS,
		"--is-light": false,
		"--is-glass": false,
		"--is-pixel": false,
		"--bg-window": "#161619",
		"--bg-titlebar": "#212126",
		"--bg-sidebar": "#1D1D21",
		"--bg-inspector": "#1B1B1F",
		"--bg-card": "#232328",
		"--bg-surface": "#2C2C32",
		"--bg-control": "#34343C",
		"--bg-control-hover": "#42424C",
		"--bg-control-active": "#4E4E5A",
		"--bg-field": "#1A1A1E",
		"--bg-zebra": "#FFFFFF06",
		"--bg-hover": "#FFFFFF0D",
		"--bg-active": accentSoft,
		"--bg-stage": "#0B0C10",
		"--border-outer": "#00000099",
		"--border-inner": "#FFFFFF1E",
		"--border-hairline": "#2F2F36",
		"--border-control": "#3E3E48",
		"--text-primary": "#F5F5F7",
		"--text-secondary": "#A1A1AA",
		"--text-muted": "#71717A",
		"--text-disabled": "#52525B",
		"--text-on-accent": "#FFFFFF",
		"--color-accent": accent,
		"--color-accent-soft": accentSoft,
		"--color-success": "#30D158",
		"--color-success-soft": "#30D15824",
		"--color-warning": "#FF9F0A",
		"--color-warning-soft": "#FF9F0A24",
		"--color-danger": "#FF453A",
		"--color-danger-soft": "#FF453A24",
		"--color-icon": "#D4D4D8",
		"--backdrop-style": "none",
		"--backdrop-radius": 0,
		"--backdrop-tint": "0x00000000"
	};
}
async function applyWindowBackdrop(tokens, override) {
	const style = override?.style ?? tokens["--backdrop-style"];
	const radius = override?.radius ?? tokens["--backdrop-radius"];
	const tint = override?.tint ?? tokens["--backdrop-tint"];
	const cornerRadius = override?.cornerRadius ?? tokens["--win-radius"];
	await host.call("ewok.window.setBackdrop", {
		style,
		radius,
		tint,
		cornerRadius
	}).catch(() => {});
}
function createThemeStore(opts) {
	const syncBd = opts?.syncBackdrop !== false;
	const prefsSig = signal(DEFAULT_THEME_PREFS);
	const tokensSig = signal(resolveTokens(DEFAULT_THEME_PREFS));
	const mergePrefs = (raw) => {
		const cur = prefsSig();
		if (!raw || typeof raw !== "object") return cur;
		return {
			theme: typeof raw.theme === "string" && raw.theme ? raw.theme : cur.theme,
			accent: typeof raw.accent === "string" && raw.accent ? raw.accent : cur.accent,
			glassStyle: raw.glassStyle === "blur" ? "blur" : raw.glassStyle === "acrylic" ? "acrylic" : cur.glassStyle,
			glassRadius: typeof raw.glassRadius === "number" && raw.glassRadius >= 4 ? raw.glassRadius : cur.glassRadius,
			glassTint: raw.glassTint && GLASS_TINTS.some((g) => g.id === raw.glassTint) ? raw.glassTint : cur.glassTint
		};
	};
	const commit = (next) => {
		const wasGlass = tokensSig()["--is-glass"];
		const tok = resolveTokens(next);
		const willBeGlass = tok["--is-glass"];
		if (syncBd && willBeGlass && !wasGlass) {
			prefsSig.set(next);
			applyWindowBackdrop(tok).then(() => {
				tokensSig.set(tok);
				opts?.onChange?.(tok, next);
			});
			return tok;
		}
		prefsSig.set(next);
		tokensSig.set(tok);
		if (syncBd) {
			if (wasGlass && !willBeGlass) setTimeout(() => {
				applyWindowBackdrop(tok);
			}, 20);
			else applyWindowBackdrop(tok);
		}
		opts?.onChange?.(tok, next);
		return tok;
	};
	const reload = async () => {
		const readText = async (path) => {
			try {
				const res = await host.call("ewok.fs.read", { path });
				return res?.ok && typeof res.text === "string" ? res.text : null;
			} catch {
				return null;
			}
		};
		const [etcThemeText, savedText, liveText, liveThemeText] = await Promise.all([
			readText("/etc/desk/theme.json"),
			readText("/etc/desk/settings.json"),
			readText("/tmp/desk-settings.json"),
			readText("/tmp/desk-theme.txt")
		]);
		let etcTheme;
		if (etcThemeText) try {
			const parsed = JSON.parse(etcThemeText);
			if (typeof parsed.theme === "string" && parsed.theme) etcTheme = parsed.theme;
		} catch {}
		let saved = null;
		if (savedText) try {
			saved = JSON.parse(savedText);
		} catch {}
		let live = null;
		if (liveText) try {
			live = JSON.parse(liveText);
		} catch {}
		const liveTheme = liveThemeText?.trim() || void 0;
		const merged = mergePrefs({
			...etcTheme ? { theme: etcTheme } : {},
			...saved ?? {},
			...live ?? {},
			...liveTheme ? { theme: liveTheme } : {}
		});
		return commit(merged);
	};
	let receivedLive = false;
	host.on("ewok.settings.changed", (ev) => {
		const raw = ev;
		if (!raw || typeof raw !== "object") return;
		receivedLive = true;
		commit(mergePrefs(raw));
	});
	setTimeout(() => {
		if (!receivedLive) reload();
		else if (syncBd) applyWindowBackdrop(tokensSig());
	}, 20);
	return {
		prefs: () => prefsSig(),
		tokens: () => tokensSig(),
		update: (patch) => commit(mergePrefs(patch)),
		reload,
		syncBackdrop: () => applyWindowBackdrop(tokensSig())
	};
}

//#endregion
//#region App.tsx
const svgUri = (body) => `data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none">${body}</svg>`)}`;
const ICONS = {
	sidebar: svgUri("<rect x=\"3\" y=\"4.5\" width=\"18\" height=\"15\" rx=\"2.5\" stroke=\"#c8c8d0\" stroke-width=\"1.7\"/><line x1=\"9\" y1=\"4.5\" x2=\"9\" y2=\"19.5\" stroke=\"#c8c8d0\" stroke-width=\"1.6\"/><line x1=\"5.2\" y1=\"8.8\" x2=\"7.2\" y2=\"8.8\" stroke=\"#c8c8d0\" stroke-width=\"1.5\" stroke-linecap=\"round\"/><line x1=\"5.2\" y1=\"12\" x2=\"7.2\" y2=\"12\" stroke=\"#c8c8d0\" stroke-width=\"1.5\" stroke-linecap=\"round\"/>"),
	play: svgUri(`<path d="M8.4 5.6C8.4 4.88 9.18 4.42 9.8 4.8L19.2 10.6C19.8 10.97 19.8 11.83 19.2 12.2L9.8 18C9.18 18.38 8.4 17.92 8.4 17.2V5.6Z" fill="#121215"/>`),
	pause: svgUri("<rect x=\"6.5\" y=\"4.8\" width=\"3.9\" height=\"14.4\" rx=\"1.4\" fill=\"#121215\"/><rect x=\"13.6\" y=\"4.8\" width=\"3.9\" height=\"14.4\" rx=\"1.4\" fill=\"#121215\"/>"),
	prev: svgUri("<rect x=\"4.6\" y=\"5.8\" width=\"2.3\" height=\"12.4\" rx=\"1\" fill=\"#f5f5f7\"/><path d=\"M18.8 6.3C18.8 5.65 18.1 5.25 17.55 5.6L8.4 11.3C7.88 11.62 7.88 12.38 8.4 12.7L17.55 18.4C18.1 18.75 18.8 18.35 18.8 17.7V6.3Z\" fill=\"#f5f5f7\"/>"),
	next: svgUri("<rect x=\"17.1\" y=\"5.8\" width=\"2.3\" height=\"12.4\" rx=\"1\" fill=\"#f5f5f7\"/><path d=\"M5.2 6.3C5.2 5.65 5.9 5.25 6.45 5.6L15.6 11.3C16.12 11.62 16.12 12.38 15.6 12.7L6.45 18.4C5.9 18.75 5.2 18.35 5.2 17.7V6.3Z\" fill=\"#f5f5f7\"/>"),
	volHigh: svgUri("<path d=\"M4.5 9.6H8.2L12.8 5.8C13.3 5.4 14 5.75 14 6.4V17.6C14 18.25 13.3 18.6 12.8 18.2L8.2 14.4H4.5C3.95 14.4 3.5 13.95 3.5 13.4V10.6C3.5 10.05 3.95 9.6 4.5 9.6Z\" fill=\"#c8c8d0\"/><path d=\"M16.8 9.2C17.85 10.25 17.85 13.75 16.8 14.8\" stroke=\"#c8c8d0\" stroke-width=\"1.8\" stroke-linecap=\"round\"/><path d=\"M19.3 6.8C21.3 9.2 21.3 14.8 19.3 17.2\" stroke=\"#c8c8d0\" stroke-width=\"1.8\" stroke-linecap=\"round\"/>"),
	volLow: svgUri("<path d=\"M4.5 9.6H8.2L12.8 5.8C13.3 5.4 14 5.75 14 6.4V17.6C14 18.25 13.3 18.6 12.8 18.2L8.2 14.4H4.5C3.95 14.4 3.5 13.95 3.5 13.4V10.6C3.5 10.05 3.95 9.6 4.5 9.6Z\" fill=\"#c8c8d0\"/><path d=\"M16.8 9.2C17.85 10.25 17.85 13.75 16.8 14.8\" stroke=\"#c8c8d0\" stroke-width=\"1.8\" stroke-linecap=\"round\"/>"),
	volMute: svgUri("<path d=\"M4.5 9.6H8.2L12.8 5.8C13.3 5.4 14 5.75 14 6.4V17.6C14 18.25 13.3 18.6 12.8 18.2L8.2 14.4H4.5C3.95 14.4 3.5 13.95 3.5 13.4V10.6C3.5 10.05 3.95 9.6 4.5 9.6Z\" fill=\"#8e8e98\"/><line x1=\"16.5\" y1=\"9.2\" x2=\"21\" y2=\"14.8\" stroke=\"#ff5f57\" stroke-width=\"1.9\" stroke-linecap=\"round\"/><line x1=\"21\" y1=\"9.2\" x2=\"16.5\" y2=\"14.8\" stroke=\"#ff5f57\" stroke-width=\"1.9\" stroke-linecap=\"round\"/>"),
	waves: svgUri("<rect x=\"4\" y=\"10\" width=\"2.6\" height=\"4\" rx=\"1.3\" fill=\"#ffffff\"/><rect x=\"8.4\" y=\"6.5\" width=\"2.6\" height=\"11\" rx=\"1.3\" fill=\"#ffffff\"/><rect x=\"12.8\" y=\"4\" width=\"2.6\" height=\"16\" rx=\"1.3\" fill=\"#ffffff\"/><rect x=\"17.2\" y=\"8\" width=\"2.6\" height=\"8\" rx=\"1.3\" fill=\"#ffffff\"/>")
};
function musicUiFromTokens(t) {
	const light = t["--is-light"];
	const mono = t["--is-pixel"];
	return {
		isLight: light,
		bg: t["--bg-window"],
		sidebar: t["--bg-sidebar"],
		bar: t["--bg-titlebar"],
		stage: t["--bg-stage"],
		surface: t["--bg-surface"],
		control: t["--bg-control"],
		controlHover: t["--bg-control-hover"],
		controlActive: mono ? "#00FF4130" : light ? "#00000024" : "#ffffff2e",
		hoverSubtle: t["--bg-hover"],
		activeSubtle: mono ? "#00FF4124" : light ? "#00000018" : "#ffffff24",
		hairline: t["--border-hairline"],
		text: t["--text-primary"],
		secondary: t["--text-secondary"],
		muted: t["--text-muted"],
		accent: t["--color-accent"],
		onAccent: t["--text-on-accent"],
		onAccentSub: mono ? "#020A04CC" : "#ffffffcc",
		onAccentBadgeBg: mono ? "#020A0426" : "#ffffff26",
		sliderTrack: mono ? "#00FF4124" : light ? "#0000001c" : "#ffffff24",
		sliderVol: mono ? "#39FF6A" : light ? "#3a3a3c" : "#d1d1d6",
		playBg: mono ? "#00FF41" : light ? "#1d1d1f" : "#ffffff",
		playBgHover: mono ? "#39FF6A" : light ? "#333336" : "#ececf0",
		playBgActive: mono ? "#00CC36" : light ? "#48484c" : "#d1d1d8",
		playIcon: mono ? "#020A04" : light ? "#ffffff" : "#121215",
		icon: t["--color-icon"],
		badgeBg: mono ? "#00FF4118" : light ? "#0000000e" : "#ffffff12"
	};
}
const ui = signal(musicUiFromTokens(resolveTokens({})));
const KNOWN_META = {
	"01-Sleepy-Cat-Alejandro-Magana.mp3": {
		title: "Sleepy Cat",
		artist: "Alejandro Magana"
	},
	"02-Sweet-September-Arulo.mp3": {
		title: "Sweet September",
		artist: "Arulo"
	},
	"03-Lo-Fi-01-Lily-J.mp3": {
		title: "Lo-Fi 01",
		artist: "Lily J"
	},
	"04-Smooth-Meditation-Arulo.mp3": {
		title: "Smooth Meditation",
		artist: "Arulo"
	},
	"05-You-Got-Jazz-Diego-Nava.mp3": {
		title: "You Got Jazz",
		artist: "Diego Nava"
	},
	"06-Forest-Walk-Eugenio-Mininni.mp3": {
		title: "Forest Walk",
		artist: "Eugenio Mininni"
	},
	"07-Hazy-After-Hours-Alejandro-Magana.mp3": {
		title: "Hazy After Hours",
		artist: "Alejandro Magana"
	},
	"09-Cool-Vibes-Kevin-MacLeod.mp3": {
		title: "Cool Vibes",
		artist: "Kevin MacLeod"
	},
	"10-Dreamy-Flashback-Kevin-MacLeod.mp3": {
		title: "Dreamy Flashback",
		artist: "Kevin MacLeod"
	}
};
const MODES = [
	{
		id: 0,
		label: "Spectrum"
	},
	{
		id: 1,
		label: "Wave"
	},
	{
		id: 2,
		label: "Aurora"
	}
];
function formatTime(ms) {
	const total = Math.max(0, Math.floor(ms / 1e3));
	const m = Math.floor(total / 60);
	const s = total % 60;
	return `${m}:${s < 10 ? "0" : ""}${s}`;
}
function prettyTrack(name, path, size) {
	const known = KNOWN_META[name];
	if (known) return {
		name,
		title: known.title,
		artist: known.artist,
		path,
		size
	};
	return {
		name,
		title: name.replace(/\.mp3$/i, "").replace(/^\d+[-_ ]*/, "").replace(/[-_]+/g, " ") || name,
		artist: "Local Audio",
		path,
		size
	};
}
const SIDEBAR_W = 216;
const TOP_H = 44;
const BOTTOM_H = 88;
const STAGE_PAD = 0;
function App() {
	const tracks = signal([]);
	const currentIdx = signal(0);
	const subId = signal(null);
	const showSidebar = signal(true);
	const lastRectKey = signal("");
	let sidebarUserToggled = false;
	let initialStatusSynced = false;
	const playing = signal(true);
	const visMode = signal(0);
	const volume = signal(85);
	const savedVol = signal(85);
	const positionMs = signal(0);
	const durationMs = signal(0);
	const sampleRate = signal(48e3);
	const bitrateKbps = signal(192);
	const scrubVal = signal(null);
	const lockUntil = {};
	const lockField = (field, ms = 450) => {
		lockUntil[field] = Date.now() + ms;
	};
	const isLocked = (field) => (lockUntil[field] ?? 0) > Date.now();
	const sendCmd = (cmd) => {
		const id = subId();
		if (!id) return;
		host.call("ewok.subsurface.cmd", {
			id,
			cmd
		}).catch(() => {});
	};
	let lastVolSentAt = 0;
	let pendingVolTimer = null;
	const sendVolumeThrottled = (vol, immediate = false) => {
		const now = Date.now();
		if (immediate || now - lastVolSentAt >= 40) {
			if (pendingVolTimer) {
				clearTimeout(pendingVolTimer);
				pendingVolTimer = null;
			}
			lastVolSentAt = now;
			sendCmd(`volume ${vol}`);
		} else if (!pendingVolTimer) pendingVolTimer = setTimeout(() => {
			pendingVolTimer = null;
			lastVolSentAt = Date.now();
			sendCmd(`volume ${volume()}`);
		}, 40);
	};
	const computeStageRect = (w, h, sidebar) => {
		const compact = w < 740;
		const left = !compact && sidebar ? SIDEBAR_W : 0;
		const visible = !(compact && sidebar);
		return {
			x: Math.round(left + STAGE_PAD),
			y: Math.round(44),
			w: Math.max(120, Math.round(w - left - 0)),
			h: Math.max(80, Math.round(h - TOP_H - BOTTOM_H - 0)),
			visible
		};
	};
	const syncSubsurfaceRect = (force = false) => {
		if (!subId()) return;
		const r = computeStageRect(vp.width(), vp.height(), showSidebar());
		const vis = r.visible ? 1 : 0;
		const key = `${r.x},${r.y},${r.w},${r.h},${vis}`;
		if (!force && key === lastRectKey()) return;
		lastRectKey.set(key);
		sendCmd(`rect ${r.x} ${r.y} ${r.w} ${r.h} ${vis}`);
	};
	const vp = createResponsive({
		defaultWidth: 820,
		defaultHeight: 520,
		onChange: (w) => {
			if (!sidebarUserToggled) showSidebar.set(w >= 740);
			syncSubsurfaceRect();
		}
	});
	const loadLibrary = async () => {
		try {
			const items = ((await host.call("ewok.fs.list", { path: "/usr/media/audio" }))?.entries ?? []).filter((e) => e.kind === "file" && e.name.toLowerCase().endsWith(".mp3")).sort((a, b) => a.name.localeCompare(b.name)).map((e) => prettyTrack(e.name, `/usr/media/audio/${e.name}`, e.size ?? 0));
			if (items.length > 0) {
				tracks.set(items);
				return items[0].path;
			}
		} catch {}
		return "/usr/media/audio/01-Sleepy-Cat.mp3";
	};
	const attachSubsurface = async (initialPath) => {
		for (let attempt = 0; attempt < 25; attempt++) {
			try {
				const r = computeStageRect(vp.width(), vp.height(), showSidebar());
				const att = await host.call("ewok.subsurface.attach", {
					kind: "audio",
					x: r.x,
					y: r.y,
					width: r.w,
					height: r.h,
					media: initialPath
				});
				if (att?.ok && att.id) {
					subId.set(att.id);
					lastRectKey.set(`${r.x},${r.y},${r.w},${r.h}`);
					return;
				}
			} catch {}
			await new Promise((res) => setTimeout(res, 100));
		}
	};
	const selectTrack = (idx) => {
		const list = tracks();
		if (idx < 0 || idx >= list.length) return;
		currentIdx.set(idx);
		playing.set(true);
		positionMs.set(0);
		lockField("playing", 600);
		lockField("pos", 600);
		sendCmd(`load ${list[idx].path}`);
	};
	const togglePlay = () => {
		const next = !playing();
		playing.set(next);
		lockField("playing", 450);
		sendCmd(next ? "play" : "pause");
	};
	const stepTrack = (delta) => {
		const list = tracks();
		if (list.length === 0) return;
		selectTrack((currentIdx() + delta + list.length) % list.length);
	};
	const setMode = (id) => {
		if (visMode() === id) return;
		visMode.set(id);
		lockField("mode", 450);
		sendCmd(`mode ${id}`);
	};
	const seekToRatio = (ratio) => {
		const dur = durationMs();
		if (dur <= 0) return;
		const ms = Math.max(0, Math.min(dur, Math.round(dur * ratio)));
		positionMs.set(ms);
		lockField("pos", 500);
		sendCmd(`seek ${ms}`);
	};
	const setVolume = (vol, immediate = false) => {
		const next = Math.max(0, Math.min(100, Math.round(vol)));
		volume.set(next);
		if (next > 0) savedVol.set(next);
		lockField("vol", 500);
		sendVolumeThrottled(next, immediate);
	};
	const toggleMute = () => {
		const cur = volume();
		if (cur > 0) {
			savedVol.set(cur);
			volume.set(0);
			lockField("vol", 500);
			sendVolumeThrottled(0, true);
		} else {
			const restored = Math.max(25, savedVol());
			volume.set(restored);
			lockField("vol", 500);
			sendVolumeThrottled(restored, true);
		}
	};
	const toggleSidebar = () => {
		sidebarUserToggled = true;
		showSidebar.set(!showSidebar());
		syncSubsurfaceRect(true);
	};
	const sliderProgress = () => {
		const live = scrubVal();
		if (live !== null) return live;
		const dur = durationMs();
		return dur > 0 ? Math.min(1e3, Math.round(positionMs() * 1e3 / dur)) : 0;
	};
	const shownPosMs = () => {
		const live = scrubVal();
		const dur = durationMs();
		return live !== null && dur > 0 ? Math.round(dur * live / 1e3) : positionMs();
	};
	createThemeStore({
		syncBackdrop: true,
		onChange: (tok) => ui.set(musicUiFromTokens(tok))
	});
	let restoredPaused = false;
	setupAppState({
		capture: () => ({
			currentIdx: currentIdx(),
			visMode: visMode(),
			volume: volume(),
			playing: playing()
		}),
		restore: (st) => {
			if (typeof st.currentIdx === "number" && st.currentIdx >= 0) currentIdx.set(Math.floor(st.currentIdx));
			if (typeof st.visMode === "number" && st.visMode >= 0) visMode.set(Math.floor(st.visMode));
			if (typeof st.volume === "number" && st.volume >= 0 && st.volume <= 100) volume.set(Math.round(st.volume));
			if (st.playing === false) {
				playing.set(false);
				restoredPaused = true;
			}
		}
	});
	effect(() => {
		setBackgroundKeepAlive(playing());
	});
	setTimeout(() => {
		(async () => {
			const firstPath = await loadLibrary();
			const list = tracks();
			const idx = Math.min(Math.max(0, currentIdx()), Math.max(0, list.length - 1));
			const initialPath = list[idx]?.path ?? firstPath;
			currentIdx.set(idx);
			await attachSubsurface(initialPath);
			if (visMode() !== 0) sendCmd(`mode ${visMode()}`);
			if (volume() !== 85) sendCmd(`vol ${volume()}`);
			if (restoredPaused) sendCmd("pause");
			syncSubsurfaceRect(true);
		})();
		setInterval(() => {
			const id = subId();
			if (!id) return;
			(async () => {
				try {
					const st = await host.call("ewok.subsurface.status", { id });
					if (!st?.ok) return;
					if (!initialStatusSynced) {
						initialStatusSynced = true;
						syncSubsurfaceRect(true);
					}
					if (!isLocked("playing") && typeof st.playing === "boolean" && st.playing !== playing()) playing.set(st.playing);
					if (!isLocked("mode") && typeof st.mode === "number" && st.mode !== visMode()) visMode.set(st.mode);
					if (!isLocked("vol") && typeof st.volume === "number" && st.volume !== volume()) volume.set(st.volume);
					if (!isLocked("pos") && scrubVal() === null && typeof st.positionMs === "number" && st.positionMs !== positionMs()) positionMs.set(st.positionMs);
					if (typeof st.durationMs === "number" && st.durationMs !== durationMs()) durationMs.set(st.durationMs);
					if (typeof st.sampleRate === "number" && st.sampleRate > 0 && st.sampleRate !== sampleRate()) sampleRate.set(st.sampleRate);
					if (typeof st.bitrateKbps === "number" && st.bitrateKbps > 0 && st.bitrateKbps !== bitrateKbps()) bitrateKbps.set(st.bitrateKbps);
				} catch {}
			})();
		}, 220);
	}, 0);
	return (() => {
		const __nsh_hv0 = element("view");
		bindProp(__nsh_hv0, "onLayout", () => vp.onLayout);
		bindProp(__nsh_hv0, "style", () => ({
			flex: 1,
			width: "100%",
			height: "100%",
			backgroundColor: ui().bg,
			flexDirection: "row"
		}));
		insert(__nsh_hv0, [() => {
			if (!showSidebar()) return null;
			const compact = vp.width() < 740;
			return (() => {
				const __nsh_hv1 = element("view");
				bindProp(__nsh_hv1, "style", () => ({
					width: compact ? void 0 : SIDEBAR_W,
					flex: compact ? 1 : void 0,
					height: "100%",
					backgroundColor: ui().sidebar,
					borderRightWidth: compact ? 0 : 1,
					borderColor: ui().hairline,
					flexDirection: "column",
					paddingTop: 14,
					paddingBottom: 12,
					paddingHorizontal: 10
				}));
				const __nsh_hv2 = element("view");
				prop(__nsh_hv2, "style", {
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between",
					paddingHorizontal: 10,
					marginBottom: 8
				});
				const __nsh_hv3 = element("text");
				bindProp(__nsh_hv3, "style", () => ({
					fontSize: 13,
					fontWeight: "600",
					color: ui().muted
				}));
				const __nsh_hv4 = text("LIBRARY");
				append(__nsh_hv3, __nsh_hv4);
				const __nsh_hv5 = element("view");
				prop(__nsh_hv5, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 8
				});
				const __nsh_hv6 = element("text");
				bindProp(__nsh_hv6, "style", () => ({
					fontSize: 13,
					color: ui().muted
				}));
				insert(__nsh_hv6, () => `${tracks().length} Tracks`);
				append(__nsh_hv5, __nsh_hv6);
				insert(__nsh_hv5, () => compact ? component(Button, {
					onPress: toggleSidebar,
					get style() {
						return {
							paddingHorizontal: 10,
							height: 28,
							borderRadius: 7,
							backgroundColor: ui().control,
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return (() => {
							const __nsh_hv7 = element("text");
							bindProp(__nsh_hv7, "style", () => ({
								fontSize: 12,
								fontWeight: "600",
								color: ui().text
							}));
							const __nsh_hv8 = text("Done");
							append(__nsh_hv7, __nsh_hv8);
							return __nsh_hv7;
						})();
					}
				}) : null);
				append(__nsh_hv2, __nsh_hv3);
				append(__nsh_hv2, __nsh_hv5);
				const __nsh_hv9 = element("scroll");
				prop(__nsh_hv9, "scrollbar", false);
				prop(__nsh_hv9, "style", { flex: 1 });
				const __nsh_hv10 = element("view");
				prop(__nsh_hv10, "style", {
					flexDirection: "column",
					gap: 3
				});
				insert(__nsh_hv10, () => tracks().map((t, idx) => component(Button, {
					get key() {
						return t.path;
					},
					onPress: () => {
						selectTrack(idx);
						if (compact) {
							showSidebar.set(false);
							syncSubsurfaceRect(true);
						}
					},
					get hoverStyle() {
						return { backgroundColor: idx === currentIdx() ? ui().accent : ui().hoverSubtle };
					},
					get activeStyle() {
						return {
							backgroundColor: idx === currentIdx() ? ui().accent : ui().activeSubtle,
							opacity: .86
						};
					},
					get style() {
						return {
							paddingVertical: 8,
							paddingHorizontal: 9,
							borderRadius: 9,
							backgroundColor: idx === currentIdx() ? ui().accent : "transparent",
							flexDirection: "row",
							alignItems: "center",
							gap: 10
						};
					},
					get children() {
						return [(() => {
							const __nsh_hv11 = element("view");
							bindProp(__nsh_hv11, "style", () => ({
								width: 28,
								height: 28,
								borderRadius: 7,
								backgroundColor: idx === currentIdx() ? ui().onAccentBadgeBg : ui().badgeBg,
								alignItems: "center",
								justifyContent: "center"
							}));
							insert(__nsh_hv11, () => idx === currentIdx() && playing() ? (() => {
								const __nsh_hv12 = element("image");
								bindProp(__nsh_hv12, "src", () => ICONS.waves);
								bindProp(__nsh_hv12, "style", () => ({
									width: 15,
									height: 15,
									tintColor: ui().onAccent
								}));
								return __nsh_hv12;
							})() : (() => {
								const __nsh_hv13 = element("text");
								bindProp(__nsh_hv13, "style", () => ({
									fontSize: 13,
									fontWeight: "600",
									color: idx === currentIdx() ? ui().onAccent : ui().secondary
								}));
								insert(__nsh_hv13, `${idx + 1 < 10 ? "0" : ""}${idx + 1}`);
								return __nsh_hv13;
							})());
							return __nsh_hv11;
						})(), (() => {
							const __nsh_hv14 = element("view");
							prop(__nsh_hv14, "style", {
								flex: 1,
								flexDirection: "column",
								gap: 1
							});
							const __nsh_hv15 = element("text");
							prop(__nsh_hv15, "numberOfLines", 1);
							bindProp(__nsh_hv15, "style", () => ({
								fontSize: 15,
								fontWeight: idx === currentIdx() ? "600" : "500",
								color: idx === currentIdx() ? ui().onAccent : ui().text
							}));
							insert(__nsh_hv15, () => t.title);
							const __nsh_hv16 = element("text");
							prop(__nsh_hv16, "numberOfLines", 1);
							bindProp(__nsh_hv16, "style", () => ({
								fontSize: 13,
								color: idx === currentIdx() ? ui().onAccentSub : ui().secondary
							}));
							insert(__nsh_hv16, () => t.artist);
							append(__nsh_hv14, __nsh_hv15);
							append(__nsh_hv14, __nsh_hv16);
							return __nsh_hv14;
						})()];
					}
				})));
				append(__nsh_hv9, __nsh_hv10);
				const __nsh_hv17 = element("view");
				bindProp(__nsh_hv17, "style", () => ({
					marginTop: 8,
					paddingTop: 10,
					paddingHorizontal: 10,
					borderTopWidth: 1,
					borderColor: ui().hairline,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between"
				}));
				const __nsh_hv18 = element("text");
				bindProp(__nsh_hv18, "style", () => ({
					fontSize: 13,
					color: ui().muted
				}));
				const __nsh_hv19 = text("Output");
				append(__nsh_hv18, __nsh_hv19);
				const __nsh_hv20 = element("text");
				bindProp(__nsh_hv20, "style", () => ({
					fontSize: 13,
					fontWeight: "500",
					color: ui().secondary
				}));
				insert(__nsh_hv20, () => `${Math.round(sampleRate() / 1e3)} kHz · MP3`);
				append(__nsh_hv17, __nsh_hv18);
				append(__nsh_hv17, __nsh_hv20);
				append(__nsh_hv1, __nsh_hv2);
				append(__nsh_hv1, __nsh_hv9);
				append(__nsh_hv1, __nsh_hv17);
				return __nsh_hv1;
			})();
		}, () => {
			if (vp.width() < 740 && showSidebar()) return null;
			const compactBar = vp.width() < 620;
			const narrowHeader = vp.width() < 520;
			return (() => {
				const __nsh_hv21 = element("view");
				prop(__nsh_hv21, "style", {
					flex: 1,
					minWidth: 0,
					height: "100%",
					flexDirection: "column"
				});
				const __nsh_hv22 = element("view");
				bindProp(__nsh_hv22, "style", () => ({
					height: TOP_H,
					paddingHorizontal: narrowHeader ? 10 : 16,
					backgroundColor: ui().bar,
					borderBottomWidth: 1,
					borderColor: ui().hairline,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between",
					gap: 8
				}));
				const __nsh_hv23 = element("view");
				prop(__nsh_hv23, "style", {
					flex: 1,
					minWidth: 0,
					flexDirection: "row",
					alignItems: "center",
					gap: narrowHeader ? 8 : 12
				});
				const __nsh_hv25 = element("view");
				prop(__nsh_hv25, "style", {
					flex: 1,
					minWidth: 0,
					flexDirection: "row",
					alignItems: "center",
					gap: 6
				});
				const __nsh_hv26 = element("text");
				prop(__nsh_hv26, "numberOfLines", 1);
				bindProp(__nsh_hv26, "style", () => ({
					fontSize: narrowHeader ? 14 : 16,
					fontWeight: "600",
					color: ui().text
				}));
				insert(__nsh_hv26, () => tracks()[currentIdx()]?.title ?? "Music");
				append(__nsh_hv25, __nsh_hv26);
				insert(__nsh_hv25, () => !narrowHeader ? [(() => {
					const __nsh_hv27 = element("text");
					bindProp(__nsh_hv27, "style", () => ({
						fontSize: 14,
						color: ui().muted
					}));
					const __nsh_hv28 = text("·");
					append(__nsh_hv27, __nsh_hv28);
					return __nsh_hv27;
				})(), (() => {
					const __nsh_hv29 = element("text");
					prop(__nsh_hv29, "numberOfLines", 1);
					bindProp(__nsh_hv29, "style", () => ({
						fontSize: 14,
						color: ui().secondary
					}));
					insert(__nsh_hv29, () => tracks()[currentIdx()]?.artist ?? "EwokOS Audio");
					return __nsh_hv29;
				})()] : null);
				append(__nsh_hv23, __nsh_hv25);
				insert(__nsh_hv23, component(Button, {
					onPress: toggleSidebar,
					get hoverStyle() {
						return { backgroundColor: ui().controlHover };
					},
					get activeStyle() {
						return { backgroundColor: ui().controlActive };
					},
					get style() {
						return {
							width: 36,
							height: 32,
							borderRadius: 7,
							backgroundColor: showSidebar() ? ui().control : "transparent",
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return (() => {
							const __nsh_hv24 = element("image");
							bindProp(__nsh_hv24, "src", () => ICONS.sidebar);
							bindProp(__nsh_hv24, "style", () => ({
								width: 16,
								height: 16,
								tintColor: ui().icon
							}));
							return __nsh_hv24;
						})();
					}
				}), __nsh_hv25);
				const __nsh_hv30 = element("view");
				bindProp(__nsh_hv30, "style", () => ({
					flexDirection: "row",
					alignItems: "center",
					backgroundColor: ui().surface,
					borderWidth: 1,
					borderColor: ui().hairline,
					borderRadius: 8,
					padding: 2,
					gap: 2
				}));
				insert(__nsh_hv30, () => MODES.map((m) => component(Button, {
					get key() {
						return m.id;
					},
					onPress: () => setMode(m.id),
					get hoverStyle() {
						return { backgroundColor: visMode() === m.id ? ui().controlHover : ui().hoverSubtle };
					},
					get activeStyle() {
						return { backgroundColor: ui().controlActive };
					},
					get style() {
						return {
							height: 32,
							paddingHorizontal: narrowHeader ? 8 : 14,
							borderRadius: 7,
							backgroundColor: visMode() === m.id ? ui().control : "transparent",
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return (() => {
							const __nsh_hv31 = element("text");
							bindProp(__nsh_hv31, "style", () => ({
								fontSize: narrowHeader ? 11 : 13,
								fontWeight: visMode() === m.id ? "600" : "500",
								color: visMode() === m.id ? ui().text : ui().secondary
							}));
							insert(__nsh_hv31, () => m.label);
							return __nsh_hv31;
						})();
					}
				})));
				append(__nsh_hv22, __nsh_hv23);
				append(__nsh_hv22, __nsh_hv30);
				const __nsh_hv32 = element("view");
				bindProp(__nsh_hv32, "style", () => ({
					flex: 1,
					backgroundColor: ui().stage
				}));
				const __nsh_hv33 = element("view");
				bindProp(__nsh_hv33, "style", () => ({
					height: BOTTOM_H,
					paddingHorizontal: 22,
					paddingTop: 6,
					paddingBottom: 14,
					borderTopWidth: 1,
					borderColor: ui().hairline,
					backgroundColor: ui().bar,
					flexDirection: "column",
					justifyContent: "space-between"
				}));
				const __nsh_hv34 = element("view");
				prop(__nsh_hv34, "style", {
					height: 26,
					flexDirection: "row",
					alignItems: "center",
					gap: 12
				});
				const __nsh_hv35 = element("text");
				bindProp(__nsh_hv35, "style", () => ({
					width: 56,
					fontSize: 13,
					color: ui().secondary
				}));
				insert(__nsh_hv35, () => formatTime(shownPosMs()));
				const __nsh_hv36 = element("view");
				prop(__nsh_hv36, "style", {
					flex: 1,
					height: 22,
					justifyContent: "center"
				});
				insert(__nsh_hv36, component(Slider, {
					get value() {
						return sliderProgress();
					},
					min: 0,
					max: 1e3,
					step: 1,
					onChange: ({ value }) => {
						if (typeof value === "number") scrubVal.set(value);
					},
					onChangeEnd: ({ value }) => {
						scrubVal.set(null);
						if (typeof value === "number") seekToRatio(value / 1e3);
					},
					trackStyle: {
						height: 20,
						justifyContent: "center"
					},
					get indicatorStyle() {
						return {
							height: 4,
							borderRadius: 2,
							backgroundColor: ui().sliderTrack
						};
					},
					get rangeStyle() {
						return {
							height: 4,
							borderRadius: 2,
							backgroundColor: ui().accent
						};
					},
					thumbStyle: {
						width: 12,
						height: 12,
						borderRadius: 6,
						backgroundColor: "#ffffff",
						borderWidth: 1,
						borderColor: "#00000038"
					}
				}));
				const __nsh_hv37 = element("text");
				bindProp(__nsh_hv37, "style", () => ({
					width: 56,
					fontSize: 13,
					color: ui().secondary,
					textAlign: "right"
				}));
				insert(__nsh_hv37, () => formatTime(durationMs()));
				append(__nsh_hv34, __nsh_hv35);
				append(__nsh_hv34, __nsh_hv36);
				append(__nsh_hv34, __nsh_hv37);
				const __nsh_hv38 = element("view");
				prop(__nsh_hv38, "style", {
					height: 44,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between"
				});
				const __nsh_hv45 = element("view");
				prop(__nsh_hv45, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: compactBar ? 12 : 16
				});
				insert(__nsh_hv45, [
					component(Button, {
						onPress: () => stepTrack(-1),
						get hoverStyle() {
							return { backgroundColor: ui().hoverSubtle };
						},
						get activeStyle() {
							return { backgroundColor: ui().activeSubtle };
						},
						style: {
							width: 36,
							height: 36,
							borderRadius: 18,
							backgroundColor: "transparent",
							alignItems: "center",
							justifyContent: "center"
						},
						get children() {
							return (() => {
								const __nsh_hv46 = element("image");
								bindProp(__nsh_hv46, "src", () => ICONS.prev);
								bindProp(__nsh_hv46, "style", () => ({
									width: 17,
									height: 17,
									tintColor: ui().text
								}));
								return __nsh_hv46;
							})();
						}
					}),
					component(Button, {
						onPress: togglePlay,
						get hoverStyle() {
							return { backgroundColor: ui().playBgHover };
						},
						get activeStyle() {
							return { backgroundColor: ui().playBgActive };
						},
						get style() {
							return {
								width: 42,
								height: 42,
								borderRadius: 21,
								backgroundColor: ui().playBg,
								alignItems: "center",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv47 = element("image");
								bindProp(__nsh_hv47, "src", () => playing() ? ICONS.pause : ICONS.play);
								bindProp(__nsh_hv47, "style", () => ({
									width: 19,
									height: 19,
									tintColor: ui().playIcon
								}));
								return __nsh_hv47;
							})();
						}
					}),
					component(Button, {
						onPress: () => stepTrack(1),
						get hoverStyle() {
							return { backgroundColor: ui().hoverSubtle };
						},
						get activeStyle() {
							return { backgroundColor: ui().activeSubtle };
						},
						style: {
							width: 36,
							height: 36,
							borderRadius: 18,
							backgroundColor: "transparent",
							alignItems: "center",
							justifyContent: "center"
						},
						get children() {
							return (() => {
								const __nsh_hv48 = element("image");
								bindProp(__nsh_hv48, "src", () => ICONS.next);
								bindProp(__nsh_hv48, "style", () => ({
									width: 17,
									height: 17,
									tintColor: ui().text
								}));
								return __nsh_hv48;
							})();
						}
					})
				]);
				const __nsh_hv49 = element("view");
				prop(__nsh_hv49, "style", {
					width: compactBar ? 136 : 170,
					flexDirection: "row",
					alignItems: "center",
					gap: 6
				});
				const __nsh_hv51 = element("view");
				prop(__nsh_hv51, "style", {
					flex: 1,
					height: 20,
					justifyContent: "center"
				});
				insert(__nsh_hv51, component(Slider, {
					get value() {
						return volume();
					},
					min: 0,
					max: 100,
					step: 1,
					onChange: ({ value }) => {
						if (typeof value === "number") setVolume(value, false);
					},
					onChangeEnd: ({ value }) => {
						if (typeof value === "number") setVolume(value, true);
					},
					trackStyle: {
						height: 20,
						justifyContent: "center"
					},
					get indicatorStyle() {
						return {
							height: 4,
							borderRadius: 2,
							backgroundColor: ui().sliderTrack
						};
					},
					get rangeStyle() {
						return {
							height: 4,
							borderRadius: 2,
							backgroundColor: ui().sliderVol
						};
					},
					thumbStyle: {
						width: 12,
						height: 12,
						borderRadius: 6,
						backgroundColor: "#ffffff",
						borderWidth: 1,
						borderColor: "#00000038"
					}
				}));
				const __nsh_hv52 = element("text");
				bindProp(__nsh_hv52, "style", () => ({
					width: 46,
					fontSize: 13,
					color: ui().muted,
					textAlign: "right"
				}));
				insert(__nsh_hv52, () => `${volume()}%`);
				append(__nsh_hv49, __nsh_hv51);
				append(__nsh_hv49, __nsh_hv52);
				insert(__nsh_hv49, component(Button, {
					onPress: toggleMute,
					get hoverStyle() {
						return { backgroundColor: ui().hoverSubtle };
					},
					get activeStyle() {
						return { backgroundColor: ui().activeSubtle };
					},
					get style() {
						return {
							width: 28,
							height: 28,
							borderRadius: 7,
							backgroundColor: volume() <= 0 ? "#ff453a20" : "transparent",
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return (() => {
							const __nsh_hv50 = element("image");
							bindProp(__nsh_hv50, "src", () => volume() <= 0 ? ICONS.volMute : volume() < 50 ? ICONS.volLow : ICONS.volHigh);
							bindProp(__nsh_hv50, "style", () => ({
								width: 16,
								height: 16,
								tintColor: volume() <= 0 ? void 0 : ui().icon
							}));
							return __nsh_hv50;
						})();
					}
				}), __nsh_hv51);
				append(__nsh_hv38, __nsh_hv45);
				append(__nsh_hv38, __nsh_hv49);
				insert(__nsh_hv38, () => !compactBar ? (() => {
					const __nsh_hv39 = element("view");
					prop(__nsh_hv39, "style", {
						width: 170,
						flexDirection: "row",
						alignItems: "center",
						gap: 8
					});
					const __nsh_hv40 = element("view");
					bindProp(__nsh_hv40, "style", () => ({
						width: 30,
						height: 30,
						borderRadius: 7,
						backgroundColor: ui().accent,
						alignItems: "center",
						justifyContent: "center"
					}));
					const __nsh_hv41 = element("image");
					bindProp(__nsh_hv41, "src", () => ICONS.waves);
					bindProp(__nsh_hv41, "style", () => ({
						width: 15,
						height: 15,
						tintColor: ui().onAccent
					}));
					append(__nsh_hv40, __nsh_hv41);
					const __nsh_hv42 = element("view");
					prop(__nsh_hv42, "style", {
						flex: 1,
						flexDirection: "column",
						gap: 1
					});
					const __nsh_hv43 = element("text");
					prop(__nsh_hv43, "numberOfLines", 1);
					bindProp(__nsh_hv43, "style", () => ({
						fontSize: 14,
						fontWeight: "600",
						color: ui().text
					}));
					insert(__nsh_hv43, () => tracks()[currentIdx()]?.title ?? "Music");
					const __nsh_hv44 = element("text");
					prop(__nsh_hv44, "numberOfLines", 1);
					bindProp(__nsh_hv44, "style", () => ({
						fontSize: 12,
						color: ui().muted
					}));
					insert(__nsh_hv44, () => `${bitrateKbps()} kbps · ${playing() ? "Playing" : "Paused"}`);
					append(__nsh_hv42, __nsh_hv43);
					append(__nsh_hv42, __nsh_hv44);
					append(__nsh_hv39, __nsh_hv40);
					append(__nsh_hv39, __nsh_hv42);
					return __nsh_hv39;
				})() : null, __nsh_hv45);
				append(__nsh_hv33, __nsh_hv34);
				append(__nsh_hv33, __nsh_hv38);
				append(__nsh_hv21, __nsh_hv22);
				append(__nsh_hv21, __nsh_hv32);
				append(__nsh_hv21, __nsh_hv33);
				return __nsh_hv21;
			})();
		}]);
		return __nsh_hv0;
	})();
}
mount(() => component(Window, {
	id: "main",
	transparent: true,
	defaultSize: {
		width: 820,
		height: 520
	},
	get children() {
		return App;
	}
}));

//#endregion