import * as rt from "nsh:rt";
import { append, bindProp, component, element, insert, prop, setup, text } from "nsh:rt";
import { cleanup, host, mount, signal } from "nsh";
import { Terminal } from "nsh/base";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.terminal\",\"name\":\"Terminal\",\"version\":null,\"build\":null,\"development\":false}");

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
function terminalPaletteFor(tokens) {
	if (tokens["--is-pixel"]) return {
		foreground: "#4DFF78",
		background: "#020804",
		ansi: [
			"#041409",
			"#1FD44E",
			"#39FF6A",
			"#80FF9E",
			"#14B844",
			"#2CE65D",
			"#66FF8C",
			"#B8FFC9",
			"#108A32",
			"#39FF6A",
			"#5CFF85",
			"#9EFFB5",
			"#2CE65D",
			"#4DFF78",
			"#80FF9E",
			"#E6FFEC"
		]
	};
	if (tokens["--is-light"]) return {
		foreground: "#1E293B",
		background: "#FFFFFF",
		ansi: [
			"#1E293B",
			"#DC2626",
			"#16A34A",
			"#CA8A04",
			"#2563EB",
			"#9333EA",
			"#0891B2",
			"#64748B",
			"#475569",
			"#EF4444",
			"#22C55E",
			"#EAB308",
			"#3B82F6",
			"#A855F7",
			"#06B6D4",
			"#0F172A"
		]
	};
	if (tokens["--is-glass"]) return {
		foreground: "#F1F5F9",
		background: "#090E1A00",
		ansi: [
			"#1E293B",
			"#FB7185",
			"#34D399",
			"#FBBF24",
			"#60A5FA",
			"#C084FC",
			"#22D3EE",
			"#E2E8F0",
			"#64748B",
			"#FDA4AF",
			"#6EE7B7",
			"#FDE68A",
			"#93C5FD",
			"#D8B4FE",
			"#67E8F9",
			"#FFFFFF"
		]
	};
	return {
		foreground: "#E6EDF3",
		background: tokens["--bg-stage"],
		ansi: [
			"#161B22",
			"#FF7B72",
			"#3FB950",
			"#D29922",
			"#58A6FF",
			"#BC8CFF",
			"#39C5CF",
			"#B1BAC4",
			"#6E7681",
			"#FFA198",
			"#56D364",
			"#E3B341",
			"#79C0FF",
			"#D2A8FF",
			"#56D4DD",
			"#F0F6FC"
		]
	};
}
function TerminalApp() {
	const theme = createThemeStore({ syncBackdrop: true });
	const resp = createResponsive();
	let nextTabId = 1;
	const termRefs = /* @__PURE__ */ new Map();
	const spawnedTabs = /* @__PURE__ */ new Set();
	const pendingOutput = /* @__PURE__ */ new Map();
	const promptCarry = /* @__PURE__ */ new Map();
	const EWOK_PROMPT_RE = /\x1b\[4m\[\/dev\/term\d+(?::([^\]]+))?\]:([^$#\x1b]+)([$#])\x1b\[0m /g;
	const formatAppleDir = (path, user) => {
		const clean = path.length > 1 ? path.replace(/\/+$/, "") : path;
		if (clean === "/" || clean === "") return "/";
		if (clean === `/home/${user}` || clean === "/root") return "~";
		const slash = clean.lastIndexOf("/");
		return slash >= 0 ? clean.slice(slash + 1) || "/" : clean;
	};
	const formatAppleOutput = (tabId, raw) => {
		const text = (promptCarry.get(tabId) ?? "") + raw;
		promptCarry.delete(tabId);
		let lastDir = null;
		let out = text.replace(EWOK_PROMPT_RE, (_m, userPart, pathPart, markPart) => {
			const user = userPart && userPart.length > 0 ? userPart : markPart === "#" ? "root" : "ewok";
			const dir = formatAppleDir(pathPart, user);
			const sigil = markPart === "#" ? "#" : "%";
			lastDir = dir;
			return `${user}@EwokOS ${dir} ${sigil} `;
		});
		out = out.replace(/\x1b\[2J/g, "\x1B[2J\x1B[H");
		const partialIdx = out.lastIndexOf("\x1B[4m[/dev/term");
		if (partialIdx >= 0 && out.length - partialIdx < 160 && !out.slice(partialIdx).includes("\x1B[0m ")) {
			promptCarry.set(tabId, out.slice(partialIdx));
			out = out.slice(0, partialIdx);
		} else if (out.endsWith("\x1B[2")) {
			promptCarry.set(tabId, "\x1B[2");
			out = out.slice(0, -3);
		}
		if (lastDir !== null) {
			const cur = getTab(tabId);
			if (cur && cur.title !== lastDir) updateTab(tabId, { title: lastDir });
		}
		return out;
	};
	const writeTermOutput = (tabId, raw) => {
		const formatted = formatAppleOutput(tabId, raw);
		if (formatted) termRefs.get(tabId)?.write(formatted);
	};
	const makeTab = (id) => ({
		id,
		title: "~",
		sid: null,
		pid: null,
		dev: "",
		cols: 80,
		rows: 24,
		status: "starting",
		exitCode: null,
		error: null
	});
	const MAX_TABS = 6;
	const SLOTS = [
		0,
		1,
		2,
		3,
		4,
		5
	];
	const initialTab = makeTab(nextTabId++);
	const slotTabIds = SLOTS.map((idx) => signal(idx === 0 ? initialTab.id : null));
	const tabIds = signal([initialTab.id]);
	const tabs = signal([initialTab]);
	const activeTabId = signal(initialTab.id);
	const fontSize = signal(13);
	const stageHeight = signal(0);
	const bellFlash = signal(false);
	const STAGE_PAD_TOP = 4;
	const STAGE_PAD_BOTTOM = 4;
	const STAGE_PAD_X = 10;
	const lineHeight = () => Math.round(fontSize() * 1.35);
	const snappedTerminalHeight = () => {
		const avail = stageHeight() - STAGE_PAD_TOP - STAGE_PAD_BOTTOM;
		const lh = lineHeight();
		return avail >= lh ? Math.floor(avail / lh) * lh : 0;
	};
	const getTab = (id) => tabs().find((t) => t.id === id);
	const activeTab = () => getTab(activeTabId()) ?? tabs()[0];
	const tok = () => theme.tokens();
	const updateTab = (tabId, patch) => {
		tabs.set(tabs().map((t) => t.id === tabId ? {
			...t,
			...patch
		} : t));
	};
	const syncKeepAlive = () => {
		const anyLive = tabs().some((t) => t.status === "running" || t.status === "starting");
		host.call("ewok.lifecycle.setKeepAlive", { active: anyLive }).catch(() => {});
	};
	const flushPendingOutput = (tabId, sid) => {
		const queued = pendingOutput.get(sid);
		const ref = termRefs.get(tabId);
		if (!queued || !ref) return;
		pendingOutput.delete(sid);
		for (const chunk of queued) writeTermOutput(tabId, chunk);
	};
	const spawnForTab = async (tabId, cols, rows) => {
		if (spawnedTabs.has(tabId)) return;
		spawnedTabs.add(tabId);
		const c = Math.max(20, Math.min(300, Math.floor(cols || 80)));
		const r = Math.max(6, Math.min(120, Math.floor(rows || 24)));
		updateTab(tabId, {
			status: "starting",
			cols: c,
			rows: r,
			error: null,
			exitCode: null
		});
		syncKeepAlive();
		try {
			const reply = await host.call("ewok.term.spawn", {
				cols: c,
				rows: r,
				shell: "/bin/shell"
			});
			if (reply?.ok && typeof reply.sid === "number" && reply.sid > 0) {
				const sid = reply.sid;
				if (!tabs().some((t) => t.id === tabId)) {
					host.call("ewok.term.close", { sid }).catch(() => {});
					return;
				}
				updateTab(tabId, {
					sid,
					pid: typeof reply.pid === "number" ? reply.pid : null,
					dev: typeof reply.dev === "string" ? reply.dev : "",
					cols: typeof reply.cols === "number" ? reply.cols : c,
					rows: typeof reply.rows === "number" ? reply.rows : r,
					status: "running",
					error: null
				});
				flushPendingOutput(tabId, sid);
				if (activeTabId() === tabId) termRefs.get(tabId)?.focus();
				syncKeepAlive();
			} else {
				const msg = reply?.error || "Failed to spawn /bin/shell";
				updateTab(tabId, {
					status: "error",
					error: msg
				});
				termRefs.get(tabId)?.write(`\r\n\x1b[31m[terminal] ${msg}\x1b[0m\r\n`);
				syncKeepAlive();
			}
		} catch (err) {
			const msg = String(err);
			updateTab(tabId, {
				status: "error",
				error: msg
			});
			termRefs.get(tabId)?.write(`\r\n\x1b[31m[terminal] ${msg}\x1b[0m\r\n`);
			syncKeepAlive();
		}
	};
	const scheduleFallbackSpawn = (tabId) => {
		setTimeout(() => {
			const cur = getTab(tabId);
			if (cur && !spawnedTabs.has(tabId)) spawnForTab(tabId, cur.cols, cur.rows);
		}, 180);
	};
	scheduleFallbackSpawn(initialTab.id);
	const offData = host.on("ewok.term.data", (raw) => {
		const ev = raw;
		if (!ev || typeof ev.sid !== "number" || typeof ev.data !== "string" || !ev.data) return;
		const owner = tabs().find((t) => t.sid === ev.sid);
		if (!owner) {
			const list = pendingOutput.get(ev.sid) ?? [];
			list.push(ev.data);
			pendingOutput.set(ev.sid, list);
			return;
		}
		writeTermOutput(owner.id, ev.data);
	});
	const offExit = host.on("ewok.term.exit", (raw) => {
		const ev = raw;
		if (!ev || typeof ev.sid !== "number") return;
		const owner = tabs().find((t) => t.sid === ev.sid);
		if (!owner) return;
		const code = typeof ev.code === "number" ? ev.code : 0;
		updateTab(owner.id, {
			status: "exited",
			exitCode: code
		});
		termRefs.get(owner.id)?.write(`\r\n\x1b[2m[Process exited with status ${code} — click Restart to start a new shell]\x1b[0m\r\n`);
		syncKeepAlive();
	});
	const closeAllSessions = () => {
		for (const t of tabs()) if (t.sid !== null) host.call("ewok.term.close", { sid: t.sid }).catch(() => {});
		host.call("ewok.lifecycle.setKeepAlive", { active: false }).catch(() => {});
	};
	cleanup(() => {
		offData();
		offExit();
		closeAllSessions();
	});
	const sendData = (tabId, data) => {
		const t = getTab(tabId);
		if (!t || t.sid === null || t.status !== "running") return;
		host.call("ewok.term.write", {
			sid: t.sid,
			data
		}).catch(() => {});
	};
	const handleResize = (tabId, cols, rows) => {
		const c = Math.max(20, Math.min(300, Math.floor(cols)));
		const r = Math.max(6, Math.min(120, Math.floor(rows)));
		const cur = getTab(tabId);
		if (!cur) return;
		if (!spawnedTabs.has(tabId)) {
			spawnForTab(tabId, c, r);
			return;
		}
		if (cur.cols === c && cur.rows === r) return;
		updateTab(tabId, {
			cols: c,
			rows: r
		});
		if (cur.sid !== null && cur.status === "running") host.call("ewok.term.resize", {
			sid: cur.sid,
			cols: c,
			rows: r
		}).catch(() => {});
	};
	const selectTab = (tabId) => {
		activeTabId.set(tabId);
		termRefs.get(tabId)?.focus();
		setTimeout(() => termRefs.get(tabId)?.focus(), 10);
	};
	const addTab = () => {
		if (tabs().length >= MAX_TABS) return;
		const freeSlot = slotTabIds.find((s) => s() === null);
		if (!freeSlot) return;
		const nt = makeTab(nextTabId++);
		tabs.set([...tabs(), nt]);
		tabIds.set([...tabIds(), nt.id]);
		freeSlot.set(nt.id);
		activeTabId.set(nt.id);
		scheduleFallbackSpawn(nt.id);
	};
	const closeTab = (tabId) => {
		const list = tabs();
		const target = list.find((t) => t.id === tabId);
		if (target?.sid !== null && target?.sid !== void 0) host.call("ewok.term.close", { sid: target.sid }).catch(() => {});
		spawnedTabs.delete(tabId);
		promptCarry.delete(tabId);
		termRefs.delete(tabId);
		const ownerSlot = slotTabIds.find((s) => s() === tabId);
		const remaining = list.filter((t) => t.id !== tabId);
		if (remaining.length === 0) {
			const fresh = makeTab(nextTabId++);
			tabs.set([fresh]);
			tabIds.set([fresh.id]);
			if (ownerSlot) ownerSlot.set(fresh.id);
			else slotTabIds[0].set(fresh.id);
			activeTabId.set(fresh.id);
			scheduleFallbackSpawn(fresh.id);
		} else {
			if (ownerSlot) ownerSlot.set(null);
			tabs.set(remaining);
			tabIds.set(remaining.map((t) => t.id));
			if (activeTabId() === tabId) {
				const nextId = remaining[remaining.length - 1].id;
				selectTab(nextId);
			}
		}
		syncKeepAlive();
	};
	const restartActiveTab = async () => {
		const cur = activeTab();
		if (!cur) return;
		if (cur.sid !== null) await host.call("ewok.term.close", { sid: cur.sid }).catch(() => {});
		spawnedTabs.delete(cur.id);
		promptCarry.delete(cur.id);
		updateTab(cur.id, {
			sid: null,
			pid: null,
			status: "starting",
			exitCode: null,
			error: null
		});
		termRefs.get(cur.id)?.reset();
		await spawnForTab(cur.id, cur.cols, cur.rows);
	};
	const clearActiveTab = () => {
		const cur = activeTab();
		if (!cur) return;
		const ref = termRefs.get(cur.id);
		if (!ref) return;
		ref.reset();
		if (cur.sid !== null && cur.status === "running") host.call("ewok.term.write", {
			sid: cur.sid,
			data: "\r"
		}).catch(() => {});
		ref.focus();
	};
	const sendCtrlC = () => {
		const cur = activeTab();
		if (!cur) return;
		sendData(cur.id, "");
		termRefs.get(cur.id)?.focus();
	};
	const bumpFontSize = (delta) => {
		const next = Math.max(10, Math.min(22, fontSize() + delta));
		fontSize.set(next);
		const cur = activeTab();
		if (cur) setTimeout(() => termRefs.get(cur.id)?.focus(), 10);
	};
	const triggerBell = () => {
		bellFlash.set(true);
		setTimeout(() => bellFlash.set(false), 140);
	};
	const isCompact = () => resp.isCompact();
	const statusText = () => {
		const cur = activeTab();
		if (!cur) return "Idle";
		if (cur.status === "running") return cur.pid ? `/bin/shell · PID ${cur.pid}` : "/bin/shell";
		if (cur.status === "starting") return "Starting /bin/shell…";
		if (cur.status === "exited") return `Exited (${cur.exitCode ?? 0})`;
		return cur.error ?? "Error";
	};
	const restartHighlighted = () => activeTab()?.status === "exited" || activeTab()?.status === "error";
	const dotColorFor = (id) => {
		const st = getTab(id)?.status ?? "starting";
		if (st === "running") return tok()["--color-success"];
		if (st === "starting") return tok()["--color-warning"];
		return tok()["--color-danger"];
	};
	const TerminalPane = (props) => (() => {
		const __nsh_hv0 = element("view");
		bindProp(__nsh_hv0, "style", () => snappedTerminalHeight() > 0 ? {
			height: snappedTerminalHeight(),
			width: "100%"
		} : {
			flex: 1,
			width: "100%"
		});
		insert(__nsh_hv0, component(Terminal, {
			ref: (r) => {
				termRefs.set(props.id, r);
				const cur = getTab(props.id);
				if (cur?.sid !== null && cur?.sid !== void 0) flushPendingOutput(props.id, cur.sid);
				if (activeTabId() === props.id) r.focus();
			},
			get fontSize() {
				return fontSize();
			},
			get lineHeight() {
				return lineHeight();
			},
			scrollback: 2e3,
			cursorBlink: true,
			get palette() {
				return terminalPaletteFor(tok());
			},
			accessibilityLabel: "EwokOS Terminal",
			onData: ({ data }) => sendData(props.id, data),
			onResize: ({ cols, rows }) => handleResize(props.id, cols, rows),
			onTitleChange: ({ title }) => {
				if (title) updateTab(props.id, { title });
			},
			onBell: triggerBell,
			style: { flex: 1 }
		}));
		return __nsh_hv0;
	})();
	return (() => {
		const __nsh_hv1 = element("view");
		bindProp(__nsh_hv1, "style", () => ({
			flex: 1,
			flexDirection: "column",
			backgroundColor: tok()["--bg-window"]
		}));
		const __nsh_hv2 = element("view");
		bindProp(__nsh_hv2, "style", () => ({
			height: isCompact() ? 34 : 30,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			paddingLeft: 10,
			paddingRight: 10,
			gap: 8,
			backgroundColor: tok()["--bg-titlebar"],
			borderBottomWidth: 1,
			borderBottomColor: tok()["--border-hairline"]
		}));
		const __nsh_hv3 = element("view");
		prop(__nsh_hv3, "style", {
			flexDirection: "row",
			alignItems: "center",
			gap: 5,
			flex: 1
		});
		insert(__nsh_hv3, [() => tabIds().map((id) => (() => {
			const __nsh_hv4 = element("view");
			bindProp(__nsh_hv4, "key", () => String(id));
			prop(__nsh_hv4, "onPress", () => selectTab(id));
			bindProp(__nsh_hv4, "style", () => ({
				flexDirection: "row",
				alignItems: "center",
				gap: 6,
				height: 22,
				paddingLeft: 9,
				paddingRight: tabIds().length > 1 ? 5 : 9,
				borderRadius: 6,
				backgroundColor: activeTabId() === id ? tok()["--bg-control"] : "transparent",
				borderWidth: 1,
				borderColor: activeTabId() === id ? tok()["--border-hairline"] : "transparent"
			}));
			const __nsh_hv5 = element("view");
			bindProp(__nsh_hv5, "style", () => ({
				width: 6,
				height: 6,
				borderRadius: 3,
				backgroundColor: dotColorFor(id)
			}));
			const __nsh_hv6 = element("text");
			bindProp(__nsh_hv6, "style", () => ({
				fontSize: 12,
				fontWeight: activeTabId() === id ? "600" : "400",
				color: activeTabId() === id ? tok()["--text-primary"] : tok()["--text-secondary"]
			}));
			insert(__nsh_hv6, () => getTab(id)?.title || "shell");
			append(__nsh_hv4, __nsh_hv5);
			append(__nsh_hv4, __nsh_hv6);
			insert(__nsh_hv4, () => tabIds().length > 1 ? (() => {
				const __nsh_hv7 = element("view");
				prop(__nsh_hv7, "onPress", () => closeTab(id));
				bindProp(__nsh_hv7, "style", () => ({
					width: 16,
					height: 16,
					borderRadius: 4,
					alignItems: "center",
					justifyContent: "center",
					backgroundColor: tok()["--bg-hover"]
				}));
				const __nsh_hv8 = element("text");
				bindProp(__nsh_hv8, "style", () => ({
					fontSize: 11,
					color: tok()["--text-muted"]
				}));
				const __nsh_hv9 = text("×");
				append(__nsh_hv8, __nsh_hv9);
				append(__nsh_hv7, __nsh_hv8);
				return __nsh_hv7;
			})() : null);
			return __nsh_hv4;
		})()), () => tabIds().length < 6 ? (() => {
			const __nsh_hv10 = element("view");
			prop(__nsh_hv10, "onPress", addTab);
			prop(__nsh_hv10, "style", {
				width: 22,
				height: 22,
				borderRadius: 6,
				alignItems: "center",
				justifyContent: "center",
				backgroundColor: "transparent"
			});
			const __nsh_hv11 = element("text");
			bindProp(__nsh_hv11, "style", () => ({
				fontSize: 14,
				fontWeight: "500",
				color: tok()["--text-muted"]
			}));
			const __nsh_hv12 = text("+");
			append(__nsh_hv11, __nsh_hv12);
			append(__nsh_hv10, __nsh_hv11);
			return __nsh_hv10;
		})() : null]);
		const __nsh_hv13 = element("view");
		prop(__nsh_hv13, "style", {
			flexDirection: "row",
			alignItems: "center",
			gap: 4
		});
		const __nsh_hv21 = element("view");
		prop(__nsh_hv21, "onPress", clearActiveTab);
		prop(__nsh_hv21, "style", {
			height: 22,
			paddingLeft: 7,
			paddingRight: 7,
			borderRadius: 5,
			alignItems: "center",
			justifyContent: "center",
			backgroundColor: "transparent"
		});
		const __nsh_hv22 = element("text");
		bindProp(__nsh_hv22, "style", () => ({
			fontSize: 11,
			color: tok()["--text-muted"]
		}));
		const __nsh_hv23 = text("Clear");
		append(__nsh_hv22, __nsh_hv23);
		append(__nsh_hv21, __nsh_hv22);
		const __nsh_hv24 = element("view");
		prop(__nsh_hv24, "onPress", () => void restartActiveTab());
		bindProp(__nsh_hv24, "style", () => ({
			height: 22,
			paddingLeft: 7,
			paddingRight: 7,
			borderRadius: 5,
			alignItems: "center",
			justifyContent: "center",
			backgroundColor: restartHighlighted() ? tok()["--color-accent"] : "transparent"
		}));
		const __nsh_hv25 = element("text");
		bindProp(__nsh_hv25, "style", () => ({
			fontSize: 11,
			fontWeight: restartHighlighted() ? "600" : "400",
			color: restartHighlighted() ? tok()["--text-on-accent"] : tok()["--text-muted"]
		}));
		const __nsh_hv26 = text("Restart");
		append(__nsh_hv25, __nsh_hv26);
		append(__nsh_hv24, __nsh_hv25);
		append(__nsh_hv13, __nsh_hv21);
		append(__nsh_hv13, __nsh_hv24);
		insert(__nsh_hv13, () => !isCompact() ? (() => {
			const __nsh_hv14 = element("view");
			prop(__nsh_hv14, "style", {
				flexDirection: "row",
				alignItems: "center",
				gap: 2
			});
			const __nsh_hv15 = element("view");
			prop(__nsh_hv15, "onPress", () => bumpFontSize(-1));
			prop(__nsh_hv15, "style", {
				height: 22,
				paddingLeft: 6,
				paddingRight: 6,
				borderRadius: 5,
				alignItems: "center",
				justifyContent: "center",
				backgroundColor: "transparent"
			});
			const __nsh_hv16 = element("text");
			bindProp(__nsh_hv16, "style", () => ({
				fontSize: 11,
				color: tok()["--text-muted"]
			}));
			const __nsh_hv17 = text("A−");
			append(__nsh_hv16, __nsh_hv17);
			append(__nsh_hv15, __nsh_hv16);
			const __nsh_hv18 = element("view");
			prop(__nsh_hv18, "onPress", () => bumpFontSize(1));
			prop(__nsh_hv18, "style", {
				height: 22,
				paddingLeft: 6,
				paddingRight: 6,
				borderRadius: 5,
				alignItems: "center",
				justifyContent: "center",
				backgroundColor: "transparent"
			});
			const __nsh_hv19 = element("text");
			bindProp(__nsh_hv19, "style", () => ({
				fontSize: 11,
				color: tok()["--text-muted"]
			}));
			const __nsh_hv20 = text("A+");
			append(__nsh_hv19, __nsh_hv20);
			append(__nsh_hv18, __nsh_hv19);
			append(__nsh_hv14, __nsh_hv15);
			append(__nsh_hv14, __nsh_hv18);
			return __nsh_hv14;
		})() : null, __nsh_hv21);
		append(__nsh_hv2, __nsh_hv3);
		append(__nsh_hv2, __nsh_hv13);
		const __nsh_hv27 = element("view");
		prop(__nsh_hv27, "onLayout", (e) => {
			const h = Math.floor(e?.bounds?.size?.height ?? 0);
			if (h > 0 && h !== stageHeight()) stageHeight.set(h);
		});
		bindProp(__nsh_hv27, "style", () => ({
			flex: 1,
			position: "relative",
			backgroundColor: bellFlash() ? tok()["--color-accent-soft"] : tok()["--is-light"] ? "#FFFFFF" : tok()["--bg-stage"]
		}));
		insert(__nsh_hv27, () => SLOTS.map((slotIdx) => (() => {
			const __nsh_hv28 = element("view");
			prop(__nsh_hv28, "key", `slot-${slotIdx}`);
			bindProp(__nsh_hv28, "style", () => ({
				position: "absolute",
				top: 0,
				left: 0,
				right: 0,
				bottom: 0,
				flexDirection: "column",
				justifyContent: "flex-start",
				paddingLeft: STAGE_PAD_X,
				paddingRight: STAGE_PAD_X,
				paddingTop: STAGE_PAD_TOP,
				paddingBottom: STAGE_PAD_BOTTOM,
				opacity: slotTabIds[slotIdx]() !== null && slotTabIds[slotIdx]() === activeTabId() ? 1 : 0,
				pointerEvents: slotTabIds[slotIdx]() !== null && slotTabIds[slotIdx]() === activeTabId() ? "auto" : "none"
			}));
			insert(__nsh_hv28, () => {
				const id = slotTabIds[slotIdx]();
				return id === null ? null : component(TerminalPane, { id });
			});
			return __nsh_hv28;
		})()));
		const __nsh_hv32 = element("view");
		bindProp(__nsh_hv32, "style", () => ({
			height: 22,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			paddingLeft: 10,
			paddingRight: 10,
			backgroundColor: tok()["--bg-titlebar"],
			borderTopWidth: 1,
			borderTopColor: tok()["--border-hairline"]
		}));
		const __nsh_hv33 = element("view");
		prop(__nsh_hv33, "style", {
			flexDirection: "row",
			alignItems: "center",
			gap: 10
		});
		const __nsh_hv34 = element("text");
		bindProp(__nsh_hv34, "style", () => ({
			fontSize: 11,
			color: tok()["--text-secondary"]
		}));
		insert(__nsh_hv34, () => statusText());
		append(__nsh_hv33, __nsh_hv34);
		insert(__nsh_hv33, () => !isCompact() && Boolean(activeTab()?.dev) ? (() => {
			const __nsh_hv35 = element("text");
			bindProp(__nsh_hv35, "style", () => ({
				fontSize: 11,
				color: tok()["--text-muted"]
			}));
			insert(__nsh_hv35, () => activeTab()?.dev ?? "");
			return __nsh_hv35;
		})() : null);
		const __nsh_hv36 = element("view");
		prop(__nsh_hv36, "style", {
			flexDirection: "row",
			alignItems: "center",
			gap: 10
		});
		const __nsh_hv37 = element("view");
		prop(__nsh_hv37, "onPress", sendCtrlC);
		prop(__nsh_hv37, "style", {
			paddingLeft: 5,
			paddingRight: 5,
			borderRadius: 4
		});
		const __nsh_hv38 = element("text");
		bindProp(__nsh_hv38, "style", () => ({
			fontSize: 11,
			color: tok()["--text-muted"]
		}));
		const __nsh_hv39 = text("^C");
		append(__nsh_hv38, __nsh_hv39);
		append(__nsh_hv37, __nsh_hv38);
		const __nsh_hv40 = element("text");
		bindProp(__nsh_hv40, "style", () => ({
			fontSize: 11,
			color: tok()["--text-muted"]
		}));
		insert(__nsh_hv40, () => activeTab() ? `${activeTab().cols}×${activeTab().rows} · ${fontSize()}px` : "");
		append(__nsh_hv36, __nsh_hv37);
		append(__nsh_hv36, __nsh_hv40);
		append(__nsh_hv32, __nsh_hv33);
		append(__nsh_hv32, __nsh_hv36);
		append(__nsh_hv1, __nsh_hv2);
		append(__nsh_hv1, __nsh_hv27);
		append(__nsh_hv1, __nsh_hv32);
		insert(__nsh_hv1, () => isCompact() ? (() => {
			const __nsh_hv29 = element("view");
			bindProp(__nsh_hv29, "style", () => ({
				height: 36,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-around",
				paddingLeft: 8,
				paddingRight: 8,
				gap: 6,
				backgroundColor: tok()["--bg-sidebar"],
				borderTopWidth: 1,
				borderTopColor: tok()["--border-hairline"]
			}));
			insert(__nsh_hv29, () => [
				{
					label: "ESC",
					seq: "\x1B"
				},
				{
					label: "TAB",
					seq: "	"
				},
				{
					label: "Ctrl+C",
					seq: ""
				},
				{
					label: "↑",
					seq: "\x1B[A"
				},
				{
					label: "↓",
					seq: "\x1B[B"
				},
				{
					label: "↵",
					seq: "\r"
				}
			].map((k) => (() => {
				const __nsh_hv30 = element("view");
				bindProp(__nsh_hv30, "key", () => k.label);
				prop(__nsh_hv30, "onPress", () => {
					const cur = activeTab();
					if (!cur) return;
					sendData(cur.id, k.seq);
					termRefs.get(cur.id)?.focus();
				});
				bindProp(__nsh_hv30, "style", () => ({
					flex: 1,
					height: 26,
					borderRadius: 6,
					alignItems: "center",
					justifyContent: "center",
					backgroundColor: tok()["--bg-control"]
				}));
				const __nsh_hv31 = element("text");
				bindProp(__nsh_hv31, "style", () => ({
					fontSize: 11,
					fontWeight: "600",
					color: tok()["--text-primary"]
				}));
				insert(__nsh_hv31, () => k.label);
				append(__nsh_hv30, __nsh_hv31);
				return __nsh_hv30;
			})()));
			return __nsh_hv29;
		})() : null, __nsh_hv32);
		return __nsh_hv1;
	})();
}
mount(() => component(Window, {
	id: "main",
	title: "Terminal",
	transparent: true,
	defaultSize: {
		width: 860,
		height: 540
	},
	minSize: {
		width: 360,
		height: 260
	},
	get children() {
		return TerminalApp;
	}
}));

//#endregion