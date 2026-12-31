import * as rt from "nsh:rt";
import { append, bindProp, component, element, insert, prop, setup, text } from "nsh:rt";
import { host, mount, signal } from "nsh";
import { Button } from "nsh/base";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.studio3d\",\"name\":\"Studio 3D\",\"version\":null,\"build\":null,\"development\":false}");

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
const INSPECTOR_ICON = `data:image/svg+xml,${encodeURIComponent("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"none\"><rect x=\"3\" y=\"4.5\" width=\"18\" height=\"15\" rx=\"2.5\" stroke=\"#c8c8d0\" stroke-width=\"1.7\"/><line x1=\"15\" y1=\"4.5\" x2=\"15\" y2=\"19.5\" stroke=\"#c8c8d0\" stroke-width=\"1.6\"/><line x1=\"16.8\" y1=\"8.8\" x2=\"18.8\" y2=\"8.8\" stroke=\"#c8c8d0\" stroke-width=\"1.5\" stroke-linecap=\"round\"/><line x1=\"16.8\" y1=\"12\" x2=\"18.8\" y2=\"12\" stroke=\"#c8c8d0\" stroke-width=\"1.5\" stroke-linecap=\"round\"/></svg>")}`;
function studioUiFromTokens(t) {
	return {
		isLight: t["--is-light"],
		bg: t["--bg-window"],
		bar: t["--bg-titlebar"],
		inspector: t["--bg-inspector"],
		stage: t["--bg-stage"],
		surface: t["--bg-surface"],
		control: t["--bg-control"],
		controlHover: t["--bg-control-hover"],
		hoverSubtle: t["--bg-hover"],
		hairline: t["--border-hairline"],
		text: t["--text-primary"],
		secondary: t["--text-secondary"],
		muted: t["--text-muted"],
		accent: t["--color-accent"],
		accentSoft: t["--color-accent-soft"],
		onAccent: t["--text-on-accent"],
		icon: t["--color-icon"]
	};
}
const ui = signal(studioUiFromTokens(resolveTokens({})));
const SCENES = [
	{
		id: 0,
		label: "Torus Knot"
	},
	{
		id: 1,
		label: "Solar Orrery"
	},
	{
		id: 2,
		label: "Crystal Core"
	},
	{
		id: 3,
		label: "Wave Field"
	}
];
const SHADES = [
	{
		id: 0,
		label: "Solid"
	},
	{
		id: 1,
		label: "Wireframe"
	},
	{
		id: 2,
		label: "Normals"
	},
	{
		id: 3,
		label: "Hologram"
	}
];
const LIGHTS = [
	{
		id: 0,
		label: "Cyan"
	},
	{
		id: 1,
		label: "Neon"
	},
	{
		id: 2,
		label: "Emerald"
	}
];
const INSPECTOR_W = 216;
const COMPACT_INSPECTOR_H = 196;
const TOP_H = 44;
const BOTTOM_H = 46;
const STAGE_PAD = 0;
function App() {
	const status = signal({});
	const subId = signal(null);
	const showInspector = signal(true);
	const lastRectKey = signal("");
	let inspectorUserToggled = false;
	let initialStatusSynced = false;
	const sendCmd = async (cmd) => {
		const id = subId();
		if (!id) return;
		try {
			await host.call("ewok.subsurface.cmd", {
				id,
				cmd
			});
		} catch {}
	};
	const computeStageRect = (w, h, inspector) => {
		const compact = w < 720;
		const right = !compact && inspector ? INSPECTOR_W : 0;
		const bottomDrawer = compact && inspector ? COMPACT_INSPECTOR_H : 0;
		return {
			x: STAGE_PAD,
			y: 44,
			w: Math.max(120, Math.round(w - right - 0)),
			h: Math.max(100, Math.round(h - TOP_H - BOTTOM_H - bottomDrawer - 0))
		};
	};
	const syncSubsurfaceRect = (force = false) => {
		if (!subId()) return;
		const r = computeStageRect(vp.width(), vp.height(), showInspector());
		const key = `${r.x},${r.y},${r.w},${r.h}`;
		if (!force && key === lastRectKey()) return;
		lastRectKey.set(key);
		sendCmd(`rect ${r.x} ${r.y} ${r.w} ${r.h} 1`);
	};
	const vp = createResponsive({
		defaultWidth: 820,
		defaultHeight: 520,
		onChange: (w) => {
			if (!inspectorUserToggled) showInspector.set(w >= 720);
			syncSubsurfaceRect();
		}
	});
	const attach3D = async () => {
		for (let attempt = 0; attempt < 25; attempt++) {
			try {
				const r = computeStageRect(vp.width(), vp.height(), showInspector());
				const att = await host.call("ewok.subsurface.attach", {
					kind: "scene3d",
					x: r.x,
					y: r.y,
					width: r.w,
					height: r.h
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
	const orbit = async (dyaw, dpitch) => {
		await sendCmd(`orbit ${dyaw} ${dpitch}`);
	};
	const adjustZoom = async (delta) => {
		const cur = status().zoom ?? 420;
		const next = Math.max(220, Math.min(760, cur + delta));
		await sendCmd(`zoom ${next}`);
	};
	const toggleSpin = async () => {
		await sendCmd(`auto ${status().autoRotate === false ? 1 : 0}`);
	};
	const cycleRefresh = async () => {
		const cur = status().targetFps ?? 120;
		await sendCmd(`fps ${cur === 60 ? 120 : cur === 120 ? 0 : 60}`);
	};
	const toggleInspector = () => {
		inspectorUserToggled = true;
		showInspector.set(!showInspector());
		syncSubsurfaceRect(true);
	};
	createThemeStore({
		syncBackdrop: true,
		onChange: (tok) => ui.set(studioUiFromTokens(tok))
	});
	setTimeout(() => {
		(async () => {
			await attach3D();
			syncSubsurfaceRect(true);
		})();
		setInterval(() => {
			const id = subId();
			if (!id) return;
			(async () => {
				try {
					const st = await host.call("ewok.subsurface.status", { id });
					if (st?.ok) {
						if (!initialStatusSynced) {
							initialStatusSynced = true;
							syncSubsurfaceRect(true);
						}
						const prev = status();
						if (prev.fps !== st.fps || prev.drawMs !== st.drawMs || prev.targetFps !== st.targetFps || prev.autoRotate !== st.autoRotate || prev.zoom !== st.zoom || prev.scene !== st.scene || prev.triangles !== st.triangles || prev.g2d !== st.g2d) status.set(st);
					}
				} catch {}
			})();
		}, 200);
	}, 0);
	return (() => {
		const __nsh_hv0 = element("view");
		bindProp(__nsh_hv0, "onLayout", () => vp.onLayout);
		bindProp(__nsh_hv0, "style", () => ({
			flex: 1,
			width: "100%",
			height: "100%",
			backgroundColor: ui().bg,
			flexDirection: vp.width() < 720 ? "column" : "row"
		}));
		const __nsh_hv1 = element("view");
		prop(__nsh_hv1, "style", {
			flex: 1,
			minWidth: 0,
			height: "100%",
			flexDirection: "column"
		});
		const __nsh_hv2 = element("view");
		bindProp(__nsh_hv2, "style", () => ({
			height: TOP_H,
			paddingHorizontal: 14,
			backgroundColor: ui().bar,
			borderBottomWidth: 1,
			borderColor: ui().hairline,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between"
		}));
		const __nsh_hv6 = element("view");
		prop(__nsh_hv6, "style", {
			flexDirection: "row",
			alignItems: "center",
			gap: 8
		});
		insert(__nsh_hv6, [() => {
			const target = status().targetFps ?? 120;
			return component(Button, {
				onPress: () => void cycleRefresh(),
				get hoverStyle() {
					return { backgroundColor: ui().controlHover };
				},
				get style() {
					return {
						height: 34,
						paddingHorizontal: 10,
						borderRadius: 6,
						backgroundColor: ui().control,
						alignItems: "center",
						justifyContent: "center"
					};
				},
				get children() {
					return (() => {
						const __nsh_hv7 = element("text");
						bindProp(__nsh_hv7, "style", () => ({
							fontSize: 13,
							fontWeight: "600",
							color: ui().text
						}));
						insert(__nsh_hv7, target === 0 ? "MAX" : `${target} Hz`);
						return __nsh_hv7;
					})();
				}
			});
		}, () => component(Button, {
			onPress: toggleInspector,
			get hoverStyle() {
				return { backgroundColor: ui().controlHover };
			},
			get style() {
				return {
					width: 34,
					height: 32,
					borderRadius: 6,
					backgroundColor: showInspector() ? ui().control : "transparent",
					alignItems: "center",
					justifyContent: "center"
				};
			},
			get children() {
				return (() => {
					const __nsh_hv8 = element("image");
					prop(__nsh_hv8, "src", INSPECTOR_ICON);
					bindProp(__nsh_hv8, "style", () => ({
						width: 15,
						height: 15,
						tintColor: ui().icon
					}));
					return __nsh_hv8;
				})();
			}
		})]);
		append(__nsh_hv2, __nsh_hv6);
		insert(__nsh_hv2, () => {
			const st = status();
			const scene = SCENES[st.scene ?? 0]?.label ?? "Torus Knot";
			return (() => {
				const __nsh_hv3 = element("view");
				prop(__nsh_hv3, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 10
				});
				const __nsh_hv4 = element("text");
				bindProp(__nsh_hv4, "style", () => ({
					fontSize: 16,
					fontWeight: "600",
					color: ui().text
				}));
				insert(__nsh_hv4, scene);
				const __nsh_hv5 = element("text");
				bindProp(__nsh_hv5, "style", () => ({
					fontSize: 13,
					color: ui().secondary
				}));
				insert(__nsh_hv5, () => `${st.fps ?? 0} fps · ${st.drawMs ?? 0} ms`);
				append(__nsh_hv3, __nsh_hv4);
				append(__nsh_hv3, __nsh_hv5);
				return __nsh_hv3;
			})();
		}, __nsh_hv6);
		const __nsh_hv9 = element("view");
		bindProp(__nsh_hv9, "style", () => ({
			flex: 1,
			backgroundColor: ui().stage
		}));
		append(__nsh_hv1, __nsh_hv2);
		append(__nsh_hv1, __nsh_hv9);
		insert(__nsh_hv1, () => {
			const narrow = vp.width() < 520;
			const btnW = narrow ? 30 : 36;
			return (() => {
				const __nsh_hv10 = element("view");
				bindProp(__nsh_hv10, "style", () => ({
					height: BOTTOM_H,
					paddingHorizontal: narrow ? 10 : 16,
					backgroundColor: ui().bar,
					borderTopWidth: 1,
					borderColor: ui().hairline,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between"
				}));
				const __nsh_hv11 = element("view");
				prop(__nsh_hv11, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: narrow ? 4 : 6
				});
				const __nsh_hv13 = element("view");
				bindProp(__nsh_hv13, "style", () => ({
					width: 1,
					height: 16,
					backgroundColor: ui().hairline,
					marginHorizontal: narrow ? 2 : 4
				}));
				append(__nsh_hv11, __nsh_hv13);
				insert(__nsh_hv11, () => [
					{
						label: "←",
						dyaw: -28,
						dpitch: 0
					},
					{
						label: "→",
						dyaw: 28,
						dpitch: 0
					},
					{
						label: "↑",
						dyaw: 0,
						dpitch: -18
					},
					{
						label: "↓",
						dyaw: 0,
						dpitch: 18
					}
				].map((b) => component(Button, {
					get key() {
						return b.label;
					},
					onPress: () => void orbit(b.dyaw, b.dpitch),
					get hoverStyle() {
						return { backgroundColor: ui().controlHover };
					},
					get style() {
						return {
							width: btnW,
							height: 34,
							borderRadius: 6,
							backgroundColor: ui().control,
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return (() => {
							const __nsh_hv12 = element("text");
							bindProp(__nsh_hv12, "style", () => ({
								fontSize: narrow ? 13 : 15,
								color: ui().text
							}));
							insert(__nsh_hv12, () => b.label);
							return __nsh_hv12;
						})();
					}
				})), __nsh_hv13);
				insert(__nsh_hv11, [component(Button, {
					onPress: () => void adjustZoom(45),
					get hoverStyle() {
						return { backgroundColor: ui().controlHover };
					},
					get style() {
						return {
							width: btnW,
							height: 34,
							borderRadius: 6,
							backgroundColor: ui().control,
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return (() => {
							const __nsh_hv14 = element("text");
							bindProp(__nsh_hv14, "style", () => ({
								fontSize: narrow ? 14 : 16,
								color: ui().text
							}));
							const __nsh_hv15 = text("−");
							append(__nsh_hv14, __nsh_hv15);
							return __nsh_hv14;
						})();
					}
				}), component(Button, {
					onPress: () => void adjustZoom(-45),
					get hoverStyle() {
						return { backgroundColor: ui().controlHover };
					},
					get style() {
						return {
							width: btnW,
							height: 34,
							borderRadius: 6,
							backgroundColor: ui().control,
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return (() => {
							const __nsh_hv16 = element("text");
							bindProp(__nsh_hv16, "style", () => ({
								fontSize: narrow ? 14 : 16,
								color: ui().text
							}));
							const __nsh_hv17 = text("+");
							append(__nsh_hv16, __nsh_hv17);
							return __nsh_hv16;
						})();
					}
				})]);
				append(__nsh_hv10, __nsh_hv11);
				insert(__nsh_hv10, () => {
					const spinning = status().autoRotate !== false;
					return (() => {
						const __nsh_hv18 = element("view");
						prop(__nsh_hv18, "style", {
							flexDirection: "row",
							alignItems: "center",
							gap: narrow ? 4 : 8
						});
						insert(__nsh_hv18, [component(Button, {
							onPress: () => void toggleSpin(),
							get hoverStyle() {
								return { backgroundColor: spinning ? ui().accent : ui().controlHover };
							},
							get style() {
								return {
									height: 34,
									paddingHorizontal: narrow ? 9 : 12,
									borderRadius: 6,
									backgroundColor: spinning ? ui().accent : ui().control,
									alignItems: "center",
									justifyContent: "center"
								};
							},
							get children() {
								return (() => {
									const __nsh_hv19 = element("text");
									bindProp(__nsh_hv19, "style", () => ({
										fontSize: narrow ? 12 : 14,
										fontWeight: "600",
										color: spinning ? ui().onAccent : ui().text
									}));
									insert(__nsh_hv19, spinning ? "Spin" : "Paused");
									return __nsh_hv19;
								})();
							}
						}), component(Button, {
							onPress: () => void sendCmd("reset"),
							get hoverStyle() {
								return { backgroundColor: ui().controlHover };
							},
							style: {
								height: 34,
								paddingHorizontal: narrow ? 8 : 10,
								borderRadius: 6,
								backgroundColor: "transparent",
								alignItems: "center",
								justifyContent: "center"
							},
							get children() {
								return (() => {
									const __nsh_hv20 = element("text");
									bindProp(__nsh_hv20, "style", () => ({
										fontSize: narrow ? 12 : 14,
										color: ui().secondary
									}));
									const __nsh_hv21 = text("Reset");
									append(__nsh_hv20, __nsh_hv21);
									return __nsh_hv20;
								})();
							}
						})]);
						return __nsh_hv18;
					})();
				});
				return __nsh_hv10;
			})();
		});
		append(__nsh_hv0, __nsh_hv1);
		insert(__nsh_hv0, () => {
			if (!showInspector()) return null;
			const compact = vp.width() < 720;
			const st = status();
			const curScene = st.scene ?? 0;
			const curShade = st.shade ?? 0;
			const curLight = st.light ?? 0;
			if (compact) return (() => {
				const __nsh_hv22 = element("view");
				bindProp(__nsh_hv22, "style", () => ({
					width: "100%",
					height: COMPACT_INSPECTOR_H,
					backgroundColor: ui().inspector,
					borderTopWidth: 1,
					borderColor: ui().hairline,
					paddingHorizontal: 12,
					paddingVertical: 10,
					flexDirection: "column",
					justifyContent: "space-between",
					gap: 8
				}));
				const __nsh_hv23 = element("view");
				prop(__nsh_hv23, "style", {
					flexDirection: "column",
					gap: 4
				});
				const __nsh_hv24 = element("text");
				bindProp(__nsh_hv24, "style", () => ({
					fontSize: 11,
					fontWeight: "600",
					color: ui().muted
				}));
				const __nsh_hv25 = text("SCENE");
				append(__nsh_hv24, __nsh_hv25);
				const __nsh_hv26 = element("view");
				prop(__nsh_hv26, "style", {
					flexDirection: "row",
					gap: 4
				});
				insert(__nsh_hv26, () => SCENES.map((sc) => {
					const active = curScene === sc.id;
					return component(Button, {
						get key() {
							return sc.id;
						},
						onPress: () => void sendCmd(`scene ${sc.id}`),
						get style() {
							return {
								flex: 1,
								height: 32,
								borderRadius: 7,
								backgroundColor: active ? ui().accentSoft : ui().surface,
								alignItems: "center",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv27 = element("text");
								prop(__nsh_hv27, "numberOfLines", 1);
								bindProp(__nsh_hv27, "style", () => ({
									fontSize: 11,
									fontWeight: active ? "600" : "400",
									color: active ? ui().accent : ui().text
								}));
								insert(__nsh_hv27, () => sc.label.split(" ")[0]);
								return __nsh_hv27;
							})();
						}
					});
				}));
				append(__nsh_hv23, __nsh_hv24);
				append(__nsh_hv23, __nsh_hv26);
				const __nsh_hv28 = element("view");
				prop(__nsh_hv28, "style", {
					flexDirection: "column",
					gap: 4
				});
				const __nsh_hv29 = element("text");
				bindProp(__nsh_hv29, "style", () => ({
					fontSize: 11,
					fontWeight: "600",
					color: ui().muted
				}));
				const __nsh_hv30 = text("SHADING");
				append(__nsh_hv29, __nsh_hv30);
				const __nsh_hv31 = element("view");
				prop(__nsh_hv31, "style", {
					flexDirection: "row",
					gap: 4
				});
				insert(__nsh_hv31, () => SHADES.map((sh) => {
					const active = curShade === sh.id;
					return component(Button, {
						get key() {
							return sh.id;
						},
						onPress: () => void sendCmd(`shade ${sh.id}`),
						get style() {
							return {
								flex: 1,
								height: 30,
								borderRadius: 7,
								backgroundColor: active ? ui().control : ui().surface,
								alignItems: "center",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv32 = element("text");
								prop(__nsh_hv32, "numberOfLines", 1);
								bindProp(__nsh_hv32, "style", () => ({
									fontSize: 11,
									fontWeight: active ? "600" : "400",
									color: active ? ui().text : ui().secondary
								}));
								insert(__nsh_hv32, () => sh.label);
								return __nsh_hv32;
							})();
						}
					});
				}));
				append(__nsh_hv28, __nsh_hv29);
				append(__nsh_hv28, __nsh_hv31);
				const __nsh_hv33 = element("view");
				prop(__nsh_hv33, "style", {
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between",
					gap: 8
				});
				const __nsh_hv34 = element("view");
				bindProp(__nsh_hv34, "style", () => ({
					flex: 1,
					flexDirection: "row",
					backgroundColor: ui().surface,
					borderRadius: 8,
					padding: 2,
					gap: 2
				}));
				insert(__nsh_hv34, () => LIGHTS.map((lt) => {
					const active = curLight === lt.id;
					return component(Button, {
						get key() {
							return lt.id;
						},
						onPress: () => void sendCmd(`light ${lt.id}`),
						get style() {
							return {
								flex: 1,
								height: 28,
								borderRadius: 6,
								backgroundColor: active ? ui().control : "transparent",
								alignItems: "center",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv35 = element("text");
								bindProp(__nsh_hv35, "style", () => ({
									fontSize: 11,
									fontWeight: active ? "600" : "400",
									color: active ? ui().text : ui().secondary
								}));
								insert(__nsh_hv35, () => lt.label);
								return __nsh_hv35;
							})();
						}
					});
				}));
				const __nsh_hv36 = element("text");
				bindProp(__nsh_hv36, "style", () => ({
					fontSize: 11,
					color: ui().muted
				}));
				insert(__nsh_hv36, () => `${st.g2d ? "G2D" : "CPU"} · ${st.triangles ?? 0} tris`);
				append(__nsh_hv33, __nsh_hv34);
				append(__nsh_hv33, __nsh_hv36);
				append(__nsh_hv22, __nsh_hv23);
				append(__nsh_hv22, __nsh_hv28);
				append(__nsh_hv22, __nsh_hv33);
				return __nsh_hv22;
			})();
			return (() => {
				const __nsh_hv37 = element("view");
				bindProp(__nsh_hv37, "style", () => ({
					width: INSPECTOR_W,
					height: "100%",
					backgroundColor: ui().inspector,
					borderLeftWidth: 1,
					borderColor: ui().hairline,
					padding: 14,
					flexDirection: "column",
					justifyContent: "space-between"
				}));
				const __nsh_hv38 = element("view");
				prop(__nsh_hv38, "style", {
					flexDirection: "column",
					gap: 18
				});
				const __nsh_hv39 = element("view");
				prop(__nsh_hv39, "style", {
					flexDirection: "column",
					gap: 4
				});
				const __nsh_hv40 = element("text");
				bindProp(__nsh_hv40, "style", () => ({
					fontSize: 13,
					fontWeight: "600",
					color: ui().muted,
					paddingHorizontal: 8,
					marginBottom: 4
				}));
				const __nsh_hv41 = text("SCENE");
				append(__nsh_hv40, __nsh_hv41);
				append(__nsh_hv39, __nsh_hv40);
				insert(__nsh_hv39, () => SCENES.map((sc) => {
					const active = curScene === sc.id;
					return component(Button, {
						get key() {
							return sc.id;
						},
						onPress: () => void sendCmd(`scene ${sc.id}`),
						get hoverStyle() {
							return { backgroundColor: active ? ui().accentSoft : ui().hoverSubtle };
						},
						get style() {
							return {
								height: 40,
								paddingHorizontal: 10,
								borderRadius: 7,
								backgroundColor: active ? ui().accentSoft : "transparent",
								alignItems: "flex-start",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv42 = element("text");
								bindProp(__nsh_hv42, "style", () => ({
									fontSize: 15,
									fontWeight: active ? "600" : "400",
									color: active ? ui().accent : ui().text
								}));
								insert(__nsh_hv42, () => sc.label);
								return __nsh_hv42;
							})();
						}
					});
				}));
				const __nsh_hv43 = element("view");
				prop(__nsh_hv43, "style", {
					flexDirection: "column",
					gap: 6
				});
				const __nsh_hv44 = element("text");
				bindProp(__nsh_hv44, "style", () => ({
					fontSize: 13,
					fontWeight: "600",
					color: ui().muted,
					paddingHorizontal: 8
				}));
				const __nsh_hv45 = text("SHADING");
				append(__nsh_hv44, __nsh_hv45);
				const __nsh_hv46 = element("view");
				prop(__nsh_hv46, "style", {
					flexDirection: "column",
					gap: 4
				});
				insert(__nsh_hv46, () => [[SHADES[0], SHADES[1]], [SHADES[2], SHADES[3]]].map((pair, rIdx) => (() => {
					const __nsh_hv47 = element("view");
					prop(__nsh_hv47, "key", rIdx);
					prop(__nsh_hv47, "style", {
						flexDirection: "row",
						gap: 4
					});
					insert(__nsh_hv47, () => pair.map((sh) => {
						const active = curShade === sh.id;
						return component(Button, {
							get key() {
								return sh.id;
							},
							onPress: () => void sendCmd(`shade ${sh.id}`),
							get hoverStyle() {
								return { backgroundColor: active ? ui().controlHover : "#ffffff0d" };
							},
							get style() {
								return {
									flex: 1,
									height: 36,
									borderRadius: 7,
									backgroundColor: active ? ui().control : ui().surface,
									alignItems: "center",
									justifyContent: "center"
								};
							},
							get children() {
								return (() => {
									const __nsh_hv48 = element("text");
									bindProp(__nsh_hv48, "style", () => ({
										fontSize: 14,
										fontWeight: active ? "600" : "400",
										color: active ? ui().text : ui().secondary
									}));
									insert(__nsh_hv48, () => sh.label);
									return __nsh_hv48;
								})();
							}
						});
					}));
					return __nsh_hv47;
				})()));
				append(__nsh_hv43, __nsh_hv44);
				append(__nsh_hv43, __nsh_hv46);
				const __nsh_hv49 = element("view");
				prop(__nsh_hv49, "style", {
					flexDirection: "column",
					gap: 6
				});
				const __nsh_hv50 = element("text");
				bindProp(__nsh_hv50, "style", () => ({
					fontSize: 13,
					fontWeight: "600",
					color: ui().muted,
					paddingHorizontal: 8
				}));
				const __nsh_hv51 = text("LIGHTING");
				append(__nsh_hv50, __nsh_hv51);
				const __nsh_hv52 = element("view");
				bindProp(__nsh_hv52, "style", () => ({
					flexDirection: "row",
					backgroundColor: ui().surface,
					borderRadius: 8,
					padding: 2,
					gap: 2
				}));
				insert(__nsh_hv52, () => LIGHTS.map((lt) => {
					const active = curLight === lt.id;
					return component(Button, {
						get key() {
							return lt.id;
						},
						onPress: () => void sendCmd(`light ${lt.id}`),
						get hoverStyle() {
							return { backgroundColor: active ? ui().controlHover : "#ffffff0a" };
						},
						get style() {
							return {
								flex: 1,
								height: 34,
								borderRadius: 6,
								backgroundColor: active ? ui().control : "transparent",
								alignItems: "center",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv53 = element("text");
								bindProp(__nsh_hv53, "style", () => ({
									fontSize: 13,
									fontWeight: active ? "600" : "400",
									color: active ? ui().text : ui().secondary
								}));
								insert(__nsh_hv53, () => lt.label);
								return __nsh_hv53;
							})();
						}
					});
				}));
				append(__nsh_hv49, __nsh_hv50);
				append(__nsh_hv49, __nsh_hv52);
				append(__nsh_hv38, __nsh_hv39);
				append(__nsh_hv38, __nsh_hv43);
				append(__nsh_hv38, __nsh_hv49);
				const __nsh_hv54 = element("text");
				bindProp(__nsh_hv54, "style", () => ({
					fontSize: 13,
					color: ui().muted,
					paddingHorizontal: 6
				}));
				insert(__nsh_hv54, () => `Desk v1.3 · ${st.g2d ? "G2D" : "CPU"} · ${st.triangles ?? 0} tris`);
				append(__nsh_hv37, __nsh_hv38);
				append(__nsh_hv37, __nsh_hv54);
				return __nsh_hv37;
			})();
		});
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