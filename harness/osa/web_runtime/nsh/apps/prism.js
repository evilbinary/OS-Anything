import * as rt from "nsh:rt";
import { append, bindProp, clone, component, element, insert, prop, setup, template, text } from "nsh:rt";
import { host, mount, signal } from "nsh";
import { Button } from "nsh/base";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.prism\",\"name\":\"Prism\",\"version\":null,\"build\":null,\"development\":false}");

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
const __nsh_ht0 = template([
	"view",
	{ style: {
		flex: 1,
		borderRadius: 14,
		backgroundColor: "#00000000",
		borderWidth: 2,
		borderColor: "#22D3EEAA",
		alignItems: "center",
		justifyContent: "flex-end",
		paddingBottom: 14
	} },
	[
		"view",
		{ style: {
			paddingHorizontal: 14,
			height: 32,
			borderRadius: 13,
			backgroundColor: "#082F49D8",
			borderWidth: 1,
			borderColor: "#22D3EE99",
			justifyContent: "center"
		} },
		[
			"text",
			{ style: {
				fontSize: 13,
				fontWeight: "600",
				color: "#CFFAFE"
			} },
			"WIN_SET_REGIONS Active · Click Straight Through This Hole To Windows Below"
		]
	]
]);
const TOP_H = 44;
const SIDE_W = 240;
const DECK_H = 92;
const STAGE_PAD = 10;
const CORNER_R = WIN_METRICS["--win-radius"];
const TINTS = GLASS_TINTS;
const CURSORS = [
	{
		id: "default",
		label: "Arrow"
	},
	{
		id: "hand",
		label: "Hand"
	},
	{
		id: "crosshair",
		label: "Cross"
	},
	{
		id: "text",
		label: "Text"
	},
	{
		id: "wait",
		label: "Wait"
	},
	{
		id: "move",
		label: "Move"
	}
];
const SCENES_3D = [
	{
		id: 0,
		label: "Torus"
	},
	{
		id: 1,
		label: "Cube"
	},
	{
		id: 2,
		label: "Crystal"
	},
	{
		id: 3,
		label: "Galaxy"
	}
];
function isXApp(w) {
	const a = (w.app || "").toLowerCase();
	return a === "xdeskd" || a.startsWith("x11") || a.startsWith("xwin") || a === "";
}
let onEscapeExpose = null;
function App() {
	const showControls = signal(true);
	let controlsUserToggled = false;
	const dispSize = signal({
		w: 1376,
		h: 1032
	});
	const selfWinId = signal(0);
	const caps = signal({});
	const wins = signal([]);
	const stageMode = signal("mirror");
	const mirrorTarget = signal(0);
	const backdropStyle = signal("none");
	const blurRadius = signal(18);
	const tintIdx = signal(0);
	const opacityPct = signal(100);
	const activeCursor = signal("default");
	const exposeActive = signal(false);
	const statusBanner = signal("Live Mirror Ready");
	const sub3dId = signal(null);
	const sub3dStatus = signal({});
	const sceneIdx = signal(0);
	const vp = createResponsive({
		defaultWidth: 840,
		defaultHeight: 530,
		onChange: (w) => {
			if (!controlsUserToggled) showControls.set(w >= 760);
			applyRegions();
			syncCapturePreview();
			if (stageMode() === "sub3d") attach3d();
		}
	});
	const themeStore = createThemeStore({
		syncBackdrop: false,
		onChange: (tok, pref) => {
			if (tok["--is-glass"]) {
				backdropStyle.set(pref.glassStyle);
				blurRadius.set(pref.glassRadius);
				const idx = TINTS.findIndex((t) => t.id === pref.glassTint);
				if (idx >= 0) tintIdx.set(idx);
			} else {
				backdropStyle.set("none");
				blurRadius.set(0);
			}
			applyBackdrop();
		}
	});
	let exposeIds = [];
	function stageRect() {
		const w = vp.width();
		const h = vp.height();
		const compact = w < 760;
		const left = !compact && showControls() ? SIDE_W : 0;
		const visible = !(compact && showControls());
		return {
			x: left + STAGE_PAD,
			y: 54,
			w: Math.max(120, w - left - 20),
			h: Math.max(120, h - TOP_H - DECK_H - 20),
			visible
		};
	}
	function toggleControls() {
		controlsUserToggled = true;
		showControls.set(!showControls());
		applyRegions();
		syncCapturePreview();
		if (stageMode() === "sub3d") attach3d();
	}
	async function applyBackdrop() {
		if (stageMode() === "portal") {
			await host.call("ewok.window.setBackdrop", {
				style: "none",
				radius: 0,
				tint: 0,
				cornerRadius: CORNER_R
			}).catch(() => {});
			return;
		}
		const tint = TINTS[tintIdx()] ?? TINTS[0];
		await host.call("ewok.window.setBackdrop", {
			style: backdropStyle(),
			radius: blurRadius(),
			tint: tint.argb,
			cornerRadius: CORNER_R
		}).catch(() => {});
	}
	async function applyRegions() {
		const sw = vp.width();
		const sh = vp.height();
		const sideW = sw >= 760 && showControls() ? SIDE_W : 0;
		if (stageMode() === "portal" && !(sw < 760 && showControls())) {
			const rects = [{
				x: 0,
				y: 0,
				w: sw,
				h: TOP_H
			}];
			if (sideW > 0) rects.push({
				x: 0,
				y: TOP_H,
				w: sideW,
				h: Math.max(1, sh - TOP_H)
			});
			rects.push({
				x: sideW,
				y: Math.max(TOP_H, sh - DECK_H),
				w: Math.max(1, sw - sideW),
				h: DECK_H
			});
			await host.call("ewok.window.setRegions", { input: rects }).catch(() => {});
		} else await host.call("ewok.window.setRegions", { input: [] }).catch(() => {});
	}
	async function syncCapturePreview() {
		const r = stageRect();
		if (stageMode() !== "mirror" || !r.visible) {
			await host.call("ewok.window.setCapturePreview", { enabled: false }).catch(() => {});
			return;
		}
		await host.call("ewok.window.setCapturePreview", {
			enabled: true,
			targetWinId: mirrorTarget(),
			x: r.x + 2,
			y: r.y + 2,
			w: Math.max(64, r.w - 4),
			h: Math.max(64, r.h - 4),
			radius: 12,
			includeCursor: true,
			fps: 15
		}).catch(() => {});
	}
	async function detach3d() {
		const id = sub3dId();
		if (!id) return;
		sub3dId.set(null);
		sub3dStatus.set({});
		await host.call("ewok.subsurface.detach", { id }).catch(() => {});
	}
	async function attach3d() {
		const r = stageRect();
		const existing = sub3dId();
		const vis = r.visible ? 1 : 0;
		if (existing) {
			await host.call("ewok.subsurface.cmd", {
				id: existing,
				cmd: `rect ${r.x + 2} ${r.y + 2} ${Math.max(64, r.w - 4)} ${Math.max(64, r.h - 4)} ${vis}`
			}).catch(() => {});
			return;
		}
		const res = await host.call("ewok.subsurface.attach", {
			kind: "scene3d",
			x: r.x + 2,
			y: r.y + 2,
			width: Math.max(64, r.w - 4),
			height: Math.max(64, r.h - 4)
		}).catch(() => null);
		if (res?.ok && res.id) {
			sub3dId.set(res.id);
			await host.call("ewok.subsurface.cmd", {
				id: res.id,
				cmd: `scene ${sceneIdx()}`
			}).catch(() => {});
		}
	}
	async function switchStageMode(next) {
		if (stageMode() === next) return;
		stageMode.set(next);
		if (next !== "sub3d") await detach3d();
		await applyBackdrop();
		await applyRegions();
		await syncCapturePreview();
		if (next === "sub3d") await attach3d();
		statusBanner.set(next === "mirror" ? "Live CAPTURE_FRAME Mirror · 15fps Zero-Copy SHM" : next === "portal" ? "Click-Through Portal Active · WIN_SET_REGIONS Hole" : "120fps Independent Swapchain 3D Subsurface");
	}
	async function refreshWindows() {
		const res = await host.call("ewok.wm.list", { all: false }).catch(() => null);
		if (!res) return;
		if (res.selfWinId && res.selfWinId > 0) selfWinId.set(res.selfWinId);
		if (Array.isArray(res.windows)) wins.set(res.windows);
	}
	async function springPulse(targetId) {
		const wid = targetId ?? selfWinId();
		if (wid <= 0) return;
		const op = targetId ? 255 : Math.round(opacityPct() * 255 / 100);
		await host.call("ewok.window.setTransform", {
			winId: wid,
			ease: "out",
			scaleX: .9,
			scaleY: .9,
			opacity: op,
			durationMs: 110
		}).catch(() => {});
		setTimeout(() => {
			host.call("ewok.window.setTransform", {
				winId: wid,
				ease: "spring",
				scaleX: 1,
				scaleY: 1,
				opacity: op,
				durationMs: 360
			}).catch(() => {});
		}, 115);
		statusBanner.set(targetId ? `Spring-bounced Window #${wid} via WIN_SET_TRANSFORM` : "Spring Pulse · 120Hz Compositor Tween");
	}
	async function springGlide() {
		const wid = selfWinId();
		if (wid <= 0) return;
		const op = Math.round(opacityPct() * 255 / 100);
		await host.call("ewok.window.setTransform", {
			winId: wid,
			ease: "out",
			tx: 90,
			ty: -28,
			scaleX: .96,
			scaleY: .96,
			opacity: op,
			durationMs: 170
		}).catch(() => {});
		setTimeout(() => {
			host.call("ewok.window.setTransform", {
				winId: wid,
				ease: "spring",
				tx: 0,
				ty: 0,
				scaleX: 1,
				scaleY: 1,
				opacity: op,
				durationMs: 420
			}).catch(() => {});
		}, 175);
		statusBanner.set("Spatial Spring Glide · Logical Geometry Untouched");
	}
	async function setOpacity(pct) {
		opacityPct.set(pct);
		await host.call("ewok.window.setTransform", {
			ease: "out",
			tx: 0,
			ty: 0,
			scaleX: 1,
			scaleY: 1,
			opacity: Math.round(pct * 255 / 100),
			durationMs: 200
		}).catch(() => {});
		statusBanner.set(`Compositor Window Opacity → ${pct}%`);
	}
	async function toggleMissionControl() {
		if (exposeActive()) {
			exposeActive.set(false);
			for (const id of exposeIds) await host.call("ewok.window.setTransform", {
				winId: id,
				reset: true,
				ease: "spring",
				durationMs: 340
			}).catch(() => {});
			exposeIds = [];
			opacityPct.set(100);
			statusBanner.set("Mission Control Exited · All Windows Restored");
			return;
		}
		await refreshWindows();
		const mapped = wins().filter((w) => w.mapped && w.w > 40 && w.h > 40);
		if (mapped.length === 0) return;
		const d = dispSize();
		const padX = 96;
		const padTop = 96;
		const padBot = 180;
		const cols = mapped.length <= 2 ? mapped.length : mapped.length <= 4 ? 2 : 3;
		const rows = Math.ceil(mapped.length / cols);
		const cellW = (d.w - 192) / cols;
		const cellH = (d.h - padTop - padBot) / rows;
		exposeIds = [];
		for (let i = 0; i < mapped.length; i++) {
			const w = mapped[i];
			const col = i % cols;
			const row = Math.floor(i / cols);
			const targetCx = padX + col * cellW + cellW / 2;
			const targetCy = padTop + row * cellH + cellH / 2;
			const curCx = w.x + w.w / 2;
			const curCy = w.y + w.h / 2;
			const fitScale = Math.min(cellW * .86 / Math.max(1, w.w), cellH * .84 / Math.max(1, w.h), .78);
			const sc = Math.max(.22, fitScale);
			exposeIds.push(w.id);
			await host.call("ewok.window.setTransform", {
				winId: w.id,
				ease: "spring",
				tx: Math.round(targetCx - curCx),
				ty: Math.round(targetCy - curCy),
				scaleX: sc,
				scaleY: sc,
				opacity: 255,
				durationMs: 380
			}).catch(() => {});
		}
		exposeActive.set(true);
		statusBanner.set(`Mission Control Active (${mapped.length} Windows) · Click "Exit Mission Control" or Press Esc`);
	}
	function handleKeyDown(e) {
		if ((e?.key ?? e?.code ?? "") === "Escape" && exposeActive()) toggleMissionControl();
	}
	onEscapeExpose = () => {
		if (exposeActive()) toggleMissionControl();
	};
	host.on("ewok.connected", (payload) => {
		const p = payload;
		if (p?.display?.width && p?.display?.height) dispSize.set({
			w: p.display.width,
			h: p.display.height
		});
	});
	setTimeout(() => {
		(async () => {
			const g = await host.call("ewok.gpu.info", {}).catch(() => null);
			if (g) caps.set(g);
			await host.call("ewok.window.setSizeHints", {
				minW: 360,
				minH: 260,
				maxW: 1600,
				maxH: 1100,
				stepW: 2,
				stepH: 2
			}).catch(() => {});
			await refreshWindows();
			await applyBackdrop();
			await applyRegions();
			await syncCapturePreview();
			const wid = selfWinId();
			if (wid > 0) {
				await host.call("ewok.window.setTransform", {
					winId: wid,
					ease: "none",
					scaleX: .92,
					scaleY: .92,
					opacity: 60,
					durationMs: 0
				}).catch(() => {});
				await host.call("ewok.window.setTransform", {
					winId: wid,
					ease: "spring",
					scaleX: 1,
					scaleY: 1,
					opacity: 255,
					durationMs: 340
				}).catch(() => {});
			}
		})();
		setInterval(() => {
			refreshWindows();
			const sid = sub3dId();
			if (sid) (async () => {
				const st = await host.call("ewok.subsurface.status", { id: sid }).catch(() => null);
				if (st?.ok) sub3dStatus.set(st);
			})();
		}, 800);
	}, 40);
	const curTint = () => TINTS[tintIdx()] ?? TINTS[0];
	const tk = () => themeStore.tokens();
	return (() => {
		const __nsh_hv0 = element("view");
		prop(__nsh_hv0, "onKeyDown", handleKeyDown);
		bindProp(__nsh_hv0, "onLayout", () => vp.onLayout);
		prop(__nsh_hv0, "style", {
			flex: 1,
			width: "100%",
			height: "100%"
		});
		insert(__nsh_hv0, () => {
			const t = tk();
			const light = t["--is-light"];
			const compact = vp.width() < 760;
			const hideBadges = vp.width() < 920;
			const mode = stageMode();
			const bd = backdropStyle();
			const glass = bd !== "none";
			const accent = t["--color-accent"];
			const accentSoft = t["--color-accent-soft"];
			const onAccent = t["--text-on-accent"];
			const textPrimary = glass ? "#F8FAFC" : t["--text-primary"];
			const textSecondary = glass ? "#CBD5E1" : t["--text-secondary"];
			const textMuted = glass ? "#94A3B8" : t["--text-muted"];
			const bgWindow = mode === "portal" ? "#00000000" : glass ? curTint().shellBg : t["--bg-window"];
			const bgTitlebar = glass ? "#0B101C94" : t["--bg-titlebar"];
			const bgSidebar = glass ? "#0B101C78" : t["--bg-sidebar"];
			glass || t["--bg-inspector"];
			const bgDeck = glass ? "#0B101C82" : t["--bg-titlebar"];
			const bgControl = glass ? "#FFFFFF12" : t["--bg-control"];
			const bgControlHover = glass ? "#FFFFFF24" : t["--bg-control-hover"];
			const bgSubtle = glass ? "#FFFFFF0B" : t["--bg-card"];
			const borderHairline = glass ? "#FFFFFF1C" : t["--border-hairline"];
			const borderControl = glass ? "#FFFFFF22" : t["--border-control"];
			const badgeAccentBg = glass ? "#38BDF824" : accentSoft;
			const badgeAccentBorder = glass ? "#38BDF855" : accent;
			const badgeAccentText = glass ? "#7DD3FC" : accent;
			const successText = glass ? "#6EE7B7" : t["--color-success"];
			const successBg = glass ? "#10B98126" : t["--color-success-soft"];
			const purpleBg = glass ? "#8B5CF630" : light ? "#EDE9FE" : "#8B5CF628";
			const purpleBorder = glass ? "#A78BFA70" : light ? "#C4B5FD" : "#A78BFA60";
			const purpleText = glass ? "#EDE9FE" : light ? "#6D28D9" : "#DDD6FE";
			return (() => {
				const __nsh_hv1 = element("view");
				prop(__nsh_hv1, "style", {
					flex: 1,
					width: "100%",
					height: "100%",
					backgroundColor: bgWindow,
					flexDirection: "column",
					overflow: "hidden"
				});
				const __nsh_hv2 = element("view");
				bindProp(__nsh_hv2, "style", () => ({
					height: TOP_H,
					paddingHorizontal: compact ? 10 : WIN_METRICS["--win-pad-x"],
					backgroundColor: bgTitlebar,
					borderBottomWidth: 1,
					borderColor: borderHairline,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between",
					gap: 6
				}));
				const __nsh_hv3 = element("view");
				prop(__nsh_hv3, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: compact ? 4 : 8
				});
				const __nsh_hv4 = element("view");
				prop(__nsh_hv4, "style", {
					flexDirection: "row",
					gap: compact ? 4 : 6
				});
				insert(__nsh_hv4, () => [
					{
						id: "mirror",
						label: compact ? "Mirror" : "Live Mirror"
					},
					{
						id: "sub3d",
						label: compact ? "3D" : "3D Subsurface"
					},
					{
						id: "portal",
						label: "Portal"
					}
				].map((tab) => {
					const active = mode === tab.id;
					return component(Button, {
						get key() {
							return tab.id;
						},
						onPress: () => void switchStageMode(tab.id),
						hoverStyle: { backgroundColor: bgControlHover },
						style: {
							height: 34,
							paddingHorizontal: compact ? 9 : 11,
							borderRadius: 7,
							backgroundColor: active ? badgeAccentBg : bgControl,
							borderWidth: 1,
							borderColor: active ? badgeAccentBorder : borderControl,
							alignItems: "center",
							justifyContent: "center"
						},
						get children() {
							return (() => {
								const __nsh_hv5 = element("text");
								prop(__nsh_hv5, "style", {
									fontSize: compact ? 12 : 13,
									fontWeight: active ? "700" : "500",
									color: active ? badgeAccentText : textSecondary
								});
								insert(__nsh_hv5, () => tab.label);
								return __nsh_hv5;
							})();
						}
					});
				}));
				append(__nsh_hv3, __nsh_hv4);
				insert(__nsh_hv3, !hideBadges ? (() => {
					const c = caps();
					return (() => {
						const __nsh_hv6 = element("view");
						prop(__nsh_hv6, "style", {
							flexDirection: "row",
							alignItems: "center",
							gap: 6,
							marginLeft: 4
						});
						const __nsh_hv7 = element("view");
						prop(__nsh_hv7, "style", {
							paddingHorizontal: 8,
							height: 28,
							borderRadius: 11,
							backgroundColor: badgeAccentBg,
							borderWidth: 1,
							borderColor: badgeAccentBorder,
							justifyContent: "center"
						});
						const __nsh_hv8 = element("text");
						prop(__nsh_hv8, "style", {
							fontSize: 12,
							fontWeight: "600",
							color: badgeAccentText
						});
						insert(__nsh_hv8, () => `DESK v${c.deskVersion ?? "1.3"}`);
						append(__nsh_hv7, __nsh_hv8);
						const __nsh_hv9 = element("view");
						bindProp(__nsh_hv9, "style", () => ({
							paddingHorizontal: 8,
							height: 28,
							borderRadius: 11,
							backgroundColor: c.g2dAvailable ? successBg : bgControl,
							borderWidth: 1,
							borderColor: c.g2dAvailable ? successText : borderControl,
							justifyContent: "center"
						}));
						const __nsh_hv10 = element("text");
						bindProp(__nsh_hv10, "style", () => ({
							fontSize: 12,
							fontWeight: "600",
							color: c.g2dAvailable ? successText : textSecondary
						}));
						insert(__nsh_hv10, () => c.g2dAvailable ? "G2D HW" : "CPU");
						append(__nsh_hv9, __nsh_hv10);
						append(__nsh_hv6, __nsh_hv7);
						append(__nsh_hv6, __nsh_hv9);
						return __nsh_hv6;
					})();
				}) : null);
				const __nsh_hv11 = element("view");
				prop(__nsh_hv11, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: compact ? 4 : 8
				});
				insert(__nsh_hv11, [
					!compact ? (() => {
						if (mode === "sub3d") {
							const st = sub3dStatus();
							return (() => {
								const __nsh_hv12 = element("view");
								prop(__nsh_hv12, "style", {
									flexDirection: "row",
									alignItems: "center",
									gap: 5,
									marginRight: 4
								});
								const __nsh_hv14 = element("text");
								prop(__nsh_hv14, "style", {
									fontSize: 12,
									color: successText,
									marginLeft: 4
								});
								insert(__nsh_hv14, () => `${st.fps ?? 0} fps`);
								append(__nsh_hv12, __nsh_hv14);
								insert(__nsh_hv12, () => SCENES_3D.map((sc) => component(Button, {
									get key() {
										return String(sc.id);
									},
									onPress: () => {
										sceneIdx.set(sc.id);
										const sid = sub3dId();
										if (sid) host.call("ewok.subsurface.cmd", {
											id: sid,
											cmd: `scene ${sc.id}`
										}).catch(() => {});
									},
									get style() {
										return {
											height: 30,
											paddingHorizontal: 8,
											borderRadius: 6,
											backgroundColor: sceneIdx() === sc.id ? purpleBg : bgControl,
											borderWidth: 1,
											borderColor: sceneIdx() === sc.id ? purpleBorder : borderControl,
											justifyContent: "center"
										};
									},
									get children() {
										return (() => {
											const __nsh_hv13 = element("text");
											bindProp(__nsh_hv13, "style", () => ({
												fontSize: 12,
												color: sceneIdx() === sc.id ? purpleText : textPrimary
											}));
											insert(__nsh_hv13, () => sc.label);
											return __nsh_hv13;
										})();
									}
								})), __nsh_hv14);
								return __nsh_hv12;
							})();
						}
						return null;
					}) : null,
					() => compact ? component(Button, {
						onPress: toggleControls,
						get hoverStyle() {
							return { backgroundColor: showControls() ? accent : bgControlHover };
						},
						get style() {
							return {
								height: 34,
								paddingHorizontal: 10,
								borderRadius: 7,
								backgroundColor: showControls() ? accent : bgControl,
								borderWidth: 1,
								borderColor: showControls() ? accent : borderControl,
								alignItems: "center",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv15 = element("text");
								bindProp(__nsh_hv15, "style", () => ({
									fontSize: 12,
									fontWeight: "600",
									color: showControls() ? onAccent : textPrimary
								}));
								insert(__nsh_hv15, () => showControls() ? "Stage" : "Controls");
								return __nsh_hv15;
							})();
						}
					}) : null,
					() => {
						const on = exposeActive();
						return component(Button, {
							onPress: () => void toggleMissionControl(),
							hoverStyle: { backgroundColor: on ? accent : bgControlHover },
							style: {
								height: 34,
								paddingHorizontal: compact ? 9 : 13,
								borderRadius: 8,
								backgroundColor: on ? accent : bgControl,
								borderWidth: 1,
								borderColor: on ? accent : borderControl,
								alignItems: "center",
								justifyContent: "center"
							},
							get children() {
								return (() => {
									const __nsh_hv16 = element("text");
									prop(__nsh_hv16, "style", {
										fontSize: compact ? 12 : 14,
										fontWeight: "600",
										color: on ? onAccent : textPrimary
									});
									insert(__nsh_hv16, on ? compact ? "Exit" : "Exit Mission Control (Esc)" : compact ? "Expose" : "Mission Control");
									return __nsh_hv16;
								})();
							}
						});
					},
					!compact ? (() => {
						const portal = mode === "portal";
						return component(Button, {
							onPress: () => void switchStageMode(portal ? "mirror" : "portal"),
							hoverStyle: { backgroundColor: portal ? accent : bgControlHover },
							style: {
								height: 36,
								paddingHorizontal: 12,
								borderRadius: 8,
								backgroundColor: portal ? accent : bgControl,
								borderWidth: 1,
								borderColor: portal ? accent : borderControl,
								alignItems: "center",
								justifyContent: "center"
							},
							get children() {
								return (() => {
									const __nsh_hv17 = element("text");
									prop(__nsh_hv17, "style", {
										fontSize: 14,
										fontWeight: "600",
										color: portal ? onAccent : textPrimary
									});
									insert(__nsh_hv17, portal ? "Close Portal" : "Portal Cutout");
									return __nsh_hv17;
								})();
							}
						});
					}) : null
				]);
				append(__nsh_hv2, __nsh_hv3);
				append(__nsh_hv2, __nsh_hv11);
				const __nsh_hv18 = element("view");
				prop(__nsh_hv18, "style", {
					flex: 1,
					flexDirection: "row"
				});
				insert(__nsh_hv18, [() => showControls() ? (() => {
					const __nsh_hv19 = element("scroll");
					prop(__nsh_hv19, "scrollbar", false);
					prop(__nsh_hv19, "style", {
						width: compact ? void 0 : SIDE_W,
						flex: compact ? 1 : void 0,
						height: "100%",
						backgroundColor: bgSidebar,
						borderRightWidth: compact ? 0 : 1,
						borderColor: borderHairline
					});
					bindProp(__nsh_hv19, "contentStyle", () => ({
						padding: WIN_METRICS["--win-pad-y"],
						flexDirection: "column",
						justifyContent: "space-between",
						gap: 14
					}));
					const __nsh_hv20 = element("view");
					prop(__nsh_hv20, "style", {
						flexDirection: "column",
						gap: 14
					});
					const __nsh_hv21 = element("view");
					prop(__nsh_hv21, "style", {
						flexDirection: "column",
						gap: 7
					});
					const __nsh_hv22 = element("text");
					prop(__nsh_hv22, "style", {
						fontSize: 12,
						fontWeight: "700",
						color: textMuted
					});
					const __nsh_hv23 = text("COMPOSITOR GLASS · BACKDROP");
					append(__nsh_hv22, __nsh_hv23);
					const __nsh_hv24 = element("view");
					prop(__nsh_hv24, "style", {
						flexDirection: "row",
						gap: 5
					});
					insert(__nsh_hv24, () => [
						"acrylic",
						"blur",
						"none"
					].map((st) => {
						const active = bd === st && mode !== "portal";
						return component(Button, {
							key: st,
							onPress: () => {
								backdropStyle.set(st);
								if (st !== "none" && blurRadius() < 4) blurRadius.set(18);
								if (stageMode() === "portal") stageMode.set("mirror");
								applyBackdrop();
								applyRegions();
								syncCapturePreview();
								statusBanner.set(`Backdrop Material → ${st.toUpperCase()}`);
							},
							hoverStyle: { backgroundColor: bgControlHover },
							style: {
								flex: 1,
								height: 34,
								borderRadius: 7,
								backgroundColor: active ? badgeAccentBg : bgControl,
								borderWidth: 1,
								borderColor: active ? badgeAccentBorder : borderControl,
								alignItems: "center",
								justifyContent: "center"
							},
							get children() {
								return (() => {
									const __nsh_hv25 = element("text");
									prop(__nsh_hv25, "style", {
										fontSize: 13,
										fontWeight: active ? "700" : "500",
										color: active ? badgeAccentText : textSecondary
									});
									insert(__nsh_hv25, st === "acrylic" ? "Acrylic" : st === "blur" ? "Blur" : "Off");
									return __nsh_hv25;
								})();
							}
						});
					}));
					const __nsh_hv26 = element("view");
					prop(__nsh_hv26, "style", {
						flexDirection: "row",
						gap: 5
					});
					insert(__nsh_hv26, () => [
						8,
						18,
						28
					].map((r) => {
						const active = blurRadius() === r && glass;
						return component(Button, {
							get key() {
								return String(r);
							},
							onPress: () => {
								blurRadius.set(r);
								if (backdropStyle() === "none") backdropStyle.set("acrylic");
								applyBackdrop();
								statusBanner.set(`Compositor Blur Radius → ${r}px`);
							},
							hoverStyle: { backgroundColor: bgControlHover },
							style: {
								flex: 1,
								height: 30,
								borderRadius: 6,
								backgroundColor: active ? badgeAccentBg : bgSubtle,
								borderWidth: 1,
								borderColor: active ? badgeAccentBorder : borderHairline,
								alignItems: "center",
								justifyContent: "center"
							},
							get children() {
								return (() => {
									const __nsh_hv27 = element("text");
									prop(__nsh_hv27, "style", {
										fontSize: 12,
										color: active ? badgeAccentText : textMuted
									});
									insert(__nsh_hv27, `${r}px`);
									return __nsh_hv27;
								})();
							}
						});
					}));
					const __nsh_hv28 = element("view");
					prop(__nsh_hv28, "style", {
						flexDirection: "row",
						gap: 7,
						paddingTop: 2
					});
					insert(__nsh_hv28, () => TINTS.map((sw, idx) => {
						const active = tintIdx() === idx;
						return component(Button, {
							get key() {
								return sw.id;
							},
							onPress: () => {
								tintIdx.set(idx);
								if (backdropStyle() === "none") {
									backdropStyle.set("acrylic");
									if (blurRadius() < 4) blurRadius.set(18);
								}
								applyBackdrop();
								statusBanner.set(`Glass Tint → ${sw.label}`);
							},
							get style() {
								return {
									flex: 1,
									height: 28,
									borderRadius: 11,
									backgroundColor: sw.swatch,
									borderWidth: active ? 2 : 1,
									borderColor: active ? light ? "#1D1D1F" : "#FFFFFF" : borderControl
								};
							}
						});
					}));
					append(__nsh_hv21, __nsh_hv22);
					append(__nsh_hv21, __nsh_hv24);
					append(__nsh_hv21, __nsh_hv26);
					append(__nsh_hv21, __nsh_hv28);
					const __nsh_hv29 = element("view");
					prop(__nsh_hv29, "style", {
						flexDirection: "column",
						gap: 7
					});
					const __nsh_hv30 = element("text");
					prop(__nsh_hv30, "style", {
						fontSize: 12,
						fontWeight: "700",
						color: textMuted
					});
					const __nsh_hv31 = text("120HZ SPRING · WIN_SET_TRANSFORM");
					append(__nsh_hv30, __nsh_hv31);
					const __nsh_hv32 = element("view");
					prop(__nsh_hv32, "style", {
						flexDirection: "row",
						gap: 6
					});
					insert(__nsh_hv32, [component(Button, {
						onPress: () => void springPulse(),
						hoverStyle: { backgroundColor: bgControlHover },
						style: {
							flex: 1,
							height: 36,
							borderRadius: 7,
							backgroundColor: purpleBg,
							borderWidth: 1,
							borderColor: purpleBorder,
							alignItems: "center",
							justifyContent: "center"
						},
						get children() {
							return (() => {
								const __nsh_hv33 = element("text");
								prop(__nsh_hv33, "style", {
									fontSize: 13,
									fontWeight: "600",
									color: purpleText
								});
								const __nsh_hv34 = text("Spring Pop");
								append(__nsh_hv33, __nsh_hv34);
								return __nsh_hv33;
							})();
						}
					}), component(Button, {
						onPress: () => void springGlide(),
						hoverStyle: { backgroundColor: bgControlHover },
						style: {
							flex: 1,
							height: 36,
							borderRadius: 7,
							backgroundColor: badgeAccentBg,
							borderWidth: 1,
							borderColor: badgeAccentBorder,
							alignItems: "center",
							justifyContent: "center"
						},
						get children() {
							return (() => {
								const __nsh_hv35 = element("text");
								prop(__nsh_hv35, "style", {
									fontSize: 13,
									fontWeight: "600",
									color: badgeAccentText
								});
								const __nsh_hv36 = text("Spatial Glide");
								append(__nsh_hv35, __nsh_hv36);
								return __nsh_hv35;
							})();
						}
					})]);
					const __nsh_hv37 = element("view");
					prop(__nsh_hv37, "style", {
						flexDirection: "row",
						gap: 5
					});
					insert(__nsh_hv37, () => [
						100,
						85,
						65,
						45
					].map((pct) => {
						const active = opacityPct() === pct;
						return component(Button, {
							get key() {
								return String(pct);
							},
							onPress: () => void setOpacity(pct),
							hoverStyle: { backgroundColor: bgControlHover },
							style: {
								flex: 1,
								height: 30,
								borderRadius: 6,
								backgroundColor: active ? badgeAccentBg : bgSubtle,
								borderWidth: 1,
								borderColor: active ? badgeAccentBorder : borderHairline,
								alignItems: "center",
								justifyContent: "center"
							},
							get children() {
								return (() => {
									const __nsh_hv38 = element("text");
									prop(__nsh_hv38, "style", {
										fontSize: 12,
										color: active ? badgeAccentText : textMuted
									});
									insert(__nsh_hv38, `${pct}%`);
									return __nsh_hv38;
								})();
							}
						});
					}));
					append(__nsh_hv29, __nsh_hv30);
					append(__nsh_hv29, __nsh_hv32);
					append(__nsh_hv29, __nsh_hv37);
					const __nsh_hv39 = element("view");
					prop(__nsh_hv39, "style", {
						flexDirection: "column",
						gap: 7
					});
					const __nsh_hv40 = element("text");
					prop(__nsh_hv40, "style", {
						fontSize: 12,
						fontWeight: "700",
						color: textMuted
					});
					const __nsh_hv41 = text("NATIVE CURSOR LAB · 12 GLYPHS");
					append(__nsh_hv40, __nsh_hv41);
					const __nsh_hv42 = element("view");
					prop(__nsh_hv42, "style", {
						flexDirection: "row",
						flexWrap: "wrap",
						gap: 5
					});
					insert(__nsh_hv42, () => CURSORS.map((c) => {
						const active = activeCursor() === c.id;
						return component(Button, {
							get key() {
								return c.id;
							},
							onPress: () => {
								activeCursor.set(c.id);
								host.call("ewok.window.setCursor", { cursor: c.id }).catch(() => {});
								statusBanner.set(`Compositor Cursor → ${c.label}`);
							},
							hoverStyle: { backgroundColor: bgControlHover },
							style: {
								width: 84,
								height: 30,
								borderRadius: 6,
								backgroundColor: active ? successBg : bgControl,
								borderWidth: 1,
								borderColor: active ? successText : borderControl,
								alignItems: "center",
								justifyContent: "center"
							},
							get children() {
								return (() => {
									const __nsh_hv43 = element("text");
									prop(__nsh_hv43, "style", {
										fontSize: 12,
										color: active ? successText : textSecondary
									});
									insert(__nsh_hv43, () => c.label);
									return __nsh_hv43;
								})();
							}
						});
					}));
					append(__nsh_hv39, __nsh_hv40);
					append(__nsh_hv39, __nsh_hv42);
					append(__nsh_hv20, __nsh_hv21);
					append(__nsh_hv20, __nsh_hv29);
					append(__nsh_hv20, __nsh_hv39);
					const __nsh_hv44 = element("view");
					prop(__nsh_hv44, "style", {
						padding: 9,
						borderRadius: 10,
						backgroundColor: bgSubtle,
						borderWidth: 1,
						borderColor: borderHairline,
						gap: 3
					});
					const __nsh_hv45 = element("text");
					prop(__nsh_hv45, "style", {
						fontSize: 12,
						fontWeight: "700",
						color: badgeAccentText
					});
					const __nsh_hv46 = text("BEYOND XSERVERD");
					append(__nsh_hv45, __nsh_hv46);
					const __nsh_hv47 = element("text");
					prop(__nsh_hv47, "style", {
						fontSize: 12,
						color: textMuted
					});
					const __nsh_hv48 = text("Backdrop · Spring · Regions · Capture · Subsurface · G2D");
					append(__nsh_hv47, __nsh_hv48);
					append(__nsh_hv44, __nsh_hv45);
					append(__nsh_hv44, __nsh_hv47);
					append(__nsh_hv19, __nsh_hv20);
					append(__nsh_hv19, __nsh_hv44);
					return __nsh_hv19;
				})() : null, () => !(compact && showControls()) ? (() => {
					const __nsh_hv49 = element("view");
					prop(__nsh_hv49, "style", {
						flex: 1,
						minWidth: 0,
						height: "100%",
						flexDirection: "column"
					});
					const __nsh_hv50 = element("view");
					bindProp(__nsh_hv50, "style", () => ({
						flex: 1,
						padding: STAGE_PAD,
						backgroundColor: mode === "portal" ? "#00000000" : glass ? "#070B1324" : t["--bg-window"]
					}));
					insert(__nsh_hv50, () => mode === "portal" ? clone(__nsh_ht0) : (() => {
						const __nsh_hv51 = element("view");
						bindProp(__nsh_hv51, "style", () => ({
							flex: 1,
							borderRadius: 14,
							backgroundColor: glass ? "#05080FB8" : t["--bg-stage"],
							borderWidth: 1,
							borderColor: exposeActive() ? accent : borderControl
						}));
						return __nsh_hv51;
					})());
					const __nsh_hv52 = element("view");
					prop(__nsh_hv52, "style", {
						height: DECK_H,
						paddingHorizontal: 14,
						paddingVertical: 10,
						backgroundColor: bgDeck,
						borderTopWidth: 1,
						borderColor: borderHairline,
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "space-between",
						gap: 10
					});
					const __nsh_hv53 = element("view");
					prop(__nsh_hv53, "style", {
						flex: 1,
						flexDirection: "row",
						alignItems: "center",
						gap: 8
					});
					insert(__nsh_hv53, [component(Button, {
						onPress: () => {
							mirrorTarget.set(0);
							if (stageMode() !== "mirror") switchStageMode("mirror");
							else syncCapturePreview();
							statusBanner.set("Full Desktop");
						},
						hoverStyle: { backgroundColor: bgControlHover },
						get style() {
							return {
								width: 124,
								height: 68,
								padding: 7,
								borderRadius: 9,
								backgroundColor: mirrorTarget() === 0 && mode === "mirror" ? badgeAccentBg : bgSubtle,
								borderWidth: 1,
								borderColor: mirrorTarget() === 0 && mode === "mirror" ? badgeAccentBorder : borderControl,
								flexDirection: "column",
								justifyContent: "space-between"
							};
						},
						get children() {
							return [
								(() => {
									const __nsh_hv54 = element("text");
									prop(__nsh_hv54, "style", {
										fontSize: 10,
										fontWeight: "700",
										color: badgeAccentText
									});
									const __nsh_hv55 = text("LIVE DISPLAY");
									append(__nsh_hv54, __nsh_hv55);
									return __nsh_hv54;
								})(),
								(() => {
									const __nsh_hv56 = element("text");
									prop(__nsh_hv56, "style", {
										fontSize: 12,
										fontWeight: "600",
										color: textPrimary
									});
									const __nsh_hv57 = text("Full Desktop");
									append(__nsh_hv56, __nsh_hv57);
									return __nsh_hv56;
								})(),
								(() => {
									const __nsh_hv58 = element("text");
									prop(__nsh_hv58, "style", {
										fontSize: 10,
										color: textMuted
									});
									const __nsh_hv59 = text("All Layers");
									append(__nsh_hv58, __nsh_hv59);
									return __nsh_hv58;
								})()
							];
						}
					}), () => wins().filter((w) => w.mapped).slice(0, 2).map((w) => {
						const xapp = isXApp(w);
						const selected = mirrorTarget() === w.id && mode === "mirror";
						return (() => {
							const __nsh_hv60 = element("view");
							bindProp(__nsh_hv60, "key", () => String(w.id));
							prop(__nsh_hv60, "style", {
								width: 146,
								height: 68,
								padding: 7,
								borderRadius: 9,
								backgroundColor: selected ? purpleBg : bgSubtle,
								borderWidth: 1,
								borderColor: selected ? purpleBorder : borderControl,
								flexDirection: "column",
								justifyContent: "space-between"
							});
							const __nsh_hv61 = element("view");
							prop(__nsh_hv61, "style", {
								flexDirection: "row",
								justifyContent: "space-between",
								alignItems: "center",
								gap: 4
							});
							const __nsh_hv62 = element("text");
							prop(__nsh_hv62, "numberOfLines", 1);
							prop(__nsh_hv62, "style", {
								fontSize: 11,
								fontWeight: "600",
								color: textPrimary
							});
							insert(__nsh_hv62, () => (w.title || w.app || `Win #${w.id}`).slice(0, 10));
							const __nsh_hv63 = element("text");
							bindProp(__nsh_hv63, "style", () => ({
								fontSize: 10,
								fontWeight: "700",
								color: xapp ? t["--color-warning"] : successText
							}));
							insert(__nsh_hv63, xapp ? "X11" : "NSH");
							append(__nsh_hv61, __nsh_hv62);
							append(__nsh_hv61, __nsh_hv63);
							const __nsh_hv64 = element("view");
							prop(__nsh_hv64, "style", {
								flexDirection: "row",
								gap: 4
							});
							insert(__nsh_hv64, [component(Button, {
								onPress: () => {
									mirrorTarget.set(w.id);
									if (stageMode() !== "mirror") switchStageMode("mirror");
									else syncCapturePreview();
									statusBanner.set(`Mirroring #${w.id}`);
								},
								style: {
									flex: 1,
									height: 24,
									borderRadius: 5,
									backgroundColor: bgControl,
									borderWidth: 1,
									borderColor: borderHairline,
									alignItems: "center",
									justifyContent: "center"
								},
								get children() {
									return (() => {
										const __nsh_hv65 = element("text");
										prop(__nsh_hv65, "style", {
											fontSize: 11,
											color: textPrimary
										});
										const __nsh_hv66 = text("Mirror");
										append(__nsh_hv65, __nsh_hv66);
										return __nsh_hv65;
									})();
								}
							}), component(Button, {
								onPress: () => void springPulse(w.id),
								style: {
									flex: 1,
									height: 24,
									borderRadius: 5,
									backgroundColor: purpleBg,
									borderWidth: 1,
									borderColor: purpleBorder,
									alignItems: "center",
									justifyContent: "center"
								},
								get children() {
									return (() => {
										const __nsh_hv67 = element("text");
										prop(__nsh_hv67, "style", {
											fontSize: 11,
											color: purpleText
										});
										const __nsh_hv68 = text("Bounce");
										append(__nsh_hv67, __nsh_hv68);
										return __nsh_hv67;
									})();
								}
							})]);
							append(__nsh_hv60, __nsh_hv61);
							append(__nsh_hv60, __nsh_hv64);
							return __nsh_hv60;
						})();
					})]);
					append(__nsh_hv52, __nsh_hv53);
					insert(__nsh_hv52, () => !compact ? (() => {
						const __nsh_hv69 = element("view");
						prop(__nsh_hv69, "style", {
							flex: 1,
							minWidth: 0,
							alignItems: "flex-end",
							justifyContent: "center",
							paddingLeft: 8
						});
						const __nsh_hv70 = element("text");
						prop(__nsh_hv70, "numberOfLines", 2);
						prop(__nsh_hv70, "style", {
							fontSize: 11,
							color: textMuted,
							textAlign: "right"
						});
						insert(__nsh_hv70, () => statusBanner());
						append(__nsh_hv69, __nsh_hv70);
						return __nsh_hv69;
					})() : null);
					append(__nsh_hv49, __nsh_hv50);
					append(__nsh_hv49, __nsh_hv52);
					return __nsh_hv49;
				})() : null]);
				append(__nsh_hv1, __nsh_hv2);
				append(__nsh_hv1, __nsh_hv18);
				return __nsh_hv1;
			})();
		});
		return __nsh_hv0;
	})();
}
mount(() => component(Window, {
	id: "main",
	title: "Prism",
	transparent: true,
	onKeyDown: (e) => {
		if ((e?.key ?? e?.code ?? "") === "Escape") onEscapeExpose?.();
	},
	defaultPosition: "center",
	defaultSize: {
		width: 840,
		height: 530
	},
	get children() {
		return App;
	}
}));

//#endregion