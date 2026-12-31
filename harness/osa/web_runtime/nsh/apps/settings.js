import * as rt from "nsh:rt";
import { append, bindProp, clone, component, cond, element, insert, prop, setup, template, text } from "nsh:rt";
import { host, mount, signal } from "nsh";
import { Button } from "nsh/base";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.settings\",\"name\":\"Settings\",\"version\":null,\"build\":null,\"development\":false}");

//#endregion
//#region shared/theme.ts
const DEFAULT_AR_TINT = "#00FF00";
const AR_TINTS = [
	{
		id: "#00FF00",
		label: "Green",
		sub: "525 nm · Default"
	},
	{
		id: "#FFB000",
		label: "Amber",
		sub: "590 nm · Tactical"
	},
	{
		id: "#00E5FF",
		label: "Cyan",
		sub: "490 nm · Ice HUD"
	},
	{
		id: "#3B82FF",
		label: "Blue",
		sub: "465 nm · Cobalt"
	},
	{
		id: "#FF3B30",
		label: "Crimson",
		sub: "635 nm · Night Ops"
	},
	{
		id: "#D946EF",
		label: "Violet",
		sub: "420 nm · UV Synth"
	},
	{
		id: "#F0F6FF",
		label: "White",
		sub: "Neutral · Mono"
	}
];
function normalizeHexColor(raw) {
	const s = raw.trim().replace(/^#/, "");
	if (/^[0-9a-fA-F]{3}$/.test(s)) {
		const r = s[0] + s[0];
		const g = s[1] + s[1];
		const b = s[2] + s[2];
		return `#${(r + g + b).toUpperCase()}`;
	}
	if (/^[0-9a-fA-F]{6}$/.test(s)) return `#${s.toUpperCase()}`;
	return null;
}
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
const THEME_LIST = [
	{
		id: "macos-dark",
		label: "Dark",
		sub: "Graphite",
		chrome: "#24272e",
		body: "#16171b",
		accent: "#0a84ff",
		glass: false,
		pixel: false
	},
	{
		id: "apple-light",
		label: "Light",
		sub: "Silver",
		chrome: "#eceef3",
		body: "#f5f6f8",
		accent: "#007aff",
		glass: false,
		pixel: false
	},
	{
		id: "midnight-ocean",
		label: "Midnight",
		sub: "Sapphire",
		chrome: "#182740",
		body: "#0e1729",
		accent: "#38bdf8",
		glass: false,
		pixel: false
	},
	{
		id: "emerald-noir",
		label: "Emerald",
		sub: "Forest",
		chrome: "#162a25",
		body: "#0d1a17",
		accent: "#34d399",
		glass: false,
		pixel: false
	},
	{
		id: "prism-glass",
		label: "Glass",
		sub: "Acrylic Blur",
		chrome: "#1A2B48CC",
		body: "#0F1D3399",
		accent: "#38bdf8",
		glass: true,
		pixel: false
	},
	{
		id: "ar-green",
		label: "AR Pixel",
		sub: "Green HUD",
		chrome: "#001406",
		body: "#000000",
		accent: "#00FF41",
		glass: false,
		pixel: true
	}
];
const ACCENT_LIST = [
	{
		id: "#0a84ff",
		label: "Blue"
	},
	{
		id: "#af52de",
		label: "Purple"
	},
	{
		id: "#fa2d55",
		label: "Pink"
	},
	{
		id: "#ff9f0a",
		label: "Orange"
	},
	{
		id: "#30d158",
		label: "Green"
	},
	{
		id: "#5ac8fa",
		label: "Teal"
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

//#endregion
//#region shared/wallpapers.ts
const WALLPAPERS = [
	{
		id: "starwars",
		label: "Tatooine Sunset",
		sub: "Photo · Classic",
		image: "/usr/system/wallpapers/starwars.jpg",
		thumb: "asset:/wp_starwars.jpg",
		top: "#1b2436",
		mid: "#6e463b",
		bot: "#c77d48"
	},
	{
		id: "pastoral-h",
		label: "Pastoral Sunset",
		sub: "Photo · Landscape",
		image: "/usr/system/wallpapers/a_h.jpeg",
		thumb: "asset:/wp_pastoral_h.jpg",
		hasWordmark: true,
		top: "#4a5a96",
		mid: "#d49068",
		bot: "#5d7a47"
	},
	{
		id: "pastoral-v",
		label: "Pastoral Sunset",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/a_v.jpeg",
		thumb: "asset:/wp_pastoral_v.jpg",
		hasWordmark: true,
		top: "#43558f",
		mid: "#d89566",
		bot: "#627f48"
	},
	{
		id: "metropolis-h",
		label: "Neo Metropolis",
		sub: "Photo · Landscape",
		image: "/usr/system/wallpapers/b_h.jpeg",
		thumb: "asset:/wp_metropolis_h.jpg",
		hasWordmark: true,
		top: "#2f385c",
		mid: "#c87a52",
		bot: "#2f434a"
	},
	{
		id: "metropolis-v",
		label: "Neo Metropolis",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/b_v.jpeg",
		thumb: "asset:/wp_metropolis_v.jpg",
		hasWordmark: true,
		top: "#2c355a",
		mid: "#cc7d50",
		bot: "#324449"
	},
	{
		id: "endor-h",
		label: "Endor Canopy",
		sub: "Photo · Landscape",
		image: "/usr/system/wallpapers/c_h.jpeg",
		thumb: "asset:/wp_endor_h.jpg",
		hasWordmark: true,
		top: "#33353d",
		mid: "#835e49",
		bot: "#483f39"
	},
	{
		id: "endor-v",
		label: "Endor Canopy",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/c_v.jpeg",
		thumb: "asset:/wp_endor_v.jpg",
		hasWordmark: true,
		top: "#282c37",
		mid: "#8c6552",
		bot: "#393a3b"
	},
	{
		id: "mecha-h",
		label: "Mecha Shipyard",
		sub: "Photo · Landscape",
		image: "/usr/system/wallpapers/d_h.jpeg",
		thumb: "asset:/wp_mecha_h.jpg",
		hasWordmark: true,
		top: "#5a4a57",
		mid: "#9c674e",
		bot: "#483a35"
	},
	{
		id: "mecha-v",
		label: "Mecha Shipyard",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/d_v.jpeg",
		thumb: "asset:/wp_mecha_v.jpg",
		hasWordmark: true,
		top: "#54495d",
		mid: "#a57557",
		bot: "#3f3632"
	},
	{
		id: "coast-h",
		label: "Coastal Promenade",
		sub: "Photo · Landscape",
		image: "/usr/system/wallpapers/e_h.jpeg",
		thumb: "asset:/wp_coast_h.jpg",
		hasWordmark: true,
		top: "#a08da1",
		mid: "#ce9c7d",
		bot: "#986a57"
	},
	{
		id: "coast-v",
		label: "Coastal Promenade",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/e_v.jpeg",
		thumb: "asset:/wp_coast_v.jpg",
		hasWordmark: true,
		top: "#907c8e",
		mid: "#cb9978",
		bot: "#6b4732"
	},
	{
		id: "cove-h",
		label: "Tropical Cove",
		sub: "Photo · Landscape",
		image: "/usr/system/wallpapers/f_h.jpeg",
		thumb: "asset:/wp_cove_h.jpg",
		hasWordmark: true,
		top: "#907e8c",
		mid: "#9b7a5a",
		bot: "#5e4b32"
	},
	{
		id: "cove-v",
		label: "Tropical Cove",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/f_v.jpeg",
		thumb: "asset:/wp_cove_v.jpg",
		hasWordmark: true,
		top: "#917d87",
		mid: "#aa8965",
		bot: "#705d3d"
	},
	{
		id: "starfighter-v",
		label: "Orbital Dogfight",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/g_v.jpeg",
		thumb: "asset:/wp_starfighter_v.jpg",
		top: "#1f2e3d",
		mid: "#7d6852",
		bot: "#3a3632"
	},
	{
		id: "aurora-v",
		label: "Arctic Aurora",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/h_v.jpeg",
		thumb: "asset:/wp_aurora_v.jpg",
		top: "#102138",
		mid: "#3e8b76",
		bot: "#1a3b45"
	},
	{
		id: "spring-v",
		label: "Spring Blossom",
		sub: "Seasons · Portrait",
		image: "/usr/system/wallpapers/i0_v.jpeg",
		thumb: "asset:/wp_spring_v.jpg",
		isLight: true,
		top: "#d6e0e6",
		mid: "#ece5d8",
		bot: "#6c8c4c"
	},
	{
		id: "summer-v",
		label: "Summer Dusk",
		sub: "Seasons · Portrait",
		image: "/usr/system/wallpapers/i1_v.jpeg",
		thumb: "asset:/wp_summer_v.jpg",
		isLight: true,
		top: "#c4b6bc",
		mid: "#eab89a",
		bot: "#58603a"
	},
	{
		id: "autumn-v",
		label: "Autumn Mist",
		sub: "Seasons · Portrait",
		image: "/usr/system/wallpapers/i2_v.jpeg",
		thumb: "asset:/wp_autumn_v.jpg",
		isLight: true,
		top: "#ddd3c3",
		mid: "#e9d4b4",
		bot: "#7a5e3c"
	},
	{
		id: "winter-v",
		label: "Winter Pines",
		sub: "Seasons · Portrait",
		image: "/usr/system/wallpapers/i3_v.jpeg",
		thumb: "asset:/wp_winter_v.jpg",
		isLight: true,
		top: "#c7d6e6",
		mid: "#e6eaee",
		bot: "#7b8fa3"
	},
	{
		id: "cosmos-h",
		label: "Ringed Cosmos",
		sub: "Photo · Landscape",
		image: "/usr/system/wallpapers/i5_v.jpeg",
		thumb: "asset:/wp_cosmos_h.jpg",
		top: "#080d16",
		mid: "#1d293e",
		bot: "#101a1d"
	},
	{
		id: "cosmos-v",
		label: "Ringed Cosmos",
		sub: "Photo · Portrait",
		image: "/usr/system/wallpapers/i4_v.jpeg",
		thumb: "asset:/wp_cosmos_v.jpg",
		top: "#080d16",
		mid: "#1d293e",
		bot: "#101a1d"
	},
	{
		id: "deep-space",
		label: "Deep Space",
		sub: "Obsidian Studio",
		top: "#090d16",
		mid: "#13203a",
		bot: "#1c3158"
	},
	{
		id: "aurora-night",
		label: "Aurora Night",
		sub: "Nordic Teal",
		top: "#071819",
		mid: "#0f3336",
		bot: "#1a5659"
	},
	{
		id: "silver-mist",
		label: "Silver Mist",
		sub: "Light Studio",
		isLight: true,
		top: "#dce5f4",
		mid: "#e6ecf6",
		bot: "#f1f4f9"
	},
	{
		id: "ocean-dusk",
		label: "Ocean Dusk",
		sub: "Indigo Violet",
		top: "#10162b",
		mid: "#241d46",
		bot: "#3a2968"
	}
];
const PHOTO_WALLPAPERS = WALLPAPERS.filter((w) => Boolean(w.image));
const STUDIO_WALLPAPERS = WALLPAPERS.filter((w) => !w.image);
function wallpaperById(id) {
	return WALLPAPERS.find((w) => w.id === id);
}

//#endregion
//#region data.ts
const THEMES = THEME_LIST;
const ACCENTS = ACCENT_LIST;
const RESOLUTION_PRESETS = [
	{
		id: "2752x2064",
		width: 2752,
		height: 2064,
		label: "iPad Pro 13\" Full Panel",
		detail: "1376 × 1032 pt @2x · native panel · default",
		aspect: "4:3"
	},
	{
		id: "2752x2000",
		width: 2752,
		height: 2e3,
		label: "iPad Pro 13\" Windowed",
		detail: "1376 × 1000 pt @2x · fits with titlebar",
		aspect: "1.376:1"
	},
	{
		id: "2736x1260",
		width: 2736,
		height: 1260,
		label: "iPhone Landscape",
		detail: "1368 × 630 pt @2x · iPhone Air fullscreen",
		aspect: "19.5:9"
	},
	{
		id: "1260x2736",
		width: 1260,
		height: 2736,
		label: "iPhone Portrait",
		detail: "630 × 1368 pt @2x · iPhone Air fullscreen",
		aspect: "9:19.5"
	},
	{
		id: "2560x1440",
		width: 2560,
		height: 1440,
		label: "QHD Widescreen",
		detail: "1280 × 720 pt @2x · 2K display",
		aspect: "16:9"
	},
	{
		id: "1920x1200",
		width: 1920,
		height: 1200,
		label: "WUXGA Desktop",
		detail: "1280 × 800 pt @1.5x · balanced workspace",
		aspect: "16:10"
	},
	{
		id: "1920x1080",
		width: 1920,
		height: 1080,
		label: "Full HD 1080p",
		detail: "1280 × 720 pt @1.5x · standard 16:9",
		aspect: "16:9"
	},
	{
		id: "1600x1000",
		width: 1600,
		height: 1e3,
		label: "MacBook Compact",
		detail: "1067 × 667 pt @1.5x · crisp windowed",
		aspect: "16:10"
	},
	{
		id: "1440x900",
		width: 1440,
		height: 900,
		label: "Compact WXGA+",
		detail: "1440 × 900 pt @1x · fast software blit",
		aspect: "16:10"
	},
	{
		id: "1280x800",
		width: 1280,
		height: 800,
		label: "HD Lightweight",
		detail: "1280 × 800 pt @1x · lowest memory",
		aspect: "16:10"
	},
	{
		id: "1024x768",
		width: 1024,
		height: 768,
		label: "Classic XGA",
		detail: "1024 × 768 pt @1x · compact 4:3",
		aspect: "4:3"
	}
];
const DEFAULT_PREFS = {
	...DEFAULT_THEME_PREFS,
	arTint: DEFAULT_AR_TINT,
	wallpaperPreset: "starwars",
	wallpaperFit: "cover",
	showDesktopTitle: true,
	desktopTitle: "EwokOS",
	desktopSubtitle: "A long time ago in a galaxy far, far away…",
	menuBarStyle: "auto",
	dockStyle: "auto",
	dockMode: "show",
	wifiEnabled: true,
	wifiNetwork: "EwokNet-5G",
	bluetoothEnabled: true
};
const TITLE_PRESETS = [
	{
		id: "ewokos",
		label: "Classic",
		title: "EwokOS",
		subtitle: "A long time ago in a galaxy far, far away…"
	},
	{
		id: "studio",
		label: "Studio",
		title: "EwokOS Desktop",
		subtitle: "AArch64 Micro-Kernel · Desk Protocol v1.1"
	},
	{
		id: "minimal",
		label: "Minimal",
		title: "EwokOS",
		subtitle: ""
	}
];
const badge = (bg1, bg2, glyph) => `data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 28"><defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="${bg1}"/><stop offset="1" stop-color="${bg2}"/></linearGradient></defs><rect x="1" y="1" width="26" height="26" rx="7" fill="url(#g)"/>${glyph}</svg>`)}`;
const NAV_ICONS = {
	wifi: badge("#0A84FF", "#0066D6", `<path d="M6.2 12.2a11.5 11.5 0 0 1 15.6 0M9 15.2a7.5 7.5 0 0 1 10 0M11.8 18.2a3.5 3.5 0 0 1 4.4 0" fill="none" stroke="#fff" stroke-width="1.9" stroke-linecap="round"/><circle cx="14" cy="21" r="1.4" fill="#fff"/>`),
	bluetooth: badge("#007AFF", "#0055D4", `<path d="M10.5 9.8 18 17.2 14 21V7l4 3.8-7.5 7.4" fill="none" stroke="#fff" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>`),
	appearance: badge("#0A84FF", "#5E5CE6", `<circle cx="14" cy="14" r="7" fill="none" stroke="#fff" stroke-width="2"/><path d="M14 7a7 7 0 0 1 0 14z" fill="#fff"/>`),
	wallpaper: badge("#32ADE6", "#007AFF", "<rect x=\"6\" y=\"7\" width=\"16\" height=\"14\" rx=\"2.5\" fill=\"none\" stroke=\"#fff\" stroke-width=\"1.8\"/><circle cx=\"11\" cy=\"11.5\" r=\"1.6\" fill=\"#fff\"/><path d=\"M7.5 18.5l4.2-4.2 3.2 3.1 2.2-2.2 3.4 3.3\" stroke=\"#fff\" stroke-width=\"1.7\" fill=\"none\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>"),
	dock: badge("#5E5CE6", "#AF52DE", "<rect x=\"5\" y=\"6\" width=\"18\" height=\"16\" rx=\"3\" fill=\"none\" stroke=\"#fff\" stroke-width=\"1.8\"/><rect x=\"8\" y=\"17\" width=\"12\" height=\"2.6\" rx=\"1.3\" fill=\"#fff\"/>"),
	display: badge("#FF9F0A", "#FF6B00", "<rect x=\"5.5\" y=\"6.5\" width=\"17\" height=\"11.5\" rx=\"2\" fill=\"none\" stroke=\"#fff\" stroke-width=\"1.8\"/><path d=\"M10.5 21.5h7M14 18v3.5\" stroke=\"#fff\" stroke-width=\"1.8\" stroke-linecap=\"round\"/>"),
	general: badge("#8E8E93", "#636366", "<circle cx=\"14\" cy=\"14\" r=\"5.2\" fill=\"none\" stroke=\"#fff\" stroke-width=\"2.2\" stroke-dasharray=\"3.2 2.2\"/><circle cx=\"14\" cy=\"14\" r=\"2.1\" fill=\"#fff\"/>"),
	about: badge("#64748B", "#475569", `<circle cx="14" cy="14" r="7.5" fill="none" stroke="#fff" stroke-width="1.8"/><circle cx="14" cy="10.2" r="1.2" fill="#fff"/><path d="M14 13v5.2" stroke="#fff" stroke-width="2" stroke-linecap="round"/>`)
};
const greenBadge = (glyph) => `data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 28"><rect x="1" y="1" width="26" height="26" rx="7" fill="#072812" stroke="#00FF41" stroke-opacity="0.65" stroke-width="1.2"/>${glyph}</svg>`)}`;
const NAV_ICONS_GREEN = {
	wifi: greenBadge(`<path d="M6.2 12.2a11.5 11.5 0 0 1 15.6 0M9 15.2a7.5 7.5 0 0 1 10 0M11.8 18.2a3.5 3.5 0 0 1 4.4 0" fill="none" stroke="#00FF41" stroke-width="1.9" stroke-linecap="round"/><circle cx="14" cy="21" r="1.4" fill="#00FF41"/>`),
	bluetooth: greenBadge(`<path d="M10.5 9.8 18 17.2 14 21V7l4 3.8-7.5 7.4" fill="none" stroke="#00FF41" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>`),
	appearance: greenBadge(`<circle cx="14" cy="14" r="7" fill="none" stroke="#00FF41" stroke-width="2"/><path d="M14 7a7 7 0 0 1 0 14z" fill="#00FF41"/>`),
	wallpaper: greenBadge("<rect x=\"6\" y=\"7\" width=\"16\" height=\"14\" rx=\"2.5\" fill=\"none\" stroke=\"#00FF41\" stroke-width=\"1.8\"/><circle cx=\"11\" cy=\"11.5\" r=\"1.6\" fill=\"#00FF41\"/><path d=\"M7.5 18.5l4.2-4.2 3.2 3.1 2.2-2.2 3.4 3.3\" stroke=\"#00FF41\" stroke-width=\"1.7\" fill=\"none\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>"),
	dock: greenBadge("<rect x=\"5\" y=\"6\" width=\"18\" height=\"16\" rx=\"3\" fill=\"none\" stroke=\"#00FF41\" stroke-width=\"1.8\"/><rect x=\"8\" y=\"17\" width=\"12\" height=\"2.6\" rx=\"1.3\" fill=\"#00FF41\"/>"),
	display: greenBadge("<rect x=\"5.5\" y=\"6.5\" width=\"17\" height=\"11.5\" rx=\"2\" fill=\"none\" stroke=\"#00FF41\" stroke-width=\"1.8\"/><path d=\"M10.5 21.5h7M14 18v3.5\" stroke=\"#00FF41\" stroke-width=\"1.8\" stroke-linecap=\"round\"/>"),
	general: greenBadge("<circle cx=\"14\" cy=\"14\" r=\"5.2\" fill=\"none\" stroke=\"#00FF41\" stroke-width=\"2.2\" stroke-dasharray=\"3.2 2.2\"/><circle cx=\"14\" cy=\"14\" r=\"2.1\" fill=\"#00FF41\"/>"),
	about: greenBadge(`<circle cx="14" cy="14" r="7.5" fill="none" stroke="#00FF41" stroke-width="1.8"/><circle cx="14" cy="10.2" r="1.2" fill="#00FF41"/><path d="M14 13v5.2" stroke="#00FF41" stroke-width="2" stroke-linecap="round"/>`)
};
const SECTION_GROUPS = [
	{
		id: "connectivity",
		items: [{
			id: "wifi",
			label: "Wi-Fi"
		}, {
			id: "bluetooth",
			label: "Bluetooth"
		}]
	},
	{
		id: "personalization",
		items: [
			{
				id: "appearance",
				label: "Appearance"
			},
			{
				id: "wallpaper",
				label: "Wallpaper"
			},
			{
				id: "dock",
				label: "Desktop & Dock"
			}
		]
	},
	{
		id: "system",
		items: [
			{
				id: "display",
				label: "Display & Fonts"
			},
			{
				id: "general",
				label: "General"
			},
			{
				id: "about",
				label: "About"
			}
		]
	}
];
const SECTIONS = SECTION_GROUPS.flatMap((g) => g.items);
function paletteFor(themeId, accent, glassTint) {
	const t = resolveTokens({
		theme: themeId,
		accent,
		glassTint
	});
	return {
		isLight: t["--is-light"],
		isGlass: t["--is-glass"],
		isPixel: t["--is-pixel"],
		bg: t["--bg-window"],
		titlebar: t["--bg-titlebar"],
		sidebar: t["--bg-sidebar"],
		card: t["--bg-card"],
		surface: t["--bg-surface"],
		control: t["--bg-control"],
		controlHover: t["--bg-control-hover"],
		hairline: t["--border-hairline"],
		outerBorder: t["--border-inner"],
		text: t["--text-primary"],
		secondary: t["--text-secondary"],
		muted: t["--text-muted"],
		accent: t["--color-accent"],
		onAccent: t["--text-on-accent"],
		rowHover: t["--bg-hover"],
		navActive: t["--bg-active"]
	};
}

//#endregion
//#region AppearancePanes.tsx
const __nsh_ht0$1 = template(["view", { style: {
	width: 10,
	height: 6,
	borderRadius: 3,
	backgroundColor: "#a855f788"
} }]);
const __nsh_ht1 = template(["view", { style: {
	width: 14,
	height: 10,
	borderRadius: 4,
	backgroundColor: "#f59e0b80"
} }]);
const __nsh_ht2 = template(["view", { style: {
	width: 7,
	height: 7,
	borderRadius: 4,
	backgroundColor: "#ffffff"
} }]);
const __nsh_ht3 = template([
	"view",
	{ style: {
		height: 10,
		backgroundColor: "#FFFFFF18",
		paddingHorizontal: 5,
		flexDirection: "row",
		alignItems: "center",
		justifyContent: "space-between"
	} },
	["view", { style: {
		width: 22,
		height: 3,
		borderRadius: 1.5,
		backgroundColor: "#FFFFFF80"
	} }],
	["view", { style: {
		width: 14,
		height: 3,
		borderRadius: 1.5,
		backgroundColor: "#FFFFFF55"
	} }]
]);
const __nsh_ht4 = template([
	"view",
	{ style: {
		flex: 1,
		alignItems: "center",
		justifyContent: "center",
		paddingHorizontal: 14
	} },
	[
		"view",
		{ style: {
			width: "76%",
			height: 30,
			borderRadius: 5,
			backgroundColor: "#232A3B",
			borderWidth: 1,
			borderColor: "#FFFFFF28",
			padding: 4,
			gap: 4
		} },
		[
			"view",
			{ style: {
				flexDirection: "row",
				gap: 3
			} },
			["view", { style: {
				width: 4,
				height: 4,
				borderRadius: 2,
				backgroundColor: "#FF5F57"
			} }],
			["view", { style: {
				width: 4,
				height: 4,
				borderRadius: 2,
				backgroundColor: "#FEBC2E"
			} }],
			["view", { style: {
				width: 4,
				height: 4,
				borderRadius: 2,
				backgroundColor: "#28C840"
			} }]
		],
		["view", { style: {
			width: "65%",
			height: 3,
			borderRadius: 1.5,
			backgroundColor: "#FFFFFF35"
		} }]
	]
]);
const __nsh_ht5 = template(["view", { style: {
	width: 5,
	height: 5,
	borderRadius: 1.5,
	backgroundColor: "#F43F5E"
} }]);
const __nsh_ht6 = template(["view", { style: {
	width: 5,
	height: 5,
	borderRadius: 1.5,
	backgroundColor: "#38BDF8"
} }]);
const __nsh_ht7 = template(["view", { style: {
	width: 5,
	height: 5,
	borderRadius: 1.5,
	backgroundColor: "#94A3B8"
} }]);
const __nsh_ht8 = template([
	"view",
	{ style: {
		height: 10,
		paddingHorizontal: 6,
		flexDirection: "row",
		alignItems: "center",
		justifyContent: "space-between"
	} },
	["view", { style: {
		width: 12,
		height: 3,
		borderRadius: 1.5,
		backgroundColor: "#FFFFFF90"
	} }],
	["view", { style: {
		width: 12,
		height: 3,
		borderRadius: 1.5,
		backgroundColor: "#FFFFFF70"
	} }]
]);
const __nsh_ht9 = template(["view", { style: {
	width: "85%",
	height: 3,
	borderRadius: 1.5,
	backgroundColor: "#FFFFFF38"
} }]);
const __nsh_ht10 = template(["view", { style: {
	width: "68%",
	height: 3,
	borderRadius: 1.5,
	backgroundColor: "#FFFFFF24"
} }]);
const __nsh_ht11 = template([
	"view",
	{ style: {
		height: 9,
		alignItems: "center",
		justifyContent: "center",
		backgroundColor: "#232A3B"
	} },
	["view", { style: {
		width: 28,
		height: 3,
		borderRadius: 1.5,
		backgroundColor: "#FFFFFFA8"
	} }]
]);
function Toggle(props) {
	return component(Button, {
		get onPress() {
			return props.onToggle;
		},
		get style() {
			return {
				width: 42,
				height: 24,
				borderRadius: 12,
				padding: 2,
				backgroundColor: props.on ? props.ui.accent : props.ui.control,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: props.on ? "flex-end" : "flex-start"
			};
		},
		get children() {
			return (() => {
				const __nsh_hv0 = element("view");
				bindProp(__nsh_hv0, "style", () => ({
					width: 20,
					height: 20,
					borderRadius: 10,
					backgroundColor: props.ui.isPixel ? props.on ? "#020A04" : "#39FF6A" : "#ffffff"
				}));
				return __nsh_hv0;
			})();
		}
	});
}
function Segmented(props) {
	return (() => {
		const __nsh_hv1 = element("view");
		bindProp(__nsh_hv1, "style", () => ({
			flexDirection: "row",
			backgroundColor: props.ui.surface,
			borderRadius: 8,
			padding: 2,
			gap: 2
		}));
		insert(__nsh_hv1, () => props.options.map((opt) => {
			const sel = opt.id === props.active;
			return component(Button, {
				get key() {
					return opt.id;
				},
				onPress: () => props.onPick(opt.id),
				get hoverStyle() {
					return { backgroundColor: sel ? props.ui.card : props.ui.rowHover };
				},
				get style() {
					return {
						height: 34,
						paddingHorizontal: 14,
						borderRadius: 7,
						backgroundColor: sel ? props.ui.card : "transparent",
						alignItems: "center",
						justifyContent: "center"
					};
				},
				get children() {
					return (() => {
						const __nsh_hv2 = element("text");
						bindProp(__nsh_hv2, "style", () => ({
							fontSize: 14,
							fontWeight: sel ? "600" : "400",
							color: sel ? props.ui.text : props.ui.secondary
						}));
						insert(__nsh_hv2, () => opt.label);
						return __nsh_hv2;
					})();
				}
			});
		}));
		return __nsh_hv1;
	})();
}
const customArHex = signal(DEFAULT_AR_TINT);
const customArErr = signal("");
let lastSyncedArTint = "";
function AppearancePane({ ui, p, compact, onApply }) {
	const activeArTint = (p.arTint ?? "#00FF00").toUpperCase();
	if (activeArTint !== lastSyncedArTint) {
		lastSyncedArTint = activeArTint;
		customArHex.set(activeArTint);
	}
	const activeArSpec = AR_TINTS.find((c) => c.id.toUpperCase() === activeArTint);
	const submitCustomArHex = (raw) => {
		const norm = normalizeHexColor(raw);
		if (!norm) {
			customArErr.set("Use #RRGGBB");
			return;
		}
		customArErr.set("");
		customArHex.set(norm);
		onApply({ arTint: norm }, `AR HUD: ${norm}`);
	};
	return (() => {
		const __nsh_hv3 = element("view");
		prop(__nsh_hv3, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv4 = element("view");
		prop(__nsh_hv4, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv5 = element("text");
		bindProp(__nsh_hv5, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv6 = text("THEME");
		append(__nsh_hv5, __nsh_hv6);
		const __nsh_hv7 = element("view");
		bindProp(__nsh_hv7, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			padding: 14,
			flexDirection: "column",
			gap: 10
		}));
		insert(__nsh_hv7, () => (compact ? [
			THEMES.slice(0, 2),
			THEMES.slice(2, 4),
			THEMES.slice(4, 6)
		] : [THEMES.slice(0, 3), THEMES.slice(3, 6)]).map((row, rowIdx) => (() => {
			const __nsh_hv8 = element("view");
			prop(__nsh_hv8, "key", rowIdx);
			prop(__nsh_hv8, "style", {
				flexDirection: "row",
				gap: 12
			});
			insert(__nsh_hv8, () => row.map((t) => {
				const active = p.theme === t.id;
				const monoPreview = ui.isPixel || t.pixel;
				const bodyBg = ui.isPixel ? t.id === "ar-green" ? "#020804" : "#041208" : t.body;
				const chromeBg = ui.isPixel ? t.id === "ar-green" ? "#061D0D" : "#082411" : t.chrome;
				const accentBar = ui.isPixel ? t.id === "ar-green" ? "#00FF41" : "#1FD44E" : t.accent;
				return component(Button, {
					get key() {
						return t.id;
					},
					onPress: () => onApply({ theme: t.id }, `Theme: ${t.label}`),
					get hoverStyle() {
						return { backgroundColor: ui.rowHover };
					},
					get style() {
						return {
							flex: 1,
							padding: 8,
							borderRadius: 10,
							backgroundColor: active ? ui.navActive : "transparent",
							borderWidth: 2,
							borderColor: active ? ui.accent : "transparent",
							flexDirection: "column",
							alignItems: "center",
							gap: 8
						};
					},
					get children() {
						return [(() => {
							const __nsh_hv9 = element("view");
							bindProp(__nsh_hv9, "style", () => ({
								width: "100%",
								height: 62,
								borderRadius: 7,
								backgroundColor: bodyBg,
								borderWidth: 1,
								borderColor: ui.isPixel ? active ? "#00FF41CC" : "#00FF4144" : t.pixel ? "#00FF4180" : t.id === "apple-light" ? "#cbd0dc" : t.glass ? "#38bdf870" : "#ffffff22",
								overflow: "hidden",
								flexDirection: "column"
							}));
							const __nsh_hv10 = element("view");
							prop(__nsh_hv10, "style", {
								height: 15,
								paddingHorizontal: 6,
								backgroundColor: chromeBg,
								flexDirection: "row",
								alignItems: "center",
								gap: 4
							});
							const __nsh_hv11 = element("view");
							prop(__nsh_hv11, "style", {
								width: 5,
								height: 5,
								borderRadius: 3,
								backgroundColor: monoPreview ? "#00FF41" : "#ff5f57"
							});
							const __nsh_hv12 = element("view");
							prop(__nsh_hv12, "style", {
								width: 5,
								height: 5,
								borderRadius: 3,
								backgroundColor: monoPreview ? "#18B844" : "#febc2e"
							});
							const __nsh_hv13 = element("view");
							prop(__nsh_hv13, "style", {
								width: 5,
								height: 5,
								borderRadius: 3,
								backgroundColor: monoPreview ? "#0C7A2B" : "#28c840"
							});
							append(__nsh_hv10, __nsh_hv11);
							append(__nsh_hv10, __nsh_hv12);
							append(__nsh_hv10, __nsh_hv13);
							const __nsh_hv14 = element("view");
							prop(__nsh_hv14, "style", {
								flex: 1,
								padding: 8,
								justifyContent: "space-between"
							});
							const __nsh_hv15 = element("view");
							prop(__nsh_hv15, "style", {
								flexDirection: "row",
								alignItems: "center",
								gap: 4
							});
							const __nsh_hv16 = element("view");
							bindProp(__nsh_hv16, "style", () => ({
								width: "62%",
								height: 6,
								borderRadius: 3,
								backgroundColor: monoPreview ? "#00FF4138" : t.id === "apple-light" ? "#d5d9e2" : t.glass ? "#ffffff38" : "#ffffff20"
							}));
							append(__nsh_hv15, __nsh_hv16);
							insert(__nsh_hv15, () => t.glass && !ui.isPixel ? clone(__nsh_ht0$1) : null);
							const __nsh_hv17 = element("view");
							prop(__nsh_hv17, "style", {
								flexDirection: "row",
								alignItems: "center",
								justifyContent: "space-between"
							});
							const __nsh_hv18 = element("view");
							prop(__nsh_hv18, "style", {
								width: 34,
								height: 10,
								borderRadius: 4,
								backgroundColor: accentBar
							});
							append(__nsh_hv17, __nsh_hv18);
							insert(__nsh_hv17, () => t.glass && !ui.isPixel ? clone(__nsh_ht1) : null);
							append(__nsh_hv14, __nsh_hv15);
							append(__nsh_hv14, __nsh_hv17);
							append(__nsh_hv9, __nsh_hv10);
							append(__nsh_hv9, __nsh_hv14);
							return __nsh_hv9;
						})(), (() => {
							const __nsh_hv19 = element("view");
							prop(__nsh_hv19, "style", {
								alignItems: "center",
								gap: 1
							});
							const __nsh_hv20 = element("text");
							bindProp(__nsh_hv20, "style", () => ({
								fontSize: 14,
								fontWeight: active ? "600" : "500",
								color: ui.text
							}));
							insert(__nsh_hv20, () => t.label);
							const __nsh_hv21 = element("text");
							bindProp(__nsh_hv21, "style", () => ({
								fontSize: 12,
								color: ui.muted
							}));
							insert(__nsh_hv21, () => t.sub);
							append(__nsh_hv19, __nsh_hv20);
							append(__nsh_hv19, __nsh_hv21);
							return __nsh_hv19;
						})()];
					}
				});
			}));
			return __nsh_hv8;
		})()));
		append(__nsh_hv4, __nsh_hv5);
		append(__nsh_hv4, __nsh_hv7);
		const __nsh_hv74 = element("view");
		prop(__nsh_hv74, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv75 = element("text");
		bindProp(__nsh_hv75, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv76 = text("ACCENT COLOR");
		append(__nsh_hv75, __nsh_hv76);
		const __nsh_hv77 = element("view");
		bindProp(__nsh_hv77, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 12,
			borderWidth: 1,
			borderColor: ui.hairline,
			minHeight: 54,
			paddingHorizontal: compact ? 14 : 16,
			paddingVertical: 14,
			flexDirection: compact ? "column" : "row",
			alignItems: compact ? "stretch" : "center",
			justifyContent: "space-between",
			gap: compact ? 10 : 12
		}));
		const __nsh_hv78 = element("view");
		prop(__nsh_hv78, "style", {
			flex: compact ? void 0 : 1,
			minWidth: 0,
			flexDirection: "column",
			gap: 3
		});
		const __nsh_hv79 = element("text");
		bindProp(__nsh_hv79, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv80 = text("Accent Color");
		append(__nsh_hv79, __nsh_hv80);
		const __nsh_hv81 = element("text");
		bindProp(__nsh_hv81, "style", () => ({
			fontSize: 13,
			lineHeight: 18,
			color: ui.secondary
		}));
		insert(__nsh_hv81, () => p.theme === "ar-green" ? "Driven by AR HUD Display Color above" : "Highlights active controls, selections, and switches");
		append(__nsh_hv78, __nsh_hv79);
		append(__nsh_hv78, __nsh_hv81);
		const __nsh_hv82 = element("view");
		prop(__nsh_hv82, "style", {
			flexDirection: "row",
			alignItems: "center",
			gap: 10
		});
		insert(__nsh_hv82, () => p.theme === "ar-green" ? (() => {
			const __nsh_hv83 = element("view");
			bindProp(__nsh_hv83, "style", () => ({
				paddingHorizontal: 10,
				paddingVertical: 5,
				borderRadius: 999,
				backgroundColor: ui.surface,
				borderWidth: 1,
				borderColor: ui.hairline,
				flexDirection: "row",
				alignItems: "center",
				gap: 7
			}));
			const __nsh_hv84 = element("view");
			bindProp(__nsh_hv84, "style", () => ({
				width: 8,
				height: 8,
				borderRadius: 4,
				backgroundColor: ui.accent
			}));
			const __nsh_hv85 = element("text");
			bindProp(__nsh_hv85, "style", () => ({
				fontSize: 12,
				fontWeight: "600",
				color: ui.text
			}));
			insert(__nsh_hv85, () => activeArSpec ? `${activeArSpec.label} · ${activeArSpec.sub}` : `Custom Monochrome · ${activeArTint}`);
			append(__nsh_hv83, __nsh_hv84);
			append(__nsh_hv83, __nsh_hv85);
			return __nsh_hv83;
		})() : ACCENTS.map((ac) => {
			const sel = p.accent.toLowerCase() === ac.id.toLowerCase();
			return component(Button, {
				get key() {
					return ac.id;
				},
				onPress: () => onApply({ accent: ac.id }, `Accent: ${ac.label}`),
				get style() {
					return {
						width: 24,
						height: 24,
						borderRadius: 12,
						backgroundColor: ac.id,
						borderWidth: sel ? 2 : 1,
						borderColor: sel ? ui.text : "#00000033",
						alignItems: "center",
						justifyContent: "center"
					};
				},
				get children() {
					return sel ? clone(__nsh_ht2) : null;
				}
			});
		}));
		append(__nsh_hv77, __nsh_hv78);
		append(__nsh_hv77, __nsh_hv82);
		append(__nsh_hv74, __nsh_hv75);
		append(__nsh_hv74, __nsh_hv77);
		append(__nsh_hv3, __nsh_hv4);
		append(__nsh_hv3, __nsh_hv74);
		insert(__nsh_hv3, [() => p.theme === "prism-glass" ? (() => {
			const __nsh_hv22 = element("view");
			prop(__nsh_hv22, "style", {
				flexDirection: "column",
				gap: 8
			});
			const __nsh_hv23 = element("text");
			bindProp(__nsh_hv23, "style", () => ({
				fontSize: 14,
				fontWeight: "600",
				color: ui.secondary,
				paddingLeft: 4
			}));
			const __nsh_hv24 = text("FROSTED GLASS MATERIAL (WIN_SET_BACKDROP)");
			append(__nsh_hv23, __nsh_hv24);
			const __nsh_hv25 = element("view");
			bindProp(__nsh_hv25, "style", () => ({
				backgroundColor: ui.card,
				borderRadius: 11,
				borderWidth: 1,
				borderColor: ui.hairline,
				overflow: "hidden"
			}));
			const __nsh_hv26 = element("view");
			bindProp(__nsh_hv26, "style", () => ({
				minHeight: 50,
				paddingHorizontal: 16,
				paddingVertical: 10,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between",
				borderBottomWidth: 1,
				borderColor: ui.hairline
			}));
			const __nsh_hv27 = element("view");
			prop(__nsh_hv27, "style", {
				flex: 1,
				gap: 2
			});
			const __nsh_hv28 = element("text");
			bindProp(__nsh_hv28, "style", () => ({
				fontSize: 15,
				fontWeight: "500",
				color: ui.text
			}));
			const __nsh_hv29 = text("Backdrop Style");
			append(__nsh_hv28, __nsh_hv29);
			const __nsh_hv30 = element("text");
			bindProp(__nsh_hv30, "style", () => ({
				fontSize: 13,
				color: ui.secondary
			}));
			const __nsh_hv31 = text("Real-time multi-pass compositor blur behind window");
			append(__nsh_hv30, __nsh_hv31);
			append(__nsh_hv27, __nsh_hv28);
			append(__nsh_hv27, __nsh_hv30);
			append(__nsh_hv26, __nsh_hv27);
			insert(__nsh_hv26, component(Segmented, {
				ui,
				options: [{
					id: "acrylic",
					label: "Acrylic"
				}, {
					id: "blur",
					label: "Blur"
				}],
				get active() {
					return p.glassStyle ?? "acrylic";
				},
				onPick: (glassStyle) => onApply({ glassStyle }, `Glass: ${glassStyle}`)
			}));
			const __nsh_hv32 = element("view");
			bindProp(__nsh_hv32, "style", () => ({
				minHeight: 50,
				paddingHorizontal: 16,
				paddingVertical: 10,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between",
				borderBottomWidth: 1,
				borderColor: ui.hairline
			}));
			const __nsh_hv33 = element("view");
			prop(__nsh_hv33, "style", {
				flex: 1,
				gap: 2
			});
			const __nsh_hv34 = element("text");
			bindProp(__nsh_hv34, "style", () => ({
				fontSize: 15,
				fontWeight: "500",
				color: ui.text
			}));
			const __nsh_hv35 = text("Blur Radius");
			append(__nsh_hv34, __nsh_hv35);
			const __nsh_hv36 = element("text");
			bindProp(__nsh_hv36, "style", () => ({
				fontSize: 13,
				color: ui.secondary
			}));
			const __nsh_hv37 = text("Frosted diffusion kernel strength");
			append(__nsh_hv36, __nsh_hv37);
			append(__nsh_hv33, __nsh_hv34);
			append(__nsh_hv33, __nsh_hv36);
			append(__nsh_hv32, __nsh_hv33);
			insert(__nsh_hv32, component(Segmented, {
				ui,
				options: [
					{
						id: "8",
						label: "8px"
					},
					{
						id: "18",
						label: "18px"
					},
					{
						id: "28",
						label: "28px"
					}
				],
				get active() {
					return String(p.glassRadius ?? 18);
				},
				onPick: (v) => onApply({ glassRadius: Number(v) }, `Blur: ${v}px`)
			}));
			const __nsh_hv38 = element("view");
			prop(__nsh_hv38, "style", {
				minHeight: 54,
				paddingHorizontal: 16,
				paddingVertical: 10,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between"
			});
			const __nsh_hv39 = element("view");
			prop(__nsh_hv39, "style", {
				flex: 1,
				gap: 2
			});
			const __nsh_hv40 = element("text");
			bindProp(__nsh_hv40, "style", () => ({
				fontSize: 15,
				fontWeight: "500",
				color: ui.text
			}));
			const __nsh_hv41 = text("Glass Tint");
			append(__nsh_hv40, __nsh_hv41);
			const __nsh_hv42 = element("text");
			bindProp(__nsh_hv42, "style", () => ({
				fontSize: 13,
				color: ui.secondary
			}));
			const __nsh_hv43 = text("Same Prism liquid-glass material swatches");
			append(__nsh_hv42, __nsh_hv43);
			append(__nsh_hv39, __nsh_hv40);
			append(__nsh_hv39, __nsh_hv42);
			const __nsh_hv44 = element("view");
			prop(__nsh_hv44, "style", {
				flexDirection: "row",
				alignItems: "center",
				gap: 10
			});
			insert(__nsh_hv44, () => GLASS_TINTS.map((gt) => {
				const sel = (p.glassTint ?? "obsidian") === gt.id;
				return component(Button, {
					get key() {
						return gt.id;
					},
					onPress: () => onApply({ glassTint: gt.id }, `Tint: ${gt.label}`),
					get style() {
						return {
							width: 28,
							height: 24,
							borderRadius: 8,
							backgroundColor: gt.swatch,
							borderWidth: sel ? 2 : 1,
							borderColor: sel ? "#ffffff" : "#ffffff44",
							alignItems: "center",
							justifyContent: "center"
						};
					},
					get children() {
						return sel ? clone(__nsh_ht2) : null;
					}
				});
			}));
			append(__nsh_hv38, __nsh_hv39);
			append(__nsh_hv38, __nsh_hv44);
			append(__nsh_hv25, __nsh_hv26);
			append(__nsh_hv25, __nsh_hv32);
			append(__nsh_hv25, __nsh_hv38);
			append(__nsh_hv22, __nsh_hv23);
			append(__nsh_hv22, __nsh_hv25);
			return __nsh_hv22;
		})() : null, () => p.theme === "ar-green" ? (() => {
			const __nsh_hv45 = element("view");
			prop(__nsh_hv45, "style", {
				flexDirection: "column",
				gap: 8
			});
			const __nsh_hv46 = element("text");
			bindProp(__nsh_hv46, "style", () => ({
				fontSize: 14,
				fontWeight: "600",
				color: ui.secondary,
				paddingLeft: 4
			}));
			const __nsh_hv47 = text("AR HUD DISPLAY COLOR");
			append(__nsh_hv46, __nsh_hv47);
			const __nsh_hv48 = element("view");
			bindProp(__nsh_hv48, "style", () => ({
				backgroundColor: ui.card,
				borderRadius: 12,
				borderWidth: 1,
				borderColor: ui.hairline,
				flexDirection: "column",
				overflow: "hidden"
			}));
			const __nsh_hv49 = element("view");
			bindProp(__nsh_hv49, "style", () => ({
				paddingHorizontal: compact ? 14 : 16,
				paddingVertical: 14,
				borderBottomWidth: 1,
				borderColor: ui.hairline,
				flexDirection: "column",
				gap: 12
			}));
			const __nsh_hv50 = element("view");
			prop(__nsh_hv50, "style", {
				flexDirection: "column",
				gap: 4
			});
			const __nsh_hv51 = element("view");
			prop(__nsh_hv51, "style", {
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between",
				gap: 10
			});
			const __nsh_hv52 = element("text");
			bindProp(__nsh_hv52, "style", () => ({
				flex: 1,
				minWidth: 0,
				fontSize: 15,
				fontWeight: "500",
				color: ui.text
			}));
			const __nsh_hv53 = text("Optical Tint");
			append(__nsh_hv52, __nsh_hv53);
			const __nsh_hv54 = element("view");
			bindProp(__nsh_hv54, "style", () => ({
				flexDirection: "row",
				alignItems: "center",
				gap: 6,
				paddingHorizontal: 9,
				paddingVertical: 4,
				borderRadius: 999,
				backgroundColor: ui.surface,
				borderWidth: 1,
				borderColor: ui.hairline
			}));
			const __nsh_hv55 = element("view");
			bindProp(__nsh_hv55, "style", () => ({
				width: 7,
				height: 7,
				borderRadius: 4,
				backgroundColor: ui.accent
			}));
			const __nsh_hv56 = element("text");
			bindProp(__nsh_hv56, "style", () => ({
				fontSize: 12,
				fontWeight: "600",
				color: ui.text
			}));
			insert(__nsh_hv56, () => activeArSpec ? `${activeArSpec.label} · ${activeArTint}` : `Custom · ${activeArTint}`);
			append(__nsh_hv54, __nsh_hv55);
			append(__nsh_hv54, __nsh_hv56);
			append(__nsh_hv51, __nsh_hv52);
			append(__nsh_hv51, __nsh_hv54);
			const __nsh_hv57 = element("text");
			bindProp(__nsh_hv57, "style", () => ({
				fontSize: 13,
				lineHeight: 18,
				color: ui.secondary
			}));
			const __nsh_hv58 = text("Tints the entire monochrome AR display (default: Green #00FF00).");
			append(__nsh_hv57, __nsh_hv58);
			append(__nsh_hv50, __nsh_hv51);
			append(__nsh_hv50, __nsh_hv57);
			const __nsh_hv59 = element("view");
			prop(__nsh_hv59, "style", {
				flexDirection: "column",
				gap: 8
			});
			insert(__nsh_hv59, () => (compact ? [AR_TINTS.slice(0, 4), AR_TINTS.slice(4, 7)] : [AR_TINTS]).map((row, rowIdx) => (() => {
				const __nsh_hv60 = element("view");
				prop(__nsh_hv60, "key", rowIdx);
				prop(__nsh_hv60, "style", {
					flexDirection: "row",
					gap: 8
				});
				insert(__nsh_hv60, [() => row.map((tint) => {
					const sel = activeArTint === tint.id.toUpperCase();
					return component(Button, {
						get key() {
							return tint.id;
						},
						onPress: () => {
							customArErr.set("");
							customArHex.set(tint.id);
							onApply({ arTint: tint.id }, `AR HUD: ${tint.label} (${tint.id})`);
						},
						get hoverStyle() {
							return { backgroundColor: sel ? ui.accent : ui.controlHover };
						},
						get style() {
							return {
								flex: 1,
								minWidth: 0,
								height: compact ? 36 : 34,
								paddingHorizontal: compact ? 6 : 10,
								borderRadius: 9,
								backgroundColor: sel ? ui.accent : ui.surface,
								borderWidth: 1,
								borderColor: sel ? ui.accent : ui.hairline,
								alignItems: "center",
								justifyContent: "center"
							};
						},
						get children() {
							return (() => {
								const __nsh_hv61 = element("text");
								prop(__nsh_hv61, "numberOfLines", 1);
								bindProp(__nsh_hv61, "style", () => ({
									fontSize: 13,
									fontWeight: sel ? "700" : "500",
									color: sel ? ui.onAccent : ui.text
								}));
								insert(__nsh_hv61, () => tint.label);
								return __nsh_hv61;
							})();
						}
					});
				}), () => compact && row.length < 4 ? (() => {
					const __nsh_hv62 = element("view");
					bindProp(__nsh_hv62, "style", () => ({ flex: 4 - row.length }));
					return __nsh_hv62;
				})() : null]);
				return __nsh_hv60;
			})()));
			append(__nsh_hv49, __nsh_hv50);
			append(__nsh_hv49, __nsh_hv59);
			const __nsh_hv63 = element("view");
			prop(__nsh_hv63, "style", {
				minHeight: 58,
				paddingHorizontal: compact ? 14 : 16,
				paddingVertical: 14,
				flexDirection: compact ? "column" : "row",
				alignItems: compact ? "stretch" : "center",
				justifyContent: "space-between",
				gap: compact ? 12 : 16
			});
			const __nsh_hv64 = element("view");
			prop(__nsh_hv64, "style", {
				flex: compact ? void 0 : 1,
				minWidth: 0,
				flexDirection: "column",
				gap: 3
			});
			const __nsh_hv65 = element("text");
			bindProp(__nsh_hv65, "style", () => ({
				fontSize: 15,
				fontWeight: "500",
				color: ui.text
			}));
			const __nsh_hv66 = text("Custom Hex Color");
			append(__nsh_hv65, __nsh_hv66);
			const __nsh_hv67 = element("text");
			bindProp(__nsh_hv67, "style", () => ({
				fontSize: 13,
				lineHeight: 18,
				color: customArErr() ? ui.accent : ui.secondary
			}));
			insert(__nsh_hv67, () => customArErr() || "Enter any #RRGGBB optical tint and press Apply.");
			append(__nsh_hv64, __nsh_hv65);
			append(__nsh_hv64, __nsh_hv67);
			const __nsh_hv68 = element("view");
			prop(__nsh_hv68, "style", {
				flexDirection: "row",
				alignItems: "center",
				gap: 8,
				width: compact ? "100%" : void 0
			});
			const __nsh_hv69 = element("input");
			bindProp(__nsh_hv69, "value", () => customArHex());
			prop(__nsh_hv69, "onChange", ({ value }) => {
				customArHex.set(value);
				if (customArErr()) customArErr.set("");
			});
			prop(__nsh_hv69, "onSubmit", ({ text }) => submitCustomArHex(text));
			prop(__nsh_hv69, "placeholder", "#00FF00");
			bindProp(__nsh_hv69, "style", () => ({
				flex: compact ? 1 : void 0,
				width: compact ? void 0 : 114,
				minWidth: 0,
				height: compact ? 36 : 34,
				backgroundColor: ui.surface,
				borderRadius: 9,
				borderWidth: 1,
				borderColor: ui.hairline,
				paddingHorizontal: 11,
				fontSize: 13,
				color: ui.text
			}));
			append(__nsh_hv68, __nsh_hv69);
			insert(__nsh_hv68, [component(Button, {
				onPress: () => submitCustomArHex(customArHex()),
				get hoverStyle() {
					return { backgroundColor: ui.accent };
				},
				get style() {
					return {
						height: compact ? 36 : 34,
						paddingHorizontal: compact ? 16 : 14,
						borderRadius: 9,
						backgroundColor: ui.accent,
						alignItems: "center",
						justifyContent: "center"
					};
				},
				get children() {
					return (() => {
						const __nsh_hv70 = element("text");
						bindProp(__nsh_hv70, "style", () => ({
							fontSize: 13,
							fontWeight: "600",
							color: ui.onAccent
						}));
						const __nsh_hv71 = text("Apply");
						append(__nsh_hv70, __nsh_hv71);
						return __nsh_hv70;
					})();
				}
			}), component(Button, {
				onPress: () => {
					customArErr.set("");
					customArHex.set(DEFAULT_AR_TINT);
					onApply({ arTint: DEFAULT_AR_TINT }, `AR HUD: Default Green (${DEFAULT_AR_TINT})`);
				},
				get hoverStyle() {
					return { backgroundColor: ui.controlHover };
				},
				get style() {
					return {
						height: compact ? 36 : 34,
						paddingHorizontal: compact ? 14 : 12,
						borderRadius: 9,
						backgroundColor: ui.surface,
						borderWidth: 1,
						borderColor: ui.hairline,
						alignItems: "center",
						justifyContent: "center"
					};
				},
				get children() {
					return (() => {
						const __nsh_hv72 = element("text");
						bindProp(__nsh_hv72, "style", () => ({
							fontSize: 13,
							fontWeight: "500",
							color: ui.text
						}));
						const __nsh_hv73 = text("Reset");
						append(__nsh_hv72, __nsh_hv73);
						return __nsh_hv72;
					})();
				}
			})]);
			append(__nsh_hv63, __nsh_hv64);
			append(__nsh_hv63, __nsh_hv68);
			append(__nsh_hv48, __nsh_hv49);
			append(__nsh_hv48, __nsh_hv63);
			append(__nsh_hv45, __nsh_hv46);
			append(__nsh_hv45, __nsh_hv48);
			return __nsh_hv45;
		})() : null], __nsh_hv74);
		return __nsh_hv3;
	})();
}
function WallpaperPane({ ui, p, compact, onApply }) {
	const curPreset = () => TITLE_PRESETS.find((tp) => tp.subtitle === p().desktopSubtitle)?.id ?? "ewokos";
	const pickWallpaper = (wp) => {
		const curWp = wallpaperById(p().wallpaperPreset);
		const patch = { wallpaperPreset: wp.id };
		if (wp.hasWordmark) patch.showDesktopTitle = false;
		else if (curWp?.hasWordmark) patch.showDesktopTitle = true;
		onApply(patch, `Wallpaper: ${wp.label}`);
	};
	return (() => {
		const __nsh_hv86 = element("view");
		prop(__nsh_hv86, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv87 = element("view");
		prop(__nsh_hv87, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv88 = element("text");
		bindProp(__nsh_hv88, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui().secondary,
			paddingLeft: 4
		}));
		const __nsh_hv89 = text("PHOTO WALLPAPERS");
		append(__nsh_hv88, __nsh_hv89);
		const __nsh_hv90 = element("view");
		bindProp(__nsh_hv90, "style", () => ({
			backgroundColor: ui().card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui().hairline,
			padding: 14,
			flexDirection: "row",
			flexWrap: "wrap",
			gap: 10
		}));
		insert(__nsh_hv90, () => PHOTO_WALLPAPERS.map((wp) => {
			const active = () => p().wallpaperPreset === wp.id;
			return component(Button, {
				get key() {
					return wp.id;
				},
				onPress: () => pickWallpaper(wp),
				get hoverStyle() {
					return { backgroundColor: ui().rowHover };
				},
				get style() {
					return {
						width: compact() ? 168 : 250,
						padding: 6,
						borderRadius: 10,
						backgroundColor: active() ? ui().navActive : "transparent",
						borderWidth: 2,
						borderColor: active() ? ui().accent : "transparent",
						flexDirection: "column",
						gap: 6
					};
				},
				get children() {
					return [(() => {
						const __nsh_hv91 = element("view");
						bindProp(__nsh_hv91, "style", () => ({
							width: "100%",
							height: 112,
							borderRadius: 7,
							overflow: "hidden",
							borderWidth: 1,
							borderColor: "#ffffff24",
							backgroundColor: wp.top
						}));
						const __nsh_hv92 = element("image");
						bindProp(__nsh_hv92, "src", () => wp.thumb ?? wp.image);
						prop(__nsh_hv92, "style", {
							width: "100%",
							height: "100%",
							objectFit: "cover"
						});
						append(__nsh_hv91, __nsh_hv92);
						return __nsh_hv91;
					})(), (() => {
						const __nsh_hv93 = element("view");
						prop(__nsh_hv93, "style", { paddingHorizontal: 2 });
						const __nsh_hv94 = element("text");
						bindProp(__nsh_hv94, "style", () => ({
							fontSize: 14,
							fontWeight: active() ? "600" : "500",
							color: ui().text
						}));
						insert(__nsh_hv94, () => wp.label);
						const __nsh_hv95 = element("text");
						bindProp(__nsh_hv95, "style", () => ({
							fontSize: 12,
							color: ui().muted
						}));
						insert(__nsh_hv95, () => wp.sub);
						append(__nsh_hv93, __nsh_hv94);
						append(__nsh_hv93, __nsh_hv95);
						return __nsh_hv93;
					})()];
				}
			});
		}));
		append(__nsh_hv87, __nsh_hv88);
		append(__nsh_hv87, __nsh_hv90);
		const __nsh_hv96 = element("view");
		prop(__nsh_hv96, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv97 = element("text");
		bindProp(__nsh_hv97, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui().secondary,
			paddingLeft: 4
		}));
		const __nsh_hv98 = text("STUDIO BACKDROPS");
		append(__nsh_hv97, __nsh_hv98);
		const __nsh_hv99 = element("view");
		bindProp(__nsh_hv99, "style", () => ({
			backgroundColor: ui().card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui().hairline,
			padding: 14,
			flexDirection: "row",
			gap: 10
		}));
		insert(__nsh_hv99, () => STUDIO_WALLPAPERS.map((wp) => {
			const active = () => p().wallpaperPreset === wp.id;
			return component(Button, {
				get key() {
					return wp.id;
				},
				onPress: () => pickWallpaper(wp),
				get hoverStyle() {
					return { backgroundColor: ui().rowHover };
				},
				get style() {
					return {
						flex: 1,
						padding: 6,
						borderRadius: 10,
						backgroundColor: active() ? ui().navActive : "transparent",
						borderWidth: 2,
						borderColor: active() ? ui().accent : "transparent",
						flexDirection: "column",
						gap: 6
					};
				},
				get children() {
					return [(() => {
						const __nsh_hv100 = element("view");
						prop(__nsh_hv100, "style", {
							width: "100%",
							height: 58,
							borderRadius: 7,
							overflow: "hidden",
							borderWidth: 1,
							borderColor: "#ffffff24",
							flexDirection: "column"
						});
						const __nsh_hv101 = element("view");
						bindProp(__nsh_hv101, "style", () => ({
							flex: 1,
							backgroundColor: wp.top
						}));
						const __nsh_hv102 = element("view");
						bindProp(__nsh_hv102, "style", () => ({
							flex: 1,
							backgroundColor: wp.mid
						}));
						const __nsh_hv103 = element("view");
						bindProp(__nsh_hv103, "style", () => ({
							flex: 1,
							backgroundColor: wp.bot
						}));
						append(__nsh_hv100, __nsh_hv101);
						append(__nsh_hv100, __nsh_hv102);
						append(__nsh_hv100, __nsh_hv103);
						return __nsh_hv100;
					})(), (() => {
						const __nsh_hv104 = element("view");
						prop(__nsh_hv104, "style", { paddingHorizontal: 2 });
						const __nsh_hv105 = element("text");
						bindProp(__nsh_hv105, "style", () => ({
							fontSize: 14,
							fontWeight: active() ? "600" : "500",
							color: ui().text
						}));
						insert(__nsh_hv105, () => wp.label);
						const __nsh_hv106 = element("text");
						bindProp(__nsh_hv106, "style", () => ({
							fontSize: 12,
							color: ui().muted
						}));
						insert(__nsh_hv106, () => wp.sub);
						append(__nsh_hv104, __nsh_hv105);
						append(__nsh_hv104, __nsh_hv106);
						return __nsh_hv104;
					})()];
				}
			});
		}));
		append(__nsh_hv96, __nsh_hv97);
		append(__nsh_hv96, __nsh_hv99);
		const __nsh_hv107 = element("view");
		prop(__nsh_hv107, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv108 = element("text");
		bindProp(__nsh_hv108, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui().secondary,
			paddingLeft: 4
		}));
		const __nsh_hv109 = text("DESKTOP OPTIONS");
		append(__nsh_hv108, __nsh_hv109);
		const __nsh_hv110 = element("view");
		bindProp(__nsh_hv110, "style", () => ({
			backgroundColor: ui().card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui().hairline,
			overflow: "hidden"
		}));
		const __nsh_hv111 = element("view");
		bindProp(__nsh_hv111, "style", () => ({
			minHeight: 50,
			paddingHorizontal: 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			borderBottomWidth: 1,
			borderColor: ui().hairline
		}));
		const __nsh_hv112 = element("view");
		prop(__nsh_hv112, "style", {
			flex: 1,
			gap: 2
		});
		const __nsh_hv113 = element("text");
		bindProp(__nsh_hv113, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui().text
		}));
		const __nsh_hv114 = text("Photo Scaling");
		append(__nsh_hv113, __nsh_hv114);
		const __nsh_hv115 = element("text");
		bindProp(__nsh_hv115, "style", () => ({
			fontSize: 13,
			color: ui().secondary
		}));
		const __nsh_hv116 = text("Applies to photo wallpapers");
		append(__nsh_hv115, __nsh_hv116);
		append(__nsh_hv112, __nsh_hv113);
		append(__nsh_hv112, __nsh_hv115);
		append(__nsh_hv111, __nsh_hv112);
		insert(__nsh_hv111, () => component(Segmented, {
			get ui() {
				return ui();
			},
			options: [
				{
					id: "cover",
					label: "Fill"
				},
				{
					id: "contain",
					label: "Fit"
				},
				{
					id: "fill",
					label: "Stretch"
				}
			],
			get active() {
				return p().wallpaperFit;
			},
			onPick: (wallpaperFit) => onApply({ wallpaperFit }, `Scaling: ${wallpaperFit}`)
		}));
		const __nsh_hv117 = element("view");
		bindProp(__nsh_hv117, "style", () => ({
			minHeight: 50,
			paddingHorizontal: 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			borderBottomWidth: 1,
			borderColor: ui().hairline
		}));
		const __nsh_hv118 = element("view");
		prop(__nsh_hv118, "style", {
			flex: 1,
			gap: 2
		});
		const __nsh_hv119 = element("text");
		bindProp(__nsh_hv119, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui().text
		}));
		const __nsh_hv120 = text("Show Desktop Title");
		append(__nsh_hv119, __nsh_hv120);
		const __nsh_hv121 = element("text");
		bindProp(__nsh_hv121, "style", () => ({
			fontSize: 13,
			color: ui().secondary
		}));
		const __nsh_hv122 = text("Centered EwokOS hero wordmark");
		append(__nsh_hv121, __nsh_hv122);
		append(__nsh_hv118, __nsh_hv119);
		append(__nsh_hv118, __nsh_hv121);
		append(__nsh_hv117, __nsh_hv118);
		insert(__nsh_hv117, () => component(Toggle, {
			get ui() {
				return ui();
			},
			get on() {
				return p().showDesktopTitle;
			},
			onToggle: () => onApply({ showDesktopTitle: !p().showDesktopTitle }, !p().showDesktopTitle ? "Title shown" : "Title hidden")
		}));
		const __nsh_hv123 = element("view");
		prop(__nsh_hv123, "style", {
			minHeight: 50,
			paddingHorizontal: 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between"
		});
		const __nsh_hv124 = element("view");
		prop(__nsh_hv124, "style", {
			flex: 1,
			gap: 2
		});
		const __nsh_hv125 = element("text");
		bindProp(__nsh_hv125, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui().text
		}));
		const __nsh_hv126 = text("Wordmark Style");
		append(__nsh_hv125, __nsh_hv126);
		const __nsh_hv127 = element("text");
		bindProp(__nsh_hv127, "style", () => ({
			fontSize: 13,
			color: ui().secondary
		}));
		const __nsh_hv128 = text("Desktop title and subtitle preset");
		append(__nsh_hv127, __nsh_hv128);
		append(__nsh_hv124, __nsh_hv125);
		append(__nsh_hv124, __nsh_hv127);
		append(__nsh_hv123, __nsh_hv124);
		insert(__nsh_hv123, () => component(Segmented, {
			get ui() {
				return ui();
			},
			options: [
				{
					id: "ewokos",
					label: "Classic"
				},
				{
					id: "studio",
					label: "Studio"
				},
				{
					id: "minimal",
					label: "Minimal"
				}
			],
			get active() {
				return curPreset();
			},
			onPick: (id) => {
				const preset = TITLE_PRESETS.find((tp) => tp.id === id) ?? TITLE_PRESETS[0];
				onApply({
					desktopTitle: preset.title,
					desktopSubtitle: preset.subtitle,
					showDesktopTitle: true
				}, `Wordmark: ${preset.label}`);
			}
		}));
		append(__nsh_hv110, __nsh_hv111);
		append(__nsh_hv110, __nsh_hv117);
		append(__nsh_hv110, __nsh_hv123);
		append(__nsh_hv107, __nsh_hv108);
		append(__nsh_hv107, __nsh_hv110);
		append(__nsh_hv86, __nsh_hv87);
		append(__nsh_hv86, __nsh_hv96);
		append(__nsh_hv86, __nsh_hv107);
		return __nsh_hv86;
	})();
}
function DockPane({ ui, p, compact = false, shellMode = "loading", switchingShell = false, onSwitchShell, onApply, onReset }) {
	const mode = p.dockMode ?? "show";
	const modes = [{
		id: "desktop",
		label: "Desktop",
		sub: "Multi-window · MenuBar & Dock"
	}, {
		id: "mobile",
		label: "Mobile / Pad",
		sub: "Full-bleed · Home & Gestures"
	}];
	return (() => {
		const __nsh_hv129 = element("view");
		prop(__nsh_hv129, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv130 = element("view");
		prop(__nsh_hv130, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv131 = element("view");
		prop(__nsh_hv131, "style", {
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			paddingHorizontal: 4
		});
		const __nsh_hv132 = element("text");
		bindProp(__nsh_hv132, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary
		}));
		const __nsh_hv133 = text("INTERFACE MODE");
		append(__nsh_hv132, __nsh_hv133);
		const __nsh_hv134 = element("text");
		bindProp(__nsh_hv134, "style", () => ({
			fontSize: 12,
			color: switchingShell ? ui.accent : ui.muted
		}));
		insert(__nsh_hv134, switchingShell ? "Switching…" : shellMode === "loading" ? "Detecting…" : shellMode === "mobile" ? "Mobile / Pad Active" : "Desktop Active");
		append(__nsh_hv131, __nsh_hv132);
		append(__nsh_hv131, __nsh_hv134);
		const __nsh_hv135 = element("view");
		bindProp(__nsh_hv135, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			padding: compact ? 10 : 14,
			flexDirection: "row",
			gap: compact ? 10 : 12
		}));
		insert(__nsh_hv135, () => modes.map((m) => {
			const active = shellMode === m.id;
			return component(Button, {
				get key() {
					return m.id;
				},
				onPress: () => onSwitchShell?.(m.id),
				get hoverStyle() {
					return { backgroundColor: active ? ui.rowHover : ui.surface };
				},
				get style() {
					return {
						flex: 1,
						padding: compact ? 8 : 10,
						borderRadius: 10,
						borderWidth: active ? 2 : 1,
						borderColor: active ? ui.accent : ui.hairline,
						backgroundColor: active ? ui.rowHover : "transparent",
						flexDirection: "column",
						alignItems: "center",
						gap: 8
					};
				},
				get children() {
					return [(() => {
						const __nsh_hv136 = element("view");
						prop(__nsh_hv136, "style", {
							width: "100%",
							height: compact ? 64 : 74,
							borderRadius: 7,
							backgroundColor: "#141A29",
							borderWidth: 1,
							borderColor: "#FFFFFF22",
							overflow: "hidden",
							flexDirection: "column",
							justifyContent: "space-between"
						});
						insert(__nsh_hv136, () => m.id === "desktop" ? [
							clone(__nsh_ht3),
							clone(__nsh_ht4),
							(() => {
								const __nsh_hv137 = element("view");
								prop(__nsh_hv137, "style", {
									alignItems: "center",
									paddingBottom: 4
								});
								const __nsh_hv138 = element("view");
								prop(__nsh_hv138, "style", {
									height: 11,
									paddingHorizontal: 6,
									borderRadius: 5,
									backgroundColor: "#FFFFFF26",
									borderWidth: 1,
									borderColor: "#FFFFFF38",
									flexDirection: "row",
									alignItems: "center",
									gap: 3
								});
								const __nsh_hv139 = element("view");
								bindProp(__nsh_hv139, "style", () => ({
									width: 5,
									height: 5,
									borderRadius: 1.5,
									backgroundColor: ui.accent
								}));
								const __nsh_hv140 = clone(__nsh_ht5);
								const __nsh_hv141 = clone(__nsh_ht6);
								const __nsh_hv142 = clone(__nsh_ht7);
								append(__nsh_hv138, __nsh_hv139);
								append(__nsh_hv138, __nsh_hv140);
								append(__nsh_hv138, __nsh_hv141);
								append(__nsh_hv138, __nsh_hv142);
								append(__nsh_hv137, __nsh_hv138);
								return __nsh_hv137;
							})()
						] : [
							clone(__nsh_ht8),
							(() => {
								const __nsh_hv143 = element("view");
								prop(__nsh_hv143, "style", {
									flex: 1,
									backgroundColor: "#232A3B",
									paddingHorizontal: 8,
									paddingVertical: 6,
									justifyContent: "center",
									gap: 5
								});
								const __nsh_hv144 = element("view");
								bindProp(__nsh_hv144, "style", () => ({
									width: "55%",
									height: 4,
									borderRadius: 2,
									backgroundColor: ui.accent
								}));
								const __nsh_hv145 = clone(__nsh_ht9);
								const __nsh_hv146 = clone(__nsh_ht10);
								append(__nsh_hv143, __nsh_hv144);
								append(__nsh_hv143, __nsh_hv145);
								append(__nsh_hv143, __nsh_hv146);
								return __nsh_hv143;
							})(),
							clone(__nsh_ht11)
						]);
						return __nsh_hv136;
					})(), (() => {
						const __nsh_hv147 = element("view");
						prop(__nsh_hv147, "style", {
							alignItems: "center",
							gap: 2
						});
						const __nsh_hv148 = element("text");
						bindProp(__nsh_hv148, "style", () => ({
							fontSize: 14,
							fontWeight: "600",
							color: ui.text
						}));
						insert(__nsh_hv148, () => m.label);
						const __nsh_hv149 = element("text");
						prop(__nsh_hv149, "numberOfLines", 1);
						bindProp(__nsh_hv149, "style", () => ({
							fontSize: compact ? 11 : 12,
							color: ui.secondary
						}));
						insert(__nsh_hv149, () => m.sub);
						append(__nsh_hv147, __nsh_hv148);
						append(__nsh_hv147, __nsh_hv149);
						return __nsh_hv147;
					})()];
				}
			});
		}));
		append(__nsh_hv130, __nsh_hv131);
		append(__nsh_hv130, __nsh_hv135);
		const __nsh_hv150 = element("view");
		prop(__nsh_hv150, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv151 = element("view");
		prop(__nsh_hv151, "style", {
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			paddingHorizontal: 4
		});
		const __nsh_hv152 = element("text");
		bindProp(__nsh_hv152, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary
		}));
		const __nsh_hv153 = text("DOCK VISIBILITY");
		append(__nsh_hv152, __nsh_hv153);
		append(__nsh_hv151, __nsh_hv152);
		insert(__nsh_hv151, () => shellMode === "mobile" ? (() => {
			const __nsh_hv154 = element("text");
			bindProp(__nsh_hv154, "style", () => ({
				fontSize: 12,
				color: ui.muted
			}));
			const __nsh_hv155 = text("Desktop Mode only");
			append(__nsh_hv154, __nsh_hv155);
			return __nsh_hv154;
		})() : null);
		const __nsh_hv156 = element("view");
		bindProp(__nsh_hv156, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		const __nsh_hv157 = element("view");
		bindProp(__nsh_hv157, "style", () => ({
			minHeight: 52,
			paddingHorizontal: compact ? 14 : 16,
			paddingVertical: 10,
			flexDirection: compact ? "column" : "row",
			alignItems: compact ? "flex-start" : "center",
			justifyContent: "space-between",
			gap: compact ? 8 : 12,
			borderBottomWidth: 1,
			borderColor: ui.hairline
		}));
		const __nsh_hv158 = element("view");
		prop(__nsh_hv158, "style", {
			flex: compact ? void 0 : 1,
			gap: 2
		});
		const __nsh_hv159 = element("text");
		bindProp(__nsh_hv159, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv160 = text("Dock Display Mode");
		append(__nsh_hv159, __nsh_hv160);
		const __nsh_hv161 = element("text");
		bindProp(__nsh_hv161, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		const __nsh_hv162 = text("Always visible, auto-reveal at bottom edge, or hidden");
		append(__nsh_hv161, __nsh_hv162);
		append(__nsh_hv158, __nsh_hv159);
		append(__nsh_hv158, __nsh_hv161);
		append(__nsh_hv157, __nsh_hv158);
		insert(__nsh_hv157, component(Segmented, {
			ui,
			options: [
				{
					id: "show",
					label: "Show"
				},
				{
					id: "auto-hide",
					label: "Auto-Hide"
				},
				{
					id: "hidden",
					label: "Hidden"
				}
			],
			active: mode,
			onPick: (dockMode) => onApply({ dockMode }, dockMode === "show" ? "Dock: Always Show" : dockMode === "auto-hide" ? "Dock: Auto-Hide" : "Dock: Hidden")
		}));
		const __nsh_hv163 = element("view");
		prop(__nsh_hv163, "style", {
			minHeight: 52,
			paddingHorizontal: compact ? 14 : 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			gap: 12
		});
		const __nsh_hv164 = element("view");
		prop(__nsh_hv164, "style", {
			flex: 1,
			gap: 2
		});
		const __nsh_hv165 = element("text");
		bindProp(__nsh_hv165, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv166 = text("Automatically Hide and Show the Dock");
		append(__nsh_hv165, __nsh_hv166);
		const __nsh_hv167 = element("text");
		bindProp(__nsh_hv167, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		const __nsh_hv168 = text("Slide Dock away when idle; move pointer to bottom edge to reveal");
		append(__nsh_hv167, __nsh_hv168);
		append(__nsh_hv164, __nsh_hv165);
		append(__nsh_hv164, __nsh_hv167);
		append(__nsh_hv163, __nsh_hv164);
		insert(__nsh_hv163, component(Toggle, {
			ui,
			on: mode === "auto-hide",
			onToggle: () => {
				const nextMode = mode === "auto-hide" ? "show" : "auto-hide";
				onApply({ dockMode: nextMode }, nextMode === "auto-hide" ? "Dock: Auto-Hide" : "Dock: Always Show");
			}
		}));
		append(__nsh_hv156, __nsh_hv157);
		append(__nsh_hv156, __nsh_hv163);
		append(__nsh_hv150, __nsh_hv151);
		append(__nsh_hv150, __nsh_hv156);
		const __nsh_hv169 = element("view");
		prop(__nsh_hv169, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv170 = element("text");
		bindProp(__nsh_hv170, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv171 = text("SHELL CHROME");
		append(__nsh_hv170, __nsh_hv171);
		const __nsh_hv172 = element("view");
		bindProp(__nsh_hv172, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		const __nsh_hv173 = element("view");
		bindProp(__nsh_hv173, "style", () => ({
			minHeight: 52,
			paddingHorizontal: compact ? 14 : 16,
			paddingVertical: 10,
			flexDirection: compact ? "column" : "row",
			alignItems: compact ? "flex-start" : "center",
			justifyContent: "space-between",
			gap: compact ? 8 : 12,
			borderBottomWidth: 1,
			borderColor: ui.hairline
		}));
		const __nsh_hv174 = element("view");
		prop(__nsh_hv174, "style", {
			flex: compact ? void 0 : 1,
			gap: 2
		});
		const __nsh_hv175 = element("text");
		bindProp(__nsh_hv175, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv176 = text("Menu Bar Style");
		append(__nsh_hv175, __nsh_hv176);
		const __nsh_hv177 = element("text");
		bindProp(__nsh_hv177, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		const __nsh_hv178 = text("Follow active theme or lock dark/light");
		append(__nsh_hv177, __nsh_hv178);
		append(__nsh_hv174, __nsh_hv175);
		append(__nsh_hv174, __nsh_hv177);
		append(__nsh_hv173, __nsh_hv174);
		insert(__nsh_hv173, component(Segmented, {
			ui,
			options: [
				{
					id: "auto",
					label: "Auto"
				},
				{
					id: "dark",
					label: "Dark"
				},
				{
					id: "light",
					label: "Light"
				}
			],
			get active() {
				return p.menuBarStyle;
			},
			onPick: (menuBarStyle) => onApply({ menuBarStyle }, `Menu Bar: ${menuBarStyle}`)
		}));
		const __nsh_hv179 = element("view");
		prop(__nsh_hv179, "style", {
			minHeight: 52,
			paddingHorizontal: compact ? 14 : 16,
			paddingVertical: 10,
			flexDirection: compact ? "column" : "row",
			alignItems: compact ? "flex-start" : "center",
			justifyContent: "space-between",
			gap: compact ? 8 : 12
		});
		const __nsh_hv180 = element("view");
		prop(__nsh_hv180, "style", {
			flex: compact ? void 0 : 1,
			gap: 2
		});
		const __nsh_hv181 = element("text");
		bindProp(__nsh_hv181, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv182 = text("Dock Glass Style");
		append(__nsh_hv181, __nsh_hv182);
		const __nsh_hv183 = element("text");
		bindProp(__nsh_hv183, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		const __nsh_hv184 = text("Tint of the floating bottom Dock pill");
		append(__nsh_hv183, __nsh_hv184);
		append(__nsh_hv180, __nsh_hv181);
		append(__nsh_hv180, __nsh_hv183);
		append(__nsh_hv179, __nsh_hv180);
		insert(__nsh_hv179, component(Segmented, {
			ui,
			options: [
				{
					id: "auto",
					label: "Auto"
				},
				{
					id: "dark",
					label: "Dark"
				},
				{
					id: "light",
					label: "Light"
				}
			],
			get active() {
				return p.dockStyle;
			},
			onPick: (dockStyle) => onApply({ dockStyle }, `Dock: ${dockStyle}`)
		}));
		append(__nsh_hv172, __nsh_hv173);
		append(__nsh_hv172, __nsh_hv179);
		append(__nsh_hv169, __nsh_hv170);
		append(__nsh_hv169, __nsh_hv172);
		const __nsh_hv185 = element("view");
		prop(__nsh_hv185, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv186 = element("text");
		bindProp(__nsh_hv186, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv187 = text("RESTORE");
		append(__nsh_hv186, __nsh_hv187);
		const __nsh_hv188 = element("view");
		bindProp(__nsh_hv188, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			minHeight: 54,
			paddingHorizontal: 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between"
		}));
		const __nsh_hv189 = element("view");
		prop(__nsh_hv189, "style", {
			flex: 1,
			gap: 2
		});
		const __nsh_hv190 = element("text");
		bindProp(__nsh_hv190, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv191 = text("Reset Desktop Appearance");
		append(__nsh_hv190, __nsh_hv191);
		const __nsh_hv192 = element("text");
		bindProp(__nsh_hv192, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		const __nsh_hv193 = text("Restore Dark theme, Tatooine Sunset wallpaper, and Auto glass bars");
		append(__nsh_hv192, __nsh_hv193);
		append(__nsh_hv189, __nsh_hv190);
		append(__nsh_hv189, __nsh_hv192);
		append(__nsh_hv188, __nsh_hv189);
		insert(__nsh_hv188, component(Button, {
			onPress: onReset,
			get hoverStyle() {
				return { backgroundColor: ui.controlHover };
			},
			get style() {
				return {
					height: 38,
					paddingHorizontal: 14,
					borderRadius: 7,
					backgroundColor: ui.control,
					alignItems: "center",
					justifyContent: "center"
				};
			},
			get children() {
				return (() => {
					const __nsh_hv194 = element("text");
					bindProp(__nsh_hv194, "style", () => ({
						fontSize: 14,
						fontWeight: "500",
						color: ui.text
					}));
					const __nsh_hv195 = text("Reset");
					append(__nsh_hv194, __nsh_hv195);
					return __nsh_hv194;
				})();
			}
		}));
		append(__nsh_hv185, __nsh_hv186);
		append(__nsh_hv185, __nsh_hv188);
		append(__nsh_hv129, __nsh_hv130);
		append(__nsh_hv129, __nsh_hv150);
		append(__nsh_hv129, __nsh_hv169);
		append(__nsh_hv129, __nsh_hv185);
		return __nsh_hv129;
	})();
}

//#endregion
//#region ConnectivityPanes.tsx
function SettingsSwitch(props) {
	return component(Button, {
		get onPress() {
			return props.onToggle;
		},
		get style() {
			return {
				width: 46,
				height: 26,
				borderRadius: 13,
				backgroundColor: props.on ? props.ui.accent : props.ui.control,
				padding: 3,
				justifyContent: "center",
				alignItems: props.on ? "flex-end" : "flex-start"
			};
		},
		get children() {
			return (() => {
				const __nsh_hv0 = element("view");
				bindProp(__nsh_hv0, "style", () => ({
					width: 20,
					height: 20,
					borderRadius: 10,
					backgroundColor: props.ui.isPixel ? props.on ? "#020A04" : "#39FF6A" : "#ffffff"
				}));
				return __nsh_hv0;
			})();
		}
	});
}
const WIFI_NETWORKS = [
	{
		ssid: "EwokNet-5G",
		band: "Wi-Fi 6 · 5 GHz",
		security: "WPA3",
		bars: 3
	},
	{
		ssid: "EwokStudio-6E",
		band: "Wi-Fi 6E · 6 GHz",
		security: "WPA3",
		bars: 3
	},
	{
		ssid: "Endor-Mesh",
		band: "Wi-Fi 6 · 5 GHz",
		security: "WPA2",
		bars: 2
	},
	{
		ssid: "Starship-Guest",
		band: "2.4 GHz",
		security: "Open",
		bars: 2
	}
];
function SignalBars(props) {
	return (() => {
		const __nsh_hv1 = element("view");
		prop(__nsh_hv1, "style", {
			flexDirection: "row",
			alignItems: "flex-end",
			gap: 2,
			height: 13
		});
		insert(__nsh_hv1, () => [
			5,
			9,
			13
		].map((h, i) => (() => {
			const __nsh_hv2 = element("view");
			prop(__nsh_hv2, "key", i);
			bindProp(__nsh_hv2, "style", () => ({
				width: 3,
				height: h,
				borderRadius: 1.5,
				backgroundColor: i < props.bars ? props.color : props.muted
			}));
			return __nsh_hv2;
		})()));
		return __nsh_hv1;
	})();
}
function WifiPane(props) {
	const { ui, p, compact = false, onApply } = props;
	const wifiOn = p.wifiEnabled !== false;
	const activeSsid = p.wifiNetwork || "EwokNet-5G";
	const otherNetworks = WIFI_NETWORKS.filter((n) => n.ssid !== activeSsid);
	return (() => {
		const __nsh_hv3 = element("view");
		prop(__nsh_hv3, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv4 = element("view");
		bindProp(__nsh_hv4, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 12,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		const __nsh_hv5 = element("view");
		bindProp(__nsh_hv5, "style", () => ({
			minHeight: 52,
			paddingHorizontal: compact ? 14 : 16,
			paddingVertical: 11,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			borderBottomWidth: wifiOn ? 1 : 0,
			borderColor: ui.hairline,
			gap: 12
		}));
		const __nsh_hv6 = element("view");
		prop(__nsh_hv6, "style", {
			flex: 1,
			minWidth: 0,
			gap: 2
		});
		const __nsh_hv7 = element("text");
		bindProp(__nsh_hv7, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv8 = text("Wi-Fi");
		append(__nsh_hv7, __nsh_hv8);
		const __nsh_hv9 = element("text");
		bindProp(__nsh_hv9, "style", () => ({
			fontSize: 13,
			lineHeight: 18,
			color: ui.secondary
		}));
		insert(__nsh_hv9, wifiOn ? `Connected to ${activeSsid}` : "Wireless networking disabled");
		append(__nsh_hv6, __nsh_hv7);
		append(__nsh_hv6, __nsh_hv9);
		append(__nsh_hv5, __nsh_hv6);
		insert(__nsh_hv5, component(SettingsSwitch, {
			ui,
			on: wifiOn,
			onToggle: () => onApply({ wifiEnabled: !wifiOn }, wifiOn ? "Wi-Fi Off" : "Wi-Fi On")
		}));
		append(__nsh_hv4, __nsh_hv5);
		insert(__nsh_hv4, () => wifiOn ? (() => {
			const __nsh_hv10 = element("view");
			prop(__nsh_hv10, "style", {
				minHeight: 52,
				paddingHorizontal: compact ? 14 : 16,
				paddingVertical: 11,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between",
				gap: 10
			});
			const __nsh_hv11 = element("view");
			prop(__nsh_hv11, "style", {
				flexDirection: "row",
				alignItems: "center",
				gap: 10,
				flex: 1,
				minWidth: 0
			});
			const __nsh_hv12 = element("text");
			bindProp(__nsh_hv12, "style", () => ({
				fontSize: 15,
				fontWeight: "700",
				color: ui.accent
			}));
			const __nsh_hv13 = text("✓");
			append(__nsh_hv12, __nsh_hv13);
			const __nsh_hv14 = element("view");
			prop(__nsh_hv14, "style", {
				flex: 1,
				minWidth: 0,
				gap: 2
			});
			const __nsh_hv15 = element("text");
			prop(__nsh_hv15, "numberOfLines", 1);
			bindProp(__nsh_hv15, "style", () => ({
				fontSize: 15,
				fontWeight: "600",
				color: ui.text
			}));
			insert(__nsh_hv15, activeSsid);
			const __nsh_hv16 = element("text");
			bindProp(__nsh_hv16, "style", () => ({
				fontSize: 12,
				color: ui.secondary
			}));
			const __nsh_hv17 = text(" · Connected");
			append(__nsh_hv16, __nsh_hv17);
			insert(__nsh_hv16, () => WIFI_NETWORKS.find((n) => n.ssid === activeSsid)?.band ?? "Wi-Fi 6", __nsh_hv17);
			append(__nsh_hv14, __nsh_hv15);
			append(__nsh_hv14, __nsh_hv16);
			append(__nsh_hv11, __nsh_hv12);
			append(__nsh_hv11, __nsh_hv14);
			append(__nsh_hv10, __nsh_hv11);
			insert(__nsh_hv10, component(SignalBars, {
				bars: 3,
				get color() {
					return ui.accent;
				},
				get muted() {
					return ui.control;
				}
			}));
			return __nsh_hv10;
		})() : null);
		append(__nsh_hv3, __nsh_hv4);
		insert(__nsh_hv3, [() => wifiOn ? (() => {
			const __nsh_hv18 = element("view");
			prop(__nsh_hv18, "style", {
				flexDirection: "column",
				gap: 8
			});
			const __nsh_hv19 = element("text");
			bindProp(__nsh_hv19, "style", () => ({
				fontSize: 13,
				fontWeight: "600",
				color: ui.secondary,
				paddingLeft: 4
			}));
			const __nsh_hv20 = text("NETWORK DETAILS");
			append(__nsh_hv19, __nsh_hv20);
			const __nsh_hv21 = element("view");
			bindProp(__nsh_hv21, "style", () => ({
				backgroundColor: ui.card,
				borderRadius: 12,
				borderWidth: 1,
				borderColor: ui.hairline,
				overflow: "hidden"
			}));
			insert(__nsh_hv21, () => [
				["IP Address", "10.0.2.15"],
				["Subnet Mask", "255.255.255.0"],
				["Router", "10.0.2.2"],
				["DNS", "10.0.2.3"],
				["Interface", "virtio-net (/dev/net0)"]
			].map(([label, val], idx, arr) => (() => {
				const __nsh_hv22 = element("view");
				prop(__nsh_hv22, "key", label);
				bindProp(__nsh_hv22, "style", () => ({
					minHeight: 44,
					paddingHorizontal: compact ? 14 : 16,
					paddingVertical: 10,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between",
					borderBottomWidth: idx < arr.length - 1 ? 1 : 0,
					borderColor: ui.hairline,
					gap: 12
				}));
				const __nsh_hv23 = element("text");
				bindProp(__nsh_hv23, "style", () => ({
					fontSize: 14,
					fontWeight: "500",
					color: ui.text
				}));
				insert(__nsh_hv23, label);
				const __nsh_hv24 = element("text");
				bindProp(__nsh_hv24, "style", () => ({
					fontSize: 14,
					color: ui.secondary
				}));
				insert(__nsh_hv24, val);
				append(__nsh_hv22, __nsh_hv23);
				append(__nsh_hv22, __nsh_hv24);
				return __nsh_hv22;
			})()));
			append(__nsh_hv18, __nsh_hv19);
			append(__nsh_hv18, __nsh_hv21);
			return __nsh_hv18;
		})() : null, () => wifiOn ? (() => {
			const __nsh_hv25 = element("view");
			prop(__nsh_hv25, "style", {
				flexDirection: "column",
				gap: 8
			});
			const __nsh_hv26 = element("text");
			bindProp(__nsh_hv26, "style", () => ({
				fontSize: 13,
				fontWeight: "600",
				color: ui.secondary,
				paddingLeft: 4
			}));
			const __nsh_hv27 = text("OTHER NETWORKS");
			append(__nsh_hv26, __nsh_hv27);
			const __nsh_hv28 = element("view");
			bindProp(__nsh_hv28, "style", () => ({
				backgroundColor: ui.card,
				borderRadius: 12,
				borderWidth: 1,
				borderColor: ui.hairline,
				overflow: "hidden"
			}));
			insert(__nsh_hv28, () => otherNetworks.map((net, idx) => component(Button, {
				get key() {
					return net.ssid;
				},
				onPress: () => onApply({
					wifiNetwork: net.ssid,
					wifiEnabled: true
				}, `Joined ${net.ssid}`),
				get hoverStyle() {
					return { backgroundColor: ui.rowHover };
				},
				get style() {
					return {
						minHeight: 50,
						paddingHorizontal: compact ? 14 : 16,
						paddingVertical: 10,
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "space-between",
						borderBottomWidth: idx < otherNetworks.length - 1 ? 1 : 0,
						borderColor: ui.hairline,
						backgroundColor: "transparent",
						gap: 10
					};
				},
				get children() {
					return [(() => {
						const __nsh_hv29 = element("view");
						prop(__nsh_hv29, "style", {
							flex: 1,
							minWidth: 0,
							gap: 2
						});
						const __nsh_hv30 = element("text");
						prop(__nsh_hv30, "numberOfLines", 1);
						bindProp(__nsh_hv30, "style", () => ({
							fontSize: 15,
							fontWeight: "500",
							color: ui.text
						}));
						insert(__nsh_hv30, () => net.ssid);
						const __nsh_hv31 = element("text");
						bindProp(__nsh_hv31, "style", () => ({
							fontSize: 12,
							color: ui.secondary
						}));
						const __nsh_hv32 = text(" · ");
						append(__nsh_hv31, __nsh_hv32);
						insert(__nsh_hv31, () => net.band, __nsh_hv32);
						insert(__nsh_hv31, () => net.security);
						append(__nsh_hv29, __nsh_hv30);
						append(__nsh_hv29, __nsh_hv31);
						return __nsh_hv29;
					})(), component(SignalBars, {
						get bars() {
							return net.bars;
						},
						get color() {
							return ui.secondary;
						},
						get muted() {
							return ui.control;
						}
					})];
				}
			})));
			append(__nsh_hv25, __nsh_hv26);
			append(__nsh_hv25, __nsh_hv28);
			return __nsh_hv25;
		})() : null]);
		return __nsh_hv3;
	})();
}
const BT_DEVICES = [
	{
		id: "airpods",
		name: "AirPods Pro",
		kind: "Spatial Audio",
		battery: "94%"
	},
	{
		id: "keyboard",
		name: "Magic Keyboard",
		kind: "Input Device",
		battery: "82%"
	},
	{
		id: "trackpad",
		name: "Ewok Trackpad",
		kind: "Multi-Touch",
		battery: "76%"
	},
	{
		id: "gamepad",
		name: "DualSense Wireless",
		kind: "Controller",
		battery: "68%"
	}
];
const btConnected = signal({
	airpods: true,
	keyboard: true,
	trackpad: false,
	gamepad: false
});
function BluetoothPane(props) {
	const { ui, p, compact = false, onApply } = props;
	const btOn = p.bluetoothEnabled !== false;
	const toggleDevice = (dev) => {
		const cur = btConnected();
		const nextVal = !cur[dev.id];
		btConnected.set({
			...cur,
			[dev.id]: nextVal
		});
		onApply({}, nextVal ? `Connected ${dev.name}` : `Disconnected ${dev.name}`);
	};
	return (() => {
		const __nsh_hv33 = element("view");
		prop(__nsh_hv33, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv34 = element("view");
		prop(__nsh_hv34, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv35 = element("view");
		bindProp(__nsh_hv35, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 12,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		const __nsh_hv36 = element("view");
		prop(__nsh_hv36, "style", {
			minHeight: 52,
			paddingHorizontal: compact ? 14 : 16,
			paddingVertical: 11,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			gap: 12
		});
		const __nsh_hv37 = element("view");
		prop(__nsh_hv37, "style", {
			flex: 1,
			minWidth: 0,
			gap: 2
		});
		const __nsh_hv38 = element("text");
		bindProp(__nsh_hv38, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv39 = text("Bluetooth");
		append(__nsh_hv38, __nsh_hv39);
		const __nsh_hv40 = element("text");
		bindProp(__nsh_hv40, "style", () => ({
			fontSize: 13,
			lineHeight: 18,
			color: ui.secondary
		}));
		insert(__nsh_hv40, btOn ? "Enabled · Ready for accessories" : "Off");
		append(__nsh_hv37, __nsh_hv38);
		append(__nsh_hv37, __nsh_hv40);
		append(__nsh_hv36, __nsh_hv37);
		insert(__nsh_hv36, component(SettingsSwitch, {
			ui,
			on: btOn,
			onToggle: () => onApply({ bluetoothEnabled: !btOn }, btOn ? "Bluetooth Off" : "Bluetooth On")
		}));
		append(__nsh_hv35, __nsh_hv36);
		append(__nsh_hv34, __nsh_hv35);
		insert(__nsh_hv34, () => btOn ? (() => {
			const __nsh_hv41 = element("text");
			bindProp(__nsh_hv41, "style", () => ({
				fontSize: 12,
				lineHeight: 17,
				color: ui.muted,
				paddingHorizontal: 6
			}));
			const __nsh_hv42 = text("Now discoverable as \"EwokOS Device\".");
			append(__nsh_hv41, __nsh_hv42);
			return __nsh_hv41;
		})() : null);
		append(__nsh_hv33, __nsh_hv34);
		insert(__nsh_hv33, [() => btOn ? (() => {
			const __nsh_hv43 = element("view");
			prop(__nsh_hv43, "style", {
				flexDirection: "column",
				gap: 8
			});
			const __nsh_hv44 = element("text");
			bindProp(__nsh_hv44, "style", () => ({
				fontSize: 13,
				fontWeight: "600",
				color: ui.secondary,
				paddingLeft: 4
			}));
			const __nsh_hv45 = text("MY DEVICES");
			append(__nsh_hv44, __nsh_hv45);
			const __nsh_hv46 = element("view");
			bindProp(__nsh_hv46, "style", () => ({
				backgroundColor: ui.card,
				borderRadius: 12,
				borderWidth: 1,
				borderColor: ui.hairline,
				overflow: "hidden"
			}));
			insert(__nsh_hv46, () => BT_DEVICES.map((dev, idx) => {
				const isConn = () => Boolean(btConnected()[dev.id]);
				return component(Button, {
					get key() {
						return dev.id;
					},
					onPress: () => toggleDevice(dev),
					get hoverStyle() {
						return { backgroundColor: ui.rowHover };
					},
					get style() {
						return {
							minHeight: 52,
							paddingHorizontal: compact ? 14 : 16,
							paddingVertical: 10,
							flexDirection: "row",
							alignItems: "center",
							justifyContent: "space-between",
							borderBottomWidth: idx < BT_DEVICES.length - 1 ? 1 : 0,
							borderColor: ui.hairline,
							backgroundColor: "transparent",
							gap: 10
						};
					},
					get children() {
						return [(() => {
							const __nsh_hv47 = element("view");
							prop(__nsh_hv47, "style", {
								flex: 1,
								minWidth: 0,
								gap: 2
							});
							const __nsh_hv48 = element("text");
							prop(__nsh_hv48, "numberOfLines", 1);
							bindProp(__nsh_hv48, "style", () => ({
								fontSize: 15,
								fontWeight: "500",
								color: ui.text
							}));
							insert(__nsh_hv48, () => dev.name);
							const __nsh_hv49 = element("text");
							bindProp(__nsh_hv49, "style", () => ({
								fontSize: 12,
								color: ui.secondary
							}));
							insert(__nsh_hv49, () => isConn() ? `${dev.kind} · Battery ${dev.battery}` : dev.kind);
							append(__nsh_hv47, __nsh_hv48);
							append(__nsh_hv47, __nsh_hv49);
							return __nsh_hv47;
						})(), (() => {
							const __nsh_hv50 = element("text");
							bindProp(__nsh_hv50, "style", () => ({
								fontSize: 13,
								fontWeight: "500",
								color: isConn() ? ui.accent : ui.muted
							}));
							insert(__nsh_hv50, () => isConn() ? "Connected" : "Not Connected");
							return __nsh_hv50;
						})()];
					}
				});
			}));
			append(__nsh_hv43, __nsh_hv44);
			append(__nsh_hv43, __nsh_hv46);
			return __nsh_hv43;
		})() : null, () => btOn ? (() => {
			const __nsh_hv51 = element("view");
			prop(__nsh_hv51, "style", {
				flexDirection: "column",
				gap: 8
			});
			const __nsh_hv52 = element("text");
			bindProp(__nsh_hv52, "style", () => ({
				fontSize: 13,
				fontWeight: "600",
				color: ui.secondary,
				paddingLeft: 4
			}));
			const __nsh_hv53 = text("OTHER DEVICES");
			append(__nsh_hv52, __nsh_hv53);
			const __nsh_hv54 = element("view");
			bindProp(__nsh_hv54, "style", () => ({
				backgroundColor: ui.card,
				borderRadius: 12,
				borderWidth: 1,
				borderColor: ui.hairline,
				paddingHorizontal: compact ? 14 : 16,
				paddingVertical: 14
			}));
			const __nsh_hv55 = element("text");
			bindProp(__nsh_hv55, "style", () => ({
				fontSize: 13,
				lineHeight: 18,
				color: ui.muted
			}));
			const __nsh_hv56 = text("Searching for nearby Bluetooth accessories…");
			append(__nsh_hv55, __nsh_hv56);
			append(__nsh_hv54, __nsh_hv55);
			append(__nsh_hv51, __nsh_hv52);
			append(__nsh_hv51, __nsh_hv54);
			return __nsh_hv51;
		})() : null]);
		return __nsh_hv33;
	})();
}
function AboutPane(props) {
	const { ui, display: d, gpu: g, shellMode, compact = false } = props;
	const curW = d.physicalWidth ?? d.width ?? 2752;
	const curH = d.physicalHeight ?? d.height ?? 2064;
	const scale = d.scale ?? 2;
	const rows = [
		["Name", "EwokOS Device"],
		["Software Version", "EwokOS 1.3 (Desk v1.3)"],
		["Model Name", curW === 1260 && curH === 2736 ? "iPhone Air" : curW === 2736 && curH === 1260 ? "iPhone Air (Landscape)" : curW === 2752 && curH >= 2e3 ? "iPad Pro 13\"" : "EwokOS Workstation"],
		["Interface Mode", shellMode === "desktop" ? "Desktop" : "Mobile / Pad"],
		["Architecture", "ARM64 (aarch64-virt)"],
		["Display", `${curW} × ${curH} @${scale}x`],
		["Graphics", g.g2d ? "G2D Hardware Accelerated" : "Software Compositor"],
		["Compositor", "deskd (Desk Protocol v1.3)"],
		["App Runtime", "Pure Native /bin/nsh"],
		["Kernel", "EwokOS Micro-Kernel"],
		["Serial Number", "EWOK-A64-2026-1301"]
	];
	return (() => {
		const __nsh_hv57 = element("view");
		prop(__nsh_hv57, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv58 = element("view");
		bindProp(__nsh_hv58, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 12,
			borderWidth: 1,
			borderColor: ui.hairline,
			padding: compact ? 16 : 20,
			flexDirection: "row",
			alignItems: "center",
			gap: 14
		}));
		const __nsh_hv59 = element("view");
		bindProp(__nsh_hv59, "style", () => ({
			width: 52,
			height: 52,
			borderRadius: 14,
			backgroundColor: ui.accent,
			alignItems: "center",
			justifyContent: "center"
		}));
		const __nsh_hv60 = element("text");
		bindProp(__nsh_hv60, "style", () => ({
			fontSize: 22,
			fontWeight: "700",
			color: ui.onAccent
		}));
		const __nsh_hv61 = text("E");
		append(__nsh_hv60, __nsh_hv61);
		append(__nsh_hv59, __nsh_hv60);
		const __nsh_hv62 = element("view");
		prop(__nsh_hv62, "style", {
			flex: 1,
			minWidth: 0,
			gap: 3
		});
		const __nsh_hv63 = element("text");
		bindProp(__nsh_hv63, "style", () => ({
			fontSize: 18,
			fontWeight: "700",
			color: ui.text
		}));
		const __nsh_hv64 = text("EwokOS");
		append(__nsh_hv63, __nsh_hv64);
		const __nsh_hv65 = element("text");
		bindProp(__nsh_hv65, "style", () => ({
			fontSize: 13,
			lineHeight: 18,
			color: ui.secondary
		}));
		const __nsh_hv66 = text("Version 1.3 · AArch64 Micro-Kernel OS");
		append(__nsh_hv65, __nsh_hv66);
		append(__nsh_hv62, __nsh_hv63);
		append(__nsh_hv62, __nsh_hv65);
		append(__nsh_hv58, __nsh_hv59);
		append(__nsh_hv58, __nsh_hv62);
		const __nsh_hv67 = element("view");
		prop(__nsh_hv67, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv68 = element("text");
		bindProp(__nsh_hv68, "style", () => ({
			fontSize: 13,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv69 = text("DEVICE INFORMATION");
		append(__nsh_hv68, __nsh_hv69);
		const __nsh_hv70 = element("view");
		bindProp(__nsh_hv70, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 12,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		insert(__nsh_hv70, () => rows.map(([label, val], idx) => (() => {
			const __nsh_hv71 = element("view");
			prop(__nsh_hv71, "key", label);
			bindProp(__nsh_hv71, "style", () => ({
				minHeight: 46,
				paddingHorizontal: compact ? 14 : 16,
				paddingVertical: 10,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between",
				borderBottomWidth: idx < rows.length - 1 ? 1 : 0,
				borderColor: ui.hairline,
				gap: 12
			}));
			const __nsh_hv72 = element("text");
			bindProp(__nsh_hv72, "style", () => ({
				fontSize: 14,
				fontWeight: "500",
				color: ui.text
			}));
			insert(__nsh_hv72, label);
			const __nsh_hv73 = element("text");
			prop(__nsh_hv73, "numberOfLines", 1);
			bindProp(__nsh_hv73, "style", () => ({
				fontSize: 14,
				color: ui.secondary,
				textAlign: "right"
			}));
			insert(__nsh_hv73, val);
			append(__nsh_hv71, __nsh_hv72);
			append(__nsh_hv71, __nsh_hv73);
			return __nsh_hv71;
		})()));
		append(__nsh_hv67, __nsh_hv68);
		append(__nsh_hv67, __nsh_hv70);
		append(__nsh_hv57, __nsh_hv58);
		append(__nsh_hv57, __nsh_hv67);
		return __nsh_hv57;
	})();
}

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
//#region SystemPanes.tsx
function DisplayPane(props) {
	const { ui, display: d, gpu: g, fonts: fc } = props;
	const curW = d.physicalWidth ?? d.width ?? 2752;
	const curH = d.physicalHeight ?? d.height ?? 2064;
	const logicalW = d.width ?? curW;
	const logicalH = d.height ?? curH;
	const curScale = d.scale ?? 1;
	const families = fc.families && fc.families.length > 0 ? fc.families : [
		{
			name: "sarasa-mono-sc",
			label: "Sarasa Mono SC",
			file: "/usr/system/fonts/SarasaMonoSC-Regular.ttf"
		},
		{
			name: "system-cn",
			label: "EwokOS System CN",
			file: "/usr/system/fonts/system-cn.ttf"
		},
		{
			name: "Hack-Regular",
			label: "Hack",
			file: "/usr/system/fonts/Hack-Regular.ttf"
		}
	];
	const activeFont = fc.default ?? "sarasa-mono-sc";
	return (() => {
		const __nsh_hv0 = element("view");
		prop(__nsh_hv0, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv1 = element("view");
		prop(__nsh_hv1, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv2 = element("view");
		prop(__nsh_hv2, "style", {
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			paddingHorizontal: 4
		});
		const __nsh_hv3 = element("text");
		bindProp(__nsh_hv3, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary
		}));
		const __nsh_hv4 = text("RESOLUTION (LIVE SWITCH · /etc/display.json)");
		append(__nsh_hv3, __nsh_hv4);
		const __nsh_hv5 = element("text");
		bindProp(__nsh_hv5, "style", () => ({
			fontSize: 13,
			color: ui.muted
		}));
		insert(__nsh_hv5, curScale !== 1 ? `${curW} × ${curH} · ${logicalW} × ${logicalH} pt @${curScale}x` : `${curW} × ${curH}`);
		append(__nsh_hv2, __nsh_hv3);
		append(__nsh_hv2, __nsh_hv5);
		const __nsh_hv6 = element("view");
		bindProp(__nsh_hv6, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		insert(__nsh_hv6, () => RESOLUTION_PRESETS.map((preset, idx) => {
			const active = curW === preset.width && curH === preset.height;
			const busy = props.switchingRes === preset.id;
			return component(Button, {
				get key() {
					return preset.id;
				},
				onPress: () => props.onSelectResolution(preset.width, preset.height),
				get hoverStyle() {
					return { backgroundColor: ui.rowHover };
				},
				get style() {
					return {
						minHeight: 40,
						paddingHorizontal: 14,
						paddingVertical: 6,
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "space-between",
						backgroundColor: active ? ui.rowHover : "transparent",
						borderBottomWidth: idx < RESOLUTION_PRESETS.length - 1 ? 1 : 0,
						borderColor: ui.hairline
					};
				},
				get children() {
					return [(() => {
						const __nsh_hv7 = element("view");
						prop(__nsh_hv7, "style", {
							flexDirection: "column",
							gap: 1
						});
						const __nsh_hv8 = element("view");
						prop(__nsh_hv8, "style", {
							flexDirection: "row",
							alignItems: "center",
							gap: 7
						});
						const __nsh_hv9 = element("text");
						bindProp(__nsh_hv9, "style", () => ({
							fontSize: 13,
							fontWeight: "600",
							color: ui.text
						}));
						insert(__nsh_hv9, () => `${preset.width} × ${preset.height}`);
						const __nsh_hv10 = element("view");
						bindProp(__nsh_hv10, "style", () => ({
							paddingHorizontal: 5,
							paddingVertical: 1,
							borderRadius: 4,
							backgroundColor: ui.surface
						}));
						const __nsh_hv11 = element("text");
						bindProp(__nsh_hv11, "style", () => ({
							fontSize: 10,
							fontWeight: "600",
							color: ui.secondary
						}));
						insert(__nsh_hv11, () => preset.aspect);
						append(__nsh_hv10, __nsh_hv11);
						const __nsh_hv12 = element("text");
						bindProp(__nsh_hv12, "style", () => ({
							fontSize: 12,
							fontWeight: "500",
							color: ui.secondary
						}));
						insert(__nsh_hv12, () => preset.label);
						append(__nsh_hv8, __nsh_hv9);
						append(__nsh_hv8, __nsh_hv10);
						append(__nsh_hv8, __nsh_hv12);
						const __nsh_hv13 = element("text");
						bindProp(__nsh_hv13, "style", () => ({
							fontSize: 11,
							color: ui.muted
						}));
						insert(__nsh_hv13, () => preset.detail);
						append(__nsh_hv7, __nsh_hv8);
						append(__nsh_hv7, __nsh_hv13);
						return __nsh_hv7;
					})(), (() => {
						const __nsh_hv14 = element("view");
						prop(__nsh_hv14, "style", {
							flexDirection: "row",
							alignItems: "center",
							gap: 7
						});
						const __nsh_hv19 = element("view");
						bindProp(__nsh_hv19, "style", () => ({
							width: 18,
							height: 18,
							borderRadius: 9,
							borderWidth: 2,
							borderColor: active ? ui.accent : ui.muted,
							backgroundColor: active ? ui.accent : "transparent",
							alignItems: "center",
							justifyContent: "center"
						}));
						insert(__nsh_hv19, () => active ? (() => {
							const __nsh_hv20 = element("view");
							bindProp(__nsh_hv20, "style", () => ({
								width: 6,
								height: 6,
								borderRadius: 3,
								backgroundColor: ui.onAccent
							}));
							return __nsh_hv20;
						})() : null);
						append(__nsh_hv14, __nsh_hv19);
						insert(__nsh_hv14, () => busy ? (() => {
							const __nsh_hv15 = element("text");
							bindProp(__nsh_hv15, "style", () => ({
								fontSize: 11,
								fontWeight: "600",
								color: ui.secondary
							}));
							const __nsh_hv16 = text("Switching…");
							append(__nsh_hv15, __nsh_hv16);
							return __nsh_hv15;
						})() : active ? (() => {
							const __nsh_hv17 = element("text");
							bindProp(__nsh_hv17, "style", () => ({
								fontSize: 11,
								fontWeight: "600",
								color: ui.accent
							}));
							const __nsh_hv18 = text("Active");
							append(__nsh_hv17, __nsh_hv18);
							return __nsh_hv17;
						})() : null, __nsh_hv19);
						return __nsh_hv14;
					})()];
				}
			});
		}));
		append(__nsh_hv1, __nsh_hv2);
		append(__nsh_hv1, __nsh_hv6);
		const __nsh_hv21 = element("view");
		prop(__nsh_hv21, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv22 = element("text");
		bindProp(__nsh_hv22, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv23 = text("DISPLAY & ACCELERATION");
		append(__nsh_hv22, __nsh_hv23);
		const __nsh_hv24 = element("view");
		bindProp(__nsh_hv24, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		const __nsh_hv25 = element("view");
		bindProp(__nsh_hv25, "style", () => ({
			minHeight: 48,
			paddingHorizontal: 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			borderBottomWidth: 1,
			borderColor: ui.hairline
		}));
		const __nsh_hv26 = element("view");
		prop(__nsh_hv26, "style", { gap: 2 });
		const __nsh_hv27 = element("text");
		bindProp(__nsh_hv27, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv28 = text("Resolution");
		append(__nsh_hv27, __nsh_hv28);
		const __nsh_hv29 = element("text");
		bindProp(__nsh_hv29, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		const __nsh_hv30 = text("Active framebuffer geometry");
		append(__nsh_hv29, __nsh_hv30);
		append(__nsh_hv26, __nsh_hv27);
		append(__nsh_hv26, __nsh_hv29);
		const __nsh_hv31 = element("text");
		bindProp(__nsh_hv31, "style", () => ({
			fontSize: 15,
			fontWeight: "600",
			color: ui.text
		}));
		insert(__nsh_hv31, `${curW} × ${curH}`);
		append(__nsh_hv25, __nsh_hv26);
		append(__nsh_hv25, __nsh_hv31);
		const __nsh_hv32 = element("view");
		bindProp(__nsh_hv32, "style", () => ({
			minHeight: 48,
			paddingHorizontal: 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between",
			borderBottomWidth: 1,
			borderColor: ui.hairline
		}));
		const __nsh_hv33 = element("view");
		prop(__nsh_hv33, "style", { gap: 2 });
		const __nsh_hv34 = element("text");
		bindProp(__nsh_hv34, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv35 = text("Safe Area");
		append(__nsh_hv34, __nsh_hv35);
		const __nsh_hv36 = element("text");
		bindProp(__nsh_hv36, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		insert(__nsh_hv36, () => `Shape: ${d.shape ?? "rect"}`);
		append(__nsh_hv33, __nsh_hv34);
		append(__nsh_hv33, __nsh_hv36);
		const __nsh_hv37 = element("text");
		bindProp(__nsh_hv37, "style", () => ({
			fontSize: 14,
			color: ui.secondary
		}));
		insert(__nsh_hv37, () => d.safe ? `${d.safe.width} × ${d.safe.height} @ ${d.safe.x},${d.safe.y}` : "Full Panel");
		append(__nsh_hv32, __nsh_hv33);
		append(__nsh_hv32, __nsh_hv37);
		const __nsh_hv38 = element("view");
		prop(__nsh_hv38, "style", {
			minHeight: 48,
			paddingHorizontal: 16,
			paddingVertical: 10,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "space-between"
		});
		const __nsh_hv39 = element("view");
		prop(__nsh_hv39, "style", { gap: 2 });
		const __nsh_hv40 = element("text");
		bindProp(__nsh_hv40, "style", () => ({
			fontSize: 15,
			fontWeight: "500",
			color: ui.text
		}));
		const __nsh_hv41 = text("Graphics Engine");
		append(__nsh_hv40, __nsh_hv41);
		const __nsh_hv42 = element("text");
		bindProp(__nsh_hv42, "style", () => ({
			fontSize: 13,
			color: ui.secondary
		}));
		const __nsh_hv43 = text("Desk Protocol v1.2 Subsurface & Backdrop");
		append(__nsh_hv42, __nsh_hv43);
		append(__nsh_hv39, __nsh_hv40);
		append(__nsh_hv39, __nsh_hv42);
		const __nsh_hv44 = element("text");
		bindProp(__nsh_hv44, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: g.g2dAvailable || g.g2dAccel ? "#30d158" : ui.secondary
		}));
		insert(__nsh_hv44, () => g.g2dAvailable || g.g2dAccel ? "G2D Hardware Active" : "Software Blit");
		append(__nsh_hv38, __nsh_hv39);
		append(__nsh_hv38, __nsh_hv44);
		append(__nsh_hv24, __nsh_hv25);
		append(__nsh_hv24, __nsh_hv32);
		append(__nsh_hv24, __nsh_hv38);
		append(__nsh_hv21, __nsh_hv22);
		append(__nsh_hv21, __nsh_hv24);
		const __nsh_hv45 = element("view");
		prop(__nsh_hv45, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv46 = element("text");
		bindProp(__nsh_hv46, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv47 = text("SYSTEM TYPOGRAPHY (/etc/desk/fonts.json)");
		append(__nsh_hv46, __nsh_hv47);
		const __nsh_hv48 = element("view");
		bindProp(__nsh_hv48, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		insert(__nsh_hv48, () => families.map((fam, idx) => {
			const sel = fam.name === activeFont;
			return component(Button, {
				get key() {
					return fam.name;
				},
				onPress: () => props.onSelectFont(fam.name),
				get hoverStyle() {
					return { backgroundColor: ui.rowHover };
				},
				get style() {
					return {
						minHeight: 48,
						paddingHorizontal: 16,
						paddingVertical: 9,
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "space-between",
						borderBottomWidth: idx < families.length - 1 ? 1 : 0,
						borderColor: ui.hairline,
						backgroundColor: "transparent"
					};
				},
				get children() {
					return [(() => {
						const __nsh_hv49 = element("view");
						prop(__nsh_hv49, "style", {
							flexDirection: "column",
							gap: 2
						});
						const __nsh_hv50 = element("text");
						bindProp(__nsh_hv50, "style", () => ({
							fontSize: 15,
							fontWeight: sel ? "600" : "400",
							color: ui.text
						}));
						insert(__nsh_hv50, () => fam.label ?? fam.name);
						const __nsh_hv51 = element("text");
						bindProp(__nsh_hv51, "style", () => ({
							fontSize: 13,
							color: ui.muted
						}));
						insert(__nsh_hv51, () => fam.file);
						append(__nsh_hv49, __nsh_hv50);
						append(__nsh_hv49, __nsh_hv51);
						return __nsh_hv49;
					})(), (() => {
						const __nsh_hv52 = element("view");
						bindProp(__nsh_hv52, "style", () => ({
							width: 18,
							height: 18,
							borderRadius: 9,
							borderWidth: 2,
							borderColor: sel ? ui.accent : ui.muted,
							backgroundColor: sel ? ui.accent : "transparent",
							alignItems: "center",
							justifyContent: "center"
						}));
						insert(__nsh_hv52, () => sel ? (() => {
							const __nsh_hv53 = element("view");
							bindProp(__nsh_hv53, "style", () => ({
								width: 6,
								height: 6,
								borderRadius: 3,
								backgroundColor: ui.onAccent
							}));
							return __nsh_hv53;
						})() : null);
						return __nsh_hv52;
					})()];
				}
			});
		}));
		append(__nsh_hv45, __nsh_hv46);
		append(__nsh_hv45, __nsh_hv48);
		append(__nsh_hv0, __nsh_hv1);
		append(__nsh_hv0, __nsh_hv21);
		append(__nsh_hv0, __nsh_hv45);
		return __nsh_hv0;
	})();
}
function GeneralPane(props) {
	const { ui, onLaunch } = props;
	const quickApps = [
		{
			label: "Finder",
			path: "/bin/nsh",
			args: [
				"--app-id",
				"finder",
				"/apps/finder"
			]
		},
		{
			label: "Music",
			path: "/bin/nsh",
			args: [
				"--app-id",
				"music",
				"/apps/music"
			]
		},
		{
			label: "Video",
			path: "/bin/nsh",
			args: [
				"--app-id",
				"video",
				"/apps/video"
			]
		},
		{
			label: "Studio 3D",
			path: "/bin/nsh",
			args: [
				"--app-id",
				"studio3d",
				"/apps/studio3d"
			]
		},
		{
			label: "Prism",
			path: "/bin/nsh",
			args: [
				"--app-id",
				"prism",
				"/apps/prism"
			]
		},
		{
			label: "Task Manager",
			path: "/bin/taskmgr",
			args: []
		}
	];
	return (() => {
		const __nsh_hv54 = element("view");
		prop(__nsh_hv54, "style", {
			flexDirection: "column",
			gap: 18
		});
		const __nsh_hv55 = element("view");
		bindProp(__nsh_hv55, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			padding: 18,
			flexDirection: "row",
			alignItems: "center",
			gap: 16
		}));
		const __nsh_hv56 = element("view");
		bindProp(__nsh_hv56, "style", () => ({
			width: 52,
			height: 52,
			borderRadius: 14,
			backgroundColor: ui.accent,
			alignItems: "center",
			justifyContent: "center"
		}));
		const __nsh_hv57 = element("text");
		bindProp(__nsh_hv57, "style", () => ({
			fontSize: 22,
			fontWeight: "700",
			color: ui.onAccent
		}));
		const __nsh_hv58 = text("E");
		append(__nsh_hv57, __nsh_hv58);
		append(__nsh_hv56, __nsh_hv57);
		const __nsh_hv59 = element("view");
		prop(__nsh_hv59, "style", {
			flex: 1,
			gap: 3
		});
		const __nsh_hv60 = element("text");
		bindProp(__nsh_hv60, "style", () => ({
			fontSize: 19,
			fontWeight: "700",
			color: ui.text
		}));
		const __nsh_hv61 = text("EwokOS Desktop");
		append(__nsh_hv60, __nsh_hv61);
		const __nsh_hv62 = element("text");
		bindProp(__nsh_hv62, "style", () => ({
			fontSize: 14,
			color: ui.secondary
		}));
		const __nsh_hv63 = text("AArch64 Micro-Kernel · Pure Native /bin/nsh Runtime");
		append(__nsh_hv62, __nsh_hv63);
		append(__nsh_hv59, __nsh_hv60);
		append(__nsh_hv59, __nsh_hv62);
		append(__nsh_hv55, __nsh_hv56);
		append(__nsh_hv55, __nsh_hv59);
		const __nsh_hv64 = element("view");
		prop(__nsh_hv64, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv65 = element("text");
		bindProp(__nsh_hv65, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv66 = text("SYSTEM SERVICES");
		append(__nsh_hv65, __nsh_hv66);
		const __nsh_hv67 = element("view");
		bindProp(__nsh_hv67, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			overflow: "hidden"
		}));
		insert(__nsh_hv67, () => [
			[
				"Compositor",
				"/drivers/deskd",
				"Desk Protocol v1.2"
			],
			[
				"Audio Mixer",
				"/drivers/audiod · /dev/audio",
				"48 kHz Stereo · 16 Streams"
			],
			[
				"Config Root",
				"/etc/desk/",
				"theme.json · settings.json"
			]
		].map(([title, sub, val], idx) => (() => {
			const __nsh_hv68 = element("view");
			prop(__nsh_hv68, "key", title);
			bindProp(__nsh_hv68, "style", () => ({
				minHeight: 48,
				paddingHorizontal: 16,
				paddingVertical: 10,
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between",
				borderBottomWidth: idx < 2 ? 1 : 0,
				borderColor: ui.hairline
			}));
			const __nsh_hv69 = element("view");
			prop(__nsh_hv69, "style", { gap: 2 });
			const __nsh_hv70 = element("text");
			bindProp(__nsh_hv70, "style", () => ({
				fontSize: 15,
				fontWeight: "500",
				color: ui.text
			}));
			insert(__nsh_hv70, title);
			const __nsh_hv71 = element("text");
			bindProp(__nsh_hv71, "style", () => ({
				fontSize: 13,
				color: ui.secondary
			}));
			insert(__nsh_hv71, sub);
			append(__nsh_hv69, __nsh_hv70);
			append(__nsh_hv69, __nsh_hv71);
			const __nsh_hv72 = element("text");
			bindProp(__nsh_hv72, "style", () => ({
				fontSize: 14,
				color: ui.secondary
			}));
			insert(__nsh_hv72, val);
			append(__nsh_hv68, __nsh_hv69);
			append(__nsh_hv68, __nsh_hv72);
			return __nsh_hv68;
		})()));
		append(__nsh_hv64, __nsh_hv65);
		append(__nsh_hv64, __nsh_hv67);
		const __nsh_hv73 = element("view");
		prop(__nsh_hv73, "style", {
			flexDirection: "column",
			gap: 8
		});
		const __nsh_hv74 = element("text");
		bindProp(__nsh_hv74, "style", () => ({
			fontSize: 14,
			fontWeight: "600",
			color: ui.secondary,
			paddingLeft: 4
		}));
		const __nsh_hv75 = text("QUICK LAUNCH");
		append(__nsh_hv74, __nsh_hv75);
		const __nsh_hv76 = element("view");
		bindProp(__nsh_hv76, "style", () => ({
			backgroundColor: ui.card,
			borderRadius: 11,
			borderWidth: 1,
			borderColor: ui.hairline,
			padding: 12,
			flexDirection: "row",
			flexWrap: "wrap",
			gap: 8
		}));
		insert(__nsh_hv76, () => quickApps.map((app) => component(Button, {
			get key() {
				return app.label;
			},
			onPress: () => onLaunch(app.path, app.args),
			get hoverStyle() {
				return { backgroundColor: ui.controlHover };
			},
			get style() {
				return {
					height: 38,
					paddingHorizontal: 13,
					borderRadius: 7,
					backgroundColor: ui.control,
					alignItems: "center",
					justifyContent: "center"
				};
			},
			get children() {
				return (() => {
					const __nsh_hv77 = element("text");
					bindProp(__nsh_hv77, "style", () => ({
						fontSize: 14,
						fontWeight: "500",
						color: ui.text
					}));
					insert(__nsh_hv77, () => app.label);
					return __nsh_hv77;
				})();
			}
		})));
		append(__nsh_hv73, __nsh_hv74);
		append(__nsh_hv73, __nsh_hv76);
		append(__nsh_hv54, __nsh_hv55);
		append(__nsh_hv54, __nsh_hv64);
		append(__nsh_hv54, __nsh_hv73);
		return __nsh_hv54;
	})();
}

//#endregion
//#region App.tsx
const __nsh_ht0 = template(["view", { style: { width: 82 } }]);
const WIN_CORNER_R = WIN_METRICS["--win-radius"];
function easeOutCubic(t) {
	const inv = 1 - Math.max(0, Math.min(1, t));
	return 1 - inv * inv * inv;
}
function readPt(ev) {
	if (!ev) return null;
	if (ev.pagePosition) return ev.pagePosition;
	if (ev.touches?.[0]?.pagePosition) return ev.touches[0].pagePosition;
	if (ev.position) return ev.position;
	if (ev.touches?.[0]?.position) return ev.touches[0].position;
	return null;
}
function App() {
	const vp = createResponsive({
		defaultWidth: 820,
		defaultHeight: 520
	});
	const section = signal("appearance");
	const compactDetail = signal(null);
	const slideProgress = signal(0);
	setupAppState({
		capture: () => ({
			section: section(),
			compactDetail: compactDetail()
		}),
		restore: (st) => {
			if (typeof st.section === "string" && SECTIONS.some((s) => s.id === st.section)) section.set(st.section);
			if (typeof st.compactDetail === "string" && SECTIONS.some((s) => s.id === st.compactDetail)) {
				compactDetail.set(st.compactDetail);
				slideProgress.set(1);
			}
		}
	});
	const prefs = signal(DEFAULT_PREFS);
	const displayInfo = signal({});
	const gpuInfo = signal({});
	const fontsCfg = signal({});
	const switchingRes = signal(null);
	const shellMode = signal("loading");
	const switchingShell = signal(false);
	const statusMsg = signal("");
	const selfWinId = signal(0);
	let statusTimer = null;
	const flashStatus = (msg) => {
		statusMsg.set(msg);
		if (statusTimer) clearTimeout(statusTimer);
		statusTimer = setTimeout(() => statusMsg.set(""), 2200);
	};
	let slideTimer = null;
	const stopSlideAnim = () => {
		if (slideTimer !== null) {
			clearInterval(slideTimer);
			slideTimer = null;
		}
	};
	const animateSlideTo = (target, durationMs = 220, onDone) => {
		stopSlideAnim();
		const start = slideProgress();
		if (Math.abs(target - start) < .01) {
			slideProgress.set(target);
			onDone?.();
			return;
		}
		const t0 = Date.now();
		slideTimer = setInterval(() => {
			const p = Math.min(1, (Date.now() - t0) / durationMs);
			slideProgress.set(start + (target - start) * easeOutCubic(p));
			if (p >= 1) {
				slideProgress.set(target);
				stopSlideAnim();
				onDone?.();
			}
		}, 16);
	};
	const pushCompactSection = (id) => {
		section.set(id);
		compactDetail.set(id);
		animateSlideTo(1, 220);
	};
	const popCompactSection = () => {
		animateSlideTo(0, 200, () => {
			compactDetail.set(null);
		});
	};
	let edgeSwipe = null;
	const onDetailPointerDown = (ev) => {
		if (!isCompact() || compactDetail() === null) return;
		const pt = readPt(ev);
		if (pt && pt.x <= 36) {
			stopSlideAnim();
			edgeSwipe = {
				startX: pt.x,
				startY: pt.y,
				active: false
			};
		} else edgeSwipe = null;
	};
	const onDetailPointerMove = (ev) => {
		if (!edgeSwipe) return;
		const pt = readPt(ev);
		if (!pt) return;
		const dx = pt.x - edgeSwipe.startX;
		const dy = pt.y - edgeSwipe.startY;
		if (!edgeSwipe.active) {
			if (dx > 10 && Math.abs(dx) > Math.abs(dy) * 1.2) edgeSwipe.active = true;
			else if (Math.abs(dy) > 14) {
				edgeSwipe = null;
				return;
			}
		}
		if (edgeSwipe.active) {
			const w = Math.max(240, vp.width());
			const progress = Math.max(0, Math.min(1, 1 - dx / w));
			slideProgress.set(progress);
		}
	};
	const onDetailPointerUp = () => {
		if (!edgeSwipe) return;
		const wasActive = edgeSwipe.active;
		edgeSwipe = null;
		if (!wasActive) return;
		if (slideProgress() < .72) popCompactSection();
		else animateSlideTo(1, 160);
	};
	const readJson = async (path) => {
		try {
			const res = await host.call("ewok.fs.read", { path });
			if (res?.ok && res.text) return JSON.parse(res.text);
		} catch {}
		return null;
	};
	const writeJson = async (path, data) => {
		try {
			return (await host.call("ewok.fs.write", {
				path,
				text: `${JSON.stringify(data, null, 2)}\n`
			}))?.ok === true;
		} catch {
			return false;
		}
	};
	const ensureSelfWinId = async () => {
		const cur = selfWinId();
		if (cur > 0) return cur;
		try {
			const res = await host.call("ewok.window.selfId", {});
			if (res?.winId && res.winId > 0) {
				selfWinId.set(res.winId);
				return res.winId;
			}
		} catch {}
		return 0;
	};
	const syncBackdrop = async (p) => {
		if (p.theme === "prism-glass") {
			const gt = glassTintById(p.glassTint);
			await host.call("ewok.window.setBackdrop", {
				style: p.glassStyle ?? "acrylic",
				radius: p.glassRadius ?? 18,
				tint: gt.argb,
				cornerRadius: WIN_CORNER_R
			}).catch(() => {});
		} else await host.call("ewok.window.setBackdrop", {
			style: "none",
			radius: 0,
			tint: 0,
			cornerRadius: WIN_CORNER_R
		}).catch(() => {});
	};
	const applyPrefs = async (patch, label = "Applied") => {
		const prev = prefs();
		const next = {
			...prev,
			...patch
		};
		const backdropChanged = patch.theme !== void 0 || patch.glassStyle !== void 0 || patch.glassRadius !== void 0 || patch.glassTint !== void 0;
		const enteringGlass = prev.theme !== "prism-glass" && next.theme === "prism-glass";
		const leavingGlass = prev.theme === "prism-glass" && next.theme !== "prism-glass";
		const broadcastPromise = Object.keys(patch).length > 0 ? host.call("ewok.settings.broadcast", patch).catch(() => {}) : Promise.resolve();
		if (backdropChanged && enteringGlass) {
			await syncBackdrop(next);
			prefs.set(next);
		} else {
			prefs.set(next);
			if (backdropChanged && !leavingGlass) await syncBackdrop(next);
		}
		flashStatus(label);
		if (patch.theme !== void 0 || patch.accent !== void 0 || patch.arTint !== void 0) {
			const themePayload = {
				version: 1,
				theme: next.theme,
				accent: next.accent,
				arTint: next.arTint
			};
			if (next.theme === "ar-green") themePayload.arColor = next.arTint;
			await writeJson("/etc/desk/theme.json", themePayload);
			const scheme = next.theme === "apple-light" ? "light" : "dark";
			await host.call("ewok.theme.set", {
				theme: next.theme,
				accent: next.accent,
				arTint: next.arTint,
				colorScheme: scheme
			}).catch(() => {});
		}
		if (Object.keys(patch).length > 0) {
			await writeJson("/tmp/desk-settings.json", next);
			await writeJson("/etc/desk/settings.json", next);
		}
		await broadcastPromise;
		if (leavingGlass) await syncBackdrop(next);
	};
	const selectResolution = async (width, height) => {
		const id = `${width}x${height}`;
		switchingRes.set(id);
		flashStatus(`Switching to ${width} × ${height}…`);
		try {
			const res = await host.call("ewok.display.setMode", {
				width,
				height
			});
			if (res?.ok) {
				displayInfo.set({
					...displayInfo(),
					width: res.width ?? width,
					height: res.height ?? height,
					physicalWidth: res.physicalWidth ?? width,
					physicalHeight: res.physicalHeight ?? height,
					scale: res.scale ?? displayInfo().scale ?? 1
				});
				await writeJson("/etc/display.json", {
					width,
					height
				});
				flashStatus(`Display: ${width} × ${height}`);
			} else flashStatus(res?.error ? `Mode failed: ${res.error}` : "Mode switch failed");
		} catch {
			flashStatus("Mode switch unavailable");
		} finally {
			switchingRes.set(null);
		}
	};
	const selectFont = async (name) => {
		const next = {
			...fontsCfg().families ? fontsCfg() : { version: 1 },
			default: name
		};
		fontsCfg.set(next);
		await writeJson("/etc/desk/fonts.json", next);
		flashStatus(`Font: ${name} (new apps)`);
	};
	const switchShellMode = async (mode) => {
		if (switchingShell() || shellMode() === mode) return;
		const target = mode === "mobile" ? "/apps/desktop-mobile" : "/apps/desktop";
		switchingShell.set(true);
		flashStatus(mode === "mobile" ? "Switching to Mobile / Pad…" : "Switching to Desktop…");
		try {
			const res = await host.call("ewok.session.switchShell", {
				mode,
				shell: target
			});
			if (res?.ok) {
				shellMode.set(mode);
				flashStatus(mode === "mobile" ? "Mobile / Pad mode active" : "Desktop mode active");
			} else flashStatus(res?.error ? `Switch failed: ${res.error}` : "Switch failed");
		} catch {
			flashStatus("Shell switch unavailable");
		} finally {
			switchingShell.set(false);
		}
	};
	const launchApp = async (path, args) => {
		flashStatus(`Launching ${path.split("/").pop()}…`);
		await host.call("ewok.sys.launch", {
			path,
			args
		}).catch(() => {});
	};
	host.on("ewok.session.changed", (ev) => {
		const data = ev;
		if (data?.mode === "desktop" || data?.mode === "mobile") shellMode.set(data.mode);
	});
	host.on("ewok.settings.changed", (ev) => {
		const data = ev;
		if (!data || typeof data !== "object") return;
		prefs.set({
			...prefs(),
			...data
		});
	});
	setTimeout(() => {
		(async () => {
			await ensureSelfWinId();
			const [savedSettings, liveSettings, shellCfg, themeFile, disp, gpu, fonts, sess] = await Promise.all([
				readJson("/etc/desk/settings.json"),
				readJson("/tmp/desk-settings.json"),
				readJson("/etc/desk/shell.json"),
				readJson("/etc/desk/theme.json"),
				host.call("ewok.display.info", {}).catch(() => null),
				host.call("ewok.gpu.info", {}).catch(() => null),
				readJson("/etc/desk/fonts.json"),
				host.call("ewok.session.info", {}).catch(() => null)
			]);
			const loaded = {
				...DEFAULT_PREFS,
				...shellCfg?.desktop?.title ? { desktopTitle: shellCfg.desktop.title } : {},
				...typeof shellCfg?.desktop?.subtitle === "string" ? { desktopSubtitle: shellCfg.desktop.subtitle } : {},
				...themeFile?.theme ? { theme: themeFile.theme } : {},
				...savedSettings ?? {},
				...liveSettings ?? {}
			};
			prefs.set(loaded);
			await syncBackdrop(loaded);
			if (disp) displayInfo.set(disp);
			if (gpu) gpuInfo.set(gpu);
			if (fonts) fontsCfg.set(fonts);
			if (sess?.mode === "desktop" || sess?.mode === "mobile") shellMode.set(sess.mode);
		})();
	}, 30);
	const ui = () => paletteFor(prefs().theme, prefs().accent, prefs().glassTint);
	const isCompact = () => vp.width() < 680;
	const sidebarW = () => vp.width() < 920 ? 194 : 210;
	const summaryFor = (id) => {
		const p = prefs();
		if (id === "wifi") return p.wifiEnabled !== false ? p.wifiNetwork || "Connected" : "Off";
		if (id === "bluetooth") return p.bluetoothEnabled !== false ? "On" : "Off";
		if (id === "appearance") return THEMES.find((t) => t.id === p.theme)?.label ?? "Dark";
		if (id === "wallpaper") return wallpaperById(p.wallpaperPreset)?.label ?? "Photo";
		if (id === "dock") return shellMode() === "desktop" ? "Desktop" : "Mobile";
		if (id === "display") {
			const d = displayInfo();
			const w = d.physicalWidth ?? d.width;
			const h = d.physicalHeight ?? d.height;
			return w && h ? `${w}×${h}` : "";
		}
		if (id === "about") return "EwokOS 1.3";
		return "";
	};
	const renderDetailContent = (curSection) => {
		if (curSection === "wallpaper") return component(WallpaperPane, {
			ui,
			p: prefs,
			compact: isCompact,
			onApply: (patch, label) => void applyPrefs(patch, label),
			onReset: () => void applyPrefs(DEFAULT_PREFS, "Reset to defaults")
		});
		return () => {
			const p = prefs();
			const curUi = ui();
			const compact = isCompact();
			if (curSection === "wifi") return component(WifiPane, {
				ui: curUi,
				p,
				compact,
				onApply: (patch, label) => void applyPrefs(patch, label)
			});
			if (curSection === "bluetooth") return component(BluetoothPane, {
				ui: curUi,
				p,
				compact,
				onApply: (patch, label) => void applyPrefs(patch, label)
			});
			if (curSection === "appearance") return component(AppearancePane, {
				ui: curUi,
				p,
				compact,
				onApply: (patch, label) => void applyPrefs(patch, label),
				onReset: () => void applyPrefs(DEFAULT_PREFS, "Reset to defaults")
			});
			if (curSection === "dock") return component(DockPane, {
				ui: curUi,
				p,
				compact,
				get shellMode() {
					return shellMode();
				},
				get switchingShell() {
					return switchingShell();
				},
				onSwitchShell: (mode) => void switchShellMode(mode),
				onApply: (patch, label) => void applyPrefs(patch, label),
				onReset: () => void applyPrefs(DEFAULT_PREFS, "Reset to defaults")
			});
			if (curSection === "display") return component(DisplayPane, {
				ui: curUi,
				get display() {
					return displayInfo();
				},
				get gpu() {
					return gpuInfo();
				},
				get fonts() {
					return fontsCfg();
				},
				get switchingRes() {
					return switchingRes();
				},
				onSelectResolution: (w, h) => void selectResolution(w, h),
				onSelectFont: (name) => void selectFont(name)
			});
			if (curSection === "about") return component(AboutPane, {
				ui: curUi,
				get display() {
					return displayInfo();
				},
				get gpu() {
					return gpuInfo();
				},
				get shellMode() {
					return shellMode();
				},
				compact
			});
			return component(GeneralPane, {
				ui: curUi,
				onLaunch: (path, args) => void launchApp(path, args)
			});
		};
	};
	return (() => {
		const __nsh_hv0 = element("view");
		bindProp(__nsh_hv0, "onLayout", () => vp.onLayout);
		prop(__nsh_hv0, "style", {
			flex: 1,
			width: "100%",
			height: "100%",
			flexDirection: "column"
		});
		const __nsh_hv1 = element("view");
		bindProp(__nsh_hv1, "style", () => ({
			flex: 1,
			width: "100%",
			height: "100%",
			backgroundColor: ui().bg,
			flexDirection: "column",
			overflow: "hidden"
		}));
		insert(__nsh_hv1, [cond(() => isCompact(), () => (() => {
			const __nsh_hv2 = element("view");
			prop(__nsh_hv2, "style", {
				flex: 1,
				width: "100%",
				position: "relative",
				overflow: "hidden"
			});
			prop(__nsh_hv2, "onMouseMove", (ev) => onDetailPointerMove(ev));
			prop(__nsh_hv2, "onMouseUp", () => onDetailPointerUp());
			const __nsh_hv3 = element("view");
			bindProp(__nsh_hv3, "style", () => ({
				position: "absolute",
				top: 0,
				left: 0,
				right: 0,
				bottom: 0,
				backgroundColor: ui().bg,
				opacity: slideProgress() >= .999 ? 0 : 1,
				pointerEvents: compactDetail() !== null ? "none" : "auto",
				transform: [{ translateX: Math.round(-slideProgress() * vp.width() * .28) }]
			}));
			const __nsh_hv4 = element("scroll");
			prop(__nsh_hv4, "scrollbar", false);
			prop(__nsh_hv4, "style", { flex: 1 });
			prop(__nsh_hv4, "contentStyle", {
				padding: 16,
				gap: 20
			});
			const __nsh_hv5 = element("view");
			prop(__nsh_hv5, "style", {
				paddingTop: 6,
				paddingHorizontal: 4,
				gap: 2
			});
			const __nsh_hv6 = element("text");
			bindProp(__nsh_hv6, "style", () => ({
				fontSize: 30,
				fontWeight: "700",
				color: ui().text
			}));
			const __nsh_hv7 = text("Settings");
			append(__nsh_hv6, __nsh_hv7);
			append(__nsh_hv5, __nsh_hv6);
			const __nsh_hv16 = element("text");
			bindProp(__nsh_hv16, "style", () => ({
				fontSize: 12,
				color: ui().muted,
				textAlign: "center",
				paddingBottom: 12
			}));
			const __nsh_hv17 = text("EwokOS · Desk v1.3");
			append(__nsh_hv16, __nsh_hv17);
			append(__nsh_hv4, __nsh_hv5);
			append(__nsh_hv4, __nsh_hv16);
			insert(__nsh_hv4, () => SECTION_GROUPS.map((group) => (() => {
				const __nsh_hv8 = element("view");
				bindProp(__nsh_hv8, "key", () => group.id);
				bindProp(__nsh_hv8, "style", () => ({
					backgroundColor: ui().card,
					borderRadius: 13,
					borderWidth: 1,
					borderColor: ui().hairline,
					overflow: "hidden"
				}));
				insert(__nsh_hv8, () => group.items.map((item, idx) => component(Button, {
					get key() {
						return item.id;
					},
					onPress: () => pushCompactSection(item.id),
					get hoverStyle() {
						return { backgroundColor: ui().rowHover };
					},
					get style() {
						return {
							minHeight: 50,
							paddingHorizontal: 14,
							paddingVertical: 10,
							flexDirection: "row",
							alignItems: "center",
							justifyContent: "space-between",
							borderBottomWidth: idx < group.items.length - 1 ? 1 : 0,
							borderColor: ui().hairline,
							backgroundColor: "transparent",
							gap: 12
						};
					},
					get children() {
						return [(() => {
							const __nsh_hv9 = element("view");
							prop(__nsh_hv9, "style", {
								flexDirection: "row",
								alignItems: "center",
								gap: 12,
								flex: 1,
								minWidth: 0
							});
							const __nsh_hv10 = element("image");
							bindProp(__nsh_hv10, "src", () => ui().isPixel ? NAV_ICONS_GREEN[item.id] : NAV_ICONS[item.id]);
							prop(__nsh_hv10, "style", {
								width: 28,
								height: 28,
								flexShrink: 0
							});
							const __nsh_hv11 = element("text");
							prop(__nsh_hv11, "numberOfLines", 1);
							bindProp(__nsh_hv11, "style", () => ({
								fontSize: 16,
								fontWeight: "400",
								color: ui().text
							}));
							insert(__nsh_hv11, () => item.label);
							append(__nsh_hv9, __nsh_hv10);
							append(__nsh_hv9, __nsh_hv11);
							return __nsh_hv9;
						})(), (() => {
							const __nsh_hv12 = element("view");
							prop(__nsh_hv12, "style", {
								flexDirection: "row",
								alignItems: "center",
								gap: 6,
								flexShrink: 0
							});
							const __nsh_hv14 = element("text");
							bindProp(__nsh_hv14, "style", () => ({
								fontSize: 18,
								fontWeight: "500",
								color: ui().muted
							}));
							const __nsh_hv15 = text("›");
							append(__nsh_hv14, __nsh_hv15);
							append(__nsh_hv12, __nsh_hv14);
							insert(__nsh_hv12, () => {
								const val = summaryFor(item.id);
								return val ? (() => {
									const __nsh_hv13 = element("text");
									prop(__nsh_hv13, "numberOfLines", 1);
									bindProp(__nsh_hv13, "style", () => ({
										fontSize: 14,
										color: ui().secondary
									}));
									insert(__nsh_hv13, val);
									return __nsh_hv13;
								})() : null;
							}, __nsh_hv14);
							return __nsh_hv12;
						})()];
					}
				})));
				return __nsh_hv8;
			})()), __nsh_hv16);
			append(__nsh_hv3, __nsh_hv4);
			append(__nsh_hv2, __nsh_hv3);
			insert(__nsh_hv2, cond(() => compactDetail() !== null, () => (() => {
				const __nsh_hv18 = element("view");
				bindProp(__nsh_hv18, "style", () => ({
					position: "absolute",
					top: 0,
					left: 0,
					right: 0,
					bottom: 0,
					backgroundColor: ui().bg,
					flexDirection: "column",
					boxShadow: "-8 0 24 rgba(0, 0, 0, 0.35)",
					transform: [{ translateX: Math.round((1 - slideProgress()) * vp.width()) }]
				}));
				prop(__nsh_hv18, "onPressDown", (ev) => onDetailPointerDown(ev));
				prop(__nsh_hv18, "onPressUp", () => onDetailPointerUp());
				const __nsh_hv19 = element("view");
				bindProp(__nsh_hv19, "style", () => ({
					height: 50,
					paddingHorizontal: 10,
					backgroundColor: ui().sidebar,
					borderBottomWidth: 1,
					borderColor: ui().hairline,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between"
				}));
				const __nsh_hv24 = element("text");
				prop(__nsh_hv24, "numberOfLines", 1);
				bindProp(__nsh_hv24, "style", () => ({
					flex: 1,
					minWidth: 0,
					textAlign: "center",
					fontSize: 16,
					fontWeight: "600",
					color: ui().text
				}));
				insert(__nsh_hv24, () => SECTIONS.find((s) => s.id === (compactDetail() ?? section()))?.label ?? "Settings");
				const __nsh_hv25 = clone(__nsh_ht0);
				append(__nsh_hv19, __nsh_hv24);
				append(__nsh_hv19, __nsh_hv25);
				insert(__nsh_hv19, component(Button, {
					onPress: popCompactSection,
					get hoverStyle() {
						return { backgroundColor: ui().rowHover };
					},
					style: {
						height: 36,
						paddingHorizontal: 8,
						borderRadius: 8,
						backgroundColor: "transparent",
						flexDirection: "row",
						alignItems: "center",
						gap: 4
					},
					get children() {
						return [(() => {
							const __nsh_hv20 = element("text");
							bindProp(__nsh_hv20, "style", () => ({
								fontSize: 22,
								fontWeight: "500",
								color: ui().accent
							}));
							const __nsh_hv21 = text("‹");
							append(__nsh_hv20, __nsh_hv21);
							return __nsh_hv20;
						})(), (() => {
							const __nsh_hv22 = element("text");
							bindProp(__nsh_hv22, "style", () => ({
								fontSize: 16,
								fontWeight: "500",
								color: ui().accent
							}));
							const __nsh_hv23 = text("Settings");
							append(__nsh_hv22, __nsh_hv23);
							return __nsh_hv22;
						})()];
					}
				}), __nsh_hv24);
				const __nsh_hv26 = element("scroll");
				prop(__nsh_hv26, "scrollbar", false);
				prop(__nsh_hv26, "style", { flex: 1 });
				prop(__nsh_hv26, "contentStyle", { padding: 14 });
				insert(__nsh_hv26, () => renderDetailContent(compactDetail() ?? section()));
				const __nsh_hv27 = element("view");
				bindProp(__nsh_hv27, "style", () => ({
					height: 34,
					paddingHorizontal: 14,
					borderTopWidth: 1,
					borderColor: ui().hairline,
					flexDirection: "row",
					alignItems: "center",
					justifyContent: "space-between"
				}));
				const __nsh_hv28 = element("text");
				prop(__nsh_hv28, "numberOfLines", 1);
				bindProp(__nsh_hv28, "style", () => ({
					fontSize: 12,
					color: ui().muted
				}));
				insert(__nsh_hv28, () => {
					const curUi = ui();
					const p = prefs();
					const activeTitle = SECTIONS.find((s) => s.id === (compactDetail() ?? section()))?.label ?? "Settings";
					return curUi.isPixel ? `${activeTitle} · AR HUD (${(p.arTint ?? "#00FF00").toUpperCase()})` : `${activeTitle} · Saved to /etc/desk/`;
				});
				append(__nsh_hv27, __nsh_hv28);
				insert(__nsh_hv27, () => {
					const msg = statusMsg();
					return msg ? (() => {
						const __nsh_hv29 = element("text");
						bindProp(__nsh_hv29, "style", () => ({
							fontSize: 12,
							fontWeight: "600",
							color: ui().accent
						}));
						insert(__nsh_hv29, msg);
						return __nsh_hv29;
					})() : null;
				});
				append(__nsh_hv18, __nsh_hv19);
				append(__nsh_hv18, __nsh_hv26);
				append(__nsh_hv18, __nsh_hv27);
				return __nsh_hv18;
			})()));
			return __nsh_hv2;
		})()), cond(() => !isCompact(), () => (() => {
			const __nsh_hv30 = element("view");
			prop(__nsh_hv30, "style", {
				flex: 1,
				flexDirection: "row",
				overflow: "hidden"
			});
			const __nsh_hv31 = element("view");
			bindProp(__nsh_hv31, "style", () => ({
				width: sidebarW(),
				height: "100%",
				backgroundColor: ui().sidebar,
				borderRightWidth: 1,
				borderColor: ui().hairline,
				paddingVertical: 14,
				paddingHorizontal: 10,
				flexDirection: "column",
				justifyContent: "space-between"
			}));
			const __nsh_hv32 = element("scroll");
			prop(__nsh_hv32, "scrollbar", false);
			prop(__nsh_hv32, "style", { flex: 1 });
			const __nsh_hv33 = element("view");
			prop(__nsh_hv33, "style", {
				flexDirection: "column",
				gap: 14
			});
			const __nsh_hv34 = element("text");
			bindProp(__nsh_hv34, "style", () => ({
				fontSize: 13,
				fontWeight: "600",
				color: ui().muted,
				paddingHorizontal: 12
			}));
			const __nsh_hv35 = text("SYSTEM SETTINGS");
			append(__nsh_hv34, __nsh_hv35);
			append(__nsh_hv33, __nsh_hv34);
			insert(__nsh_hv33, () => SECTION_GROUPS.map((group) => (() => {
				const __nsh_hv36 = element("view");
				bindProp(__nsh_hv36, "key", () => group.id);
				prop(__nsh_hv36, "style", {
					flexDirection: "column",
					gap: 3
				});
				insert(__nsh_hv36, () => group.items.map((s) => component(Button, {
					get key() {
						return s.id;
					},
					onPress: () => section.set(s.id),
					get hoverStyle() {
						return { backgroundColor: section() === s.id ? ui().accent : ui().rowHover };
					},
					get style() {
						return {
							height: 40,
							paddingHorizontal: 10,
							borderRadius: 9,
							backgroundColor: section() === s.id ? ui().accent : "transparent",
							flexDirection: "row",
							alignItems: "center",
							gap: 11
						};
					},
					get children() {
						return [(() => {
							const __nsh_hv37 = element("image");
							bindProp(__nsh_hv37, "src", () => ui().isPixel ? NAV_ICONS_GREEN[s.id] : NAV_ICONS[s.id]);
							prop(__nsh_hv37, "style", {
								width: 24,
								height: 24
							});
							return __nsh_hv37;
						})(), (() => {
							const __nsh_hv38 = element("text");
							prop(__nsh_hv38, "numberOfLines", 1);
							bindProp(__nsh_hv38, "style", () => ({
								fontSize: 14,
								fontWeight: section() === s.id ? "600" : "400",
								color: section() === s.id ? ui().onAccent : ui().text
							}));
							insert(__nsh_hv38, () => s.label);
							return __nsh_hv38;
						})()];
					}
				})));
				return __nsh_hv36;
			})()));
			append(__nsh_hv32, __nsh_hv33);
			const __nsh_hv39 = element("text");
			bindProp(__nsh_hv39, "style", () => ({
				fontSize: 12,
				color: ui().muted,
				paddingHorizontal: 12,
				paddingTop: 8
			}));
			const __nsh_hv40 = text("EwokOS · Desk v1.3");
			append(__nsh_hv39, __nsh_hv40);
			append(__nsh_hv31, __nsh_hv32);
			append(__nsh_hv31, __nsh_hv39);
			const __nsh_hv41 = element("view");
			prop(__nsh_hv41, "style", {
				flex: 1,
				minWidth: 0,
				height: "100%",
				flexDirection: "column"
			});
			const __nsh_hv42 = element("scroll");
			prop(__nsh_hv42, "scrollbar", false);
			prop(__nsh_hv42, "style", { flex: 1 });
			prop(__nsh_hv42, "contentStyle", { padding: 20 });
			insert(__nsh_hv42, () => renderDetailContent(section()));
			const __nsh_hv43 = element("view");
			bindProp(__nsh_hv43, "style", () => ({
				height: 36,
				paddingHorizontal: 18,
				borderTopWidth: 1,
				borderColor: ui().hairline,
				backgroundColor: ui().isGlass ? "#0B101C55" : "transparent",
				flexDirection: "row",
				alignItems: "center",
				justifyContent: "space-between"
			}));
			const __nsh_hv44 = element("text");
			bindProp(__nsh_hv44, "style", () => ({
				fontSize: 12,
				color: ui().muted
			}));
			insert(__nsh_hv44, () => {
				const curUi = ui();
				const p = prefs();
				const activeTitle = SECTIONS.find((s) => s.id === section())?.label ?? "Settings";
				return curUi.isGlass ? `${activeTitle} · PRISM GLASS (${p.glassStyle ?? "acrylic"}, ${p.glassRadius ?? 18}px blur)` : curUi.isPixel ? `${activeTitle} · AR HUD (${(p.arTint ?? "#00FF00").toUpperCase()})` : `${activeTitle} · Saved to /etc/desk/`;
			});
			append(__nsh_hv43, __nsh_hv44);
			insert(__nsh_hv43, () => {
				const msg = statusMsg();
				return msg ? (() => {
					const __nsh_hv45 = element("text");
					bindProp(__nsh_hv45, "style", () => ({
						fontSize: 12,
						fontWeight: "600",
						color: ui().accent
					}));
					insert(__nsh_hv45, msg);
					return __nsh_hv45;
				})() : null;
			});
			append(__nsh_hv41, __nsh_hv42);
			append(__nsh_hv41, __nsh_hv43);
			append(__nsh_hv30, __nsh_hv31);
			append(__nsh_hv30, __nsh_hv41);
			return __nsh_hv30;
		})())]);
		append(__nsh_hv0, __nsh_hv1);
		return __nsh_hv0;
	})();
}
mount(() => component(Window, {
	id: "main",
	title: "System Settings",
	defaultSize: {
		width: 820,
		height: 520
	},
	minSize: {
		width: 320,
		height: 420
	},
	get children() {
		return component(App, {});
	}
}));

//#endregion