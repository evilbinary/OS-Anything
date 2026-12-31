import * as rt from "nsh:rt";
import { append, bindProp, clone, component, element, insert, prop, setup, template, text } from "nsh:rt";
import { host, mount, signal } from "nsh";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.finder\",\"name\":\"Finder\",\"version\":null,\"build\":null,\"development\":false}");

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
const __nsh_ht0 = template(["view", { style: { width: 4 } }]);
function svgUri(inner, viewBox = "0 0 24 24") {
	const svg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="${viewBox}" fill="none">${inner}</svg>`;
	return `data:image/svg+xml,${encodeURIComponent(svg)}`;
}
const ICONS = {
	chevronLeft: svgUri(`<path d="M15.2 5.2L8.4 12l6.8 6.8" stroke="#ffffff" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>`),
	chevronRight: svgUri(`<path d="M8.8 5.2L15.6 12l-6.8 6.8" stroke="#ffffff" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>`),
	arrowUp: svgUri(`<path d="M12 19V5.5M5.8 11.4L12 5.2l6.2 6.2" stroke="#ffffff" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"/>`),
	refresh: svgUri(`<path d="M19.5 12a7.5 7.5 0 1 1-2.1-5.2L19.5 9" stroke="#ffffff" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/><path d="M19.5 4.5V9H15" stroke="#ffffff" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>`),
	inspector: svgUri(`<rect x="3" y="4.5" width="18" height="15" rx="2.8" stroke="#ffffff" stroke-width="2.1"/><path d="M15 4.5v15" stroke="#ffffff" stroke-width="2.1"/>`),
	sortUp: svgUri(`<path d="M6.5 14.8L12 9.2l5.5 5.6" stroke="#ffffff" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>`),
	sortDown: svgUri(`<path d="M6.5 9.2L12 14.8l5.5-5.6" stroke="#ffffff" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>`)
};
function higFromTokens(t) {
	const light = t["--is-light"];
	const glass = t["--is-glass"];
	const mono = t["--is-pixel"];
	const acc = t["--color-accent"];
	return {
		isLight: light,
		windowBg: t["--bg-window"],
		toolbarBg: t["--bg-titlebar"],
		sidebarBg: t["--bg-sidebar"],
		inspectorBg: t["--bg-inspector"],
		groupBg: t["--bg-card"],
		fieldBg: t["--bg-field"],
		zebraBg: t["--bg-zebra"],
		controlBg: t["--bg-control"],
		controlHover: t["--bg-control-hover"],
		controlActive: t["--bg-control-active"],
		rowHover: t["--bg-hover"],
		separator: t["--border-outer"],
		hairline: t["--border-hairline"],
		controlBorder: t["--border-control"],
		fieldBorder: t["--border-hairline"],
		label: t["--text-primary"],
		secondaryLabel: t["--text-secondary"],
		tertiaryLabel: t["--text-muted"],
		disabledLabel: t["--text-disabled"],
		blue: acc,
		blueHover: acc,
		blueActive: acc,
		onAccent: t["--text-on-accent"],
		onAccentSub: mono ? "#020A04CC" : "#e8f2ff",
		onAccentPill: mono ? "#020A0424" : "#ffffff2e",
		folderBlue: mono ? "#4DFF78" : light ? "#007aff" : "#38bdf8",
		folderFill: mono ? "#00FF4128" : light ? "#e3f0ff" : glass ? "#38bdf826" : "#1a334d",
		indigo: mono ? "#2CE85B" : light ? "#5856d6" : "#818cf8",
		indigoFill: mono ? "#00FF411E" : light ? "#ececff" : glass ? "#818cf826" : "#25244a",
		teal: mono ? "#6BFF8E" : light ? "#0a84a8" : "#2dd4bf",
		tealFill: mono ? "#00FF4122" : light ? "#e0f5fa" : glass ? "#2dd4bf26" : "#17333b",
		purple: mono ? "#1EC448" : light ? "#af52de" : "#c084fc",
		purpleFill: mono ? "#00FF4118" : light ? "#f5e8fc" : glass ? "#c084fc26" : "#351e45",
		green: t["--color-success"],
		greenFill: mono ? "#00FF4124" : light ? "#e3f6e8" : glass ? "#34d39926" : "#193322",
		orange: t["--color-warning"],
		orangeFill: mono ? "#80FF9E20" : light ? "#fff1de" : glass ? "#fbbf2426" : "#3b2a14",
		red: t["--color-danger"],
		redFill: mono ? "#00CC3624" : light ? "#ffe6e8" : glass ? "#fb718526" : "#3b1b1a",
		grayBadge: mono ? "#139436" : light ? "#8e8e93" : "#48484a",
		grayFill: mono ? "#00FF4112" : light ? "#eceef2" : glass ? "#ffffff16" : "#2c2c2e"
	};
}
const themeRev = signal(0);
let hig = higFromTokens(resolveTokens({}));
function applyTokens(tok) {
	hig = higFromTokens(tok);
	themeRev.set(themeRev() + 1);
}
function getFavorites() {
	return [
		{
			label: "EwokOS",
			path: "/",
			badge: "HD",
			color: hig.folderBlue,
			fill: hig.folderFill
		},
		{
			label: "Applications",
			path: "/apps",
			badge: "APP",
			color: hig.green,
			fill: hig.greenFill
		},
		{
			label: "Binaries",
			path: "/bin",
			badge: "BIN",
			color: hig.indigo,
			fill: hig.indigoFill
		},
		{
			label: "System",
			path: "/etc",
			badge: "CFG",
			color: hig.orange,
			fill: hig.orangeFill
		},
		{
			label: "Desk Config",
			path: "/etc/desk",
			badge: "UI",
			color: hig.teal,
			fill: hig.tealFill
		},
		{
			label: "Drivers",
			path: "/drivers",
			badge: "DRV",
			color: hig.purple,
			fill: hig.purpleFill
		},
		{
			label: "Resources",
			path: "/usr",
			badge: "USR",
			color: hig.green,
			fill: hig.greenFill
		}
	];
}
function getLocations() {
	return [{
		label: "Devices",
		path: "/dev",
		badge: "DEV",
		color: hig.secondaryLabel,
		fill: hig.grayFill
	}, {
		label: "Temporary",
		path: "/tmp",
		badge: "TMP",
		color: hig.secondaryLabel,
		fill: hig.grayFill
	}];
}
function joinPath(base, name) {
	if (base === "/" || base === "") return "/" + name;
	return base.endsWith("/") ? base + name : base + "/" + name;
}
function parentPath(path) {
	if (!path || path === "/") return "/";
	const trimmed = path.endsWith("/") ? path.slice(0, -1) : path;
	const idx = trimmed.lastIndexOf("/");
	if (idx <= 0) return "/";
	return trimmed.slice(0, idx);
}
function folderTitle(path) {
	if (!path || path === "/") return "EwokOS";
	const parts = path.split("/").filter(Boolean);
	return parts[parts.length - 1] ?? "EwokOS";
}
function breadcrumbs(path) {
	const out = [{
		label: "EwokOS",
		path: "/"
	}];
	if (!path || path === "/") return out;
	const parts = path.split("/").filter(Boolean);
	let acc = "";
	for (const part of parts) {
		acc += "/" + part;
		out.push({
			label: part,
			path: acc
		});
	}
	return out;
}
function formatBytes(bytes) {
	if (bytes < 0) return "--";
	if (bytes < 1024) return `${bytes} B`;
	if (bytes < 1048576) return `${(bytes / 1024).toFixed(1)} KB`;
	if (bytes < 1073741824) return `${(bytes / 1048576).toFixed(2)} MB`;
	return `${(bytes / 1073741824).toFixed(2)} GB`;
}
function formatMode(mode, kind) {
	const prefix = kind === "dir" ? "d" : kind === "link" ? "l" : kind === "char" ? "c" : kind === "block" ? "b" : kind === "pipe" ? "p" : "-";
	const perm = mode & 511;
	if (perm === 0) return `${prefix}---------`;
	const bits = (v) => `${v & 4 ? "r" : "-"}${v & 2 ? "w" : "-"}${v & 1 ? "x" : "-"}`;
	const oct = perm.toString(8).padStart(3, "0");
	return `${prefix}${bits(perm >> 6 & 7)}${bits(perm >> 3 & 7)}${bits(perm & 7)} (0${oct})`;
}
/** Native Desk GUI binaries under /bin (excludes pure CLI tools). */
const DESK_GUI_BINS = /* @__PURE__ */ new Set(["taskmgr"]);
/** Non-runnable asset/source file extensions inside /apps subtrees. */
const NON_EXEC_EXTS = [
	".json",
	".txt",
	".md",
	".conf",
	".cfg",
	".rd",
	".sh",
	".ttf",
	".otf",
	".png",
	".jpg",
	".jpeg",
	".svg",
	".gif",
	".bmp",
	".tsx",
	".ts",
	".jsx",
	".js",
	".xwl",
	".css",
	".html"
];
function isGuiExecutableFile(entry, dirPath) {
	if (entry.kind !== "file") return false;
	if (dirPath === "/bin") return DESK_GUI_BINS.has(entry.name);
	if (dirPath === "/apps" || dirPath.startsWith("/apps/")) {
		const lower = entry.name.toLowerCase();
		if (NON_EXEC_EXTS.some((ext) => lower.endsWith(ext))) return false;
		return (entry.mode & 73) !== 0 || !entry.name.includes(".");
	}
	return false;
}
function describeEntry(entry, dirPath, bundles) {
	if (entry.kind === "dir") {
		const full = joinPath(dirPath, entry.name);
		const bundle = bundles?.[full];
		if (bundle?.kind === "nsh") return {
			badge: "NSH",
			kindLabel: "NSH App",
			color: hig.orange,
			fill: hig.orangeFill
		};
		if (bundle?.kind === "native") return {
			badge: "APP",
			kindLabel: "EwokOS App",
			color: hig.green,
			fill: hig.greenFill
		};
		return {
			badge: "DIR",
			kindLabel: "Folder",
			color: hig.folderBlue,
			fill: hig.folderFill
		};
	}
	if (entry.kind === "char") return {
		badge: "CHR",
		kindLabel: "Character Device",
		color: hig.secondaryLabel,
		fill: hig.grayFill
	};
	if (entry.kind === "block") return {
		badge: "BLK",
		kindLabel: "Block Device",
		color: hig.secondaryLabel,
		fill: hig.grayFill
	};
	if (entry.kind === "pipe") return {
		badge: "PIP",
		kindLabel: "Named Pipe",
		color: hig.teal,
		fill: hig.tealFill
	};
	if (entry.kind === "link") return {
		badge: "LNK",
		kindLabel: "Symbolic Link",
		color: hig.teal,
		fill: hig.tealFill
	};
	const lower = entry.name.toLowerCase();
	if (lower.endsWith(".json")) return {
		badge: "JSON",
		kindLabel: "JSON Document",
		color: hig.orange,
		fill: hig.orangeFill
	};
	if (lower.endsWith(".rd") || lower.endsWith(".sh")) return {
		badge: "RD",
		kindLabel: "Init Script",
		color: hig.green,
		fill: hig.greenFill
	};
	if (lower.endsWith(".ttf") || lower.endsWith(".otf")) return {
		badge: "TTF",
		kindLabel: "TrueType Font",
		color: hig.purple,
		fill: hig.purpleFill
	};
	if (lower.endsWith(".png") || lower.endsWith(".jpg") || lower.endsWith(".svg")) return {
		badge: "IMG",
		kindLabel: "Image Asset",
		color: hig.teal,
		fill: hig.tealFill
	};
	if (lower.endsWith(".txt") || lower.endsWith(".md") || lower.endsWith(".conf") || lower.endsWith(".cfg")) return {
		badge: "TXT",
		kindLabel: "Plain Text",
		color: hig.green,
		fill: hig.greenFill
	};
	if (dirPath === "/bin" || dirPath === "/drivers" || dirPath.startsWith("/bin/") || dirPath.startsWith("/drivers/") || (entry.mode & 73) !== 0) return {
		badge: "BIN",
		kindLabel: "EwokOS Executable",
		color: hig.indigo,
		fill: hig.indigoFill
	};
	return {
		badge: "DOC",
		kindLabel: "Document",
		color: hig.secondaryLabel,
		fill: hig.grayFill
	};
}
function ToolbarIconButton(props) {
	const iconSize = props.size ?? 15;
	return (() => {
		const __nsh_hv0 = element("view");
		prop(__nsh_hv0, "role", "button");
		prop(__nsh_hv0, "onPress", () => {
			if (!props.disabled) props.onPress();
		});
		bindProp(__nsh_hv0, "style", () => ({
			height: 28,
			width: props.width ?? 30,
			borderRadius: 6,
			backgroundColor: props.active ? hig.blue : hig.controlBg,
			borderWidth: 1,
			borderColor: props.active ? hig.blue : hig.controlBorder,
			alignItems: "center",
			justifyContent: "center",
			opacity: props.disabled ? .42 : 1
		}));
		bindProp(__nsh_hv0, "hoverStyle", () => props.disabled ? void 0 : { backgroundColor: props.active ? hig.blueHover : hig.controlHover });
		bindProp(__nsh_hv0, "activeStyle", () => props.disabled ? void 0 : { backgroundColor: props.active ? hig.blueActive : hig.controlActive });
		const __nsh_hv1 = element("image");
		bindProp(__nsh_hv1, "src", () => props.icon);
		bindProp(__nsh_hv1, "style", () => ({
			width: iconSize,
			height: iconSize,
			tintColor: props.disabled ? hig.disabledLabel : props.active ? hig.onAccent : hig.label
		}));
		append(__nsh_hv0, __nsh_hv1);
		return __nsh_hv0;
	})();
}
function InspectorRow(props) {
	return (() => {
		const __nsh_hv2 = element("view");
		bindProp(__nsh_hv2, "style", () => ({
			flexDirection: "row",
			justifyContent: "space-between",
			alignItems: "center",
			paddingHorizontal: 10,
			paddingVertical: 7,
			gap: 8,
			borderBottomWidth: props.last ? 0 : 1,
			borderBottomColor: hig.hairline
		}));
		const __nsh_hv3 = element("text");
		bindProp(__nsh_hv3, "style", () => ({
			fontSize: 12,
			color: hig.tertiaryLabel
		}));
		insert(__nsh_hv3, () => props.label);
		const __nsh_hv4 = element("text");
		prop(__nsh_hv4, "numberOfLines", 1);
		bindProp(__nsh_hv4, "style", () => ({
			fontSize: 12,
			fontWeight: "500",
			color: hig.label
		}));
		insert(__nsh_hv4, () => props.value);
		append(__nsh_hv2, __nsh_hv3);
		append(__nsh_hv2, __nsh_hv4);
		return __nsh_hv2;
	})();
}
function FinderApp() {
	const currentPath = signal("/");
	const history = signal(["/"]);
	const historyIndex = signal(0);
	const entries = signal([]);
	const loading = signal(true);
	const errorMsg = signal(null);
	const connected = signal(false);
	const searchQuery = signal("");
	const searchFocused = signal(false);
	const sortKey = signal("name");
	const sortAsc = signal(true);
	const showInspector = signal(true);
	const selectedName = signal(null);
	const previewPath = signal(null);
	const previewLoading = signal(false);
	const previewData = signal(null);
	const appBundles = signal({});
	const launchStatus = signal(null);
	let listReqSeq = 0;
	let previewReqSeq = 0;
	let statusSeq = 0;
	function showLaunchStatus(msg) {
		const seq = ++statusSeq;
		launchStatus.set(msg);
		setTimeout(() => {
			if (seq === statusSeq) launchStatus.set(null);
		}, 3e3);
	}
	function resolveLaunch(entry, dir) {
		const full = joinPath(dir, entry.name);
		if (entry.kind === "dir") return appBundles()[full] ?? null;
		if (isGuiExecutableFile(entry, dir)) return {
			kind: "native",
			app: full,
			label: entry.name
		};
		return null;
	}
	function launchApp(spec) {
		if (!host.available()) return;
		showLaunchStatus(`Opening ${spec.label}...`);
		host.call("ewok.sys.launch", { path: spec.app }).then(() => {
			showLaunchStatus(`Launched ${spec.label}`);
		}).catch((err) => {
			showLaunchStatus(`Launch failed: ${err?.message ?? spec.label}`);
		});
	}
	/** Detect NSH (`nsh.json`) and native EwokOS app bundles (`/apps/<name>/<name>`) under `/apps`. */
	function probeAppBundles(dir, list, req) {
		if (dir !== "/apps" || !host.available()) return;
		const dirs = list.filter((e) => e.kind === "dir" && e.name !== "desktop");
		for (const d of dirs) {
			const full = joinPath(dir, d.name);
			if (appBundles()[full]) continue;
			host.call("ewok.fs.list", { path: full }).then((res) => {
				if (req !== listReqSeq) return;
				const kids = Array.isArray(res?.entries) ? res.entries : [];
				let spec = null;
				if (kids.some((k) => k.kind === "file" && k.name === "nsh.json")) spec = {
					kind: "nsh",
					app: `nsh:${full}`,
					label: d.name
				};
				else {
					const bin = kids.find((k) => k.kind === "file" && k.name === d.name);
					if (bin) spec = {
						kind: "native",
						app: joinPath(full, bin.name),
						label: d.name
					};
				}
				if (spec) appBundles.set({
					...appBundles(),
					[full]: spec
				});
			}).catch(() => {});
		}
	}
	function loadPreview(entry, dir) {
		if (!entry) {
			previewPath.set(null);
			previewData.set(null);
			previewLoading.set(false);
			return;
		}
		const full = joinPath(dir, entry.name);
		previewPath.set(full);
		if (entry.kind !== "file") {
			previewData.set(null);
			previewLoading.set(false);
			return;
		}
		if (!host.available()) {
			previewData.set(null);
			previewLoading.set(false);
			return;
		}
		const req = ++previewReqSeq;
		previewLoading.set(true);
		previewData.set(null);
		host.call("ewok.fs.read", {
			path: full,
			max: 6144
		}).then((res) => {
			if (req !== previewReqSeq) return;
			previewData.set(res);
			previewLoading.set(false);
		}).catch((err) => {
			if (req !== previewReqSeq) return;
			previewData.set({
				ok: false,
				path: full,
				error: err?.message ?? "Failed to read file"
			});
			previewLoading.set(false);
		});
	}
	function loadDir(path, recordHistory) {
		const normalized = path && path.startsWith("/") ? path : "/";
		currentPath.set(normalized);
		searchQuery.set("");
		selectedName.set(null);
		previewPath.set(null);
		previewData.set(null);
		previewLoading.set(false);
		if (recordHistory) {
			const idx = historyIndex();
			const nextHist = history().slice(0, idx + 1);
			if (nextHist[nextHist.length - 1] !== normalized) {
				nextHist.push(normalized);
				history.set(nextHist);
				historyIndex.set(nextHist.length - 1);
			}
		}
		if (!host.available()) {
			loading.set(false);
			connected.set(false);
			errorMsg.set("Waiting for EwokOS VFS host connection...");
			entries.set([]);
			return;
		}
		const req = ++listReqSeq;
		loading.set(true);
		errorMsg.set(null);
		host.call("ewok.fs.list", { path: normalized }).then((res) => {
			if (req !== listReqSeq) return;
			connected.set(true);
			loading.set(false);
			const data = res;
			if (!data || !data.ok) {
				errorMsg.set(data?.error ?? "Unable to open folder");
				entries.set([]);
				return;
			}
			const list = Array.isArray(data.entries) ? data.entries : [];
			entries.set(list);
			probeAppBundles(normalized, list, req);
		}).catch((err) => {
			if (req !== listReqSeq) return;
			loading.set(false);
			errorMsg.set(err?.message ?? "VFS request failed");
			entries.set([]);
		});
	}
	function goBack() {
		const idx = historyIndex();
		if (idx <= 0) return;
		const nextIdx = idx - 1;
		historyIndex.set(nextIdx);
		loadDir(history()[nextIdx], false);
	}
	function goForward() {
		const hist = history();
		const idx = historyIndex();
		if (idx + 1 >= hist.length) return;
		const nextIdx = idx + 1;
		historyIndex.set(nextIdx);
		loadDir(hist[nextIdx], false);
	}
	function goUp() {
		const cur = currentPath();
		if (cur === "/") return;
		loadDir(parentPath(cur), true);
	}
	function toggleSort(key) {
		if (sortKey() === key) sortAsc.set(!sortAsc());
		else {
			sortKey.set(key);
			sortAsc.set(true);
		}
	}
	function filteredAndSorted() {
		const dir = currentPath();
		const q = searchQuery().trim().toLowerCase();
		const key = sortKey();
		const asc = sortAsc();
		const list = entries().filter((e) => {
			if (!q) return true;
			return e.name.toLowerCase().includes(q);
		});
		list.sort((a, b) => {
			const aDir = a.kind === "dir" ? 0 : 1;
			const bDir = b.kind === "dir" ? 0 : 1;
			if (aDir !== bDir) return aDir - bDir;
			let cmp = 0;
			if (key === "name") cmp = a.name.toLowerCase().localeCompare(b.name.toLowerCase());
			else if (key === "size") cmp = a.size - b.size;
			else {
				const bundles = appBundles();
				const ka = describeEntry(a, dir, bundles).kindLabel;
				const kb = describeEntry(b, dir, bundles).kindLabel;
				cmp = ka.localeCompare(kb) || a.name.toLowerCase().localeCompare(b.name.toLowerCase());
			}
			return asc ? cmp : -cmp;
		});
		return list;
	}
	function activateEntry(entry, dir) {
		const spec = resolveLaunch(entry, dir);
		if (spec) {
			launchApp(spec);
			return;
		}
		if (entry.kind === "dir") loadDir(joinPath(dir, entry.name), true);
	}
	function onRowPress(entry, e) {
		const dir = currentPath();
		if ((e?.clickCount ?? 1) >= 2) {
			activateEntry(entry, dir);
			return;
		}
		selectedName.set(entry.name);
		loadPreview(entry, dir);
	}
	function handleSearchSubmit(text) {
		if (typeof text === "string") searchQuery.set(text);
		const list = filteredAndSorted();
		if (list.length === 0) {
			selectedName.set(null);
			loadPreview(null, currentPath());
			return;
		}
		const dir = currentPath();
		const cur = list.find((e) => e.name === selectedName());
		if (list.length === 1 && list[0].kind === "dir") {
			loadDir(joinPath(dir, list[0].name), true);
			return;
		}
		const target = cur ?? list[0];
		selectedName.set(target.name);
		loadPreview(target, dir);
	}
	function handleKeyDown(e) {
		const key = e?.key ?? e?.code ?? "";
		if (key === "Escape") {
			if (searchQuery().length > 0) searchQuery.set("");
			return;
		}
		if (searchFocused()) return;
		const list = filteredAndSorted();
		if (key === "ArrowDown" || key === "ArrowUp") {
			if (list.length === 0) return;
			const curIdx = list.findIndex((item) => item.name === selectedName());
			const next = list[key === "ArrowDown" ? curIdx < 0 ? 0 : Math.min(list.length - 1, curIdx + 1) : curIdx <= 0 ? 0 : curIdx - 1];
			selectedName.set(next.name);
			loadPreview(next, currentPath());
			return;
		}
		if (key === "Enter") {
			const sel = list.find((item) => item.name === selectedName());
			if (sel) activateEntry(sel, currentPath());
			return;
		}
		if (key === "Backspace") goUp();
	}
	function selectSidebar(path) {
		if (currentPath() === path) loadDir(path, false);
		else loadDir(path, true);
	}
	createThemeStore({
		syncBackdrop: true,
		onChange: (tok) => applyTokens(tok)
	});
	const vp = createResponsive({
		defaultWidth: 960,
		defaultHeight: 580,
		onChange: (w) => {
			if (w < 860 && !inspectorUserToggled) showInspector.set(false);
			else if (w >= 920 && !inspectorUserToggled) showInspector.set(true);
		}
	});
	let inspectorUserToggled = false;
	const toggleInspector = () => {
		inspectorUserToggled = true;
		showInspector.set(!showInspector());
	};
	setupAppState({
		capture: () => ({
			cwd: currentPath(),
			selectedName: selectedName(),
			searchQuery: searchQuery(),
			sortAsc: sortAsc()
		}),
		restore: (st) => {
			if (typeof st.sortAsc === "boolean") sortAsc.set(st.sortAsc);
			if (typeof st.searchQuery === "string") searchQuery.set(st.searchQuery);
			if (typeof st.cwd === "string" && st.cwd.startsWith("/")) loadDir(st.cwd, false);
			if (typeof st.selectedName === "string") selectedName.set(st.selectedName);
		}
	});
	if (host.available()) host.on("ewok.connected", () => {
		connected.set(true);
		loadDir(currentPath(), false);
	});
	loadDir("/", false);
	return (() => {
		const __nsh_hv5 = element("view");
		bindProp(__nsh_hv5, "onLayout", () => vp.onLayout);
		prop(__nsh_hv5, "style", {
			flex: 1,
			width: "100%",
			height: "100%"
		});
		insert(__nsh_hv5, () => {
			themeRev();
			const compact = vp.width() < 680;
			const showKindCol = vp.width() >= 600;
			const sidebarW = vp.width() < 920 ? 156 : 176;
			const inspectorW = vp.width() < 920 ? 210 : 236;
			const fullWidthInspector = compact && showInspector();
			return (() => {
				const __nsh_hv6 = element("view");
				prop(__nsh_hv6, "onKeyDown", handleKeyDown);
				bindProp(__nsh_hv6, "style", () => ({
					flex: 1,
					flexDirection: "row",
					backgroundColor: hig.windowBg
				}));
				const __nsh_hv29 = element("view");
				bindProp(__nsh_hv29, "style", () => ({
					flex: 1,
					minWidth: 0,
					flexDirection: "column",
					backgroundColor: hig.windowBg
				}));
				const __nsh_hv30 = element("view");
				bindProp(__nsh_hv30, "style", () => ({
					backgroundColor: hig.toolbarBg,
					borderBottomWidth: 1,
					borderBottomColor: hig.separator,
					paddingHorizontal: compact ? 10 : 12,
					paddingVertical: compact ? 8 : 0,
					height: compact ? void 0 : 46,
					flexDirection: compact ? "column" : "row",
					alignItems: compact ? "stretch" : "center",
					justifyContent: "space-between",
					gap: 8
				}));
				const __nsh_hv31 = element("view");
				prop(__nsh_hv31, "style", {
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between",
					gap: 6
				});
				const __nsh_hv32 = element("view");
				prop(__nsh_hv32, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 6,
					flex: 1,
					minWidth: 0
				});
				const __nsh_hv33 = clone(__nsh_ht0);
				const __nsh_hv34 = element("text");
				prop(__nsh_hv34, "numberOfLines", 1);
				bindProp(__nsh_hv34, "style", () => ({
					fontSize: 15,
					fontWeight: "700",
					color: hig.label,
					flex: 1
				}));
				insert(__nsh_hv34, () => folderTitle(currentPath()));
				append(__nsh_hv32, __nsh_hv33);
				append(__nsh_hv32, __nsh_hv34);
				insert(__nsh_hv32, [
					() => component(ToolbarIconButton, {
						get icon() {
							return ICONS.chevronLeft;
						},
						size: 15,
						width: 30,
						get disabled() {
							return historyIndex() <= 0;
						},
						onPress: goBack
					}),
					!compact ? (() => component(ToolbarIconButton, {
						get icon() {
							return ICONS.chevronRight;
						},
						size: 15,
						width: 30,
						get disabled() {
							return historyIndex() + 1 >= history().length;
						},
						onPress: goForward
					})) : null,
					() => component(ToolbarIconButton, {
						get icon() {
							return ICONS.arrowUp;
						},
						size: 15,
						width: 30,
						get disabled() {
							return currentPath() === "/";
						},
						onPress: goUp
					})
				], __nsh_hv33);
				append(__nsh_hv31, __nsh_hv32);
				insert(__nsh_hv31, () => compact ? (() => {
					const __nsh_hv35 = element("view");
					prop(__nsh_hv35, "style", {
						flexDirection: "row",
						alignItems: "center",
						gap: 6
					});
					insert(__nsh_hv35, [component(ToolbarIconButton, {
						get icon() {
							return ICONS.refresh;
						},
						size: 15,
						width: 30,
						onPress: () => loadDir(currentPath(), false)
					}), () => component(ToolbarIconButton, {
						get icon() {
							return ICONS.inspector;
						},
						size: 15,
						width: 30,
						get active() {
							return showInspector();
						},
						onPress: toggleInspector
					})]);
					return __nsh_hv35;
				})() : null);
				const __nsh_hv36 = element("view");
				prop(__nsh_hv36, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 6
				});
				const __nsh_hv37 = element("input");
				bindProp(__nsh_hv37, "value", () => searchQuery());
				prop(__nsh_hv37, "onChange", ({ value }) => searchQuery.set(value));
				prop(__nsh_hv37, "onSubmit", ({ text }) => handleSearchSubmit(text));
				prop(__nsh_hv37, "onFocus", () => searchFocused.set(true));
				prop(__nsh_hv37, "onBlur", () => searchFocused.set(false));
				prop(__nsh_hv37, "placeholder", "Filter folder...");
				bindProp(__nsh_hv37, "style", () => ({
					flex: compact ? 1 : void 0,
					width: compact ? void 0 : vp.width() < 920 ? 132 : 176,
					height: 30,
					backgroundColor: hig.fieldBg,
					borderRadius: 6,
					borderWidth: 1,
					borderColor: hig.fieldBorder,
					paddingHorizontal: 9,
					fontSize: 13,
					color: hig.label
				}));
				append(__nsh_hv36, __nsh_hv37);
				insert(__nsh_hv36, [() => searchQuery().length > 0 ? (() => {
					const __nsh_hv38 = element("view");
					prop(__nsh_hv38, "role", "button");
					prop(__nsh_hv38, "accessibilityLabel", "Clear filter");
					prop(__nsh_hv38, "onPress", () => searchQuery.set(""));
					bindProp(__nsh_hv38, "style", () => ({
						width: 26,
						height: 26,
						borderRadius: 6,
						backgroundColor: hig.controlBg,
						borderWidth: 1,
						borderColor: hig.controlBorder,
						alignItems: "center",
						justifyContent: "center"
					}));
					bindProp(__nsh_hv38, "hoverStyle", () => ({ backgroundColor: hig.controlHover }));
					const __nsh_hv39 = element("text");
					bindProp(__nsh_hv39, "style", () => ({
						fontSize: 13,
						fontWeight: "600",
						color: hig.secondaryLabel
					}));
					const __nsh_hv40 = text("×");
					append(__nsh_hv39, __nsh_hv40);
					append(__nsh_hv38, __nsh_hv39);
					return __nsh_hv38;
				})() : null, () => !compact ? [component(ToolbarIconButton, {
					get icon() {
						return ICONS.refresh;
					},
					size: 15,
					width: 30,
					onPress: () => loadDir(currentPath(), false)
				}), () => component(ToolbarIconButton, {
					get icon() {
						return ICONS.inspector;
					},
					size: 15,
					width: 30,
					get active() {
						return showInspector();
					},
					onPress: toggleInspector
				})] : null]);
				append(__nsh_hv30, __nsh_hv31);
				append(__nsh_hv30, __nsh_hv36);
				insert(__nsh_hv30, () => compact ? (() => {
					const __nsh_hv41 = element("scroll");
					prop(__nsh_hv41, "horizontal", true);
					prop(__nsh_hv41, "scrollbar", false);
					prop(__nsh_hv41, "style", {
						width: "100%",
						height: 32
					});
					const __nsh_hv42 = element("view");
					prop(__nsh_hv42, "style", {
						flexDirection: "row",
						alignItems: "center",
						gap: 6,
						paddingRight: 8
					});
					insert(__nsh_hv42, () => [...getFavorites(), ...getLocations()].map((item) => {
						const active = currentPath() === item.path;
						return (() => {
							const __nsh_hv43 = element("view");
							bindProp(__nsh_hv43, "key", () => item.path);
							prop(__nsh_hv43, "role", "button");
							prop(__nsh_hv43, "onPress", () => {
								if (fullWidthInspector) showInspector.set(false);
								selectSidebar(item.path);
							});
							bindProp(__nsh_hv43, "style", () => ({
								paddingHorizontal: 10,
								height: 28,
								flexShrink: 0,
								borderRadius: 14,
								backgroundColor: active ? hig.blue : hig.controlBg,
								alignItems: "center",
								justifyContent: "center"
							}));
							const __nsh_hv44 = element("text");
							prop(__nsh_hv44, "numberOfLines", 1);
							bindProp(__nsh_hv44, "style", () => ({
								fontSize: 12,
								fontWeight: active ? "600" : "500",
								color: active ? hig.onAccent : hig.label
							}));
							insert(__nsh_hv44, () => item.label);
							append(__nsh_hv43, __nsh_hv44);
							return __nsh_hv43;
						})();
					}));
					append(__nsh_hv41, __nsh_hv42);
					return __nsh_hv41;
				})() : null);
				const __nsh_hv45 = element("view");
				prop(__nsh_hv45, "style", {
					flex: 1,
					flexDirection: "row",
					minWidth: 0
				});
				insert(__nsh_hv45, [() => !fullWidthInspector ? (() => {
					const __nsh_hv46 = element("view");
					prop(__nsh_hv46, "style", {
						flex: 1,
						minWidth: 0,
						flexDirection: "column"
					});
					const __nsh_hv47 = element("view");
					bindProp(__nsh_hv47, "style", () => ({
						height: 30,
						backgroundColor: hig.toolbarBg,
						borderBottomWidth: 1,
						borderBottomColor: hig.separator,
						paddingHorizontal: 14,
						flexDirection: "row",
						alignItems: "center"
					}));
					const __nsh_hv48 = element("view");
					prop(__nsh_hv48, "role", "button");
					prop(__nsh_hv48, "onPress", () => toggleSort("name"));
					prop(__nsh_hv48, "style", {
						flex: 1,
						flexDirection: "row",
						alignItems: "center",
						gap: 4
					});
					const __nsh_hv49 = element("text");
					bindProp(__nsh_hv49, "style", () => ({
						fontSize: 12,
						fontWeight: "600",
						color: hig.secondaryLabel
					}));
					const __nsh_hv50 = text("Name");
					append(__nsh_hv49, __nsh_hv50);
					append(__nsh_hv48, __nsh_hv49);
					insert(__nsh_hv48, () => sortKey() === "name" ? (() => {
						const __nsh_hv51 = element("image");
						bindProp(__nsh_hv51, "src", () => sortAsc() ? ICONS.sortUp : ICONS.sortDown);
						bindProp(__nsh_hv51, "style", () => ({
							width: 12,
							height: 12,
							tintColor: hig.secondaryLabel
						}));
						return __nsh_hv51;
					})() : null);
					const __nsh_hv56 = element("view");
					prop(__nsh_hv56, "role", "button");
					prop(__nsh_hv56, "onPress", () => toggleSort("size"));
					prop(__nsh_hv56, "style", {
						width: 74,
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "flex-end",
						gap: 4
					});
					const __nsh_hv57 = element("text");
					bindProp(__nsh_hv57, "style", () => ({
						fontSize: 12,
						fontWeight: "600",
						color: hig.secondaryLabel
					}));
					const __nsh_hv58 = text("Size");
					append(__nsh_hv57, __nsh_hv58);
					append(__nsh_hv56, __nsh_hv57);
					insert(__nsh_hv56, () => sortKey() === "size" ? (() => {
						const __nsh_hv59 = element("image");
						bindProp(__nsh_hv59, "src", () => sortAsc() ? ICONS.sortUp : ICONS.sortDown);
						bindProp(__nsh_hv59, "style", () => ({
							width: 12,
							height: 12,
							tintColor: hig.secondaryLabel
						}));
						return __nsh_hv59;
					})() : null);
					append(__nsh_hv47, __nsh_hv48);
					append(__nsh_hv47, __nsh_hv56);
					insert(__nsh_hv47, () => showKindCol ? (() => {
						const __nsh_hv52 = element("view");
						prop(__nsh_hv52, "role", "button");
						prop(__nsh_hv52, "onPress", () => toggleSort("kind"));
						prop(__nsh_hv52, "style", {
							width: 132,
							flexDirection: "row",
							alignItems: "center",
							gap: 4
						});
						const __nsh_hv53 = element("text");
						bindProp(__nsh_hv53, "style", () => ({
							fontSize: 12,
							fontWeight: "600",
							color: hig.secondaryLabel
						}));
						const __nsh_hv54 = text("Kind");
						append(__nsh_hv53, __nsh_hv54);
						append(__nsh_hv52, __nsh_hv53);
						insert(__nsh_hv52, () => sortKey() === "kind" ? (() => {
							const __nsh_hv55 = element("image");
							bindProp(__nsh_hv55, "src", () => sortAsc() ? ICONS.sortUp : ICONS.sortDown);
							bindProp(__nsh_hv55, "style", () => ({
								width: 12,
								height: 12,
								tintColor: hig.secondaryLabel
							}));
							return __nsh_hv55;
						})() : null);
						return __nsh_hv52;
					})() : null, __nsh_hv56);
					const __nsh_hv60 = element("scroll");
					prop(__nsh_hv60, "scrollbar", false);
					prop(__nsh_hv60, "style", {
						flex: 1,
						paddingHorizontal: 10,
						paddingVertical: 8
					});
					insert(__nsh_hv60, () => {
						if (loading()) return (() => {
							const __nsh_hv61 = element("view");
							prop(__nsh_hv61, "style", {
								paddingVertical: 44,
								alignItems: "center",
								justifyContent: "center",
								gap: 10
							});
							const __nsh_hv62 = element("text");
							bindProp(__nsh_hv62, "style", () => ({
								fontSize: 19,
								fontWeight: "600",
								color: hig.label
							}));
							const __nsh_hv63 = text("Reading EwokOS VFS...");
							append(__nsh_hv62, __nsh_hv63);
							const __nsh_hv64 = element("text");
							bindProp(__nsh_hv64, "style", () => ({
								fontSize: 16,
								color: hig.secondaryLabel
							}));
							insert(__nsh_hv64, () => currentPath());
							append(__nsh_hv61, __nsh_hv62);
							append(__nsh_hv61, __nsh_hv64);
							return __nsh_hv61;
						})();
						const err = errorMsg();
						if (err) return (() => {
							const __nsh_hv65 = element("view");
							bindProp(__nsh_hv65, "style", () => ({
								margin: 14,
								padding: 20,
								borderRadius: 12,
								backgroundColor: hig.redFill,
								borderWidth: 1,
								borderColor: hig.red,
								flexDirection: "column",
								gap: 8
							}));
							const __nsh_hv66 = element("text");
							bindProp(__nsh_hv66, "style", () => ({
								fontSize: 19,
								fontWeight: "600",
								color: hig.label
							}));
							const __nsh_hv67 = text("Cannot Open \"");
							const __nsh_hv68 = text("\"");
							append(__nsh_hv66, __nsh_hv67);
							append(__nsh_hv66, __nsh_hv68);
							insert(__nsh_hv66, () => currentPath(), __nsh_hv68);
							const __nsh_hv69 = element("text");
							bindProp(__nsh_hv69, "style", () => ({
								fontSize: 16,
								color: hig.secondaryLabel
							}));
							insert(__nsh_hv69, err);
							append(__nsh_hv65, __nsh_hv66);
							append(__nsh_hv65, __nsh_hv69);
							return __nsh_hv65;
						})();
						const list = filteredAndSorted();
						const dir = currentPath();
						const sel = selectedName();
						if (list.length === 0) return (() => {
							const __nsh_hv70 = element("view");
							prop(__nsh_hv70, "style", {
								paddingVertical: 52,
								alignItems: "center",
								justifyContent: "center",
								gap: 8
							});
							const __nsh_hv71 = element("text");
							bindProp(__nsh_hv71, "style", () => ({
								fontSize: 19,
								fontWeight: "600",
								color: hig.secondaryLabel
							}));
							insert(__nsh_hv71, () => searchQuery().trim() ? "No matching items" : "This folder is empty");
							const __nsh_hv72 = element("text");
							bindProp(__nsh_hv72, "style", () => ({
								fontSize: 16,
								color: hig.tertiaryLabel
							}));
							insert(__nsh_hv72, dir);
							append(__nsh_hv70, __nsh_hv71);
							append(__nsh_hv70, __nsh_hv72);
							return __nsh_hv70;
						})();
						return (() => {
							const __nsh_hv73 = element("view");
							prop(__nsh_hv73, "style", {
								flexDirection: "column",
								gap: 3
							});
							insert(__nsh_hv73, () => list.map((entry, idx) => {
								const selected = sel === entry.name;
								const vis = describeEntry(entry, dir, appBundles());
								const rowBg = selected ? hig.blue : idx % 2 === 1 ? hig.zebraBg : "transparent";
								return (() => {
									const __nsh_hv74 = element("view");
									prop(__nsh_hv74, "role", "button");
									prop(__nsh_hv74, "onPress", (e) => onRowPress(entry, e));
									prop(__nsh_hv74, "style", {
										height: 36,
										borderRadius: 7,
										paddingHorizontal: 8,
										backgroundColor: rowBg,
										flexDirection: "row",
										alignItems: "center"
									});
									bindProp(__nsh_hv74, "hoverStyle", () => selected ? void 0 : { backgroundColor: hig.rowHover });
									const __nsh_hv75 = element("view");
									prop(__nsh_hv75, "style", {
										flex: 1,
										minWidth: 0,
										overflow: "hidden",
										flexDirection: "row",
										alignItems: "center",
										gap: 9,
										paddingRight: 8
									});
									const __nsh_hv76 = element("view");
									bindProp(__nsh_hv76, "style", () => ({
										width: 38,
										height: 22,
										borderRadius: 5,
										backgroundColor: selected ? hig.onAccentPill : vis.fill,
										alignItems: "center",
										justifyContent: "center"
									}));
									const __nsh_hv77 = element("text");
									bindProp(__nsh_hv77, "style", () => ({
										fontSize: 10,
										fontWeight: "700",
										color: selected ? hig.onAccent : vis.color
									}));
									insert(__nsh_hv77, () => vis.badge);
									append(__nsh_hv76, __nsh_hv77);
									const __nsh_hv78 = element("text");
									prop(__nsh_hv78, "numberOfLines", 1);
									bindProp(__nsh_hv78, "style", () => ({
										fontSize: 13,
										fontWeight: selected || entry.kind === "dir" ? "600" : "400",
										color: selected ? hig.onAccent : hig.label
									}));
									insert(__nsh_hv78, () => entry.name);
									append(__nsh_hv75, __nsh_hv76);
									append(__nsh_hv75, __nsh_hv78);
									const __nsh_hv81 = element("view");
									prop(__nsh_hv81, "style", {
										width: 74,
										alignItems: "flex-end"
									});
									const __nsh_hv82 = element("text");
									prop(__nsh_hv82, "numberOfLines", 1);
									bindProp(__nsh_hv82, "style", () => ({
										fontSize: 12,
										color: selected ? hig.onAccentSub : hig.tertiaryLabel
									}));
									insert(__nsh_hv82, () => entry.kind === "dir" ? "--" : formatBytes(entry.size));
									append(__nsh_hv81, __nsh_hv82);
									append(__nsh_hv74, __nsh_hv75);
									append(__nsh_hv74, __nsh_hv81);
									insert(__nsh_hv74, () => showKindCol ? (() => {
										const __nsh_hv79 = element("view");
										prop(__nsh_hv79, "style", { width: 132 });
										const __nsh_hv80 = element("text");
										prop(__nsh_hv80, "numberOfLines", 1);
										bindProp(__nsh_hv80, "style", () => ({
											fontSize: 12,
											color: selected ? hig.onAccentSub : hig.secondaryLabel
										}));
										insert(__nsh_hv80, () => vis.kindLabel);
										append(__nsh_hv79, __nsh_hv80);
										return __nsh_hv79;
									})() : null, __nsh_hv81);
									return __nsh_hv74;
								})();
							}));
							return __nsh_hv73;
						})();
					});
					append(__nsh_hv46, __nsh_hv47);
					append(__nsh_hv46, __nsh_hv60);
					return __nsh_hv46;
				})() : null, () => {
					if (!showInspector()) return null;
					const dir = currentPath();
					const sel = selectedName();
					const entry = entries().find((e) => e.name === sel) ?? null;
					if (!entry) {
						const total = entries().length;
						const dirs = entries().filter((e) => e.kind === "dir").length;
						const files = total - dirs;
						return (() => {
							const __nsh_hv83 = element("view");
							bindProp(__nsh_hv83, "style", () => ({
								width: fullWidthInspector ? void 0 : inspectorW,
								flex: fullWidthInspector ? 1 : void 0,
								backgroundColor: hig.inspectorBg,
								borderLeftWidth: fullWidthInspector ? 0 : 1,
								borderLeftColor: hig.separator,
								padding: 14,
								flexDirection: "column",
								gap: 12
							}));
							const __nsh_hv84 = element("view");
							prop(__nsh_hv84, "style", {
								alignItems: "center",
								paddingTop: 6,
								gap: 7
							});
							const __nsh_hv85 = element("view");
							bindProp(__nsh_hv85, "style", () => ({
								width: 56,
								height: 46,
								borderRadius: 11,
								backgroundColor: hig.folderFill,
								borderWidth: 1,
								borderColor: hig.folderBlue,
								alignItems: "center",
								justifyContent: "center",
								boxShadow: "0 6 14 rgba(0, 0, 0, 0.25)"
							}));
							const __nsh_hv86 = element("text");
							bindProp(__nsh_hv86, "style", () => ({
								fontSize: 16,
								fontWeight: "700",
								color: hig.folderBlue
							}));
							const __nsh_hv87 = text("DIR");
							append(__nsh_hv86, __nsh_hv87);
							append(__nsh_hv85, __nsh_hv86);
							const __nsh_hv88 = element("text");
							bindProp(__nsh_hv88, "style", () => ({
								fontSize: 16,
								fontWeight: "700",
								color: hig.label
							}));
							insert(__nsh_hv88, () => folderTitle(dir));
							const __nsh_hv89 = element("text");
							bindProp(__nsh_hv89, "style", () => ({
								fontSize: 12,
								color: hig.secondaryLabel
							}));
							insert(__nsh_hv89, `${total} ${total === 1 ? "item" : "items"} · ${dirs} ${dirs === 1 ? "folder" : "folders"}, ${files} ${files === 1 ? "file" : "files"}`);
							append(__nsh_hv84, __nsh_hv85);
							append(__nsh_hv84, __nsh_hv88);
							append(__nsh_hv84, __nsh_hv89);
							const __nsh_hv90 = element("view");
							bindProp(__nsh_hv90, "style", () => ({
								backgroundColor: hig.groupBg,
								borderRadius: 10,
								borderWidth: 1,
								borderColor: hig.separator,
								flexDirection: "column"
							}));
							insert(__nsh_hv90, [
								component(InspectorRow, {
									label: "Kind",
									value: "Folder"
								}),
								component(InspectorRow, {
									label: "Where",
									value: dir
								}),
								component(InspectorRow, {
									label: "Filesystem",
									value: "EwokOS VFS",
									last: true
								})
							]);
							const __nsh_hv91 = element("text");
							bindProp(__nsh_hv91, "style", () => ({
								fontSize: 12,
								color: hig.tertiaryLabel,
								paddingHorizontal: 4
							}));
							const __nsh_hv92 = text("Select a file for live Quick Look preview, or double-click a folder to open it.");
							append(__nsh_hv91, __nsh_hv92);
							append(__nsh_hv83, __nsh_hv84);
							append(__nsh_hv83, __nsh_hv90);
							append(__nsh_hv83, __nsh_hv91);
							return __nsh_hv83;
						})();
					}
					const vis = describeEntry(entry, dir, appBundles());
					const launchSpec = resolveLaunch(entry, dir);
					const full = joinPath(dir, entry.name);
					const pv = previewData();
					const pvLoading = previewLoading();
					return (() => {
						const __nsh_hv93 = element("view");
						bindProp(__nsh_hv93, "style", () => ({
							width: fullWidthInspector ? void 0 : inspectorW,
							flex: fullWidthInspector ? 1 : void 0,
							backgroundColor: hig.inspectorBg,
							borderLeftWidth: fullWidthInspector ? 0 : 1,
							borderLeftColor: hig.separator,
							padding: 14,
							flexDirection: "column",
							gap: 10
						}));
						const __nsh_hv94 = element("view");
						prop(__nsh_hv94, "style", {
							alignItems: "center",
							gap: 6,
							paddingTop: 2
						});
						const __nsh_hv95 = element("view");
						bindProp(__nsh_hv95, "style", () => ({
							width: 54,
							height: 44,
							borderRadius: 11,
							backgroundColor: vis.fill,
							borderWidth: 1,
							borderColor: vis.color,
							alignItems: "center",
							justifyContent: "center",
							boxShadow: "0 6 14 rgba(0, 0, 0, 0.25)"
						}));
						const __nsh_hv96 = element("text");
						bindProp(__nsh_hv96, "style", () => ({
							fontSize: 15,
							fontWeight: "700",
							color: vis.color
						}));
						insert(__nsh_hv96, () => vis.badge);
						append(__nsh_hv95, __nsh_hv96);
						const __nsh_hv97 = element("text");
						prop(__nsh_hv97, "numberOfLines", 1);
						bindProp(__nsh_hv97, "style", () => ({
							fontSize: 15,
							fontWeight: "700",
							color: hig.label
						}));
						insert(__nsh_hv97, () => entry.name);
						const __nsh_hv98 = element("text");
						bindProp(__nsh_hv98, "style", () => ({
							fontSize: 12,
							color: hig.secondaryLabel
						}));
						insert(__nsh_hv98, () => entry.kind === "dir" ? vis.kindLabel : `${vis.kindLabel} · ${formatBytes(entry.size)}`);
						append(__nsh_hv94, __nsh_hv95);
						append(__nsh_hv94, __nsh_hv97);
						append(__nsh_hv94, __nsh_hv98);
						const __nsh_hv109 = element("view");
						bindProp(__nsh_hv109, "style", () => ({
							backgroundColor: hig.groupBg,
							borderRadius: 12,
							borderWidth: 1,
							borderColor: hig.separator,
							flexDirection: "column"
						}));
						insert(__nsh_hv109, [
							component(InspectorRow, {
								label: "Kind",
								get value() {
									return vis.kindLabel;
								}
							}),
							component(InspectorRow, {
								label: "Size",
								get value() {
									return entry.kind === "dir" ? "--" : formatBytes(entry.size);
								}
							}),
							component(InspectorRow, {
								label: "Mode",
								get value() {
									return formatMode(entry.mode, entry.kind);
								}
							}),
							component(InspectorRow, {
								label: "Path",
								value: full,
								last: true
							})
						]);
						append(__nsh_hv93, __nsh_hv94);
						append(__nsh_hv93, __nsh_hv109);
						insert(__nsh_hv93, () => launchSpec ? (() => {
							const __nsh_hv99 = element("view");
							prop(__nsh_hv99, "style", {
								flexDirection: "column",
								gap: 6
							});
							const __nsh_hv100 = element("view");
							prop(__nsh_hv100, "role", "button");
							prop(__nsh_hv100, "onPress", () => launchApp(launchSpec));
							bindProp(__nsh_hv100, "style", () => ({
								height: 32,
								borderRadius: 7,
								backgroundColor: hig.blue,
								alignItems: "center",
								justifyContent: "center"
							}));
							bindProp(__nsh_hv100, "hoverStyle", () => ({ backgroundColor: hig.blueHover }));
							bindProp(__nsh_hv100, "activeStyle", () => ({ backgroundColor: hig.blueActive }));
							const __nsh_hv101 = element("text");
							bindProp(__nsh_hv101, "style", () => ({
								fontSize: 13,
								fontWeight: "600",
								color: hig.onAccent
							}));
							const __nsh_hv102 = text("Open App");
							append(__nsh_hv101, __nsh_hv102);
							append(__nsh_hv100, __nsh_hv101);
							append(__nsh_hv99, __nsh_hv100);
							insert(__nsh_hv99, () => entry.kind === "dir" ? (() => {
								const __nsh_hv103 = element("view");
								prop(__nsh_hv103, "role", "button");
								prop(__nsh_hv103, "onPress", () => loadDir(full, true));
								bindProp(__nsh_hv103, "style", () => ({
									height: 28,
									borderRadius: 7,
									backgroundColor: hig.controlBg,
									borderWidth: 1,
									borderColor: hig.separator,
									alignItems: "center",
									justifyContent: "center"
								}));
								bindProp(__nsh_hv103, "hoverStyle", () => ({ backgroundColor: hig.controlHover }));
								bindProp(__nsh_hv103, "activeStyle", () => ({ backgroundColor: hig.controlActive }));
								const __nsh_hv104 = element("text");
								bindProp(__nsh_hv104, "style", () => ({
									fontSize: 12,
									fontWeight: "500",
									color: hig.label
								}));
								const __nsh_hv105 = text("Browse Files");
								append(__nsh_hv104, __nsh_hv105);
								append(__nsh_hv103, __nsh_hv104);
								return __nsh_hv103;
							})() : null);
							return __nsh_hv99;
						})() : entry.kind === "dir" ? (() => {
							const __nsh_hv106 = element("view");
							prop(__nsh_hv106, "role", "button");
							prop(__nsh_hv106, "onPress", () => loadDir(full, true));
							bindProp(__nsh_hv106, "style", () => ({
								height: 32,
								borderRadius: 7,
								backgroundColor: hig.blue,
								alignItems: "center",
								justifyContent: "center"
							}));
							bindProp(__nsh_hv106, "hoverStyle", () => ({ backgroundColor: hig.blueHover }));
							bindProp(__nsh_hv106, "activeStyle", () => ({ backgroundColor: hig.blueActive }));
							const __nsh_hv107 = element("text");
							bindProp(__nsh_hv107, "style", () => ({
								fontSize: 13,
								fontWeight: "600",
								color: hig.onAccent
							}));
							const __nsh_hv108 = text("Open Folder");
							append(__nsh_hv107, __nsh_hv108);
							append(__nsh_hv106, __nsh_hv107);
							return __nsh_hv106;
						})() : null, __nsh_hv109);
						insert(__nsh_hv93, () => entry.kind === "file" ? (() => {
							const __nsh_hv110 = element("view");
							prop(__nsh_hv110, "style", {
								flex: 1,
								flexDirection: "column",
								gap: 8
							});
							const __nsh_hv111 = element("view");
							prop(__nsh_hv111, "style", {
								flexDirection: "row",
								justifyContent: "space-between",
								alignItems: "center",
								paddingHorizontal: 2
							});
							const __nsh_hv112 = element("text");
							bindProp(__nsh_hv112, "style", () => ({
								fontSize: 16,
								fontWeight: "600",
								color: hig.secondaryLabel
							}));
							const __nsh_hv113 = text("Quick Look");
							append(__nsh_hv112, __nsh_hv113);
							append(__nsh_hv111, __nsh_hv112);
							insert(__nsh_hv111, () => pv?.truncated ? (() => {
								const __nsh_hv114 = element("text");
								bindProp(__nsh_hv114, "style", () => ({
									fontSize: 14,
									color: hig.orange
								}));
								const __nsh_hv115 = text("First 6 KB");
								append(__nsh_hv114, __nsh_hv115);
								return __nsh_hv114;
							})() : null);
							const __nsh_hv116 = element("scroll");
							prop(__nsh_hv116, "scrollbar", false);
							bindProp(__nsh_hv116, "style", () => ({
								flex: 1,
								backgroundColor: hig.fieldBg,
								borderRadius: 10,
								borderWidth: 1,
								borderColor: hig.separator,
								padding: 12
							}));
							insert(__nsh_hv116, () => pvLoading ? (() => {
								const __nsh_hv117 = element("text");
								bindProp(__nsh_hv117, "style", () => ({
									fontSize: 15,
									color: hig.tertiaryLabel
								}));
								const __nsh_hv118 = text("Loading preview...");
								append(__nsh_hv117, __nsh_hv118);
								return __nsh_hv117;
							})() : !pv ? (() => {
								const __nsh_hv119 = element("text");
								bindProp(__nsh_hv119, "style", () => ({
									fontSize: 15,
									color: hig.tertiaryLabel
								}));
								const __nsh_hv120 = text("No preview available.");
								append(__nsh_hv119, __nsh_hv120);
								return __nsh_hv119;
							})() : !pv.ok ? (() => {
								const __nsh_hv121 = element("text");
								bindProp(__nsh_hv121, "style", () => ({
									fontSize: 15,
									color: hig.orange
								}));
								insert(__nsh_hv121, () => pv.error ?? "Unable to preview file.");
								return __nsh_hv121;
							})() : pv.binary ? (() => {
								const __nsh_hv122 = element("view");
								prop(__nsh_hv122, "style", {
									flexDirection: "column",
									gap: 8
								});
								const __nsh_hv123 = element("text");
								bindProp(__nsh_hv123, "style", () => ({
									fontSize: 16,
									fontWeight: "600",
									color: hig.indigo
								}));
								insert(__nsh_hv123, () => pv.hex?.startsWith("7f 45 4c 46") ? "ELF Executable (aarch64)" : "Binary Data");
								const __nsh_hv124 = element("text");
								bindProp(__nsh_hv124, "style", () => ({
									fontSize: 14,
									color: hig.secondaryLabel
								}));
								const __nsh_hv125 = text("Header (48 bytes hex):");
								append(__nsh_hv124, __nsh_hv125);
								const __nsh_hv126 = element("text");
								bindProp(__nsh_hv126, "style", () => ({
									fontSize: 14,
									color: hig.label
								}));
								insert(__nsh_hv126, () => pv.hex ?? "");
								append(__nsh_hv122, __nsh_hv123);
								append(__nsh_hv122, __nsh_hv124);
								append(__nsh_hv122, __nsh_hv126);
								return __nsh_hv122;
							})() : (() => {
								const __nsh_hv127 = element("text");
								bindProp(__nsh_hv127, "style", () => ({
									fontSize: 15,
									color: hig.label
								}));
								insert(__nsh_hv127, () => pv.text && pv.text.length > 0 ? pv.text : "(empty file)");
								return __nsh_hv127;
							})());
							append(__nsh_hv110, __nsh_hv111);
							append(__nsh_hv110, __nsh_hv116);
							return __nsh_hv110;
						})() : entry.kind !== "dir" ? (() => {
							const __nsh_hv128 = element("view");
							bindProp(__nsh_hv128, "style", () => ({
								backgroundColor: hig.groupBg,
								borderRadius: 10,
								borderWidth: 1,
								borderColor: hig.separator,
								padding: 14
							}));
							const __nsh_hv129 = element("text");
							bindProp(__nsh_hv129, "style", () => ({
								fontSize: 15,
								color: hig.secondaryLabel
							}));
							const __nsh_hv130 = text("EwokOS kernel VFS node (");
							const __nsh_hv131 = text("). Direct read is skipped to avoid blocking device drivers.");
							append(__nsh_hv129, __nsh_hv130);
							append(__nsh_hv129, __nsh_hv131);
							insert(__nsh_hv129, () => entry.kind, __nsh_hv131);
							append(__nsh_hv128, __nsh_hv129);
							return __nsh_hv128;
						})() : null);
						return __nsh_hv93;
					})();
				}]);
				const __nsh_hv132 = element("view");
				bindProp(__nsh_hv132, "style", () => ({
					height: 32,
					backgroundColor: hig.sidebarBg,
					borderTopWidth: 1,
					borderTopColor: hig.separator,
					paddingHorizontal: 12,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between"
				}));
				const __nsh_hv133 = element("view");
				prop(__nsh_hv133, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 4
				});
				insert(__nsh_hv133, () => {
					const crumbs = breadcrumbs(currentPath());
					return crumbs.map((c, idx) => {
						const isLast = idx === crumbs.length - 1;
						return (() => {
							const __nsh_hv134 = element("view");
							prop(__nsh_hv134, "style", {
								flexDirection: "row",
								alignItems: "center",
								gap: 4
							});
							const __nsh_hv136 = element("view");
							prop(__nsh_hv136, "role", "button");
							prop(__nsh_hv136, "onPress", () => {
								if (!isLast) loadDir(c.path, true);
							});
							prop(__nsh_hv136, "style", {
								paddingHorizontal: 6,
								paddingVertical: 2,
								borderRadius: 5
							});
							bindProp(__nsh_hv136, "hoverStyle", () => isLast ? void 0 : { backgroundColor: hig.rowHover });
							const __nsh_hv137 = element("text");
							bindProp(__nsh_hv137, "style", () => ({
								fontSize: 12,
								fontWeight: isLast ? "600" : "400",
								color: isLast ? hig.label : hig.secondaryLabel
							}));
							insert(__nsh_hv137, () => c.label);
							append(__nsh_hv136, __nsh_hv137);
							append(__nsh_hv134, __nsh_hv136);
							insert(__nsh_hv134, () => idx > 0 ? (() => {
								const __nsh_hv135 = element("image");
								bindProp(__nsh_hv135, "src", () => ICONS.chevronRight);
								bindProp(__nsh_hv135, "style", () => ({
									width: 11,
									height: 11,
									tintColor: hig.tertiaryLabel
								}));
								return __nsh_hv135;
							})() : null, __nsh_hv136);
							return __nsh_hv134;
						})();
					});
				});
				const __nsh_hv138 = element("text");
				bindProp(__nsh_hv138, "style", () => ({
					fontSize: 12,
					color: hig.secondaryLabel
				}));
				insert(__nsh_hv138, () => {
					const msg = launchStatus();
					if (msg) return msg;
					const total = entries().length;
					const shown = filteredAndSorted().length;
					const dirs = entries().filter((e) => e.kind === "dir").length;
					if (searchQuery().trim()) return `${shown} of ${total} items`;
					return `${total} ${total === 1 ? "item" : "items"} · ${dirs} ${dirs === 1 ? "folder" : "folders"}`;
				});
				append(__nsh_hv132, __nsh_hv133);
				append(__nsh_hv132, __nsh_hv138);
				append(__nsh_hv29, __nsh_hv30);
				append(__nsh_hv29, __nsh_hv45);
				append(__nsh_hv29, __nsh_hv132);
				append(__nsh_hv6, __nsh_hv29);
				insert(__nsh_hv6, () => !compact ? (() => {
					const __nsh_hv7 = element("view");
					bindProp(__nsh_hv7, "style", () => ({
						width: sidebarW,
						backgroundColor: hig.sidebarBg,
						borderRightWidth: 1,
						borderRightColor: hig.separator,
						paddingTop: 12,
						paddingBottom: 12,
						paddingHorizontal: 8,
						flexDirection: "column",
						justifyContent: "space-between"
					}));
					const __nsh_hv8 = element("view");
					prop(__nsh_hv8, "style", {
						flexDirection: "column",
						gap: 14
					});
					const __nsh_hv9 = element("view");
					prop(__nsh_hv9, "style", {
						flexDirection: "column",
						gap: 2
					});
					const __nsh_hv10 = element("text");
					bindProp(__nsh_hv10, "style", () => ({
						fontSize: 11,
						fontWeight: "600",
						color: hig.tertiaryLabel,
						paddingHorizontal: 8,
						paddingBottom: 3
					}));
					const __nsh_hv11 = text("Favorites");
					append(__nsh_hv10, __nsh_hv11);
					append(__nsh_hv9, __nsh_hv10);
					insert(__nsh_hv9, () => {
						const cur = currentPath();
						return getFavorites().map((item) => {
							const active = cur === item.path;
							return (() => {
								const __nsh_hv12 = element("view");
								prop(__nsh_hv12, "role", "button");
								prop(__nsh_hv12, "onPress", () => selectSidebar(item.path));
								bindProp(__nsh_hv12, "style", () => ({
									flexDirection: "row",
									alignItems: "center",
									gap: 8,
									paddingHorizontal: 8,
									paddingVertical: 6,
									borderRadius: 7,
									backgroundColor: active ? hig.blue : "transparent"
								}));
								bindProp(__nsh_hv12, "hoverStyle", () => active ? void 0 : { backgroundColor: hig.rowHover });
								const __nsh_hv13 = element("view");
								bindProp(__nsh_hv13, "style", () => ({
									width: 34,
									height: 20,
									borderRadius: 5,
									backgroundColor: active ? hig.onAccentPill : item.fill,
									alignItems: "center",
									justifyContent: "center"
								}));
								const __nsh_hv14 = element("text");
								bindProp(__nsh_hv14, "style", () => ({
									fontSize: 10,
									fontWeight: "700",
									color: active ? hig.onAccent : item.color
								}));
								insert(__nsh_hv14, () => item.badge);
								append(__nsh_hv13, __nsh_hv14);
								const __nsh_hv15 = element("text");
								prop(__nsh_hv15, "numberOfLines", 1);
								bindProp(__nsh_hv15, "style", () => ({
									fontSize: 13,
									fontWeight: active ? "600" : "500",
									color: active ? hig.onAccent : hig.label
								}));
								insert(__nsh_hv15, () => item.label);
								append(__nsh_hv12, __nsh_hv13);
								append(__nsh_hv12, __nsh_hv15);
								return __nsh_hv12;
							})();
						});
					});
					const __nsh_hv16 = element("view");
					prop(__nsh_hv16, "style", {
						flexDirection: "column",
						gap: 2
					});
					const __nsh_hv17 = element("text");
					bindProp(__nsh_hv17, "style", () => ({
						fontSize: 11,
						fontWeight: "600",
						color: hig.tertiaryLabel,
						paddingHorizontal: 8,
						paddingBottom: 3
					}));
					const __nsh_hv18 = text("Locations");
					append(__nsh_hv17, __nsh_hv18);
					append(__nsh_hv16, __nsh_hv17);
					insert(__nsh_hv16, () => {
						const cur = currentPath();
						return getLocations().map((item) => {
							const active = cur === item.path;
							return (() => {
								const __nsh_hv19 = element("view");
								prop(__nsh_hv19, "role", "button");
								prop(__nsh_hv19, "onPress", () => selectSidebar(item.path));
								bindProp(__nsh_hv19, "style", () => ({
									flexDirection: "row",
									alignItems: "center",
									gap: 8,
									paddingHorizontal: 8,
									paddingVertical: 6,
									borderRadius: 7,
									backgroundColor: active ? hig.blue : "transparent"
								}));
								bindProp(__nsh_hv19, "hoverStyle", () => active ? void 0 : { backgroundColor: hig.rowHover });
								const __nsh_hv20 = element("view");
								bindProp(__nsh_hv20, "style", () => ({
									width: 34,
									height: 20,
									borderRadius: 5,
									backgroundColor: active ? hig.onAccentPill : item.fill,
									alignItems: "center",
									justifyContent: "center"
								}));
								const __nsh_hv21 = element("text");
								bindProp(__nsh_hv21, "style", () => ({
									fontSize: 10,
									fontWeight: "700",
									color: active ? hig.onAccent : item.color
								}));
								insert(__nsh_hv21, () => item.badge);
								append(__nsh_hv20, __nsh_hv21);
								const __nsh_hv22 = element("text");
								prop(__nsh_hv22, "numberOfLines", 1);
								bindProp(__nsh_hv22, "style", () => ({
									fontSize: 13,
									fontWeight: active ? "600" : "500",
									color: active ? hig.onAccent : hig.label
								}));
								insert(__nsh_hv22, () => item.label);
								append(__nsh_hv19, __nsh_hv20);
								append(__nsh_hv19, __nsh_hv22);
								return __nsh_hv19;
							})();
						});
					});
					append(__nsh_hv8, __nsh_hv9);
					append(__nsh_hv8, __nsh_hv16);
					const __nsh_hv23 = element("view");
					bindProp(__nsh_hv23, "style", () => ({
						backgroundColor: hig.groupBg,
						borderRadius: 9,
						borderWidth: 1,
						borderColor: hig.separator,
						paddingHorizontal: 10,
						paddingVertical: 8,
						flexDirection: "column",
						gap: 3
					}));
					const __nsh_hv24 = element("view");
					prop(__nsh_hv24, "style", {
						flexDirection: "row",
						alignItems: "center",
						gap: 7
					});
					const __nsh_hv26 = element("text");
					bindProp(__nsh_hv26, "style", () => ({
						fontSize: 13,
						fontWeight: "600",
						color: hig.label
					}));
					const __nsh_hv27 = text("EwokOS HD");
					append(__nsh_hv26, __nsh_hv27);
					append(__nsh_hv24, __nsh_hv26);
					insert(__nsh_hv24, () => (() => {
						const __nsh_hv25 = element("view");
						bindProp(__nsh_hv25, "style", () => ({
							width: 8,
							height: 8,
							borderRadius: 4,
							backgroundColor: connected() ? hig.green : hig.orange
						}));
						return __nsh_hv25;
					})(), __nsh_hv26);
					const __nsh_hv28 = element("text");
					bindProp(__nsh_hv28, "style", () => ({
						fontSize: 11,
						color: hig.secondaryLabel
					}));
					insert(__nsh_hv28, () => connected() ? "ext3 · Live VFS Ready" : "Connecting to VFS...");
					append(__nsh_hv23, __nsh_hv24);
					append(__nsh_hv23, __nsh_hv28);
					append(__nsh_hv7, __nsh_hv8);
					append(__nsh_hv7, __nsh_hv23);
					return __nsh_hv7;
				})() : null, __nsh_hv29);
				return __nsh_hv6;
			})();
		});
		return __nsh_hv5;
	})();
}
mount(() => component(Window, {
	id: "main",
	transparent: true,
	defaultSize: {
		width: 860,
		height: 540
	},
	get children() {
		return FinderApp;
	}
}));

//#endregion