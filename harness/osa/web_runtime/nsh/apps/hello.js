import * as rt from "nsh:rt";
import { append, bindProp, clone, component, element, insert, prop, setup, template, text } from "nsh:rt";
import { host, mount, signal } from "nsh";
import { Button } from "nsh/base";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.hello\",\"name\":\"Hello EwokOS\",\"version\":null,\"build\":null,\"development\":false}");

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
const __nsh_ht0 = template(["view", { style: { flex: 1 } }]);
function higFromTokens(t) {
	const light = t["--is-light"];
	const glass = t["--is-glass"];
	const mono = t["--is-pixel"];
	const acc = t["--color-accent"];
	return {
		windowBg: t["--bg-window"],
		sidebarBg: t["--bg-sidebar"],
		groupBg: t["--bg-card"],
		fieldBg: t["--bg-field"],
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
		blue: acc,
		blueHover: acc,
		blueActive: acc,
		onAccent: t["--text-on-accent"],
		onAccentPill: mono ? "#020A0424" : "#ffffff26",
		isPixel: mono,
		green: t["--color-success"],
		greenFill: mono ? "#00FF4122" : light ? "#e3f6e8" : glass ? "#34d39926" : "#1a3322",
		orange: t["--color-warning"]
	};
}
const themeRev = signal(0);
let hig = higFromTokens(resolveTokens({}));
function applyTokens(tok) {
	hig = higFromTokens(tok);
	themeRev.set(themeRev() + 1);
}
function SectionHeader(props) {
	return (() => {
		const __nsh_hv0 = element("text");
		bindProp(__nsh_hv0, "style", () => ({
			fontSize: 15,
			fontWeight: "600",
			color: hig.secondaryLabel,
			paddingHorizontal: 4
		}));
		insert(__nsh_hv0, () => props.children);
		return __nsh_hv0;
	})();
}
function GroupedBox(props) {
	return (() => {
		const __nsh_hv1 = element("view");
		bindProp(__nsh_hv1, "style", () => ({
			backgroundColor: hig.groupBg,
			borderRadius: 12,
			borderWidth: 1,
			borderColor: hig.separator,
			boxShadow: "0 6 18 rgba(0, 0, 0, 0.22)",
			flexDirection: "column",
			...props.style ?? {}
		}));
		insert(__nsh_hv1, () => props.children);
		return __nsh_hv1;
	})();
}
function SidebarItem(props) {
	return component(Button, {
		get onPress() {
			return props.onPress;
		},
		get hoverStyle() {
			return { backgroundColor: props.active ? hig.blue : hig.rowHover };
		},
		get activeStyle() {
			return { backgroundColor: props.active ? hig.blueActive : hig.controlActive };
		},
		get style() {
			return {
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between",
				height: 32,
				paddingHorizontal: 10,
				borderRadius: 7,
				backgroundColor: props.active ? hig.blue : "transparent"
			};
		},
		get children() {
			return [(() => {
				const __nsh_hv2 = element("text");
				bindProp(__nsh_hv2, "style", () => ({
					fontSize: 13,
					fontWeight: props.active ? "600" : "400",
					color: props.active ? hig.onAccent : hig.label
				}));
				insert(__nsh_hv2, () => props.label);
				return __nsh_hv2;
			})(), () => props.count ? (() => {
				const __nsh_hv3 = element("view");
				bindProp(__nsh_hv3, "style", () => ({
					backgroundColor: props.active ? hig.onAccentPill : hig.controlBg,
					borderRadius: 999,
					paddingHorizontal: 7,
					paddingVertical: 1,
					alignItems: "center",
					justifyContent: "center"
				}));
				const __nsh_hv4 = element("text");
				bindProp(__nsh_hv4, "style", () => ({
					fontSize: 11,
					fontWeight: "600",
					color: props.active ? hig.onAccent : hig.secondaryLabel
				}));
				insert(__nsh_hv4, () => props.count);
				append(__nsh_hv3, __nsh_hv4);
				return __nsh_hv3;
			})() : null];
		}
	});
}
function AccentButton(props) {
	return component(Button, {
		get onPress() {
			return props.onPress;
		},
		get hoverStyle() {
			return { backgroundColor: hig.blueHover };
		},
		get activeStyle() {
			return { backgroundColor: hig.blueActive };
		},
		get style() {
			return {
				backgroundColor: hig.blue,
				borderRadius: 7,
				paddingHorizontal: 13,
				height: 30,
				alignItems: "center",
				justifyContent: "center"
			};
		},
		get children() {
			return (() => {
				const __nsh_hv5 = element("text");
				bindProp(__nsh_hv5, "style", () => ({
					fontSize: 13,
					fontWeight: "600",
					color: hig.onAccent
				}));
				insert(__nsh_hv5, () => props.children);
				return __nsh_hv5;
			})();
		}
	});
}
function PushButton(props) {
	return component(Button, {
		get onPress() {
			return props.onPress;
		},
		get hoverStyle() {
			return { backgroundColor: hig.controlHover };
		},
		get activeStyle() {
			return { backgroundColor: hig.controlActive };
		},
		get style() {
			return {
				backgroundColor: hig.controlBg,
				borderRadius: 7,
				borderWidth: 1,
				borderColor: hig.controlBorder,
				paddingHorizontal: 12,
				height: 30,
				alignItems: "center",
				justifyContent: "center"
			};
		},
		get children() {
			return (() => {
				const __nsh_hv6 = element("text");
				bindProp(__nsh_hv6, "style", () => ({
					fontSize: 13,
					fontWeight: "500",
					color: hig.label
				}));
				insert(__nsh_hv6, () => props.children);
				return __nsh_hv6;
			})();
		}
	});
}
function MetricColumn(props) {
	return (() => {
		const __nsh_hv7 = element("view");
		bindProp(__nsh_hv7, "style", () => ({
			flex: 1,
			minWidth: 0,
			paddingHorizontal: props.compact ? 10 : 16,
			paddingVertical: props.compact ? 10 : 12,
			gap: 4,
			borderRightWidth: props.last ? 0 : 1,
			borderRightColor: hig.hairline
		}));
		const __nsh_hv8 = element("text");
		prop(__nsh_hv8, "numberOfLines", 1);
		bindProp(__nsh_hv8, "style", () => ({
			fontSize: props.compact ? 11 : 12,
			color: hig.secondaryLabel
		}));
		insert(__nsh_hv8, () => props.label);
		const __nsh_hv9 = element("text");
		prop(__nsh_hv9, "numberOfLines", 1);
		bindProp(__nsh_hv9, "style", () => ({
			fontSize: props.compact ? 18 : 22,
			fontWeight: "600",
			color: props.valueColor ?? hig.label
		}));
		insert(__nsh_hv9, () => props.value);
		const __nsh_hv10 = element("text");
		prop(__nsh_hv10, "numberOfLines", 1);
		bindProp(__nsh_hv10, "style", () => ({
			fontSize: props.compact ? 10 : 11,
			color: hig.tertiaryLabel
		}));
		insert(__nsh_hv10, () => props.detail);
		append(__nsh_hv7, __nsh_hv8);
		append(__nsh_hv7, __nsh_hv9);
		append(__nsh_hv7, __nsh_hv10);
		return __nsh_hv7;
	})();
}
function SettingsRow(props) {
	return (() => {
		const __nsh_hv11 = element("view");
		bindProp(__nsh_hv11, "style", () => ({
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			paddingVertical: 8,
			borderBottomWidth: props.last ? 0 : 1,
			borderBottomColor: hig.hairline
		}));
		const __nsh_hv12 = element("text");
		bindProp(__nsh_hv12, "style", () => ({
			fontSize: 12,
			color: hig.label
		}));
		insert(__nsh_hv12, () => props.label);
		const __nsh_hv13 = element("text");
		bindProp(__nsh_hv13, "style", () => ({
			fontSize: 12,
			color: props.valueColor ?? hig.secondaryLabel
		}));
		insert(__nsh_hv13, () => props.value);
		append(__nsh_hv11, __nsh_hv12);
		append(__nsh_hv11, __nsh_hv13);
		return __nsh_hv11;
	})();
}
function App() {
	const activeTab = signal("general");
	const count = signal(3);
	const draft = signal("");
	const events = signal([
		"12:00:01  Connected to /bin/nsh (Direct /dev/desk)",
		"12:00:01  Mounted Taffy Flexbox pixel layout tree",
		"12:00:02  Loaded Sarasa Mono SC TrueType metrics",
		"12:00:02  Compositor ready · libdui v0.2"
	]);
	setupAppState({
		capture: () => ({
			activeTab: activeTab(),
			count: count(),
			draft: draft(),
			events: events().slice(0, 20)
		}),
		restore: (st) => {
			if (st.activeTab === "general" || st.activeTab === "controls" || st.activeTab === "about") activeTab.set(st.activeTab);
			if (typeof st.count === "number" && Number.isFinite(st.count)) count.set(Math.round(st.count));
			if (typeof st.draft === "string") draft.set(st.draft);
			if (Array.isArray(st.events) && st.events.length > 0) events.set(st.events.filter((e) => typeof e === "string").slice(0, 20));
		}
	});
	const appendEvent = (msg) => {
		const idx = events().length + 1;
		const stamp = `12:00:${String(idx).padStart(2, "0")}`;
		events.set([`${stamp}  ${msg}`, ...events()]);
	};
	const increment = () => {
		const next = count() + 1;
		count.set(next);
		appendEvent(`Counter incremented to ${next}`);
	};
	const decrement = () => {
		const next = Math.max(0, count() - 1);
		count.set(next);
		appendEvent(`Counter decremented to ${next}`);
	};
	const resetCount = () => {
		count.set(0);
		appendEvent("Counter reset to 0");
	};
	const submitNote = () => {
		const trimmed = draft().trim();
		if (!trimmed) return;
		appendEvent(`Note: ${trimmed}`);
		draft.set("");
	};
	const progressPct = () => Math.min(100, Math.round(count() / 12 * 100));
	const pageTitle = () => activeTab() === "controls" ? "Controls" : activeTab() === "activity" ? "Activity" : "General";
	const pageSubtitle = () => activeTab() === "controls" ? "Interactive buttons, progress indicator, and native text input" : activeTab() === "activity" ? "Live Desk event stream with clipped scrolling" : "Native pixel GUI built with macOS Human Interface Guidelines";
	const vp = createResponsive({
		defaultWidth: 820,
		defaultHeight: 520
	});
	createThemeStore({
		syncBackdrop: true,
		onChange: (tok) => applyTokens(tok)
	});
	return (() => {
		const __nsh_hv14 = element("view");
		bindProp(__nsh_hv14, "onLayout", () => vp.onLayout);
		prop(__nsh_hv14, "style", {
			flex: 1,
			width: "100%",
			height: "100%"
		});
		insert(__nsh_hv14, () => {
			themeRev();
			const compact = vp.isCompact();
			const stackedSplit = vp.width() < 860;
			const sidebarW = vp.width() < 900 ? 168 : 192;
			const controlsSection = (() => {
				const __nsh_hv15 = element("view");
				prop(__nsh_hv15, "style", {
					flex: stackedSplit ? void 0 : 1,
					minWidth: 0,
					gap: 8,
					flexDirection: "column"
				});
				insert(__nsh_hv15, [component(SectionHeader, { get children() {
					return activeTab() === "activity" ? "Activity Feed" : "Controls & Notes";
				} }), component(GroupedBox, {
					style: {
						flex: stackedSplit ? void 0 : 1,
						padding: compact ? 12 : 14,
						gap: 12
					},
					get children() {
						return [
							(() => {
								const __nsh_hv16 = element("view");
								prop(__nsh_hv16, "style", {
									flexDirection: "column",
									gap: 7
								});
								const __nsh_hv17 = element("view");
								prop(__nsh_hv17, "style", {
									flexDirection: "row",
									alignItems: "center",
									justifyContent: "space-between"
								});
								const __nsh_hv18 = element("text");
								bindProp(__nsh_hv18, "style", () => ({
									fontSize: 14,
									fontWeight: "600",
									color: hig.label
								}));
								const __nsh_hv19 = text("Session Progress");
								append(__nsh_hv18, __nsh_hv19);
								const __nsh_hv20 = element("text");
								bindProp(__nsh_hv20, "style", () => ({
									fontSize: 13,
									color: hig.secondaryLabel
								}));
								insert(__nsh_hv20, () => `${progressPct()}%`);
								append(__nsh_hv17, __nsh_hv18);
								append(__nsh_hv17, __nsh_hv20);
								const __nsh_hv21 = element("view");
								bindProp(__nsh_hv21, "style", () => ({
									height: 8,
									borderRadius: 999,
									backgroundColor: hig.controlBg,
									overflow: "hidden"
								}));
								const __nsh_hv22 = element("view");
								bindProp(__nsh_hv22, "style", () => ({
									width: `${progressPct()}%`,
									height: 8,
									borderRadius: 999,
									backgroundColor: hig.blue
								}));
								append(__nsh_hv21, __nsh_hv22);
								append(__nsh_hv16, __nsh_hv17);
								append(__nsh_hv16, __nsh_hv21);
								return __nsh_hv16;
							})(),
							(() => {
								const __nsh_hv23 = element("view");
								prop(__nsh_hv23, "style", {
									flexDirection: "row",
									flexWrap: "wrap",
									gap: compact ? 8 : 10,
									alignItems: "center"
								});
								insert(__nsh_hv23, [
									component(AccentButton, {
										onPress: increment,
										get children() {
											return "Increment";
										}
									}),
									component(PushButton, {
										onPress: decrement,
										get children() {
											return "Decrement";
										}
									}),
									component(PushButton, {
										onPress: resetCount,
										get children() {
											return "Reset";
										}
									})
								]);
								return __nsh_hv23;
							})(),
							(() => {
								const __nsh_hv24 = element("view");
								prop(__nsh_hv24, "style", {
									flexDirection: "row",
									gap: 8,
									alignItems: "center"
								});
								const __nsh_hv25 = element("input");
								bindProp(__nsh_hv25, "value", () => draft());
								prop(__nsh_hv25, "onChange", ({ value }) => draft.set(value));
								prop(__nsh_hv25, "onSubmit", ({ text }) => {
									draft.set(text);
									submitNote();
								});
								prop(__nsh_hv25, "placeholder", compact ? "Add a note..." : "Add a note and press Return...");
								bindProp(__nsh_hv25, "style", () => ({
									flex: 1,
									minWidth: 0,
									height: compact ? 36 : 40,
									backgroundColor: hig.fieldBg,
									borderRadius: 8,
									borderWidth: 1,
									borderColor: hig.fieldBorder,
									paddingHorizontal: compact ? 10 : 14,
									color: hig.label,
									fontSize: compact ? 14 : 16
								}));
								append(__nsh_hv24, __nsh_hv25);
								insert(__nsh_hv24, component(AccentButton, {
									onPress: submitNote,
									get children() {
										return "Add";
									}
								}));
								return __nsh_hv24;
							})(),
							(() => {
								const __nsh_hv26 = element("scroll");
								prop(__nsh_hv26, "scrollbar", false);
								bindProp(__nsh_hv26, "style", () => ({
									flex: stackedSplit ? void 0 : 1,
									height: stackedSplit ? 190 : void 0,
									backgroundColor: hig.fieldBg,
									borderRadius: 10,
									borderWidth: 1,
									borderColor: hig.hairline
								}));
								const __nsh_hv27 = element("view");
								prop(__nsh_hv27, "style", {
									paddingHorizontal: compact ? 12 : 16,
									paddingVertical: 4
								});
								insert(__nsh_hv27, () => events().map((line, i) => (() => {
									const __nsh_hv28 = element("view");
									bindProp(__nsh_hv28, "key", () => String(i));
									bindProp(__nsh_hv28, "style", () => ({
										paddingVertical: compact ? 10 : 12,
										borderBottomWidth: i === events().length - 1 ? 0 : 1,
										borderBottomColor: hig.hairline
									}));
									const __nsh_hv29 = element("text");
									bindProp(__nsh_hv29, "style", () => ({
										fontSize: compact ? 13 : 14,
										color: i === 0 ? hig.label : hig.secondaryLabel
									}));
									insert(__nsh_hv29, line);
									append(__nsh_hv28, __nsh_hv29);
									return __nsh_hv28;
								})()));
								append(__nsh_hv26, __nsh_hv27);
								return __nsh_hv26;
							})()
						];
					}
				})]);
				return __nsh_hv15;
			})();
			const sysInfoSection = (() => {
				const __nsh_hv30 = element("view");
				prop(__nsh_hv30, "style", {
					width: stackedSplit ? "100%" : 248,
					gap: 8,
					flexDirection: "column"
				});
				const __nsh_hv31 = element("text");
				bindProp(__nsh_hv31, "style", () => ({
					fontSize: 11,
					color: hig.tertiaryLabel,
					paddingHorizontal: 4
				}));
				insert(__nsh_hv31, compact ? "Tap tabs above, adjust controls, or scroll the activity feed." : "Hover controls, click buttons, scroll the list with the wheel, or press Tab to move focus.");
				append(__nsh_hv30, __nsh_hv31);
				insert(__nsh_hv30, [component(SectionHeader, { get children() {
					return "System Information";
				} }), component(GroupedBox, {
					style: {
						paddingHorizontal: 14,
						paddingVertical: 4
					},
					get children() {
						return [
							component(SettingsRow, {
								label: "Backend",
								value: "ewokos"
							}),
							component(SettingsRow, {
								label: "Layout",
								value: "Taffy Flexbox"
							}),
							component(SettingsRow, {
								label: "TUI Engine",
								value: "None",
								get valueColor() {
									return hig.green;
								}
							}),
							component(SettingsRow, {
								label: "Typography",
								value: "skrifa TTF"
							}),
							component(SettingsRow, {
								label: "Protocol",
								value: "Desk v1.3"
							}),
							component(SettingsRow, {
								label: "Renderer",
								value: "libdui v0.2"
							}),
							component(SettingsRow, {
								label: "Active View",
								get value() {
									return pageTitle();
								},
								get valueColor() {
									return hig.blue;
								},
								last: true
							})
						];
					}
				})], __nsh_hv31);
				return __nsh_hv30;
			})();
			return (() => {
				const __nsh_hv32 = element("view");
				bindProp(__nsh_hv32, "style", () => ({
					flex: 1,
					flexDirection: compact ? "column" : "row",
					backgroundColor: hig.windowBg
				}));
				insert(__nsh_hv32, [() => compact ? (() => {
					const __nsh_hv33 = element("view");
					bindProp(__nsh_hv33, "style", () => ({
						backgroundColor: hig.sidebarBg,
						borderBottomWidth: 1,
						borderBottomColor: hig.separator,
						paddingHorizontal: 14,
						paddingVertical: 10,
						gap: 10
					}));
					const __nsh_hv34 = element("view");
					prop(__nsh_hv34, "style", {
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "space-between"
					});
					const __nsh_hv35 = element("view");
					prop(__nsh_hv35, "style", {
						flexDirection: "row",
						alignItems: "center",
						gap: 8
					});
					const __nsh_hv36 = element("view");
					bindProp(__nsh_hv36, "style", () => ({
						width: 28,
						height: 28,
						borderRadius: 7,
						...hig.isPixel ? { backgroundColor: hig.blue } : { backgroundImage: "linear-gradient(180deg, #2997ff, #0071e3)" },
						alignItems: "center",
						justifyContent: "center"
					}));
					const __nsh_hv37 = element("text");
					bindProp(__nsh_hv37, "style", () => ({
						fontSize: 14,
						fontWeight: "700",
						color: hig.onAccent
					}));
					const __nsh_hv38 = text("E");
					append(__nsh_hv37, __nsh_hv38);
					append(__nsh_hv36, __nsh_hv37);
					const __nsh_hv39 = element("view");
					prop(__nsh_hv39, "style", { flexDirection: "column" });
					const __nsh_hv40 = element("text");
					bindProp(__nsh_hv40, "style", () => ({
						fontSize: 14,
						fontWeight: "700",
						color: hig.label
					}));
					const __nsh_hv41 = text("EwokOS");
					append(__nsh_hv40, __nsh_hv41);
					const __nsh_hv42 = element("text");
					bindProp(__nsh_hv42, "style", () => ({
						fontSize: 10,
						color: hig.tertiaryLabel
					}));
					const __nsh_hv43 = text("Native /bin/nsh");
					append(__nsh_hv42, __nsh_hv43);
					append(__nsh_hv39, __nsh_hv40);
					append(__nsh_hv39, __nsh_hv42);
					append(__nsh_hv35, __nsh_hv36);
					append(__nsh_hv35, __nsh_hv39);
					const __nsh_hv44 = element("view");
					bindProp(__nsh_hv44, "style", () => ({
						flexDirection: "row",
						alignItems: "center",
						gap: 5,
						backgroundColor: hig.greenFill,
						borderRadius: 999,
						borderWidth: 1,
						borderColor: "#254d33",
						paddingHorizontal: 9,
						paddingVertical: 3
					}));
					const __nsh_hv45 = element("view");
					bindProp(__nsh_hv45, "style", () => ({
						width: 6,
						height: 6,
						borderRadius: 999,
						backgroundColor: hig.green
					}));
					const __nsh_hv46 = element("text");
					bindProp(__nsh_hv46, "style", () => ({
						fontSize: 11,
						fontWeight: "600",
						color: hig.green
					}));
					const __nsh_hv47 = text("Connected");
					append(__nsh_hv46, __nsh_hv47);
					append(__nsh_hv44, __nsh_hv45);
					append(__nsh_hv44, __nsh_hv46);
					append(__nsh_hv34, __nsh_hv35);
					append(__nsh_hv34, __nsh_hv44);
					const __nsh_hv48 = element("view");
					bindProp(__nsh_hv48, "style", () => ({
						flexDirection: "row",
						gap: 4,
						backgroundColor: hig.fieldBg,
						borderRadius: 9,
						padding: 3,
						borderWidth: 1,
						borderColor: hig.hairline
					}));
					insert(__nsh_hv48, () => [
						{
							id: "general",
							label: "General"
						},
						{
							id: "controls",
							label: `Controls (${count()})`
						},
						{
							id: "activity",
							label: `Activity (${events().length})`
						}
					].map((t) => {
						const sel = activeTab() === t.id;
						return component(Button, {
							get key() {
								return t.id;
							},
							onPress: () => activeTab.set(t.id),
							get style() {
								return {
									flex: 1,
									height: 30,
									borderRadius: 7,
									backgroundColor: sel ? hig.blue : "transparent",
									alignItems: "center",
									justifyContent: "center"
								};
							},
							get children() {
								return (() => {
									const __nsh_hv49 = element("text");
									prop(__nsh_hv49, "numberOfLines", 1);
									bindProp(__nsh_hv49, "style", () => ({
										fontSize: 12,
										fontWeight: sel ? "600" : "500",
										color: sel ? hig.onAccent : hig.secondaryLabel
									}));
									insert(__nsh_hv49, () => t.label);
									return __nsh_hv49;
								})();
							}
						});
					}));
					append(__nsh_hv33, __nsh_hv34);
					append(__nsh_hv33, __nsh_hv48);
					return __nsh_hv33;
				})() : (() => {
					const __nsh_hv50 = element("view");
					bindProp(__nsh_hv50, "style", () => ({
						width: sidebarW,
						backgroundColor: hig.sidebarBg,
						borderRightWidth: 1,
						borderRightColor: hig.separator,
						paddingHorizontal: 10,
						paddingVertical: 14,
						gap: 14,
						flexDirection: "column"
					}));
					const __nsh_hv51 = element("view");
					prop(__nsh_hv51, "style", {
						flexDirection: "row",
						alignItems: "center",
						gap: 10,
						paddingHorizontal: 4
					});
					const __nsh_hv52 = element("view");
					bindProp(__nsh_hv52, "style", () => ({
						width: 32,
						height: 32,
						borderRadius: 8,
						...hig.isPixel ? { backgroundColor: hig.blue } : { backgroundImage: "linear-gradient(180deg, #2997ff, #0071e3)" },
						alignItems: "center",
						justifyContent: "center",
						boxShadow: "0 3 10 rgba(0, 0, 0, 0.28)"
					}));
					const __nsh_hv53 = element("text");
					bindProp(__nsh_hv53, "style", () => ({
						fontSize: 16,
						fontWeight: "700",
						color: hig.onAccent
					}));
					const __nsh_hv54 = text("E");
					append(__nsh_hv53, __nsh_hv54);
					append(__nsh_hv52, __nsh_hv53);
					const __nsh_hv55 = element("view");
					prop(__nsh_hv55, "style", {
						flexDirection: "column",
						gap: 1
					});
					const __nsh_hv56 = element("text");
					bindProp(__nsh_hv56, "style", () => ({
						fontSize: 14,
						fontWeight: "600",
						color: hig.label
					}));
					const __nsh_hv57 = text("EwokOS");
					append(__nsh_hv56, __nsh_hv57);
					const __nsh_hv58 = element("text");
					bindProp(__nsh_hv58, "style", () => ({
						fontSize: 11,
						color: hig.tertiaryLabel
					}));
					const __nsh_hv59 = text("Desktop 0.2");
					append(__nsh_hv58, __nsh_hv59);
					append(__nsh_hv55, __nsh_hv56);
					append(__nsh_hv55, __nsh_hv58);
					append(__nsh_hv51, __nsh_hv52);
					append(__nsh_hv51, __nsh_hv55);
					const __nsh_hv60 = element("view");
					prop(__nsh_hv60, "style", {
						flexDirection: "column",
						gap: 3
					});
					const __nsh_hv61 = element("text");
					bindProp(__nsh_hv61, "style", () => ({
						fontSize: 11,
						fontWeight: "600",
						color: hig.tertiaryLabel,
						paddingHorizontal: 10,
						marginBottom: 2
					}));
					const __nsh_hv62 = text("Workspace");
					append(__nsh_hv61, __nsh_hv62);
					append(__nsh_hv60, __nsh_hv61);
					insert(__nsh_hv60, [
						component(SidebarItem, {
							label: "General",
							get active() {
								return activeTab() === "general";
							},
							onPress: () => activeTab.set("general")
						}),
						component(SidebarItem, {
							label: "Controls",
							get count() {
								return String(count());
							},
							get active() {
								return activeTab() === "controls";
							},
							onPress: () => activeTab.set("controls")
						}),
						component(SidebarItem, {
							label: "Activity",
							get count() {
								return String(events().length);
							},
							get active() {
								return activeTab() === "activity";
							},
							onPress: () => activeTab.set("activity")
						})
					]);
					const __nsh_hv63 = clone(__nsh_ht0);
					const __nsh_hv64 = element("view");
					bindProp(__nsh_hv64, "style", () => ({
						flexDirection: "row",
						alignItems: "center",
						gap: 10,
						paddingHorizontal: 10,
						paddingVertical: 10,
						borderTopWidth: 1,
						borderTopColor: hig.hairline
					}));
					const __nsh_hv65 = element("view");
					bindProp(__nsh_hv65, "style", () => ({
						width: 9,
						height: 9,
						borderRadius: 999,
						backgroundColor: hig.green
					}));
					const __nsh_hv66 = element("view");
					prop(__nsh_hv66, "style", {
						flexDirection: "column",
						gap: 1
					});
					const __nsh_hv67 = element("text");
					bindProp(__nsh_hv67, "style", () => ({
						fontSize: 12,
						color: hig.label
					}));
					const __nsh_hv68 = text("Native /bin/nsh");
					append(__nsh_hv67, __nsh_hv68);
					const __nsh_hv69 = element("text");
					bindProp(__nsh_hv69, "style", () => ({
						fontSize: 11,
						color: hig.tertiaryLabel
					}));
					const __nsh_hv70 = text("Direct /dev/desk");
					append(__nsh_hv69, __nsh_hv70);
					append(__nsh_hv66, __nsh_hv67);
					append(__nsh_hv66, __nsh_hv69);
					append(__nsh_hv64, __nsh_hv65);
					append(__nsh_hv64, __nsh_hv66);
					append(__nsh_hv50, __nsh_hv51);
					append(__nsh_hv50, __nsh_hv60);
					append(__nsh_hv50, __nsh_hv63);
					append(__nsh_hv50, __nsh_hv64);
					return __nsh_hv50;
				})(), () => stackedSplit ? (() => {
					const __nsh_hv71 = element("scroll");
					prop(__nsh_hv71, "scrollbar", false);
					prop(__nsh_hv71, "style", {
						flex: 1,
						minWidth: 0
					});
					prop(__nsh_hv71, "contentStyle", {
						paddingHorizontal: compact ? 14 : 18,
						paddingVertical: compact ? 12 : 16,
						gap: 14,
						flexDirection: "column"
					});
					insert(__nsh_hv71, [
						() => !compact ? (() => {
							const __nsh_hv72 = element("view");
							prop(__nsh_hv72, "style", {
								flexDirection: "row",
								alignItems: "center",
								justifyContent: "space-between"
							});
							const __nsh_hv73 = element("view");
							prop(__nsh_hv73, "style", {
								flexDirection: "column",
								gap: 2,
								flex: 1,
								minWidth: 0
							});
							const __nsh_hv74 = element("text");
							bindProp(__nsh_hv74, "style", () => ({
								fontSize: 20,
								fontWeight: "700",
								color: hig.label
							}));
							insert(__nsh_hv74, () => pageTitle());
							const __nsh_hv75 = element("text");
							prop(__nsh_hv75, "numberOfLines", 1);
							bindProp(__nsh_hv75, "style", () => ({
								fontSize: 12,
								color: hig.secondaryLabel
							}));
							insert(__nsh_hv75, () => pageSubtitle());
							append(__nsh_hv73, __nsh_hv74);
							append(__nsh_hv73, __nsh_hv75);
							const __nsh_hv76 = element("view");
							bindProp(__nsh_hv76, "style", () => ({
								flexDirection: "row",
								alignItems: "center",
								gap: 6,
								backgroundColor: hig.greenFill,
								borderRadius: 999,
								borderWidth: 1,
								borderColor: "#254d33",
								paddingHorizontal: 10,
								paddingVertical: 4
							}));
							const __nsh_hv77 = element("view");
							bindProp(__nsh_hv77, "style", () => ({
								width: 7,
								height: 7,
								borderRadius: 999,
								backgroundColor: hig.green
							}));
							const __nsh_hv78 = element("text");
							bindProp(__nsh_hv78, "style", () => ({
								fontSize: 12,
								fontWeight: "600",
								color: hig.green
							}));
							const __nsh_hv79 = text("Connected");
							append(__nsh_hv78, __nsh_hv79);
							append(__nsh_hv76, __nsh_hv77);
							append(__nsh_hv76, __nsh_hv78);
							append(__nsh_hv72, __nsh_hv73);
							append(__nsh_hv72, __nsh_hv76);
							return __nsh_hv72;
						})() : (() => {
							const __nsh_hv80 = element("view");
							prop(__nsh_hv80, "style", {
								flexDirection: "column",
								gap: 2
							});
							const __nsh_hv81 = element("text");
							bindProp(__nsh_hv81, "style", () => ({
								fontSize: 18,
								fontWeight: "700",
								color: hig.label
							}));
							insert(__nsh_hv81, () => pageTitle());
							const __nsh_hv82 = element("text");
							bindProp(__nsh_hv82, "style", () => ({
								fontSize: 12,
								color: hig.secondaryLabel
							}));
							insert(__nsh_hv82, () => pageSubtitle());
							append(__nsh_hv80, __nsh_hv81);
							append(__nsh_hv80, __nsh_hv82);
							return __nsh_hv80;
						})(),
						component(GroupedBox, {
							style: { flexDirection: "row" },
							get children() {
								return [
									component(MetricColumn, {
										label: "Interactions",
										get value() {
											return String(count());
										},
										detail: "Hit-tested",
										get valueColor() {
											return hig.blue;
										},
										compact
									}),
									component(MetricColumn, {
										label: "Typography",
										value: "14–30px",
										detail: "TrueType",
										compact
									}),
									component(MetricColumn, {
										label: "Activity",
										get value() {
											return String(events().length);
										},
										detail: "ScrollView",
										get valueColor() {
											return hig.green;
										},
										compact,
										last: true
									})
								];
							}
						}),
						controlsSection,
						sysInfoSection
					]);
					return __nsh_hv71;
				})() : (() => {
					const __nsh_hv83 = element("view");
					prop(__nsh_hv83, "style", {
						flex: 1,
						minWidth: 0,
						paddingHorizontal: 20,
						paddingVertical: 16,
						gap: 14,
						flexDirection: "column"
					});
					const __nsh_hv84 = element("view");
					prop(__nsh_hv84, "style", {
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "space-between"
					});
					const __nsh_hv85 = element("view");
					prop(__nsh_hv85, "style", {
						flexDirection: "column",
						gap: 2
					});
					const __nsh_hv86 = element("text");
					bindProp(__nsh_hv86, "style", () => ({
						fontSize: 21,
						fontWeight: "700",
						color: hig.label
					}));
					insert(__nsh_hv86, () => pageTitle());
					const __nsh_hv87 = element("text");
					bindProp(__nsh_hv87, "style", () => ({
						fontSize: 13,
						color: hig.secondaryLabel
					}));
					insert(__nsh_hv87, () => pageSubtitle());
					append(__nsh_hv85, __nsh_hv86);
					append(__nsh_hv85, __nsh_hv87);
					const __nsh_hv88 = element("view");
					bindProp(__nsh_hv88, "style", () => ({
						flexDirection: "row",
						alignItems: "center",
						gap: 6,
						backgroundColor: hig.greenFill,
						borderRadius: 999,
						borderWidth: 1,
						borderColor: "#254d33",
						paddingHorizontal: 10,
						paddingVertical: 4
					}));
					const __nsh_hv89 = element("view");
					bindProp(__nsh_hv89, "style", () => ({
						width: 7,
						height: 7,
						borderRadius: 999,
						backgroundColor: hig.green
					}));
					const __nsh_hv90 = element("text");
					bindProp(__nsh_hv90, "style", () => ({
						fontSize: 12,
						fontWeight: "600",
						color: hig.green
					}));
					const __nsh_hv91 = text("Connected");
					append(__nsh_hv90, __nsh_hv91);
					append(__nsh_hv88, __nsh_hv89);
					append(__nsh_hv88, __nsh_hv90);
					append(__nsh_hv84, __nsh_hv85);
					append(__nsh_hv84, __nsh_hv88);
					const __nsh_hv92 = element("view");
					prop(__nsh_hv92, "style", {
						flex: 1,
						flexDirection: "row",
						gap: 14,
						minWidth: 0
					});
					insert(__nsh_hv92, [controlsSection, sysInfoSection]);
					append(__nsh_hv83, __nsh_hv84);
					append(__nsh_hv83, __nsh_hv92);
					insert(__nsh_hv83, component(GroupedBox, {
						style: { flexDirection: "row" },
						get children() {
							return [
								component(MetricColumn, {
									label: "Interactions",
									get value() {
										return String(count());
									},
									detail: "Pixel hit-tested",
									get valueColor() {
										return hig.blue;
									}
								}),
								component(MetricColumn, {
									label: "Typography",
									value: "14–30px",
									detail: "TrueType skrifa"
								}),
								component(MetricColumn, {
									label: "Activity Log",
									get value() {
										return String(events().length);
									},
									detail: "Clipped ScrollView",
									get valueColor() {
										return hig.green;
									},
									last: true
								})
							];
						}
					}), __nsh_hv92);
					return __nsh_hv83;
				})()]);
				return __nsh_hv32;
			})();
		});
		return __nsh_hv14;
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