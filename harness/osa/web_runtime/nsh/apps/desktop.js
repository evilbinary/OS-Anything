import * as rt from "nsh:rt";
import { append, bindProp, clone, component, cond, each, element, insert, prop, setup, template, text } from "nsh:rt";
import { cleanup, effect, host, mount, signal } from "nsh";
import { Window } from "nsh/desktop";

//#region \0nsh-app
(0, rt.target)?.("0.10.0");
setup(null, null, null, null, "{\"id\":\"com.ewokos.desktop\",\"name\":\"EwokOS Desktop\",\"version\":null,\"build\":null,\"development\":false}");

//#endregion
//#region shared/icons.ts
const uri = (svg) => `data:image/svg+xml,${encodeURIComponent(svg)}`;
const SQ = "M8 36C8 15.2 15.2 8 36 8H92C112.8 8 120 15.2 120 36V92C120 112.8 112.8 120 92 120H36C15.2 120 8 112.8 8 92Z";
const SQ_IN = "M8.75 36.2C8.75 15.9 15.9 8.75 36.2 8.75H91.8C112.1 8.75 119.25 15.9 119.25 36.2V91.8C119.25 112.1 112.1 119.25 91.8 119.25H36.2C15.9 119.25 8.75 112.1 8.75 91.8Z";
function tile(opts) {
	const fill = opts.bgFill ?? "url(#bg)";
	const glossTop = opts.glossTop ?? .22;
	const rimTop = opts.rimTop ?? (opts.darkTile ? .34 : .52);
	const rimBot = opts.darkTile ? .1 : .16;
	const outerStroke = opts.darkTile ? .32 : .18;
	return uri(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128"><defs><clipPath id="sq"><path d="${SQ}"/></clipPath><filter id="ts" x="-12%" y="-10%" width="124%" height="128%"><feDropShadow dx="0" dy="3.2" stdDeviation="3.2" flood-color="#000000" flood-opacity="0.34"/></filter><filter id="fg" x="-22%" y="-20%" width="144%" height="152%"><feDropShadow dx="0" dy="3.4" stdDeviation="3.0" flood-color="#000000" flood-opacity="0.28"/></filter><filter id="fgSoft" x="-22%" y="-20%" width="144%" height="152%"><feDropShadow dx="0" dy="2.2" stdDeviation="2.2" flood-color="#000000" flood-opacity="0.20"/></filter><linearGradient id="gloss" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff" stop-opacity="${glossTop}"/><stop offset="0.38" stop-color="#ffffff" stop-opacity="0.03"/><stop offset="0.72" stop-color="#000000" stop-opacity="0"/><stop offset="1" stop-color="#000000" stop-opacity="0.16"/></linearGradient><linearGradient id="rim" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff" stop-opacity="${rimTop}"/><stop offset="0.32" stop-color="#ffffff" stop-opacity="0.08"/><stop offset="0.78" stop-color="#ffffff" stop-opacity="0.04"/><stop offset="1" stop-color="#ffffff" stop-opacity="${rimBot}"/></linearGradient>${opts.defs}</defs><path d="${SQ}" fill="${fill}" filter="url(#ts)"/><g clip-path="url(#sq)"><path d="${SQ}" fill="url(#gloss)"/>${opts.body}</g><path d="${SQ_IN}" fill="none" stroke="url(#rim)" stroke-width="1.35"/><path d="${SQ}" fill="none" stroke="#000000" stroke-opacity="${outerStroke}" stroke-width="0.9"/></svg>`);
}
const vgrad = (id, top, mid, bot) => `<linearGradient id="${id}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${top}"/><stop offset="0.52" stop-color="${mid}"/><stop offset="1" stop-color="${bot}"/></linearGradient>`;
function glyph(body, viewBox = "0 0 24 24") {
	return uri(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="${viewBox}" fill="none">${body}</svg>`);
}
const APP_ICONS = {
	finder: tile({
		glossTop: .36,
		rimTop: .85,
		defs: vgrad("bg", "#FFFFFF", "#F1F5FB", "#DAE3F0") + "<radialGradient id=\"fAmb\" cx=\"0.5\" cy=\"0.62\" r=\"0.48\"><stop offset=\"0\" stop-color=\"#0A66E8\" stop-opacity=\"0.18\"/><stop offset=\"1\" stop-color=\"#0A66E8\" stop-opacity=\"0\"/></radialGradient><filter id=\"fDrop\" x=\"-22%\" y=\"-20%\" width=\"144%\" height=\"156%\"><feDropShadow dx=\"0\" dy=\"4.2\" stdDeviation=\"3.6\" flood-color=\"#083B99\" flood-opacity=\"0.30\"/></filter>" + vgrad("fTab", "#38BDF8", "#0E8CE8", "#075BB8") + vgrad("fSheet", "#FFFFFF", "#F4F9FF", "#DCEBFF") + "<linearGradient id=\"fFace\" x1=\"0.15\" y1=\"0\" x2=\"0.85\" y2=\"1\"><stop offset=\"0\" stop-color=\"#60D2FF\"/><stop offset=\"0.46\" stop-color=\"#1E88FF\"/><stop offset=\"1\" stop-color=\"#0952CC\"/></linearGradient><linearGradient id=\"fSheen\" x1=\"0\" y1=\"0\" x2=\"0.7\" y2=\"1\"><stop offset=\"0\" stop-color=\"#FFFFFF\" stop-opacity=\"0.36\"/><stop offset=\"0.55\" stop-color=\"#FFFFFF\" stop-opacity=\"0.06\"/><stop offset=\"1\" stop-color=\"#FFFFFF\" stop-opacity=\"0\"/></linearGradient>",
		body: "<rect x=\"8\" y=\"8\" width=\"112\" height=\"112\" fill=\"url(#fAmb)\"/><g filter=\"url(#fDrop)\"><path d=\"M23 41.5C23 35.7 27.7 31 33.5 31H51.2C54.6 31 57.4 32.5 59.6 35.1L63.3 39.5C64.7 41.1 66.5 41.8 68.8 41.8H94.5C100.3 41.8 105 46.5 105 52.3V85.5C105 92.4 99.4 98 92.5 98H35.5C28.6 98 23 92.4 23 85.5Z\" fill=\"url(#fTab)\"/><rect x=\"30\" y=\"45\" width=\"68\" height=\"18\" rx=\"5.5\" fill=\"url(#fSheet)\"/><path d=\"M23 58C23 52.5 27.5 48 33 48H95C100.5 48 105 52.5 105 58V85.5C105 92.4 99.4 98 92.5 98H35.5C28.6 98 23 92.4 23 85.5Z\" fill=\"url(#fFace)\"/><path d=\"M33 48H95C100.5 48 105 52.5 105 58V63C82 59 53 66 23 76V58C23 52.5 27.5 48 33 48Z\" fill=\"url(#fSheen)\"/><path d=\"M33 48.9H95C99.8 48.9 103.8 52.4 104.2 57\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.78\" stroke-width=\"1.5\"/><path d=\"M32 86.5H96\" stroke=\"#063996\" stroke-opacity=\"0.22\" stroke-width=\"1.5\" stroke-linecap=\"round\"/><path d=\"M32 88H96\" stroke=\"#BAE6FD\" stroke-opacity=\"0.34\" stroke-width=\"1.1\" stroke-linecap=\"round\"/></g>"
	}),
	music: tile({
		defs: vgrad("bg", "#FF6882", "#EC2356", "#B80D44") + "<radialGradient id=\"mGlow\" cx=\"0.28\" cy=\"0.18\" r=\"0.78\"><stop offset=\"0\" stop-color=\"#FFA6B8\" stop-opacity=\"0.54\"/><stop offset=\"1\" stop-color=\"#B80D44\" stop-opacity=\"0\"/></radialGradient>" + vgrad("bar", "#FFFFFF", "#FFF4F7", "#FFD4E0") + vgrad("barCenter", "#FFFFFF", "#FFFFFF", "#FFE0EA"),
		body: "<rect x=\"8\" y=\"8\" width=\"112\" height=\"112\" fill=\"url(#mGlow)\"/><circle cx=\"64\" cy=\"64\" r=\"41\" fill=\"#FFFFFF\" fill-opacity=\"0.06\" stroke=\"#FFFFFF\" stroke-opacity=\"0.20\" stroke-width=\"1.4\"/><circle cx=\"64\" cy=\"64\" r=\"31\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.14\" stroke-width=\"1.1\"/><g filter=\"url(#fg)\"><rect x=\"30\" y=\"53\" width=\"9.5\" height=\"22\" rx=\"4.75\" fill=\"url(#bar)\"/><rect x=\"44.6\" y=\"39\" width=\"9.5\" height=\"50\" rx=\"4.75\" fill=\"url(#bar)\"/><rect x=\"59.25\" y=\"29\" width=\"9.5\" height=\"70\" rx=\"4.75\" fill=\"url(#barCenter)\"/><rect x=\"73.9\" y=\"43\" width=\"9.5\" height=\"42\" rx=\"4.75\" fill=\"url(#bar)\"/><rect x=\"88.5\" y=\"51\" width=\"9.5\" height=\"26\" rx=\"4.75\" fill=\"url(#bar)\"/><g fill=\"#FFFFFF\" fill-opacity=\"0.78\"><circle cx=\"34.75\" cy=\"57.4\" r=\"1.7\"/><circle cx=\"49.35\" cy=\"43.4\" r=\"1.7\"/><circle cx=\"64\" cy=\"33.4\" r=\"1.8\"/><circle cx=\"78.65\" cy=\"47.4\" r=\"1.7\"/><circle cx=\"93.25\" cy=\"55.4\" r=\"1.7\"/></g></g>"
	}),
	video: tile({
		darkTile: true,
		glossTop: .18,
		defs: vgrad("bg", "#2D364A", "#181E2E", "#0B0F1A") + "<radialGradient id=\"vGlow\" cx=\"0.5\" cy=\"0.48\" r=\"0.58\"><stop offset=\"0\" stop-color=\"#38BDF8\" stop-opacity=\"0.34\"/><stop offset=\"0.55\" stop-color=\"#2563EB\" stop-opacity=\"0.16\"/><stop offset=\"1\" stop-color=\"#0B0F1A\" stop-opacity=\"0\"/></radialGradient>" + vgrad("ringOut", "#E2E8F0", "#94A3B8", "#475569") + vgrad("disc", "#38BDF8", "#1D6FF2", "#1039A8") + vgrad("play", "#FFFFFF", "#F0F9FF", "#D6E8FF"),
		body: "<rect x=\"8\" y=\"8\" width=\"112\" height=\"112\" fill=\"url(#vGlow)\"/><g filter=\"url(#fg)\"><circle cx=\"64\" cy=\"64\" r=\"39.5\" fill=\"url(#ringOut)\"/><circle cx=\"64\" cy=\"64\" r=\"34.5\" fill=\"url(#disc)\"/><path d=\"M35.5 53C41.5 38.5 57.5 31 73 34.5C82.5 36.7 89.8 43 93.2 51.5C78 46.5 53 47.5 35.5 53Z\" fill=\"#FFFFFF\" fill-opacity=\"0.22\"/><circle cx=\"64\" cy=\"64\" r=\"34.5\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.48\" stroke-width=\"1.3\"/></g><g filter=\"url(#fgSoft)\"><path d=\"M55.5 50.8C55.5 47.5 59.1 45.5 61.9 47.2L81.4 59.2C84.1 60.9 84.1 64.9 81.4 66.6L61.9 78.6C59.1 80.3 55.5 78.3 55.5 75Z\" fill=\"url(#play)\"/></g>"
	}),
	studio3d: tile({
		defs: vgrad("bg", "#7C6DF8", "#4F46E5", "#2B2288") + "<radialGradient id=\"glow\" cx=\"0.35\" cy=\"0.2\" r=\"0.78\"><stop offset=\"0\" stop-color=\"#C4B5FD\" stop-opacity=\"0.52\"/><stop offset=\"1\" stop-color=\"#2B2288\" stop-opacity=\"0\"/></radialGradient><clipPath id=\"cubeClip\"><path d=\"M60.4 25.3C62.6 24 65.4 24 67.6 25.3L94.6 40.9C96.8 42.2 98.2 44.5 98.2 47.1V78.3C98.2 80.9 96.8 83.2 94.6 84.5L67.6 100.1C65.4 101.4 62.6 101.4 60.4 100.1L33.4 84.5C31.2 83.2 29.8 80.9 29.8 78.3V47.1C29.8 44.5 31.2 42.2 33.4 40.9Z\"/></clipPath><linearGradient id=\"topF\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"><stop offset=\"0\" stop-color=\"#FFFFFF\"/><stop offset=\"1\" stop-color=\"#DBEAFE\"/></linearGradient><linearGradient id=\"leftF\" x1=\"0\" y1=\"0\" x2=\"0.8\" y2=\"1\"><stop offset=\"0\" stop-color=\"#C7D2FE\"/><stop offset=\"1\" stop-color=\"#818CF8\"/></linearGradient><linearGradient id=\"rightF\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"><stop offset=\"0\" stop-color=\"#67E8F9\"/><stop offset=\"1\" stop-color=\"#0284C7\"/></linearGradient>",
		body: "<rect x=\"8\" y=\"8\" width=\"112\" height=\"112\" fill=\"url(#glow)\"/><ellipse cx=\"64\" cy=\"105\" rx=\"27\" ry=\"6\" fill=\"#130D4A\" fill-opacity=\"0.38\"/><g filter=\"url(#fg)\"><g clip-path=\"url(#cubeClip)\"><polygon points=\"64,22 100,43.5 64,64 28,43.5\" fill=\"url(#topF)\"/><polygon points=\"28,43.5 64,64 64,104 28,83\" fill=\"url(#leftF)\"/><polygon points=\"100,43.5 64,64 64,104 100,83\" fill=\"url(#rightF)\"/><path d=\"M64 64V103\" stroke=\"#FFFFFF\" stroke-opacity=\"0.58\" stroke-width=\"1.5\"/><path d=\"M29 44L64 64L99 44\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.88\" stroke-width=\"1.6\" stroke-linejoin=\"round\"/></g></g>"
	}),
	prism: tile({
		darkTile: true,
		glossTop: .17,
		defs: vgrad("bg", "#253047", "#121A2C", "#080D18") + "<radialGradient id=\"neb\" cx=\"0.52\" cy=\"0.56\" r=\"0.62\"><stop offset=\"0\" stop-color=\"#38BDF8\" stop-opacity=\"0.34\"/><stop offset=\"0.55\" stop-color=\"#7C3AED\" stop-opacity=\"0.18\"/><stop offset=\"1\" stop-color=\"#080D18\" stop-opacity=\"0\"/></radialGradient><radialGradient id=\"caustic\" cx=\"0.52\" cy=\"0.60\" r=\"0.28\"><stop offset=\"0\" stop-color=\"#FFFFFF\" stop-opacity=\"0.45\"/><stop offset=\"1\" stop-color=\"#FFFFFF\" stop-opacity=\"0\"/></radialGradient><linearGradient id=\"beamIn\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\"><stop offset=\"0\" stop-color=\"#FFFBEB\" stop-opacity=\"0.12\"/><stop offset=\"1\" stop-color=\"#FFFFFF\" stop-opacity=\"0.98\"/></linearGradient><linearGradient id=\"spec1\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\"><stop offset=\"0\" stop-color=\"#FDE047\" stop-opacity=\"0.98\"/><stop offset=\"1\" stop-color=\"#F97316\" stop-opacity=\"0.18\"/></linearGradient><linearGradient id=\"spec2\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\"><stop offset=\"0\" stop-color=\"#34D399\" stop-opacity=\"0.95\"/><stop offset=\"1\" stop-color=\"#06B6D4\" stop-opacity=\"0.18\"/></linearGradient><linearGradient id=\"spec3\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\"><stop offset=\"0\" stop-color=\"#38BDF8\" stop-opacity=\"0.98\"/><stop offset=\"1\" stop-color=\"#6366F1\" stop-opacity=\"0.18\"/></linearGradient><linearGradient id=\"spec4\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\"><stop offset=\"0\" stop-color=\"#C084FC\" stop-opacity=\"0.98\"/><stop offset=\"1\" stop-color=\"#EC4899\" stop-opacity=\"0.18\"/></linearGradient><linearGradient id=\"glL\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"><stop offset=\"0\" stop-color=\"#FFFFFF\" stop-opacity=\"0.94\"/><stop offset=\"0.55\" stop-color=\"#E0F2FE\" stop-opacity=\"0.48\"/><stop offset=\"1\" stop-color=\"#93C5FD\" stop-opacity=\"0.24\"/></linearGradient><linearGradient id=\"glR\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"><stop offset=\"0\" stop-color=\"#7DD3FC\" stop-opacity=\"0.68\"/><stop offset=\"1\" stop-color=\"#6366F1\" stop-opacity=\"0.28\"/></linearGradient>",
		body: "<rect x=\"8\" y=\"8\" width=\"112\" height=\"112\" fill=\"url(#neb)\"/><polygon points=\"10,74 47,60 49,64.5 10,81\" fill=\"url(#beamIn)\"/><polygon points=\"75,58 118,45 118,52 77,62.5\" fill=\"url(#spec1)\"/><polygon points=\"77,62.5 118,54 118,61 79,67\" fill=\"url(#spec2)\"/><polygon points=\"79,67 118,64 118,71 81,71.5\" fill=\"url(#spec3)\"/><polygon points=\"81,71.5 118,74 118,82 83,76\" fill=\"url(#spec4)\"/><g filter=\"url(#fg)\"><path d=\"M60.8 27.6C62.2 25.1 65.8 25.1 67.2 27.6L99.5 87.2C100.9 89.7 99.1 92.8 96.2 92.8H31.8C28.9 92.8 27.1 89.7 28.5 87.2Z\" fill=\"url(#glL)\"/><path d=\"M64 25.8C65.4 25.8 66.5 26.5 67.2 27.6L99.5 87.2C100.9 89.7 99.1 92.8 96.2 92.8H64Z\" fill=\"url(#glR)\"/><circle cx=\"63\" cy=\"64\" r=\"18\" fill=\"url(#caustic)\"/><path d=\"M60.8 27.6C62.2 25.1 65.8 25.1 67.2 27.6L99.5 87.2C100.9 89.7 99.1 92.8 96.2 92.8H31.8C28.9 92.8 27.1 89.7 28.5 87.2Z\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.62\" stroke-width=\"1.5\" stroke-linejoin=\"round\"/><path d=\"M64 27.5V91.8\" stroke=\"#FFFFFF\" stroke-opacity=\"0.52\" stroke-width=\"1.2\"/></g>"
	}),
	weather: tile({
		defs: vgrad("bg", "#5AC8FA", "#2484F5", "#1252CC") + "<radialGradient id=\"sunHalo\" cx=\"0.64\" cy=\"0.34\" r=\"0.42\"><stop offset=\"0\" stop-color=\"#FFF282\" stop-opacity=\"0.58\"/><stop offset=\"0.55\" stop-color=\"#FFCC33\" stop-opacity=\"0.16\"/><stop offset=\"1\" stop-color=\"#2484F5\" stop-opacity=\"0\"/></radialGradient><radialGradient id=\"sun\" cx=\"0.38\" cy=\"0.32\" r=\"0.68\"><stop offset=\"0\" stop-color=\"#FFF59D\"/><stop offset=\"0.55\" stop-color=\"#FFD426\"/><stop offset=\"1\" stop-color=\"#FF9500\"/></radialGradient>" + vgrad("cloud", "#FFFFFF", "#F2F7FE", "#D4E4F7"),
		body: "<rect x=\"8\" y=\"8\" width=\"112\" height=\"112\" fill=\"url(#sunHalo)\"/><g filter=\"url(#fgSoft)\"><circle cx=\"77\" cy=\"46\" r=\"21.5\" fill=\"url(#sun)\"/></g><g filter=\"url(#fg)\"><path d=\"M38.5 91H84.5C94.7 91 103 82.9 103 72.8C103 63.3 95.7 55.6 86.4 54.7C83.1 43.3 72.6 35 60.2 35C45.3 35 33.2 47 33.2 61.9C33.2 62.3 33.2 62.8 33.3 63.2C26.7 65.3 22 71.4 22 78.7C22 85.5 29.3 91 38.5 91Z\" fill=\"url(#cloud)\"/><path d=\"M38.5 90.2H84.5C94.1 90.2 101.9 82.8 102.2 73.4\" fill=\"none\" stroke=\"#93C5FD\" stroke-opacity=\"0.38\" stroke-width=\"1.6\"/></g>"
	}),
	settings: tile({
		glossTop: .34,
		rimTop: .78,
		defs: vgrad("bg", "#EEF1F5", "#CFD6E0", "#A6B0BE") + "<radialGradient id=\"well\" cx=\"0.5\" cy=\"0.46\" r=\"0.52\"><stop offset=\"0\" stop-color=\"#273244\"/><stop offset=\"0.72\" stop-color=\"#3E4C61\"/><stop offset=\"1\" stop-color=\"#5B697D\"/></radialGradient><linearGradient id=\"metal\" gradientUnits=\"userSpaceOnUse\" x1=\"64\" y1=\"22\" x2=\"64\" y2=\"106\"><stop offset=\"0\" stop-color=\"#FFFFFF\"/><stop offset=\"0.45\" stop-color=\"#D8E0EA\"/><stop offset=\"1\" stop-color=\"#7B8799\"/></linearGradient>" + vgrad("hub", "#5B697D", "#2E3A4E", "#1A2332") + vgrad("ring", "#FFFFFF", "#E2E8F0", "#94A3B8"),
		body: "<circle cx=\"64\" cy=\"64\" r=\"44\" fill=\"url(#well)\"/><circle cx=\"64\" cy=\"64\" r=\"44\" fill=\"none\" stroke=\"#0F172A\" stroke-opacity=\"0.30\" stroke-width=\"1.6\"/><circle cx=\"64\" cy=\"65.2\" r=\"43.5\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.48\" stroke-width=\"1.1\"/><g filter=\"url(#fg)\"><g fill=\"url(#metal)\"><rect x=\"58\" y=\"23\" width=\"12\" height=\"82\" rx=\"5.2\"/><rect x=\"58\" y=\"23\" width=\"12\" height=\"82\" rx=\"5.2\" transform=\"rotate(45 64 64)\"/><rect x=\"58\" y=\"23\" width=\"12\" height=\"82\" rx=\"5.2\" transform=\"rotate(90 64 64)\"/><rect x=\"58\" y=\"23\" width=\"12\" height=\"82\" rx=\"5.2\" transform=\"rotate(135 64 64)\"/><circle cx=\"64\" cy=\"64\" r=\"30.5\"/></g><circle cx=\"64\" cy=\"64\" r=\"22.8\" fill=\"url(#hub)\"/><circle cx=\"64\" cy=\"64\" r=\"22.8\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.58\" stroke-width=\"1.2\"/><circle cx=\"64\" cy=\"64\" r=\"14.5\" fill=\"url(#ring)\"/><circle cx=\"64\" cy=\"64\" r=\"7.2\" fill=\"#334155\"/><circle cx=\"64\" cy=\"64\" r=\"7.2\" fill=\"none\" stroke=\"#0F172A\" stroke-opacity=\"0.35\" stroke-width=\"1\"/></g>"
	}),
	hello: tile({
		defs: vgrad("bg", "#FFC444", "#FF8B1F", "#E6520B") + "<radialGradient id=\"glow\" cx=\"0.30\" cy=\"0.18\" r=\"0.78\"><stop offset=\"0\" stop-color=\"#FFF0A8\" stop-opacity=\"0.58\"/><stop offset=\"1\" stop-color=\"#E6520B\" stop-opacity=\"0\"/></radialGradient>" + vgrad("lit", "#FFFFFF", "#FFF7ED", "#FFEDD5") + vgrad("shade", "#FDE68A", "#FDBA74", "#FB923C") + vgrad("jewel", "#FB923C", "#EA580C", "#C2410C"),
		body: "<rect x=\"8\" y=\"8\" width=\"112\" height=\"112\" fill=\"url(#glow)\"/><circle cx=\"64\" cy=\"64\" r=\"37\" fill=\"#FFFFFF\" fill-opacity=\"0.10\" stroke=\"#FFFFFF\" stroke-opacity=\"0.34\" stroke-width=\"1.8\"/><circle cx=\"64\" cy=\"64\" r=\"31.5\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.18\" stroke-width=\"1\"/><g filter=\"url(#fg)\"><path d=\"M64 24L72.8 55.2L104 64L72.8 72.8L64 104L55.2 72.8L24 64L55.2 55.2Z\" fill=\"url(#lit)\"/><path d=\"M64 24L72.8 55.2L64 64Z\" fill=\"url(#shade)\" fill-opacity=\"0.62\"/><path d=\"M104 64L72.8 72.8L64 64Z\" fill=\"url(#shade)\" fill-opacity=\"0.72\"/><path d=\"M64 104L55.2 72.8L64 64Z\" fill=\"url(#shade)\" fill-opacity=\"0.62\"/><path d=\"M24 64L55.2 55.2L64 64Z\" fill=\"url(#shade)\" fill-opacity=\"0.48\"/><circle cx=\"64\" cy=\"64\" r=\"7.5\" fill=\"url(#jewel)\"/><circle cx=\"64\" cy=\"64\" r=\"7.5\" fill=\"none\" stroke=\"#FFFFFF\" stroke-opacity=\"0.85\" stroke-width=\"1.4\"/><circle cx=\"61.8\" cy=\"61.8\" r=\"2.1\" fill=\"#FFFFFF\" fill-opacity=\"0.65\"/></g>"
	}),
	taskmgr: tile({
		darkTile: true,
		defs: vgrad("bg", "#1EC786", "#0D8A62", "#064E3B") + vgrad("screen", "#0B1F1D", "#09181A", "#050F12") + "<linearGradient id=\"waveFill\" x1=\"0\" y1=\"0\" x2=\"0\" y2=\"1\"><stop offset=\"0\" stop-color=\"#34D399\" stop-opacity=\"0.48\"/><stop offset=\"1\" stop-color=\"#10B981\" stop-opacity=\"0.02\"/></linearGradient><linearGradient id=\"waveLine\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\"><stop offset=\"0\" stop-color=\"#6EE7B7\"/><stop offset=\"0.55\" stop-color=\"#34D399\"/><stop offset=\"1\" stop-color=\"#ECFDF5\"/></linearGradient>",
		body: "<g filter=\"url(#fg)\"><rect x=\"18\" y=\"22\" width=\"92\" height=\"84\" rx=\"19\" fill=\"url(#screen)\"/><rect x=\"18.75\" y=\"22.75\" width=\"90.5\" height=\"82.5\" rx=\"18.25\" fill=\"none\" stroke=\"#A7F3D0\" stroke-opacity=\"0.34\" stroke-width=\"1.5\"/><path d=\"M37 22.8H91C100.8 22.8 109.2 30.8 109.2 41V46C86 41 52 44 18.8 54V41C18.8 30.8 27.2 22.8 37 22.8Z\" fill=\"#FFFFFF\" fill-opacity=\"0.05\"/><g stroke=\"#34D399\" stroke-opacity=\"0.14\" stroke-width=\"1\"><path d=\"M24 44H104M24 64H104M24 84H104\"/><path d=\"M44 28V100M64 28V100M84 28V100\"/></g><path d=\"M23 69H38L45 53L54 79L64 38L74 74L82 58L89 69H103V95C103 99.8 99.2 103.5 94.5 103.5H31.5C26.8 103.5 23 99.8 23 95Z\" fill=\"url(#waveFill)\"/><path d=\"M23 69H38L45 53L54 79L64 38L74 74L82 58L89 69H102\" fill=\"none\" stroke=\"#34D399\" stroke-opacity=\"0.26\" stroke-width=\"8.0\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/><path d=\"M23 69H38L45 53L54 79L64 38L74 74L82 58L89 69H102\" fill=\"none\" stroke=\"url(#waveLine)\" stroke-width=\"3.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/><circle cx=\"102\" cy=\"69\" r=\"6.8\" fill=\"#34D399\" fill-opacity=\"0.34\"/><circle cx=\"102\" cy=\"69\" r=\"3.4\" fill=\"#FFFFFF\"/></g>"
	}),
	terminal: tile({
		darkTile: true,
		glossTop: .16,
		defs: vgrad("bg", "#3A4252", "#1E2430", "#11151D") + vgrad("screen", "#181C24", "#0E1117", "#090B0F"),
		body: "<rect x=\"18\" y=\"20\" width=\"92\" height=\"88\" rx=\"18\" fill=\"url(#screen)\" stroke=\"#FFFFFF\" stroke-opacity=\"0.16\" stroke-width=\"1.4\"/><g filter=\"url(#fgSoft)\"><path d=\"M35 47L53 62L35 77\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"6.5\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/><path d=\"M62 77H91\" stroke=\"#F8FAFC\" stroke-width=\"6.5\" stroke-linecap=\"round\"/></g>"
	}),
	demo: tile({
		defs: vgrad("bg", "#818CF8", "#5B5CE6", "#3730A3") + vgrad("card", "#FFFFFF", "#EEF2FF", "#C7D2FE"),
		body: "<g filter=\"url(#fg)\"><rect x=\"24\" y=\"31\" width=\"80\" height=\"54\" rx=\"12\" fill=\"url(#card)\"/><rect x=\"24\" y=\"31\" width=\"80\" height=\"16\" rx=\"12\" fill=\"#4338CA\" fill-opacity=\"0.18\"/><circle cx=\"35\" cy=\"39\" r=\"3\" fill=\"#FB7185\"/><circle cx=\"44\" cy=\"39\" r=\"3\" fill=\"#FBBF24\"/><circle cx=\"53\" cy=\"39\" r=\"3\" fill=\"#34D399\"/><rect x=\"46\" y=\"92\" width=\"36\" height=\"6\" rx=\"3\" fill=\"#FFFFFF\" fill-opacity=\"0.92\"/></g>"
	}),
	pixel: tile({
		glossTop: .3,
		rimTop: .72,
		defs: vgrad("bg", "#FFFFFF", "#E2E8F0", "#CBD5E1"),
		body: "<g filter=\"url(#fgSoft)\"><rect x=\"26\" y=\"26\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#F43F5E\"/><rect x=\"53\" y=\"26\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#F59E0B\"/><rect x=\"80\" y=\"26\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#EAB308\"/><rect x=\"26\" y=\"53\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#10B981\"/><rect x=\"53\" y=\"53\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#06B6D4\"/><rect x=\"80\" y=\"53\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#3B82F6\"/><rect x=\"26\" y=\"80\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#8B5CF6\"/><rect x=\"53\" y=\"80\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#EC4899\"/><rect x=\"80\" y=\"80\" width=\"22\" height=\"22\" rx=\"6\" fill=\"#64748B\"/></g>"
	}),
	trash: tile({
		glossTop: .3,
		rimTop: .68,
		defs: vgrad("bg", "#E2E8F0", "#94A3B8", "#64748B") + vgrad("bin", "#F8FAFC", "#E2E8F0", "#CBD5E1"),
		body: "<g filter=\"url(#fg)\"><path d=\"M38 45H90L85.4 93.5C85 97.8 81.4 101 77.1 101H50.9C46.6 101 43 97.8 42.6 93.5Z\" fill=\"url(#bin)\"/><rect x=\"33\" y=\"38\" width=\"62\" height=\"7\" rx=\"3.5\" fill=\"#FFFFFF\"/><path d=\"M53 38V33.5C53 31 55 29 57.5 29H70.5C73 29 75 31 75 33.5V38\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"4.2\" stroke-linecap=\"round\"/><path d=\"M54 56V88M64 56V88M74 56V88\" stroke=\"#64748B\" stroke-opacity=\"0.58\" stroke-width=\"3.6\" stroke-linecap=\"round\"/></g>"
	})
};
/** An item's icon: its own, or its label's initial on a sculpted studio tile. */
function normalizeIconKey(raw) {
	const s = (raw || "").trim().toLowerCase();
	if (!s) return "";
	if (s in APP_ICONS) return s;
	const dot = s.lastIndexOf(".");
	if (dot >= 0) {
		const tail = s.slice(dot + 1);
		if (tail in APP_ICONS) return tail;
	}
	if (s.includes("taskmgr") || s.includes("activity") || s.includes("task manager")) return "taskmgr";
	if (s.includes("studio3d") || s.includes("studio 3d")) return "studio3d";
	if (s.includes("settings")) return "settings";
	if (s.includes("terminal") || s.includes("终端") || s.includes("shell")) return "terminal";
	if (s.includes("finder")) return "finder";
	if (s.includes("music")) return "music";
	if (s.includes("video")) return "video";
	if (s.includes("prism")) return "prism";
	if (s.includes("weather") || s.includes("天气")) return "weather";
	if (s.includes("hello")) return "hello";
	return s;
}
const xBackdropCache = {};
/**
* Standard EwokOS Apple G2-continuous squircle background tile for native X
* applications: pearlescent studio glass base with subtle accent halo,
* overhead gloss, grounded contact drop shadow, and crisp specular rim so
* native X PNG icons layer cleanly on top.
*/
function standardIconBackdrop(accent) {
	const tint = accent && /^#[0-9a-fA-F]{6}$/.test(accent) ? accent : "#3b82f6";
	const cached = xBackdropCache[tint];
	if (cached) return cached;
	const svg = tile({
		glossTop: .36,
		rimTop: .86,
		defs: vgrad("bg", "#FFFFFF", "#F3F6FB", "#DCE5F3") + `<radialGradient id="halo" cx="50%" cy="86%" r="64%"><stop offset="0" stop-color="${tint}" stop-opacity="0.22"/><stop offset="0.62" stop-color="${tint}" stop-opacity="0.06"/><stop offset="1" stop-color="${tint}" stop-opacity="0"/></radialGradient>`,
		body: `<path d="${SQ}" fill="url(#halo)"/>`
	});
	xBackdropCache[tint] = svg;
	return svg;
}
function appIcon(name, label) {
	const key = normalizeIconKey(name) || normalizeIconKey(label);
	return APP_ICONS[key] ?? APP_ICONS[name] ?? tile({
		defs: vgrad("bg", "#818CF8", "#4F46E5", "#312E81"),
		body: `<text x="64" y="82" font-family="sans-serif" font-size="54" font-weight="700" fill="#ffffff" text-anchor="middle">${label.slice(0, 1).toUpperCase() || "?"}</text>`
	});
}
const GLYPHS = {
	ewok: glyph("<polygon points=\"12,2.2 20.5,7.1 20.5,16.9 12,21.8 3.5,16.9 3.5,7.1\" stroke=\"#ffffff\" stroke-width=\"1.9\" stroke-linejoin=\"round\" fill=\"#ffffff\" fill-opacity=\".12\"/><path d=\"M8.4 8.3h7.4M8.4 12h5.2M8.4 15.7h7.4M8.4 8.3v7.4\" stroke=\"#ffffff\" stroke-width=\"2.1\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/><circle cx=\"16.2\" cy=\"12\" r=\"1.4\" fill=\"#38BDF8\"/>"),
	wifi: glyph(`<path d="M2.5 9a14 14 0 0 1 19 0M5.8 12.4a9.3 9.3 0 0 1 12.4 0M9 15.7a4.6 4.6 0 0 1 6 0" stroke="#ffffff" stroke-width="2" stroke-linecap="round"/><circle cx="12" cy="19" r="1.6" fill="#ffffff"/>`),
	battery: glyph(`<rect x="2" y="7" width="18" height="10" rx="2.6" stroke="#ffffff" stroke-opacity=".6" stroke-width="1.4"/><rect x="4" y="9" width="12" height="6" rx="1.2" fill="#ffffff"/><path d="M21.6 10.5v3" stroke="#ffffff" stroke-opacity=".6" stroke-width="1.6" stroke-linecap="round"/>`),
	search: glyph(`<circle cx="10.5" cy="10.5" r="6" stroke="#ffffff" stroke-width="2"/><path d="M15 15l5 5" stroke="#ffffff" stroke-width="2.2" stroke-linecap="round"/>`),
	controls: glyph("<rect x=\"3\" y=\"5\" width=\"18\" height=\"6\" rx=\"3\" stroke=\"#ffffff\" stroke-width=\"1.8\"/><circle cx=\"17.5\" cy=\"8\" r=\"1.6\" fill=\"#ffffff\"/><rect x=\"3\" y=\"13\" width=\"18\" height=\"6\" rx=\"3\" stroke=\"#ffffff\" stroke-width=\"1.8\"/><circle cx=\"6.5\" cy=\"16\" r=\"1.6\" fill=\"#ffffff\"/>"),
	check: glyph(`<path d="M5 12.5l4.5 4.5L19 7.5" stroke="#ffffff" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>`)
};
const GLYPHS_GREEN = {
	ewok: uri("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\" shape-rendering=\"crispEdges\"><rect x=\"1\" y=\"1\" width=\"14\" height=\"1\" fill=\"#00FF41\"/><rect x=\"1\" y=\"14\" width=\"14\" height=\"1\" fill=\"#00FF41\"/><rect x=\"1\" y=\"2\" width=\"1\" height=\"12\" fill=\"#00FF41\"/><rect x=\"14\" y=\"2\" width=\"1\" height=\"12\" fill=\"#00FF41\"/><rect x=\"4\" y=\"4\" width=\"8\" height=\"2\" fill=\"#00FF41\"/><rect x=\"4\" y=\"7\" width=\"6\" height=\"2\" fill=\"#00FF41\"/><rect x=\"4\" y=\"10\" width=\"8\" height=\"2\" fill=\"#00FF41\"/><rect x=\"4\" y=\"4\" width=\"2\" height=\"8\" fill=\"#00FF41\"/></svg>"),
	wifi: uri("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\" shape-rendering=\"crispEdges\"><rect x=\"2\" y=\"4\" width=\"12\" height=\"2\" fill=\"#00FF41\"/><rect x=\"4\" y=\"7\" width=\"8\" height=\"2\" fill=\"#00FF41\"/><rect x=\"6\" y=\"10\" width=\"4\" height=\"2\" fill=\"#00FF41\"/><rect x=\"7\" y=\"13\" width=\"2\" height=\"2\" fill=\"#00FF41\"/></svg>"),
	battery: uri("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 21 21\" shape-rendering=\"crispEdges\"><rect x=\"1\" y=\"5\" width=\"17\" height=\"2\" fill=\"#00FF41\"/><rect x=\"1\" y=\"14\" width=\"17\" height=\"2\" fill=\"#00FF41\"/><rect x=\"1\" y=\"7\" width=\"2\" height=\"7\" fill=\"#00FF41\"/><rect x=\"16\" y=\"7\" width=\"2\" height=\"7\" fill=\"#00FF41\"/><rect x=\"4\" y=\"8\" width=\"9\" height=\"5\" fill=\"#00FF41\"/><rect x=\"18\" y=\"8\" width=\"2\" height=\"5\" fill=\"#00FF41\"/></svg>"),
	search: uri("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\" shape-rendering=\"crispEdges\"><rect x=\"3\" y=\"3\" width=\"7\" height=\"7\" fill=\"none\" stroke=\"#00FF41\" stroke-width=\"2\"/><rect x=\"10\" y=\"10\" width=\"2\" height=\"2\" fill=\"#00FF41\"/><rect x=\"12\" y=\"12\" width=\"2\" height=\"2\" fill=\"#00FF41\"/></svg>"),
	controls: uri("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\" shape-rendering=\"crispEdges\"><rect x=\"2\" y=\"3\" width=\"12\" height=\"4\" fill=\"none\" stroke=\"#00FF41\" stroke-width=\"1.5\"/><rect x=\"10\" y=\"4\" width=\"3\" height=\"2\" fill=\"#00FF41\"/><rect x=\"2\" y=\"9\" width=\"12\" height=\"4\" fill=\"none\" stroke=\"#00FF41\" stroke-width=\"1.5\"/><rect x=\"3\" y=\"10\" width=\"3\" height=\"2\" fill=\"#00FF41\"/></svg>"),
	check: uri("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\" shape-rendering=\"crispEdges\"><rect x=\"3\" y=\"8\" width=\"2\" height=\"2\" fill=\"#00FF41\"/><rect x=\"5\" y=\"10\" width=\"2\" height=\"2\" fill=\"#00FF41\"/><rect x=\"7\" y=\"8\" width=\"2\" height=\"2\" fill=\"#00FF41\"/><rect x=\"9\" y=\"6\" width=\"2\" height=\"2\" fill=\"#00FF41\"/><rect x=\"11\" y=\"4\" width=\"2\" height=\"2\" fill=\"#00FF41\"/></svg>")
};
const GLYPHS_DARK = {
	ewok: glyph("<polygon points=\"12,2.2 20.5,7.1 20.5,16.9 12,21.8 3.5,16.9 3.5,7.1\" stroke=\"#1D1D1F\" stroke-width=\"1.9\" stroke-linejoin=\"round\" fill=\"#1D1D1F\" fill-opacity=\".08\"/><path d=\"M8.4 8.3h7.4M8.4 12h5.2M8.4 15.7h7.4M8.4 8.3v7.4\" stroke=\"#1D1D1F\" stroke-width=\"2.1\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/><circle cx=\"16.2\" cy=\"12\" r=\"1.4\" fill=\"#007AFF\"/>"),
	wifi: glyph(`<path d="M2.5 9a14 14 0 0 1 19 0M5.8 12.4a9.3 9.3 0 0 1 12.4 0M9 15.7a4.6 4.6 0 0 1 6 0" stroke="#1D1D1F" stroke-width="2" stroke-linecap="round"/><circle cx="12" cy="19" r="1.6" fill="#1D1D1F"/>`),
	battery: glyph(`<rect x="2" y="7" width="18" height="10" rx="2.6" stroke="#1D1D1F" stroke-opacity=".55" stroke-width="1.4"/><rect x="4" y="9" width="12" height="6" rx="1.2" fill="#1D1D1F"/><path d="M21.6 10.5v3" stroke="#1D1D1F" stroke-opacity=".55" stroke-width="1.6" stroke-linecap="round"/>`),
	search: glyph(`<circle cx="10.5" cy="10.5" r="6" stroke="#1D1D1F" stroke-width="2"/><path d="M15 15l5 5" stroke="#1D1D1F" stroke-width="2.2" stroke-linecap="round"/>`),
	controls: glyph("<rect x=\"3\" y=\"5\" width=\"18\" height=\"6\" rx=\"3\" stroke=\"#1D1D1F\" stroke-width=\"1.8\"/><circle cx=\"17.5\" cy=\"8\" r=\"1.6\" fill=\"#1D1D1F\"/><rect x=\"3\" y=\"13\" width=\"18\" height=\"6\" rx=\"3\" stroke=\"#1D1D1F\" stroke-width=\"1.8\"/><circle cx=\"6.5\" cy=\"16\" r=\"1.6\" fill=\"#1D1D1F\"/>"),
	check: glyph(`<path d="M5 12.5l4.5 4.5L19 7.5" stroke="#1D1D1F" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>`)
};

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

//#endregion
//#region system.ts
const DEFAULT_PREFS = {
	theme: DEFAULT_THEME_PREFS.theme,
	accent: DEFAULT_THEME_PREFS.accent,
	glassStyle: DEFAULT_THEME_PREFS.glassStyle,
	glassRadius: DEFAULT_THEME_PREFS.glassRadius,
	glassTint: DEFAULT_THEME_PREFS.glassTint,
	wallpaperPreset: "starwars",
	wallpaperFit: "cover",
	showDesktopTitle: true,
	desktopTitle: "EwokOS",
	desktopSubtitle: "A long time ago in a galaxy far, far away…",
	menuBarStyle: "auto",
	dockStyle: "auto",
	dockMode: "show"
};
/** The display geometry published by `/bin/nsh`. */
const display = signal(null);
/** Every app's taskbar windows. */
const windows = signal([]);
/** Discovered desktop applications (EwokOS NSH apps + native EwokOS X apps). */
const desktopApps = signal([]);
/** Live system appearance & desktop preferences. */
const prefs = signal(DEFAULT_PREFS);
/** Live unified CSS theme tokens derived from `prefs()`. */
const tokens = () => resolveTokens(prefs());
function mergePrefs(raw) {
	const cur = prefs();
	if (!raw || typeof raw !== "object") return cur;
	const next = {
		theme: typeof raw.theme === "string" && raw.theme ? raw.theme : cur.theme,
		accent: typeof raw.accent === "string" && raw.accent ? raw.accent : cur.accent,
		glassStyle: raw.glassStyle === "blur" ? "blur" : raw.glassStyle === "acrylic" ? "acrylic" : cur.glassStyle,
		glassRadius: typeof raw.glassRadius === "number" && raw.glassRadius >= 4 ? raw.glassRadius : cur.glassRadius,
		glassTint: raw.glassTint && GLASS_TINTS.some((g) => g.id === raw.glassTint) ? raw.glassTint : cur.glassTint,
		wallpaperPreset: typeof raw.wallpaperPreset === "string" && raw.wallpaperPreset ? raw.wallpaperPreset : cur.wallpaperPreset,
		wallpaperFit: raw.wallpaperFit === "contain" || raw.wallpaperFit === "fill" || raw.wallpaperFit === "cover" ? raw.wallpaperFit : cur.wallpaperFit,
		showDesktopTitle: typeof raw.showDesktopTitle === "boolean" ? raw.showDesktopTitle : cur.showDesktopTitle,
		desktopTitle: typeof raw.desktopTitle === "string" ? raw.desktopTitle : cur.desktopTitle,
		desktopSubtitle: typeof raw.desktopSubtitle === "string" ? raw.desktopSubtitle : cur.desktopSubtitle,
		menuBarStyle: raw.menuBarStyle === "dark" || raw.menuBarStyle === "light" || raw.menuBarStyle === "auto" ? raw.menuBarStyle : cur.menuBarStyle,
		dockStyle: raw.dockStyle === "dark" || raw.dockStyle === "light" || raw.dockStyle === "auto" ? raw.dockStyle : cur.dockStyle,
		dockMode: raw.dockMode === "show" || raw.dockMode === "auto-hide" || raw.dockMode === "hidden" ? raw.dockMode : cur.dockMode
	};
	prefs.set(next);
	return next;
}
function call(name, data = {}) {
	return host.call(`ewok.${name}`, data);
}
function warn(what) {
	return (error) => console.warn(`shell: ${what}: ${error.message}`);
}
function refreshWindows() {
	return call("wm.subscribe").then((r) => {
		windows.set(r.windows);
		return r.windows;
	}, (error) => {
		warn("wm.subscribe")(error);
		return windows();
	});
}
function refreshApps() {
	return call("apps.list", {
		role: "app",
		formFactor: "desktop"
	}).then((r) => {
		const list = Array.isArray(r?.apps) ? r.apps : [];
		desktopApps.set(list);
		return list;
	}, () => desktopApps());
}
/** Subscribes to display geometry (`ewok.connected`) and live window list updates. */
function connect() {
	host.on("ewok.connected", (data) => {
		display.set(data.display);
		refreshWindows();
		refreshApps();
	});
	host.on("ewok.wm.windows", (data) => windows.set(data.windows));
	host.on("ewok.settings.changed", (data) => {
		mergePrefs(data);
	});
}
/** Queries the live compositor desktop frame rate (frames presented in the last 1s). */
function desktopFps() {
	return call("gpu.info").then((r) => typeof r?.fps === "number" && Number.isFinite(r.fps) ? Math.max(0, Math.round(r.fps)) : 0, () => 0);
}
function wmCall(op, id) {
	return call(`wm.${op}`, { id }).then(() => true, (error) => {
		warn(`wm.${op}`)(error);
		refreshWindows();
		return false;
	});
}
const wm = {
	activate: (id) => wmCall("activate", id),
	minimize: (id) => wmCall("minimize", id),
	maximize: (id) => wmCall("maximize", id),
	restore: (id) => wmCall("restore", id),
	close: (id) => wmCall("close", id),
	setPolicy: (opts) => call("wm.setPolicy", opts).catch(() => ({ ok: false }))
};
function setDisplayInsets(opts) {
	return call("display.setInsets", opts).catch(() => ({ ok: false }));
}
/** Starts `path` with `args`, detached from the shell. */
function launch(path, args = []) {
	return call("sys.launch", {
		path,
		args
	});
}
function readText(path) {
	return call("fs.read", { path });
}
/** Paints `image` (an EwokOS path) under window `window`'s content. */
function setBackground(window, image, fit = "cover") {
	return call("window.background", {
		window,
		image,
		fit
	}).catch(warn("window.background"));
}
/** Applies or clears Desk Protocol v1.2 frosted-glass backdrop on one named shell window. */
function setWindowBackdrop(window, opts) {
	return call("window.setBackdrop", {
		window,
		style: opts.style,
		radius: opts.radius,
		tint: opts.tint,
		cornerRadius: opts.cornerRadius
	}).catch(() => {});
}
/** Smoothly animates translation/scale/opacity on one named shell window via deskd. */
function setWindowTransform(window, opts) {
	return call("window.setTransform", {
		window,
		tx: opts.tx ?? 0,
		ty: opts.ty ?? 0,
		scaleX: opts.scaleX ?? 1,
		scaleY: opts.scaleY ?? 1,
		opacity: opts.opacity ?? 255,
		durationMs: opts.durationMs ?? 0,
		ease: opts.ease ?? "out"
	}).catch(() => {});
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
function wallpaperIdForPath(path) {
	if (!path) return void 0;
	return WALLPAPERS.find((w) => w.image === path)?.id;
}
function wallpaperImageFor(id, fallbackStarwarsImage) {
	const wp = wallpaperById(id);
	if (wp?.image) {
		if (wp.id === "starwars" && fallbackStarwarsImage) return fallbackStarwarsImage;
		return wp.image;
	}
	return null;
}
function isPhotoWallpaper(id) {
	return Boolean(wallpaperById(id)?.image);
}

//#endregion
//#region theme.ts
const theme = {
	font: {
	/** Average advance of the UI font (Sarasa Mono SC: half its size), for
	* sizing windows that do not follow their content. */
charWidth: .55 },
	menuBar: {
		height: 28,
		padX: 12,
		gap: 2,
		fontSize: 13,
		background: "#14161ACC",
		border: "#FFFFFF1A",
		text: "#FFFFFF",
		titlePadX: 9,
		titleRadius: 5,
		titleOpen: "#FFFFFF33",
		glyph: 15
	},
	menu: {
		minWidth: 200,
		padding: 5,
		radius: 8,
		background: "#252528F5",
		border: "#FFFFFF2E",
		separator: "#FFFFFF24",
		separatorHeight: 9,
		itemHeight: 26,
		itemPadX: 10,
		itemRadius: 5,
		checkWidth: 18,
		fontSize: 13,
		charWidth: 13 * .56,
		text: "#FFFFFF",
		shortcut: "#FFFFFF8C",
		disabled: "#FFFFFF52"
	},
	dock: {
		icon: 48,
		gap: 8,
		padX: 12,
		padY: 11,
		/** Vertical offset for the absolute-positioned running dot under icons. */
		dotRow: 0,
		dot: 4,
		radius: 18,
		marginBottom: 16,
		/** Gap between Dock top edge and hover tooltip window. */
		tooltipGap: 6,
		background: "rgba(255,255,255,0.14)",
		border: "rgba(255,255,255,0.22)",
		separator: "rgba(255,255,255,0.26)",
		dotColor: "#FFFFFFD9"
	},
	desktop: {
		title: 44,
		subtitle: 15,
		text: "#FFFFFF",
		subtle: "#FFFFFFB3"
	}
};
function withAlpha(hex, aa) {
	const clean = hex.startsWith("#") ? hex.slice(1) : hex;
	return clean.length === 6 ? `#${clean}${aa}` : hex;
}
function themeDisplayName(id) {
	switch (id) {
		case "apple-light": return "Apple Light";
		case "midnight-ocean": return "Midnight Ocean";
		case "emerald-noir": return "Emerald Noir";
		case "prism-glass": return "Prism Glass";
		case "ar-green": return "AR Pixel HUD";
		default: return "EwokOS Dark";
	}
}
function resolveMenuBarTheme(p) {
	const tok = resolveTokens(p);
	if (tok["--is-pixel"]) return {
		isLight: false,
		isGlass: false,
		isPixel: true,
		bg: "#020A04CC",
		border: "#00000000",
		text: "#4DFF78",
		titleOpen: "#00FF4130",
		titleHover: "#00FF411A",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	const accent = tok["--color-accent"];
	const isLightWallpaper = wallpaperById(p.wallpaperPreset)?.isLight === true;
	const forceDarkInk = p.menuBarStyle === "light";
	const forceLightInk = p.menuBarStyle === "dark";
	if (forceDarkInk || !forceLightInk && isLightWallpaper) return {
		isLight: true,
		isGlass: false,
		isPixel: false,
		bg: "transparent",
		border: "transparent",
		text: "#1D1D1F",
		titleOpen: withAlpha(accent, "2E"),
		titleHover: "#00000014",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	return {
		isLight: false,
		isGlass: false,
		isPixel: false,
		bg: "transparent",
		border: "transparent",
		text: "#F8FAFC",
		titleOpen: withAlpha(accent, "44"),
		titleHover: "#FFFFFF20",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
}
function resolveDockTheme(p) {
	const tok = resolveTokens(p);
	if (tok["--is-pixel"]) return {
		isLight: false,
		isGlass: false,
		isPixel: true,
		bg: "#031208D9",
		border: "#00FF4155",
		separator: "#00FF4138",
		dotColor: "#00FF41",
		iconHover: "#00FF4122",
		tooltipBg: "#041409F2",
		tooltipBorder: "#00FF4166",
		tooltipText: "#4DFF78",
		miniBg: "#041409E8",
		miniBgHover: "#082612F5",
		miniTitleBg: "#061D0D",
		miniBorder: "#00FF4148",
		miniBorderHover: "#00FF4199",
		miniDivider: "#00FF4133",
		miniLine1: "#00FF414D",
		miniLine2: "#00FF4126",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	const forceLight = p.dockStyle === "light";
	const forceDark = p.dockStyle === "dark";
	const isLight = forceLight || !forceDark && tok["--is-light"];
	const isGlass = !forceLight && !forceDark && tok["--is-glass"];
	if (isLight) return {
		isLight: true,
		isGlass: false,
		isPixel: false,
		bg: "rgba(255,255,255,0.38)",
		border: "rgba(255,255,255,0.55)",
		separator: "#00000024",
		dotColor: "#1D1D1FCC",
		iconHover: "#00000012",
		tooltipBg: "#FFFFFFF2",
		tooltipBorder: "#00000020",
		tooltipText: "#1D1D1F",
		miniBg: "#F4F6FAEE",
		miniBgHover: "#FFFFFFFA",
		miniTitleBg: "#E6E9F0",
		miniBorder: "#00000026",
		miniBorderHover: "#00000048",
		miniDivider: "#00000016",
		miniLine1: "#0000002E",
		miniLine2: "#0000001A",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	if (isGlass) return {
		isLight: false,
		isGlass: true,
		isPixel: false,
		bg: "rgba(255,255,255,0.14)",
		border: "rgba(255,255,255,0.26)",
		separator: "#FFFFFF38",
		dotColor: "#F8FAFC",
		iconHover: "#FFFFFF24",
		tooltipBg: "#0D1322DE",
		tooltipBorder: "#FFFFFF34",
		tooltipText: "#F8FAFC",
		miniBg: "#121A2CCC",
		miniBgHover: "#1B2640E8",
		miniTitleBg: "#1C263CD8",
		miniBorder: "#FFFFFF38",
		miniBorderHover: "#FFFFFF72",
		miniDivider: "#FFFFFF20",
		miniLine1: "#FFFFFF34",
		miniLine2: "#FFFFFF1E",
		backdropStyle: tok["--backdrop-style"],
		backdropRadius: tok["--backdrop-radius"],
		backdropTint: tok["--backdrop-tint"]
	};
	if (!forceDark && p.theme === "midnight-ocean") return {
		isLight: false,
		isGlass: false,
		isPixel: false,
		bg: "rgba(56,189,248,0.14)",
		border: "rgba(56,189,248,0.28)",
		separator: "#38BDF836",
		dotColor: "#E0F2FE",
		iconHover: "#FFFFFF1E",
		tooltipBg: "#111F38F2",
		tooltipBorder: "#38BDF834",
		tooltipText: "#F0F7FF",
		miniBg: "#13223EEB",
		miniBgHover: "#1C3054F5",
		miniTitleBg: "#1A2C4C",
		miniBorder: "#38BDF838",
		miniBorderHover: "#38BDF878",
		miniDivider: "#FFFFFF18",
		miniLine1: "#FFFFFF2E",
		miniLine2: "#FFFFFF1A",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	if (!forceDark && p.theme === "emerald-noir") return {
		isLight: false,
		isGlass: false,
		isPixel: false,
		bg: "rgba(52,211,153,0.14)",
		border: "rgba(52,211,153,0.28)",
		separator: "#34D39936",
		dotColor: "#D1FAE5",
		iconHover: "#FFFFFF1E",
		tooltipBg: "#0F231DF2",
		tooltipBorder: "#34D39934",
		tooltipText: "#ECFDF5",
		miniBg: "#122620EB",
		miniBgHover: "#19352CF5",
		miniTitleBg: "#19332B",
		miniBorder: "#34D39938",
		miniBorderHover: "#34D39978",
		miniDivider: "#FFFFFF18",
		miniLine1: "#FFFFFF2E",
		miniLine2: "#FFFFFF1A",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	return {
		isLight: false,
		isGlass: false,
		isPixel: false,
		bg: "rgba(255,255,255,0.14)",
		border: "rgba(255,255,255,0.22)",
		separator: "rgba(255,255,255,0.26)",
		dotColor: "#FFFFFFD9",
		iconHover: "#FFFFFF1C",
		tooltipBg: "#181A20EB",
		tooltipBorder: "#FFFFFF2A",
		tooltipText: "#FFFFFF",
		miniBg: "#1E222CEB",
		miniBgHover: "#2A2F3BF5",
		miniTitleBg: "#2C313E",
		miniBorder: "#FFFFFF33",
		miniBorderHover: "#FFFFFF66",
		miniDivider: "#FFFFFF18",
		miniLine1: "#FFFFFF2A",
		miniLine2: "#FFFFFF18",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
}
function resolveMenuTheme(p) {
	const tok = resolveTokens(p);
	if (tok["--is-pixel"]) return {
		isLight: false,
		isGlass: false,
		isPixel: true,
		bg: "#041409F5",
		border: "#00FF4166",
		separator: "#00FF4133",
		text: "#4DFF78",
		shortcut: "#1FD44E",
		disabled: "#0D6625",
		hoverBg: "#00FF41",
		hoverText: "#020A04",
		hoverShortcut: "#020A04CC",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	const accent = tok["--color-accent"];
	if (tok["--is-light"]) return {
		isLight: true,
		isGlass: false,
		isPixel: false,
		bg: "#F8F9FBF5",
		border: "#00000024",
		separator: "#00000018",
		text: "#1D1D1F",
		shortcut: "#6E6E73",
		disabled: "#A1A1AA",
		hoverBg: accent,
		hoverText: "#FFFFFF",
		hoverShortcut: "#FFFFFFCC",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	if (tok["--is-glass"]) return {
		isLight: false,
		isGlass: true,
		isPixel: false,
		bg: glassTintById(p.glassTint).shellBg,
		border: "#FFFFFF34",
		separator: "#FFFFFF24",
		text: "#F8FAFC",
		shortcut: "#CBD5E1B8",
		disabled: "#94A3B870",
		hoverBg: accent,
		hoverText: "#FFFFFF",
		hoverShortcut: "#FFFFFFCC",
		backdropStyle: tok["--backdrop-style"],
		backdropRadius: tok["--backdrop-radius"],
		backdropTint: tok["--backdrop-tint"]
	};
	if (p.theme === "midnight-ocean") return {
		isLight: false,
		isGlass: false,
		isPixel: false,
		bg: "#13213BF5",
		border: "#38BDF834",
		separator: "#38BDF824",
		text: "#F0F7FF",
		shortcut: "#94ACC9",
		disabled: "#5A7294",
		hoverBg: accent,
		hoverText: "#FFFFFF",
		hoverShortcut: "#FFFFFFCC",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	if (p.theme === "emerald-noir") return {
		isLight: false,
		isGlass: false,
		isPixel: false,
		bg: "#122520F5",
		border: "#34D39934",
		separator: "#34D39924",
		text: "#ECFDF5",
		shortcut: "#90B5A8",
		disabled: "#517568",
		hoverBg: accent,
		hoverText: "#FFFFFF",
		hoverShortcut: "#FFFFFFCC",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
	return {
		isLight: false,
		isGlass: false,
		isPixel: false,
		bg: "#25252AF5",
		border: "#FFFFFF2C",
		separator: "#FFFFFF22",
		text: "#F5F5F7",
		shortcut: "#FFFFFF8C",
		disabled: "#FFFFFF52",
		hoverBg: accent,
		hoverText: "#FFFFFF",
		hoverShortcut: "#FFFFFFCC",
		backdropStyle: "none",
		backdropRadius: 0,
		backdropTint: "0x00000000"
	};
}

//#endregion
//#region Menu.tsx
const m = theme.menu;
/** The menu's content size, for its window (it does not follow layout). */
function menuSize(items) {
	let height = m.padding * 2;
	let chars = 0;
	for (const item of items) if ("type" in item) height += m.separatorHeight;
	else {
		height += m.itemHeight;
		chars = Math.max(chars, item.label.length + (item.shortcut ? item.shortcut.length + 4 : 0));
	}
	return {
		width: Math.max(m.minWidth, Math.ceil(chars * m.charWidth) + m.itemPadX * 2 + m.checkWidth + 16),
		height
	};
}
/** Open while it is mounted: the bar mounts it when its title is pressed,
* at the title's place then. */
function MenuWindow(props) {
	const winId = `menu-${props.spec.id}`;
	const items = () => props.spec.items();
	const mt = () => resolveMenuTheme(prefs());
	const syncBackdrop = () => {
		const p = mt();
		setWindowBackdrop(winId, {
			style: p.backdropStyle,
			radius: p.backdropRadius,
			tint: p.backdropTint,
			cornerRadius: m.radius
		});
	};
	effect(() => {
		syncBackdrop();
	});
	const initTimer = setTimeout(syncBackdrop, 20);
	cleanup(() => clearTimeout(initTimer));
	const select = (item) => {
		if ("type" in item || item.disabled) return;
		props.onClose(false);
		item.onSelect?.();
	};
	return component(Window, {
		id: winId,
		kind: "popup",
		onOpenChange: ({ open }) => {
			if (!open) props.onClose(true);
		},
		get defaultPosition() {
			return props.at;
		},
		get defaultSize() {
			return menuSize(items());
		},
		transparent: true,
		focusable: false,
		taskbar: false,
		get children() {
			return (() => {
				const __nsh_hv0 = element("view");
				bindProp(__nsh_hv0, "style", () => ({
					flex: 1,
					padding: m.padding,
					borderRadius: m.radius,
					borderWidth: 1,
					borderColor: mt().border,
					backgroundColor: mt().bg
				}));
				insert(__nsh_hv0, each(() => items(), (item) => "type" in item() ? (() => {
					const __nsh_hv1 = element("view");
					bindProp(__nsh_hv1, "style", () => ({
						height: m.separatorHeight,
						justifyContent: "center",
						paddingHorizontal: m.itemPadX
					}));
					const __nsh_hv2 = element("view");
					bindProp(__nsh_hv2, "style", () => ({
						height: 1,
						backgroundColor: mt().separator
					}));
					append(__nsh_hv1, __nsh_hv2);
					return __nsh_hv1;
				})() : component(MenuRow, {
					get item() {
						return item();
					},
					palette: mt,
					onPress: () => select(item())
				})));
				return __nsh_hv0;
			})();
		}
	});
}
function MenuRow(props) {
	const item = () => props.item;
	const hovered = signal(false);
	const active = () => hovered() && !item().disabled;
	const checkGlyph = () => props.palette().isPixel ? active() ? GLYPHS_DARK.check : GLYPHS_GREEN.check : props.palette().isLight && !active() ? GLYPHS_DARK.check : GLYPHS.check;
	return (() => {
		const __nsh_hv3 = element("view");
		bindProp(__nsh_hv3, "onPress", () => props.onPress);
		prop(__nsh_hv3, "onMouseEnter", () => hovered.set(true));
		prop(__nsh_hv3, "onMouseLeave", () => hovered.set(false));
		prop(__nsh_hv3, "role", "menuitem");
		bindProp(__nsh_hv3, "accessibilityLabel", () => item().label);
		bindProp(__nsh_hv3, "style", () => ({
			height: m.itemHeight,
			flexDirection: "row",
			alignItems: "center",
			paddingHorizontal: m.itemPadX,
			borderRadius: m.itemRadius,
			backgroundColor: active() ? props.palette().hoverBg : "transparent"
		}));
		const __nsh_hv4 = element("view");
		bindProp(__nsh_hv4, "style", () => ({
			width: m.checkWidth,
			alignItems: "center",
			justifyContent: "center"
		}));
		insert(__nsh_hv4, () => item().checked ? (() => {
			const __nsh_hv5 = element("image");
			bindProp(__nsh_hv5, "src", () => checkGlyph());
			prop(__nsh_hv5, "style", {
				width: 16,
				height: 16
			});
			return __nsh_hv5;
		})() : null);
		const __nsh_hv6 = element("text");
		bindProp(__nsh_hv6, "style", () => ({
			flex: 1,
			fontSize: m.fontSize,
			color: item().disabled ? props.palette().disabled : active() ? props.palette().hoverText : props.palette().text
		}));
		insert(__nsh_hv6, () => item().label);
		append(__nsh_hv3, __nsh_hv4);
		append(__nsh_hv3, __nsh_hv6);
		insert(__nsh_hv3, () => item().shortcut ? (() => {
			const __nsh_hv7 = element("text");
			bindProp(__nsh_hv7, "style", () => ({
				fontSize: m.fontSize,
				color: item().disabled ? props.palette().disabled : active() ? props.palette().hoverShortcut : props.palette().shortcut
			}));
			insert(__nsh_hv7, () => item().shortcut);
			return __nsh_hv7;
		})() : null);
		return __nsh_hv3;
	})();
}

//#endregion
//#region MenuBar.tsx
const __nsh_ht0$2 = template(["view", { style: { flex: 1 } }]);
const b = theme.menuBar;
const SHELL_APP_ID = "desktop";
function isShellAppId(id) {
	return id === "desktop" || id === "com.ewokos.desktop" || id === "com.ewokos.desktop-mobile";
}
/** The focused window of another app (the shell's own are never listed focused). */
function frontWindow(list) {
	for (let i = list.length - 1; i >= 0; i--) if (list[i].focused && !isShellAppId(list[i].app)) return list[i];
	return null;
}
const DAYS = [
	"Sun",
	"Mon",
	"Tue",
	"Wed",
	"Thu",
	"Fri",
	"Sat"
];
const MONTHS = [
	"Jan",
	"Feb",
	"Mar",
	"Apr",
	"May",
	"Jun",
	"Jul",
	"Aug",
	"Sep",
	"Oct",
	"Nov",
	"Dec"
];
const two = (n) => String(n).padStart(2, "0");
const clockText = (d) => `${DAYS[d.getDay()]} ${d.getDate()} ${MONTHS[d.getMonth()]}  ${two(d.getHours())}:${two(d.getMinutes())}`;
function useClock() {
	const now = signal(clockText(/* @__PURE__ */ new Date()));
	const timer = setInterval(() => {
		const text = clockText(/* @__PURE__ */ new Date());
		if (text !== now()) now.set(text);
	}, 1e3);
	cleanup(() => clearInterval(timer));
	return now;
}
function useDesktopFps() {
	const fps = signal(0);
	let stopped = false;
	let busy = false;
	const poll = () => {
		if (stopped || busy) return;
		busy = true;
		desktopFps().then((n) => {
			busy = false;
			if (!stopped && n !== fps()) fps.set(n);
		}, () => {
			busy = false;
		});
	};
	poll();
	const timer = setInterval(poll, 500);
	cleanup(() => {
		stopped = true;
		clearInterval(timer);
	});
	return fps;
}
function MenuBar(props) {
	const clock = useClock();
	const fps = useDesktopFps();
	const opened = signal(null);
	const hoveredId = signal(null);
	let dismissed = null;
	const titleX = {};
	const front = () => frontWindow(windows());
	const appName = () => {
		const w = front();
		if (w === null) return "EwokOS";
		return props.dock.find((i) => i.appId === w.app && (i.title === void 0 || i.title === w.title))?.label ?? w.title ?? w.app;
	};
	const onFront = (f) => () => {
		const w = front();
		if (w !== null) f(w.id);
	};
	const ofFrontApp = () => {
		const w = front();
		return w === null ? [] : windows().filter((x) => x.app === w.app);
	};
	const settingsItem = props.dock.find((i) => i.id === "settings");
	const taskmgr = props.dock.find((i) => i.id === "taskmgr");
	const finder = props.dock.find((i) => i.id === "finder");
	const barColors = () => resolveMenuBarTheme(prefs());
	const syncBackdrop = () => {
		const c = barColors();
		setWindowBackdrop("menubar", {
			style: c.backdropStyle,
			radius: c.backdropRadius,
			tint: c.backdropTint,
			cornerRadius: 0
		});
	};
	effect(() => {
		syncBackdrop();
	});
	const initTimer = setTimeout(syncBackdrop, 30);
	cleanup(() => clearTimeout(initTimer));
	const menus = [
		{
			id: "system",
			label: null,
			items: () => [
				{
					label: "About EwokOS",
					onSelect: props.onAbout
				},
				{ type: "separator" },
				{
					label: "System Settings…",
					disabled: !settingsItem,
					onSelect: () => settingsItem && props.onLaunch(settingsItem)
				},
				{
					label: "Task Manager…",
					disabled: !taskmgr,
					onSelect: () => taskmgr && props.onLaunch(taskmgr)
				},
				{ type: "separator" },
				{
					label: "Force Quit",
					disabled: front() === null,
					onSelect: onFront(wm.close)
				}
			]
		},
		{
			id: "app",
			label: null,
			bold: true,
			items: () => [
				{
					label: `Hide ${appName()}`,
					shortcut: "⌘H",
					disabled: front() === null,
					onSelect: () => ofFrontApp().filter((w) => w.state !== "minimized").forEach((w) => wm.minimize(w.id))
				},
				{ type: "separator" },
				{
					label: `Quit ${appName()}`,
					shortcut: "⌘Q",
					disabled: front() === null,
					onSelect: () => ofFrontApp().forEach((w) => wm.close(w.id))
				}
			]
		},
		{
			id: "file",
			label: "File",
			items: () => [
				{
					label: "New Finder Window",
					shortcut: "⌘N",
					disabled: !finder,
					onSelect: () => finder && props.onLaunch(finder)
				},
				{ type: "separator" },
				{
					label: "Close Window",
					shortcut: "⌘W",
					disabled: front() === null,
					onSelect: onFront(wm.close)
				}
			]
		},
		{
			id: "edit",
			label: "Edit",
			items: () => [
				{
					label: "Undo",
					shortcut: "⌘Z",
					disabled: true
				},
				{
					label: "Redo",
					shortcut: "⇧⌘Z",
					disabled: true
				},
				{ type: "separator" },
				{
					label: "Cut",
					shortcut: "⌘X",
					disabled: true
				},
				{
					label: "Copy",
					shortcut: "⌘C",
					disabled: true
				},
				{
					label: "Paste",
					shortcut: "⌘V",
					disabled: true
				},
				{
					label: "Select All",
					shortcut: "⌘A",
					disabled: true
				}
			]
		},
		{
			id: "view",
			label: "View",
			items: () => [{
				label: front()?.state === "maximized" ? "Exit Full Size" : "Enter Full Size",
				disabled: front() === null,
				onSelect: onFront((id) => front()?.state === "maximized" ? wm.restore(id) : wm.maximize(id))
			}]
		},
		{
			id: "window",
			label: "Window",
			items: () => {
				const list = windows().filter((w) => !isShellAppId(w.app)).map((w) => {
					const name = w.title || w.app;
					return {
						label: w.state === "minimized" ? `◇ ${name}` : name,
						checked: w.focused,
						onSelect: () => w.state === "minimized" ? wm.restore(w.id) : wm.activate(w.id)
					};
				});
				return [
					{
						label: "Minimize",
						shortcut: "⌘M",
						disabled: front() === null,
						onSelect: onFront(wm.minimize)
					},
					{
						label: front()?.state === "maximized" ? "Restore Size" : "Zoom",
						disabled: front() === null,
						onSelect: onFront((id) => front()?.state === "maximized" ? wm.restore(id) : wm.maximize(id))
					},
					...list.length > 0 ? [{ type: "separator" }, ...list] : []
				];
			}
		},
		{
			id: "help",
			label: "Help",
			items: () => [
				{
					label: "About EwokOS",
					onSelect: props.onAbout
				},
				{ type: "separator" },
				{
					label: "EwokOS Help",
					disabled: true
				}
			]
		}
	];
	const toggle = (id) => {
		if (dismissed?.id === id && Date.now() - dismissed.at < 400) {
			dismissed = null;
			return;
		}
		dismissed = null;
		opened.set(opened() === id ? null : id);
	};
	const hoverSwitch = (id) => {
		if (opened() !== null && opened() !== id) {
			dismissed = null;
			opened.set(id);
		}
	};
	const close = (id, byDismiss = true) => {
		if (opened() !== id) return;
		dismissed = byDismiss ? {
			id,
			at: Date.now()
		} : null;
		opened.set(null);
	};
	const liveArea = () => display()?.safe ?? props.area;
	let lastBarX = props.area.x;
	let lastBarY = props.area.y;
	let lastBarW = props.area.width;
	effect(() => {
		const a = liveArea();
		if (a.x === lastBarX && a.y === lastBarY && a.width === lastBarW) return;
		lastBarX = a.x;
		lastBarY = a.y;
		lastBarW = a.width;
		Window.get("menubar")?.setBounds({
			origin: {
				x: a.x,
				y: a.y
			},
			size: {
				width: a.width,
				height: b.height
			}
		});
	});
	const popupPos = (spec) => {
		const a = liveArea();
		const rawX = a.x + (titleX[spec.id] ?? 0);
		const { width } = menuSize(spec.items());
		const maxX = Math.max(a.x + 6, a.x + a.width - width - 6);
		return {
			x: Math.min(rawX, maxX),
			y: a.y + b.height
		};
	};
	const title = (spec) => (() => {
		const __nsh_hv0 = element("view");
		prop(__nsh_hv0, "onLayout", (e) => titleX[spec.id] = e.bounds.origin.x);
		prop(__nsh_hv0, "onPressDown", () => toggle(spec.id));
		prop(__nsh_hv0, "onMouseEnter", () => {
			hoveredId.set(spec.id);
			hoverSwitch(spec.id);
		});
		prop(__nsh_hv0, "onMouseLeave", () => {
			if (hoveredId() === spec.id) hoveredId.set(null);
		});
		prop(__nsh_hv0, "role", "menu");
		bindProp(__nsh_hv0, "accessibilityLabel", () => spec.label ?? (spec.id === "system" ? "EwokOS" : appName()));
		prop(__nsh_hv0, "style", {
			alignSelf: "stretch",
			paddingVertical: 4,
			flexDirection: "row",
			alignItems: "center"
		});
		const __nsh_hv1 = element("view");
		bindProp(__nsh_hv1, "style", () => ({
			alignSelf: "stretch",
			paddingHorizontal: b.titlePadX,
			borderRadius: b.titleRadius,
			flexDirection: "row",
			alignItems: "center",
			backgroundColor: opened() === spec.id ? barColors().titleOpen : hoveredId() === spec.id ? barColors().titleHover : "transparent"
		}));
		insert(__nsh_hv1, () => spec.id === "system" ? (() => {
			const __nsh_hv2 = element("image");
			bindProp(__nsh_hv2, "src", () => barColors().isPixel ? GLYPHS_GREEN.ewok : barColors().isLight ? GLYPHS_DARK.ewok : GLYPHS.ewok);
			bindProp(__nsh_hv2, "style", () => ({
				width: b.glyph,
				height: b.glyph
			}));
			return __nsh_hv2;
		})() : (() => {
			const __nsh_hv3 = element("text");
			bindProp(__nsh_hv3, "style", () => ({
				fontSize: b.fontSize,
				fontWeight: spec.bold ? "bold" : "normal",
				color: barColors().text
			}));
			insert(__nsh_hv3, () => spec.id === "app" ? appName() : spec.label);
			return __nsh_hv3;
		})());
		append(__nsh_hv0, __nsh_hv1);
		return __nsh_hv0;
	})();
	return [component(Window, {
		id: "menubar",
		kind: "panel",
		frame: "none",
		get defaultPosition() {
			return {
				x: props.area.x,
				y: props.area.y
			};
		},
		get defaultSize() {
			return {
				width: props.area.width,
				height: b.height
			};
		},
		transparent: true,
		focusable: false,
		movable: false,
		resizable: false,
		taskbar: false,
		closable: false,
		get children() {
			return (() => {
				const __nsh_hv4 = element("view");
				bindProp(__nsh_hv4, "style", () => ({
					flex: 1,
					flexDirection: "row",
					alignItems: "center",
					paddingHorizontal: b.padX - b.titlePadX,
					gap: b.gap,
					backgroundColor: barColors().bg
				}));
				const __nsh_hv5 = clone(__nsh_ht0$2);
				const __nsh_hv6 = element("view");
				bindProp(__nsh_hv6, "style", () => ({
					flexDirection: "row",
					alignItems: "center",
					gap: 14,
					paddingRight: b.titlePadX
				}));
				const __nsh_hv7 = element("text");
				bindProp(__nsh_hv7, "style", () => ({
					fontSize: b.fontSize,
					color: barColors().text
				}));
				insert(__nsh_hv7, () => `${fps()} fps`);
				const __nsh_hv8 = element("image");
				bindProp(__nsh_hv8, "src", () => barColors().isPixel ? GLYPHS_GREEN.battery : barColors().isLight ? GLYPHS_DARK.battery : GLYPHS.battery);
				bindProp(__nsh_hv8, "style", () => ({
					width: b.glyph + 6,
					height: b.glyph + 6
				}));
				const __nsh_hv9 = element("image");
				bindProp(__nsh_hv9, "src", () => barColors().isPixel ? GLYPHS_GREEN.wifi : barColors().isLight ? GLYPHS_DARK.wifi : GLYPHS.wifi);
				bindProp(__nsh_hv9, "style", () => ({
					width: b.glyph,
					height: b.glyph
				}));
				const __nsh_hv10 = element("image");
				bindProp(__nsh_hv10, "src", () => barColors().isPixel ? GLYPHS_GREEN.search : barColors().isLight ? GLYPHS_DARK.search : GLYPHS.search);
				bindProp(__nsh_hv10, "style", () => ({
					width: b.glyph,
					height: b.glyph
				}));
				const __nsh_hv11 = element("view");
				prop(__nsh_hv11, "accessible", true);
				prop(__nsh_hv11, "role", "button");
				prop(__nsh_hv11, "accessibilityLabel", "Control Center");
				prop(__nsh_hv11, "onPressDown", () => {
					opened.set(null);
					props.onToggleControlCenter?.();
				});
				prop(__nsh_hv11, "onMouseEnter", () => hoveredId.set("control-center"));
				prop(__nsh_hv11, "onMouseLeave", () => {
					if (hoveredId() === "control-center") hoveredId.set(null);
				});
				bindProp(__nsh_hv11, "style", () => ({
					paddingHorizontal: 6,
					paddingVertical: 3,
					borderRadius: b.titleRadius,
					backgroundColor: props.controlCenterOpen?.() ? barColors().titleOpen : hoveredId() === "control-center" ? barColors().titleHover : "transparent",
					alignItems: "center",
					justifyContent: "center"
				}));
				const __nsh_hv12 = element("image");
				bindProp(__nsh_hv12, "src", () => barColors().isPixel ? GLYPHS_GREEN.controls : barColors().isLight ? GLYPHS_DARK.controls : GLYPHS.controls);
				bindProp(__nsh_hv12, "style", () => ({
					width: b.glyph,
					height: b.glyph
				}));
				append(__nsh_hv11, __nsh_hv12);
				const __nsh_hv13 = element("text");
				bindProp(__nsh_hv13, "style", () => ({
					fontSize: b.fontSize,
					color: barColors().text
				}));
				insert(__nsh_hv13, () => clock());
				append(__nsh_hv6, __nsh_hv7);
				append(__nsh_hv6, __nsh_hv8);
				append(__nsh_hv6, __nsh_hv9);
				append(__nsh_hv6, __nsh_hv10);
				append(__nsh_hv6, __nsh_hv11);
				append(__nsh_hv6, __nsh_hv13);
				append(__nsh_hv4, __nsh_hv5);
				append(__nsh_hv4, __nsh_hv6);
				insert(__nsh_hv4, each(() => menus, (spec) => title(spec())), __nsh_hv5);
				return __nsh_hv4;
			})();
		}
	}), each(() => menus, (spec) => cond(() => opened() === spec().id, () => component(MenuWindow, {
		get spec() {
			return spec();
		},
		get at() {
			return popupPos(spec());
		},
		onClose: (byDismiss) => close(spec().id, byDismiss)
	})))];
}

//#endregion
//#region About.tsx
const __nsh_ht0$1 = template(["view", { style: { flex: 1 } }]);
function About(props) {
	const tok = () => tokens();
	const syncBackdrop = () => {
		if (!props.open) return;
		const t = tok();
		setWindowBackdrop("about", {
			style: t["--backdrop-style"],
			radius: t["--backdrop-radius"],
			tint: t["--backdrop-tint"],
			cornerRadius: t["--win-radius"]
		});
	};
	let openTimer = null;
	effect(() => {
		const t = tok();
		if (!props.open) return;
		setWindowBackdrop("about", {
			style: t["--backdrop-style"],
			radius: t["--backdrop-radius"],
			tint: t["--backdrop-tint"],
			cornerRadius: t["--win-radius"]
		});
		if (openTimer) clearTimeout(openTimer);
		openTimer = setTimeout(syncBackdrop, 25);
	});
	cleanup(() => {
		if (openTimer) clearTimeout(openTimer);
	});
	const row = (label, value, last = false) => (() => {
		const __nsh_hv0 = element("view");
		bindProp(__nsh_hv0, "style", () => ({
			flexDirection: "row",
			alignItems: "center",
			paddingVertical: 7,
			gap: 14,
			borderBottomWidth: last ? 0 : 1,
			borderBottomColor: tok()["--border-hairline"]
		}));
		const __nsh_hv1 = element("text");
		prop(__nsh_hv1, "numberOfLines", 1);
		bindProp(__nsh_hv1, "style", () => ({
			width: 112,
			fontSize: 12,
			color: tok()["--text-secondary"],
			textAlign: "right"
		}));
		insert(__nsh_hv1, label);
		const __nsh_hv2 = element("text");
		prop(__nsh_hv2, "numberOfLines", 1);
		bindProp(__nsh_hv2, "style", () => ({
			flex: 1,
			fontSize: 12,
			color: tok()["--text-primary"]
		}));
		insert(__nsh_hv2, () => value());
		append(__nsh_hv0, __nsh_hv1);
		append(__nsh_hv0, __nsh_hv2);
		return __nsh_hv0;
	})();
	const screen = () => {
		const d = display();
		if (d === null) return "—";
		const pw = d.physicalWidth ?? d.width;
		const ph = d.physicalHeight ?? d.height;
		const sc = d.scale ?? 1;
		return sc !== 1 ? `${pw} × ${ph} · ${d.width} × ${d.height} pt @${sc}x` : `${d.width} × ${d.height} px`;
	};
	const safeArea = () => {
		const d = display();
		if (d === null) return "—";
		return `${d.safe.width} × ${d.safe.height} pt`;
	};
	const windowStats = () => {
		const apps = windows().filter((w) => !isShellAppId(w.app)).length;
		return apps === 0 ? "Desktop Shell active" : `${apps} running app${apps === 1 ? "" : "s"}`;
	};
	const appearanceLabel = () => `${themeDisplayName(prefs().theme)} · Sarasa Mono SC`;
	return component(Window, {
		id: "about",
		kind: "dialog",
		title: "About EwokOS",
		get open() {
			return props.open;
		},
		onOpenChange: ({ open }) => props.onOpenChange(open),
		defaultSize: {
			width: 480,
			height: 420
		},
		defaultPosition: "center",
		transparent: true,
		resizable: false,
		minimizable: false,
		maximizable: false,
		closeOnEscape: true,
		get children() {
			return cond(() => props.open, () => (() => {
				const __nsh_hv3 = element("view");
				bindProp(__nsh_hv3, "style", () => ({
					flex: 1,
					paddingHorizontal: 24,
					paddingTop: 18,
					paddingBottom: 14,
					backgroundColor: tok()["--bg-window"],
					flexDirection: "column"
				}));
				const __nsh_hv4 = element("view");
				prop(__nsh_hv4, "style", {
					alignItems: "center",
					gap: 4,
					paddingBottom: 14
				});
				const __nsh_hv5 = element("view");
				bindProp(__nsh_hv5, "style", () => ({
					width: 52,
					height: 52,
					borderRadius: 13,
					alignItems: "center",
					justifyContent: "center",
					backgroundColor: tok()["--bg-surface"],
					borderWidth: 1,
					borderColor: tok()["--border-control"]
				}));
				const __nsh_hv6 = element("image");
				bindProp(__nsh_hv6, "src", () => tok()["--is-pixel"] ? GLYPHS_GREEN.ewok : tok()["--is-light"] ? GLYPHS_DARK.ewok : GLYPHS.ewok);
				prop(__nsh_hv6, "style", {
					width: 34,
					height: 34
				});
				append(__nsh_hv5, __nsh_hv6);
				const __nsh_hv7 = element("text");
				bindProp(__nsh_hv7, "style", () => ({
					fontSize: 19,
					fontWeight: "bold",
					color: tok()["--text-primary"],
					marginTop: 4
				}));
				const __nsh_hv8 = text("EwokOS");
				append(__nsh_hv7, __nsh_hv8);
				const __nsh_hv9 = element("text");
				bindProp(__nsh_hv9, "style", () => ({
					fontSize: 12,
					color: tok()["--text-secondary"]
				}));
				const __nsh_hv10 = text("Desktop Environment · Version 1.2 (AArch64)");
				append(__nsh_hv9, __nsh_hv10);
				append(__nsh_hv4, __nsh_hv5);
				append(__nsh_hv4, __nsh_hv7);
				append(__nsh_hv4, __nsh_hv9);
				const __nsh_hv11 = element("view");
				bindProp(__nsh_hv11, "style", () => ({
					paddingHorizontal: 14,
					paddingVertical: 2,
					borderRadius: 10,
					backgroundColor: tok()["--bg-card"],
					borderWidth: 1,
					borderColor: tok()["--border-hairline"]
				}));
				insert(__nsh_hv11, [
					() => row("Operating System", () => "EwokOS Microkernel (POSIX-like)"),
					() => row("Architecture", () => "ARM64 / AArch64 (QEMU virt)"),
					() => row("Compositor", () => "deskd · Desk Protocol v1.2"),
					() => row("UI Runtime", () => "NSH Runtime · Direct /dev/desk"),
					() => row("Display", screen),
					() => row("Safe Area", safeArea),
					() => row("Windows", windowStats),
					() => row("Appearance", appearanceLabel, true)
				]);
				const __nsh_hv12 = clone(__nsh_ht0$1);
				const __nsh_hv13 = element("view");
				prop(__nsh_hv13, "style", {
					alignItems: "center",
					paddingTop: 10
				});
				const __nsh_hv14 = element("text");
				bindProp(__nsh_hv14, "style", () => ({
					fontSize: 11,
					color: tok()["--text-muted"]
				}));
				const __nsh_hv15 = text("© 2026 EwokOS Desktop Project · Open Source");
				append(__nsh_hv14, __nsh_hv15);
				append(__nsh_hv13, __nsh_hv14);
				append(__nsh_hv3, __nsh_hv4);
				append(__nsh_hv3, __nsh_hv11);
				append(__nsh_hv3, __nsh_hv12);
				append(__nsh_hv3, __nsh_hv13);
				return __nsh_hv3;
			})());
		}
	});
}

//#endregion
//#region config.ts
const CONFIG_PATH = "/etc/desk/shell.json";
const nshApp = (id, label, appPath) => ({
	id,
	label,
	icon: id,
	app: "/bin/nsh",
	args: [
		"--app-id",
		id,
		appPath
	],
	appId: id,
	section: "apps"
});
const DEFAULT_CONFIG = {
	wallpaper: {
		image: "/usr/system/wallpapers/starwars.jpg",
		fit: "cover"
	},
	desktop: {
		title: "EwokOS",
		subtitle: "A long time ago in a galaxy far, far away…"
	},
	dock: [
		nshApp("finder", "Finder", "/apps/finder"),
		nshApp("terminal", "Terminal", "/apps/terminal"),
		nshApp("hello", "Hello", "/apps/hello"),
		{
			id: "taskmgr",
			label: "Task Manager",
			icon: "taskmgr",
			app: "/bin/taskmgr",
			args: [],
			appId: "taskmgr",
			section: "apps"
		}
	]
};
const basename = (path) => path.slice(path.lastIndexOf("/") + 1);
const strings = (v) => Array.isArray(v) && v.every((s) => typeof s === "string") ? v : null;
const text$1 = (v, fallback) => typeof v === "string" && v !== "" ? v : fallback;
function dockItem(raw) {
	const app = raw.app;
	if (typeof app !== "string" || !app.startsWith("/")) return null;
	const label = text$1(raw.label, basename(app));
	const id = text$1(raw.id, label.toLowerCase());
	return {
		id,
		label,
		icon: text$1(raw.icon, id),
		app,
		args: strings(raw.args) ?? [],
		appId: text$1(raw.appId, basename(app)),
		title: typeof raw.title === "string" ? raw.title : void 0,
		section: raw.section === "end" ? "end" : "apps"
	};
}
function parseConfig(json) {
	const raw = JSON.parse(json);
	const items = raw.dock?.items;
	const dock = Array.isArray(items) ? items.map(dockItem).filter((i) => i !== null) : null;
	const wp = raw.wallpaper;
	return {
		wallpaper: wp === null ? null : typeof wp?.image === "string" ? {
			image: wp.image,
			fit: wp.fit === "contain" || wp.fit === "fill" ? wp.fit : "cover"
		} : DEFAULT_CONFIG.wallpaper,
		desktop: {
			title: text$1(raw.desktop?.title, DEFAULT_CONFIG.desktop.title),
			subtitle: typeof raw.desktop?.subtitle === "string" ? raw.desktop.subtitle : DEFAULT_CONFIG.desktop.subtitle
		},
		dock: dock && dock.length > 0 ? dock : DEFAULT_CONFIG.dock
	};
}
/** The configuration on the device, or the defaults when it is missing or bad. */
async function loadConfig() {
	try {
		const file = await readText(CONFIG_PATH);
		if (!file.ok || file.text === void 0) return DEFAULT_CONFIG;
		return parseConfig(file.text);
	} catch (error) {
		console.warn(`shell: ${CONFIG_PATH}: ${error.message}; using defaults`);
		return DEFAULT_CONFIG;
	}
}
function shortAppId(id) {
	const dot = id.lastIndexOf(".");
	return (dot >= 0 ? id.slice(dot + 1) : id).toLowerCase();
}
function matches(item, win) {
	return (win.app === item.appId || shortAppId(win.app) === shortAppId(item.appId)) && (item.title === void 0 || win.title === item.title);
}

//#endregion
//#region ControlCenter.tsx
const CC_WIN_ID = "control-center";
function computeDesktopControlCenterBounds(area) {
	const width = Math.min(336, Math.max(296, area.width - 20));
	return {
		x: Math.max(area.x + 8, area.x + area.width - width - 10),
		y: area.y + theme.menuBar.height + 6,
		width,
		height: 318
	};
}
const svgIcon$1 = (inner, color) => `data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="${color}" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round">${inner}</svg>`)}`;
const iconWifi = (c) => svgIcon$1(`<path d="M3 8.8a13.5 13.5 0 0 1 18 0"/><path d="M6.3 12.2a8.8 8.8 0 0 1 11.4 0"/><path d="M9.6 15.6a4.2 4.2 0 0 1 4.8 0"/><circle cx="12" cy="19" r="1.3" fill="${c}" stroke="none"/>`, c);
const iconBluetooth = (c) => svgIcon$1(`<path d="m7 7 10 10-5 5V2l5 5L7 17"/>`, c);
const iconAirDrop = (c) => svgIcon$1(`<path d="M5.6 17.5a8.5 8.5 0 1 1 12.8 0"/><path d="M8.3 15.1a5 5 0 1 1 7.4 0"/><circle cx="12" cy="12" r="1.5" fill="${c}" stroke="none"/>`, c);
const iconKeyboard = (c) => svgIcon$1(`<rect x="2.5" y="5.5" width="19" height="13" rx="2.4"/><path d="M6 9.5h1.5M10 9.5h1.5M14 9.5h1.5M17.5 9.5h.5M6 12.8h1.5M10 12.8h1.5M14 12.8h1.5M17.5 12.8h.5M7.5 16h9"/>`, c);
const iconAppearance = (c) => svgIcon$1(`<circle cx="12" cy="12" r="8"/><path d="M12 4a8 8 0 0 1 0 16z" fill="${c}" stroke="none"/>`, c);
const iconSun = (c) => svgIcon$1(`<circle cx="12" cy="12" r="4" fill="${c}" stroke="none"/><path d="M12 2.5v2.2M12 19.3v2.2M4.9 4.9l1.6 1.6M17.5 17.5l1.6 1.6M2.5 12h2.2M19.3 12h2.2M4.9 19.1l1.6-1.6M17.5 6.5l1.6-1.6"/>`, c);
const iconVolume = (c) => svgIcon$1(`<path d="M11 5 6 9H3v6h3l5 4z" fill="${c}" stroke="none"/><path d="M15.5 8.5a5 5 0 0 1 0 7"/><path d="M18.6 6a8.8 8.8 0 0 1 0 12"/>`, c);
const iconSettings = (c) => svgIcon$1(`<circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.6 1.6 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.6 1.6 0 0 0-1.8-.3 1.6 1.6 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.6 1.6 0 0 0-1-1.5 1.6 1.6 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.6 1.6 0 0 0 .3-1.8 1.6 1.6 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.6 1.6 0 0 0 1.5-1 1.6 1.6 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.6 1.6 0 0 0 1.8.3h.1a1.6 1.6 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.6 1.6 0 0 0 1 1.5 1.6 1.6 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.6 1.6 0 0 0-.3 1.8v.1a1.6 1.6 0 0 0 1.5 1H21a2 2 0 1 1 0 4h-.1a1.6 1.6 0 0 0-1.5 1z"/>`, c);
const iconActivity = (c) => svgIcon$1(`<path d="M3 12h4l2.5-6 4.5 12 2.5-6H21"/>`, c);
function readLocalX(ev) {
	if (ev?.position && typeof ev.position.x === "number") return ev.position.x;
	const t0 = ev?.touches?.[0];
	if (t0?.position && typeof t0.position.x === "number") return t0.position.x;
	return null;
}
function ControlCenter(props) {
	const wifiOn = signal(true);
	const btOn = signal(true);
	const airDropOn = signal(true);
	const brightness = signal(.8);
	const volume = signal(.72);
	let activeSlider = null;
	const isLight = () => tokens()["--is-light"];
	const isPixel = () => tokens()["--is-pixel"];
	const bounds = () => {
		return computeDesktopControlCenterBounds(display()?.safe ?? props.area());
	};
	let lastKey = "";
	let ccTimer = null;
	const syncCcWindow = () => {
		if (!props.open()) return;
		const b = bounds();
		const k = `${b.x},${b.y},${b.width},${b.height}`;
		if (k !== lastKey) {
			lastKey = k;
			Window.get(CC_WIN_ID)?.setBounds({
				origin: {
					x: b.x,
					y: b.y
				},
				size: {
					width: b.width,
					height: b.height
				}
			});
		}
		setWindowBackdrop(CC_WIN_ID, {
			style: isPixel() ? "none" : "acrylic",
			radius: 22,
			tint: isLight() ? 955183864 : 1209671208,
			cornerRadius: 20
		});
	};
	effect(() => {
		if (!props.open()) {
			lastKey = "";
			if (ccTimer) {
				clearTimeout(ccTimer);
				ccTimer = null;
			}
			return;
		}
		syncCcWindow();
		if (ccTimer) clearTimeout(ccTimer);
		ccTimer = setTimeout(() => {
			ccTimer = null;
			lastKey = "";
			syncCcWindow();
		}, 24);
	});
	cleanup(() => {
		if (ccTimer) clearTimeout(ccTimer);
	});
	const panelBg = () => isPixel() ? "rgba(2, 16, 6, 0.94)" : isLight() ? "rgba(240, 244, 250, 0.88)" : "rgba(30, 34, 44, 0.86)";
	const panelBorder = () => isPixel() ? "rgba(0, 255, 65, 0.40)" : isLight() ? "rgba(15, 23, 42, 0.12)" : "rgba(255, 255, 255, 0.16)";
	const cardBg = () => isPixel() ? "rgba(6, 36, 14, 0.90)" : isLight() ? "rgba(255, 255, 255, 0.78)" : "rgba(255, 255, 255, 0.11)";
	const circleOffBg = () => isPixel() ? "rgba(0, 255, 65, 0.14)" : isLight() ? "rgba(15, 23, 42, 0.10)" : "rgba(255, 255, 255, 0.16)";
	const fg = () => isPixel() ? "#00FF41" : isLight() ? "#0F172A" : "#FFFFFF";
	const muted = () => isPixel() ? "rgba(0, 255, 65, 0.62)" : isLight() ? "rgba(15, 23, 42, 0.56)" : "rgba(255, 255, 255, 0.60)";
	const accentBlue = () => isPixel() ? "#00FF41" : "#0A84FF";
	const sliderTrack = () => isPixel() ? "rgba(4, 28, 10, 0.94)" : isLight() ? "rgba(15, 23, 42, 0.12)" : "rgba(255, 255, 255, 0.16)";
	const toggleAppearance = () => {
		const nextTheme = isLight() ? "macos-dark" : "apple-light";
		const nextScheme = isLight() ? "dark" : "light";
		mergePrefs({ theme: nextTheme });
		host.call("ewok.settings.broadcast", {
			theme: nextTheme,
			colorScheme: nextScheme
		}).catch(() => {});
	};
	const settingsItem = () => props.dock.find((i) => i.id === "settings");
	const taskmgrItem = () => props.dock.find((i) => i.id === "taskmgr");
	const SLIDER_W = 280;
	const updateSlider = (which, ev) => {
		const lx = readLocalX(ev);
		if (lx === null) return;
		const ratio = Math.max(.05, Math.min(1, lx / SLIDER_W));
		if (which === "brightness") brightness.set(ratio);
		else volume.set(ratio);
	};
	const connRow = (label, sub, active, icon, onPress) => (() => {
		const __nsh_hv0 = element("view");
		prop(__nsh_hv0, "accessible", true);
		prop(__nsh_hv0, "role", "button");
		prop(__nsh_hv0, "accessibilityLabel", label);
		prop(__nsh_hv0, "style", {
			flexDirection: "row",
			alignItems: "center",
			gap: 9,
			paddingVertical: 2
		});
		prop(__nsh_hv0, "onPress", onPress);
		const __nsh_hv1 = element("view");
		bindProp(__nsh_hv1, "style", () => ({
			width: 30,
			height: 30,
			borderRadius: 15,
			backgroundColor: active() ? accentBlue() : circleOffBg(),
			alignItems: "center",
			justifyContent: "center"
		}));
		const __nsh_hv2 = element("image");
		bindProp(__nsh_hv2, "src", () => icon(active() ? isPixel() ? "#021006" : "#FFFFFF" : fg()));
		prop(__nsh_hv2, "style", {
			width: 15,
			height: 15
		});
		append(__nsh_hv1, __nsh_hv2);
		const __nsh_hv3 = element("view");
		prop(__nsh_hv3, "style", {
			flex: 1,
			minWidth: 0
		});
		const __nsh_hv4 = element("text");
		prop(__nsh_hv4, "numberOfLines", 1);
		bindProp(__nsh_hv4, "style", () => ({
			fontSize: 12,
			fontWeight: "600",
			color: fg()
		}));
		insert(__nsh_hv4, label);
		const __nsh_hv5 = element("text");
		prop(__nsh_hv5, "numberOfLines", 1);
		bindProp(__nsh_hv5, "style", () => ({
			fontSize: 10,
			color: muted()
		}));
		insert(__nsh_hv5, () => sub());
		append(__nsh_hv3, __nsh_hv4);
		append(__nsh_hv3, __nsh_hv5);
		append(__nsh_hv0, __nsh_hv1);
		append(__nsh_hv0, __nsh_hv3);
		return __nsh_hv0;
	})();
	return component(Window, {
		id: CC_WIN_ID,
		get open() {
			return props.open();
		},
		kind: "popup",
		frame: "none",
		get defaultPosition() {
			return {
				x: bounds().x,
				y: bounds().y
			};
		},
		get defaultSize() {
			return {
				width: bounds().width,
				height: bounds().height
			};
		},
		transparent: true,
		focusable: false,
		movable: false,
		resizable: false,
		taskbar: false,
		closable: false,
		onOpenChange: ({ open }) => {
			if (!open) props.onClose(true);
		},
		get children() {
			return cond(() => props.open(), () => (() => {
				const __nsh_hv6 = element("view");
				prop(__nsh_hv6, "accessible", true);
				prop(__nsh_hv6, "accessibilityLabel", "Control Center");
				bindProp(__nsh_hv6, "style", () => ({
					width: bounds().width,
					height: bounds().height,
					borderRadius: 20,
					backgroundColor: panelBg(),
					borderWidth: 1,
					borderColor: panelBorder(),
					padding: 12,
					gap: 10,
					flexDirection: "column"
				}));
				prop(__nsh_hv6, "onMouseUp", () => {
					activeSlider = null;
				});
				const __nsh_hv7 = element("view");
				prop(__nsh_hv7, "style", {
					flexDirection: "row",
					gap: 10,
					height: 132
				});
				const __nsh_hv8 = element("view");
				bindProp(__nsh_hv8, "style", () => ({
					flex: 1,
					borderRadius: 15,
					backgroundColor: cardBg(),
					paddingHorizontal: 10,
					paddingVertical: 10,
					justifyContent: "space-between"
				}));
				insert(__nsh_hv8, [
					() => connRow("Wi-Fi", () => wifiOn() ? "EwokNet-5G" : "Off", wifiOn, iconWifi, () => wifiOn.set(!wifiOn())),
					() => connRow("Bluetooth", () => btOn() ? "On" : "Off", btOn, iconBluetooth, () => btOn.set(!btOn())),
					() => connRow("AirDrop", () => airDropOn() ? "Contacts Only" : "Off", airDropOn, iconAirDrop, () => airDropOn.set(!airDropOn()))
				]);
				const __nsh_hv9 = element("view");
				prop(__nsh_hv9, "style", {
					flex: 1,
					gap: 10,
					justifyContent: "space-between"
				});
				const __nsh_hv10 = element("view");
				prop(__nsh_hv10, "accessible", true);
				prop(__nsh_hv10, "role", "button");
				prop(__nsh_hv10, "accessibilityLabel", "Virtual Keyboard");
				bindProp(__nsh_hv10, "style", () => ({
					flex: 1,
					borderRadius: 15,
					backgroundColor: props.keyboardOpen() ? isPixel() ? "#00FF41" : "rgba(255, 255, 255, 0.94)" : cardBg(),
					paddingHorizontal: 11,
					flexDirection: "row",
					alignItems: "center",
					gap: 9
				}));
				prop(__nsh_hv10, "onPress", () => {
					const willOpen = !props.keyboardOpen();
					props.onToggleKeyboard();
					if (willOpen) props.onClose(false);
				});
				const __nsh_hv11 = element("view");
				bindProp(__nsh_hv11, "style", () => ({
					width: 32,
					height: 32,
					borderRadius: 16,
					backgroundColor: props.keyboardOpen() ? isPixel() ? "#021006" : "#0A84FF" : circleOffBg(),
					alignItems: "center",
					justifyContent: "center"
				}));
				const __nsh_hv12 = element("image");
				bindProp(__nsh_hv12, "src", () => iconKeyboard(props.keyboardOpen() ? isPixel() ? "#00FF41" : "#FFFFFF" : fg()));
				prop(__nsh_hv12, "style", {
					width: 17,
					height: 17
				});
				append(__nsh_hv11, __nsh_hv12);
				const __nsh_hv13 = element("view");
				prop(__nsh_hv13, "style", {
					flex: 1,
					minWidth: 0
				});
				const __nsh_hv14 = element("text");
				prop(__nsh_hv14, "numberOfLines", 1);
				bindProp(__nsh_hv14, "style", () => ({
					fontSize: 12,
					fontWeight: "600",
					color: props.keyboardOpen() ? "#0F172A" : fg()
				}));
				const __nsh_hv15 = text("Keyboard");
				append(__nsh_hv14, __nsh_hv15);
				const __nsh_hv16 = element("text");
				prop(__nsh_hv16, "numberOfLines", 1);
				bindProp(__nsh_hv16, "style", () => ({
					fontSize: 10,
					fontWeight: "500",
					color: props.keyboardOpen() ? "#475569" : muted()
				}));
				insert(__nsh_hv16, () => props.keyboardOpen() ? "On" : "Off");
				append(__nsh_hv13, __nsh_hv14);
				append(__nsh_hv13, __nsh_hv16);
				append(__nsh_hv10, __nsh_hv11);
				append(__nsh_hv10, __nsh_hv13);
				const __nsh_hv17 = element("view");
				prop(__nsh_hv17, "accessible", true);
				prop(__nsh_hv17, "role", "button");
				bindProp(__nsh_hv17, "accessibilityLabel", () => isLight() ? "Switch to Dark Mode" : "Switch to Light Mode");
				bindProp(__nsh_hv17, "style", () => ({
					flex: 1,
					borderRadius: 15,
					backgroundColor: cardBg(),
					paddingHorizontal: 11,
					flexDirection: "row",
					alignItems: "center",
					gap: 9
				}));
				prop(__nsh_hv17, "onPress", toggleAppearance);
				const __nsh_hv18 = element("view");
				bindProp(__nsh_hv18, "style", () => ({
					width: 32,
					height: 32,
					borderRadius: 16,
					backgroundColor: isLight() ? accentBlue() : circleOffBg(),
					alignItems: "center",
					justifyContent: "center"
				}));
				const __nsh_hv19 = element("image");
				bindProp(__nsh_hv19, "src", () => iconAppearance(isLight() ? "#FFFFFF" : fg()));
				prop(__nsh_hv19, "style", {
					width: 17,
					height: 17
				});
				append(__nsh_hv18, __nsh_hv19);
				const __nsh_hv20 = element("view");
				prop(__nsh_hv20, "style", {
					flex: 1,
					minWidth: 0
				});
				const __nsh_hv21 = element("text");
				prop(__nsh_hv21, "numberOfLines", 1);
				bindProp(__nsh_hv21, "style", () => ({
					fontSize: 12,
					fontWeight: "600",
					color: fg()
				}));
				insert(__nsh_hv21, () => isLight() ? "Light Mode" : "Dark Mode");
				const __nsh_hv22 = element("text");
				prop(__nsh_hv22, "numberOfLines", 1);
				bindProp(__nsh_hv22, "style", () => ({
					fontSize: 10,
					color: muted()
				}));
				const __nsh_hv23 = text("Appearance");
				append(__nsh_hv22, __nsh_hv23);
				append(__nsh_hv20, __nsh_hv21);
				append(__nsh_hv20, __nsh_hv22);
				append(__nsh_hv17, __nsh_hv18);
				append(__nsh_hv17, __nsh_hv20);
				append(__nsh_hv9, __nsh_hv10);
				append(__nsh_hv9, __nsh_hv17);
				append(__nsh_hv7, __nsh_hv8);
				append(__nsh_hv7, __nsh_hv9);
				const __nsh_hv24 = element("view");
				bindProp(__nsh_hv24, "style", () => ({
					borderRadius: 15,
					backgroundColor: cardBg(),
					paddingHorizontal: 12,
					paddingVertical: 9,
					gap: 6
				}));
				const __nsh_hv25 = element("text");
				bindProp(__nsh_hv25, "style", () => ({
					fontSize: 11,
					fontWeight: "600",
					color: fg()
				}));
				const __nsh_hv26 = text("Display");
				append(__nsh_hv25, __nsh_hv26);
				const __nsh_hv27 = element("view");
				prop(__nsh_hv27, "accessible", true);
				prop(__nsh_hv27, "role", "button");
				bindProp(__nsh_hv27, "accessibilityLabel", () => `Brightness ${Math.round(brightness() * 100)}%`);
				bindProp(__nsh_hv27, "style", () => ({
					height: 22,
					borderRadius: 11,
					backgroundColor: sliderTrack(),
					overflow: "hidden",
					flexDirection: "row",
					alignItems: "center"
				}));
				prop(__nsh_hv27, "onPressDown", (ev) => {
					activeSlider = "brightness";
					updateSlider("brightness", ev);
				});
				prop(__nsh_hv27, "onMouseMove", (ev) => {
					if (activeSlider === "brightness") updateSlider("brightness", ev);
				});
				prop(__nsh_hv27, "onPressUp", () => {
					activeSlider = null;
				});
				const __nsh_hv28 = element("view");
				bindProp(__nsh_hv28, "style", () => ({
					width: `${Math.round(brightness() * 100)}%`,
					height: 22,
					borderRadius: 11,
					backgroundColor: isPixel() ? "#00FF41" : "#FFFFFF"
				}));
				const __nsh_hv29 = element("view");
				prop(__nsh_hv29, "style", {
					position: "absolute",
					left: 6
				});
				const __nsh_hv30 = element("image");
				bindProp(__nsh_hv30, "src", () => iconSun(isPixel() ? "#021006" : "#475569"));
				prop(__nsh_hv30, "style", {
					width: 13,
					height: 13
				});
				append(__nsh_hv29, __nsh_hv30);
				append(__nsh_hv27, __nsh_hv28);
				append(__nsh_hv27, __nsh_hv29);
				append(__nsh_hv24, __nsh_hv25);
				append(__nsh_hv24, __nsh_hv27);
				const __nsh_hv31 = element("view");
				prop(__nsh_hv31, "style", {
					flexDirection: "row",
					gap: 10,
					flex: 1
				});
				const __nsh_hv32 = element("view");
				bindProp(__nsh_hv32, "style", () => ({
					flex: 1.6,
					borderRadius: 15,
					backgroundColor: cardBg(),
					paddingHorizontal: 12,
					paddingVertical: 9,
					justifyContent: "space-between"
				}));
				const __nsh_hv33 = element("text");
				bindProp(__nsh_hv33, "style", () => ({
					fontSize: 11,
					fontWeight: "600",
					color: fg()
				}));
				const __nsh_hv34 = text("Sound");
				append(__nsh_hv33, __nsh_hv34);
				const __nsh_hv35 = element("view");
				prop(__nsh_hv35, "accessible", true);
				prop(__nsh_hv35, "role", "button");
				bindProp(__nsh_hv35, "accessibilityLabel", () => `Volume ${Math.round(volume() * 100)}%`);
				bindProp(__nsh_hv35, "style", () => ({
					height: 22,
					borderRadius: 11,
					backgroundColor: sliderTrack(),
					overflow: "hidden",
					flexDirection: "row",
					alignItems: "center"
				}));
				prop(__nsh_hv35, "onPressDown", (ev) => {
					activeSlider = "volume";
					updateSlider("volume", ev);
				});
				prop(__nsh_hv35, "onMouseMove", (ev) => {
					if (activeSlider === "volume") updateSlider("volume", ev);
				});
				prop(__nsh_hv35, "onPressUp", () => {
					activeSlider = null;
				});
				const __nsh_hv36 = element("view");
				bindProp(__nsh_hv36, "style", () => ({
					width: `${Math.round(volume() * 100)}%`,
					height: 22,
					borderRadius: 11,
					backgroundColor: isPixel() ? "#00FF41" : "#FFFFFF"
				}));
				const __nsh_hv37 = element("view");
				prop(__nsh_hv37, "style", {
					position: "absolute",
					left: 6
				});
				const __nsh_hv38 = element("image");
				bindProp(__nsh_hv38, "src", () => iconVolume(isPixel() ? "#021006" : "#475569"));
				prop(__nsh_hv38, "style", {
					width: 13,
					height: 13
				});
				append(__nsh_hv37, __nsh_hv38);
				append(__nsh_hv35, __nsh_hv36);
				append(__nsh_hv35, __nsh_hv37);
				append(__nsh_hv32, __nsh_hv33);
				append(__nsh_hv32, __nsh_hv35);
				const __nsh_hv39 = element("view");
				prop(__nsh_hv39, "accessible", true);
				prop(__nsh_hv39, "role", "button");
				prop(__nsh_hv39, "accessibilityLabel", "Open Activity Monitor");
				bindProp(__nsh_hv39, "style", () => ({
					flex: .7,
					borderRadius: 15,
					backgroundColor: cardBg(),
					alignItems: "center",
					justifyContent: "center"
				}));
				prop(__nsh_hv39, "onPress", () => {
					props.onClose(false);
					const item = taskmgrItem();
					if (item) props.onLaunch(item);
				});
				const __nsh_hv40 = element("image");
				bindProp(__nsh_hv40, "src", () => iconActivity(fg()));
				prop(__nsh_hv40, "style", {
					width: 19,
					height: 19
				});
				append(__nsh_hv39, __nsh_hv40);
				const __nsh_hv41 = element("view");
				prop(__nsh_hv41, "accessible", true);
				prop(__nsh_hv41, "role", "button");
				prop(__nsh_hv41, "accessibilityLabel", "Open System Settings");
				bindProp(__nsh_hv41, "style", () => ({
					flex: .7,
					borderRadius: 15,
					backgroundColor: cardBg(),
					alignItems: "center",
					justifyContent: "center"
				}));
				prop(__nsh_hv41, "onPress", () => {
					props.onClose(false);
					const item = settingsItem();
					if (item) props.onLaunch(item);
				});
				const __nsh_hv42 = element("image");
				bindProp(__nsh_hv42, "src", () => iconSettings(fg()));
				prop(__nsh_hv42, "style", {
					width: 19,
					height: 19
				});
				append(__nsh_hv41, __nsh_hv42);
				append(__nsh_hv31, __nsh_hv32);
				append(__nsh_hv31, __nsh_hv39);
				append(__nsh_hv31, __nsh_hv41);
				append(__nsh_hv6, __nsh_hv7);
				append(__nsh_hv6, __nsh_hv24);
				append(__nsh_hv6, __nsh_hv31);
				return __nsh_hv6;
			})());
		}
	});
}

//#endregion
//#region Desktop.tsx
const DESKTOP_WINDOW = "desktop";
const t = theme.desktop;
const BACKDROPS = {
	"deep-space": {
		bg: "#090d16",
		glow: "#172544",
		text: "#F5F7FA",
		subtle: "#9AA6C0"
	},
	"aurora-night": {
		bg: "#071819",
		glow: "#134245",
		text: "#ECFDF5",
		subtle: "#86C5BA"
	},
	"silver-mist": {
		bg: "#E5EAF2",
		glow: "#CFD9EA",
		text: "#1D1D1F",
		subtle: "#515154"
	},
	"ocean-dusk": {
		bg: "#10162B",
		glow: "#2B2252",
		text: "#F4F3FF",
		subtle: "#B3AEDB"
	}
};
function Desktop(props) {
	const isPhoto = () => isPhotoWallpaper(prefs().wallpaperPreset);
	const bd = () => BACKDROPS[prefs().wallpaperPreset] ?? BACKDROPS["deep-space"];
	const fg = () => isPhoto() ? t.text : bd().text;
	const sub = () => isPhoto() ? t.subtle : bd().subtle;
	let lastW = props.display.width;
	let lastH = props.display.height;
	effect(() => {
		const d = display();
		if (!d || d.width === lastW && d.height === lastH) return;
		lastW = d.width;
		lastH = d.height;
		Window.get(DESKTOP_WINDOW)?.setBounds({
			origin: {
				x: 0,
				y: 0
			},
			size: {
				width: d.width,
				height: d.height
			}
		});
	});
	return component(Window, {
		id: DESKTOP_WINDOW,
		level: "desktopIcon",
		frame: "none",
		defaultPosition: {
			x: 0,
			y: 0
		},
		get defaultSize() {
			return {
				width: props.display.width,
				height: props.display.height
			};
		},
		focusable: false,
		movable: false,
		resizable: false,
		minimizable: false,
		maximizable: false,
		closable: false,
		taskbar: false,
		shadow: false,
		get children() {
			return (() => {
				const __nsh_hv0 = element("view");
				bindProp(__nsh_hv0, "style", () => ({
					flex: 1,
					alignItems: "center",
					justifyContent: "center",
					gap: 12,
					backgroundColor: isPhoto() ? "transparent" : bd().bg
				}));
				insert(__nsh_hv0, cond(() => prefs().showDesktopTitle, () => [(() => {
					const __nsh_hv1 = element("text");
					bindProp(__nsh_hv1, "style", () => ({
						fontSize: t.title,
						fontWeight: "bold",
						color: fg()
					}));
					insert(__nsh_hv1, () => prefs().desktopTitle || props.config.desktop.title);
					return __nsh_hv1;
				})(), cond(() => Boolean(prefs().desktopSubtitle), () => (() => {
					const __nsh_hv2 = element("text");
					bindProp(__nsh_hv2, "style", () => ({
						fontSize: t.subtitle,
						color: sub()
					}));
					insert(__nsh_hv2, () => prefs().desktopSubtitle);
					return __nsh_hv2;
				})())]));
				return __nsh_hv0;
			})();
		}
	});
}

//#endregion
//#region shared/AppIcon.tsx
function AppIconTile(props) {
	const s = () => props.size;
	const r = () => props.borderRadius ?? Math.round(props.size * .24);
	const inner = () => Math.max(12, Math.round(props.size * .6));
	return (() => {
		const __nsh_hv0 = element("view");
		bindProp(__nsh_hv0, "style", () => ({
			width: s(),
			height: s(),
			position: "relative",
			alignItems: "center",
			justifyContent: "center"
		}));
		insert(__nsh_hv0, [cond(() => Boolean(props.iconFile), () => [(() => {
			const __nsh_hv1 = element("image");
			bindProp(__nsh_hv1, "src", () => standardIconBackdrop(props.accent));
			bindProp(__nsh_hv1, "style", () => ({
				position: "absolute",
				top: 0,
				left: 0,
				width: s(),
				height: s()
			}));
			return __nsh_hv1;
		})(), (() => {
			const __nsh_hv2 = element("image");
			bindProp(__nsh_hv2, "src", () => props.iconFile ?? "");
			prop(__nsh_hv2, "resizeMode", "contain");
			bindProp(__nsh_hv2, "style", () => ({
				width: inner(),
				height: inner()
			}));
			return __nsh_hv2;
		})()]), cond(() => !props.iconFile, () => (() => {
			const __nsh_hv3 = element("image");
			bindProp(__nsh_hv3, "src", () => appIcon(props.icon, props.name));
			bindProp(__nsh_hv3, "style", () => ({
				width: s(),
				height: s(),
				borderRadius: r()
			}));
			return __nsh_hv3;
		})())]);
		return __nsh_hv0;
	})();
}

//#endregion
//#region Dock.tsx
const d = theme.dock;
/** How long an icon pulses after a launch with no window yet. */
const LAUNCH_MS = 8e3;
const TOOLTIP_H = 22;
const HOTSPOT_H = 8;
function measureTooltipWidth(label) {
	let w = 0;
	for (let i = 0; i < label.length; i++) w += label.charCodeAt(i) > 127 ? 12.2 : 6.2;
	return Math.max(44, Math.ceil(w) + 16);
}
const AUTO_HIDE_DELAY_MS = 450;
const SLIDE_ANIM_MS = 200;
function dockSize(leftCount, rightCount, maxWidth) {
	const n = leftCount + rightCount;
	const hasSep = leftCount > 0 && rightCount > 0;
	let width = d.padX * 2 + n * d.icon + Math.max(0, n - 1) * d.gap + (hasSep ? d.gap + 1 : 0);
	if (maxWidth !== void 0 && maxWidth > 0) width = Math.min(width, maxWidth);
	return {
		width,
		height: d.padY * 2 + d.icon + d.dotRow
	};
}
/** The newest window of `item`, preferring one that is not minimized. */
function windowOf(item, list) {
	let found = null;
	for (const w of list) {
		if (!matches(item, w)) continue;
		if (found === null || found.state === "minimized" || w.state !== "minimized") found = w;
	}
	return found;
}
function appEntryForWindow(w) {
	const appLow = (w.app || "").toLowerCase();
	const titleLow = (w.title || "").toLowerCase();
	return desktopApps().find((a) => a.id.toLowerCase() === appLow || a.shortId.toLowerCase() === appLow || a.icon.toLowerCase() === appLow || a.name.toLowerCase() === titleLow || a.shortId.toLowerCase() === titleLow);
}
function windowIconProps(w, items) {
	const pinned = items.find((i) => matches(i, w));
	if (pinned) return {
		icon: pinned.icon,
		name: pinned.label
	};
	const reg = appEntryForWindow(w);
	if (reg) return {
		icon: reg.icon,
		name: reg.name,
		iconFile: reg.iconFile,
		accent: reg.accent
	};
	return {
		icon: w.app,
		name: w.title || w.app
	};
}
function Dock(props) {
	const apps = props.items.filter((i) => i.section === "apps");
	const end = props.items.filter((i) => i.section === "end");
	const initialSize = dockSize(apps.length, end.length, props.area.width - 16);
	const launching = signal({});
	const hovered = signal(null);
	const itemCenterX = {};
	const dockMode = () => prefs().dockMode ?? "show";
	const dockMounted = signal(dockMode() === "show");
	let pointerInDock = false;
	let pointerInHotspot = false;
	let hideDelayTimer = null;
	let unmountTimer = null;
	let revealTimer = null;
	const clearDockTimers = () => {
		if (hideDelayTimer) {
			clearTimeout(hideDelayTimer);
			hideDelayTimer = null;
		}
		if (unmountTimer) {
			clearTimeout(unmountTimer);
			unmountTimer = null;
		}
		if (revealTimer) {
			clearTimeout(revealTimer);
			revealTimer = null;
		}
	};
	cleanup(clearDockTimers);
	const dt = () => resolveDockTheme(prefs());
	const syncBackdrop = () => {
		if (!dockMounted()) return;
		const c = dt();
		setWindowBackdrop("dock", {
			style: c.backdropStyle,
			radius: c.backdropRadius,
			tint: c.backdropTint,
			cornerRadius: d.radius
		});
	};
	effect(() => {
		syncBackdrop();
	});
	const initTimer = setTimeout(syncBackdrop, 30);
	cleanup(() => clearTimeout(initTimer));
	/** Running non-minimized windows that do not match any pinned Dock item. */
	const unpinnedRunning = () => windows().filter((w) => !isShellAppId(w.app) && w.state !== "minimized" && !props.items.some((item) => matches(item, w)));
	/** Every minimized window (pinned, unpinned, or dialog) shown in the right tray. */
	const minimizedWindows = () => windows().filter((w) => w.state === "minimized");
	const liveArea = () => display()?.safe ?? props.area;
	const currentSize = () => {
		return dockSize(apps.length + unpinnedRunning().length, minimizedWindows().length + end.length, liveArea().width - 16);
	};
	const dockOrigin = () => {
		const a = liveArea();
		const s = currentSize();
		return {
			x: a.x + Math.round((a.width - s.width) / 2),
			y: a.y + a.height - s.height - d.marginBottom
		};
	};
	const hotspotBounds = () => {
		const a = liveArea();
		return {
			x: a.x,
			y: a.y + a.height - HOTSPOT_H,
			width: a.width,
			height: HOTSPOT_H
		};
	};
	const slideOutOffset = () => currentSize().height + d.marginBottom + 24;
	const revealDock = () => {
		clearDockTimers();
		if (!dockMounted()) {
			dockMounted.set(true);
			const slideY = slideOutOffset();
			revealTimer = setTimeout(() => {
				revealTimer = null;
				syncBackdrop();
				setWindowTransform("dock", {
					tx: 0,
					ty: slideY,
					opacity: 0,
					durationMs: 0
				});
				setTimeout(() => {
					setWindowTransform("dock", {
						tx: 0,
						ty: 0,
						opacity: 255,
						durationMs: SLIDE_ANIM_MS,
						ease: "out"
					});
				}, 16);
			}, 24);
		} else setWindowTransform("dock", {
			tx: 0,
			ty: 0,
			opacity: 255,
			durationMs: SLIDE_ANIM_MS,
			ease: "out"
		});
	};
	const hideDockAnimated = () => {
		clearDockTimers();
		hovered.set(null);
		if (!dockMounted()) return;
		setWindowTransform("dock", {
			tx: 0,
			ty: slideOutOffset(),
			opacity: 0,
			durationMs: SLIDE_ANIM_MS,
			ease: "out"
		});
		unmountTimer = setTimeout(() => {
			unmountTimer = null;
			if (!pointerInDock && !pointerInHotspot && dockMode() !== "show") dockMounted.set(false);
		}, 220);
	};
	const scheduleAutoHide = () => {
		if (dockMode() !== "auto-hide") return;
		if (pointerInDock || pointerInHotspot) return;
		if (hideDelayTimer) clearTimeout(hideDelayTimer);
		hideDelayTimer = setTimeout(() => {
			hideDelayTimer = null;
			if (dockMode() === "auto-hide" && !pointerInDock && !pointerInHotspot) hideDockAnimated();
		}, AUTO_HIDE_DELAY_MS);
	};
	let prevMode = dockMode();
	effect(() => {
		const mode = dockMode();
		if (mode === prevMode) return;
		prevMode = mode;
		if (mode === "show") revealDock();
		else {
			pointerInDock = false;
			pointerInHotspot = false;
			hideDockAnimated();
		}
	});
	effect(() => {
		const list = windows();
		const cur = launching();
		const entries = Object.entries(cur);
		if (entries.length === 0) return;
		const left = Object.fromEntries(entries.filter(([id]) => {
			const item = props.items.find((it) => it.id === id);
			return item === void 0 || !list.some((w) => matches(item, w));
		}));
		if (Object.keys(left).length !== entries.length) launching.set(left);
	});
	const timer = setInterval(() => {
		const cur = launching();
		if (Object.keys(cur).length === 0) return;
		const now = Date.now();
		const left = Object.fromEntries(Object.entries(cur).filter(([, at]) => now - at < LAUNCH_MS));
		if (Object.keys(left).length !== Object.keys(cur).length) launching.set(left);
	}, 500);
	cleanup(() => clearInterval(timer));
	let lastX = props.area.x + Math.round((props.area.width - initialSize.width) / 2);
	let lastY = props.area.y + props.area.height - initialSize.height - d.marginBottom;
	let lastWidth = initialSize.width;
	let lastHeight = initialSize.height;
	effect(() => {
		const mounted = dockMounted();
		const s = currentSize();
		const { x, y } = dockOrigin();
		if (!mounted) {
			lastX = x;
			lastY = y;
			lastWidth = s.width;
			lastHeight = s.height;
			return;
		}
		if (x === lastX && y === lastY && s.width === lastWidth && s.height === lastHeight) return;
		lastX = x;
		lastY = y;
		lastWidth = s.width;
		lastHeight = s.height;
		Window.get("dock")?.setBounds({
			origin: {
				x,
				y
			},
			size: s
		});
	});
	let lastHotW = props.area.width;
	let lastHotY = props.area.y + props.area.height - HOTSPOT_H;
	effect(() => {
		if (dockMode() !== "auto-hide") return;
		const hb = hotspotBounds();
		if (hb.width === lastHotW && hb.y === lastHotY) return;
		lastHotW = hb.width;
		lastHotY = hb.y;
		Window.get("dock-hotspot")?.setBounds({
			origin: {
				x: hb.x,
				y: hb.y
			},
			size: {
				width: hb.width,
				height: hb.height
			}
		});
	});
	const tooltipBounds = () => {
		const h = hovered();
		const a = liveArea();
		const s = currentSize();
		const orig = dockOrigin();
		const tipW = h ? measureTooltipWidth(h.label) : 56;
		const cx = orig.x + (h ? itemCenterX[h.key] ?? s.width / 2 : s.width / 2);
		return {
			x: Math.max(a.x + 8, Math.min(a.x + a.width - tipW - 8, Math.round(cx - tipW / 2))),
			y: Math.max(a.y + 4, orig.y - TOOLTIP_H - d.tooltipGap),
			width: tipW,
			height: TOOLTIP_H
		};
	};
	effect(() => {
		if (!hovered()) return;
		const tb = tooltipBounds();
		Window.get("dock-tooltip")?.setBounds({
			origin: {
				x: tb.x,
				y: tb.y
			},
			size: {
				width: tb.width,
				height: tb.height
			}
		});
	});
	const startLaunch = (item) => {
		if (launching()[item.id] !== void 0) return;
		launching.set({
			...launching(),
			[item.id]: Date.now()
		});
		props.onLaunch(item).catch(() => {
			const { [item.id]: _, ...rest } = launching();
			launching.set(rest);
		});
	};
	const pressPinned = (item) => {
		const w = windowOf(item, windows());
		if (w !== null) {
			(w.state === "minimized" ? wm.restore(w.id) : wm.activate(w.id)).then((ok) => {
				if (!ok && windowOf(item, windows()) === null) startLaunch(item);
			});
			return;
		}
		startLaunch(item);
	};
	const setHover = (key, label) => hovered.set({
		key,
		label
	});
	const clearHover = (key) => {
		if (hovered()?.key === key) hovered.set(null);
	};
	const pinnedIcon = (item) => {
		const key = `app:${item.id}`;
		const running = () => windows().some((w) => matches(item, w));
		const pending = () => !running() && launching()[item.id] !== void 0;
		const isHovered = () => hovered()?.key === key;
		return (() => {
			const __nsh_hv0 = element("view");
			prop(__nsh_hv0, "onLayout", (e) => {
				itemCenterX[key] = e.bounds.origin.x + e.bounds.size.width / 2;
			});
			prop(__nsh_hv0, "onPress", () => pressPinned(item));
			prop(__nsh_hv0, "onMouseEnter", () => setHover(key, item.label));
			prop(__nsh_hv0, "onMouseLeave", () => clearHover(key));
			prop(__nsh_hv0, "role", "button");
			bindProp(__nsh_hv0, "accessibilityLabel", () => item.label);
			prop(__nsh_hv0, "class", "active:opacity-70");
			bindProp(__nsh_hv0, "style", () => ({
				position: "relative",
				width: d.icon,
				height: d.icon,
				alignItems: "center",
				justifyContent: "center"
			}));
			const __nsh_hv1 = element("view");
			bindProp(__nsh_hv1, "style", () => ({
				opacity: pending() ? .55 : 1,
				borderRadius: 20,
				backgroundColor: isHovered() ? dt().iconHover : "transparent"
			}));
			const __nsh_hv2 = element("image");
			bindProp(__nsh_hv2, "src", () => appIcon(item.icon, item.label));
			bindProp(__nsh_hv2, "style", () => ({
				width: d.icon,
				height: d.icon
			}));
			append(__nsh_hv1, __nsh_hv2);
			append(__nsh_hv0, __nsh_hv1);
			insert(__nsh_hv0, () => running() ? (() => {
				const __nsh_hv3 = element("view");
				bindProp(__nsh_hv3, "style", () => ({
					position: "absolute",
					bottom: -7,
					width: d.dot,
					height: d.dot,
					borderRadius: d.dot / 2,
					backgroundColor: dt().dotColor
				}));
				return __nsh_hv3;
			})() : null);
			return __nsh_hv0;
		})();
	};
	const unpinnedTile = (win) => {
		const key = () => `run:${win().id}`;
		const label = () => win().title || win().app;
		const isHovered = () => hovered()?.key === key();
		return (() => {
			const __nsh_hv4 = element("view");
			prop(__nsh_hv4, "onLayout", (e) => {
				itemCenterX[key()] = e.bounds.origin.x + e.bounds.size.width / 2;
			});
			prop(__nsh_hv4, "onPress", () => wm.activate(win().id));
			prop(__nsh_hv4, "onMouseEnter", () => setHover(key(), label()));
			prop(__nsh_hv4, "onMouseLeave", () => clearHover(key()));
			prop(__nsh_hv4, "role", "button");
			bindProp(__nsh_hv4, "accessibilityLabel", () => label());
			prop(__nsh_hv4, "class", "active:opacity-70");
			bindProp(__nsh_hv4, "style", () => ({
				position: "relative",
				width: d.icon,
				height: d.icon,
				alignItems: "center",
				justifyContent: "center"
			}));
			const __nsh_hv5 = element("view");
			bindProp(__nsh_hv5, "style", () => ({
				borderRadius: 20,
				backgroundColor: isHovered() ? dt().iconHover : "transparent"
			}));
			insert(__nsh_hv5, component(AppIconTile, {
				get icon() {
					return windowIconProps(win(), props.items).icon;
				},
				get name() {
					return windowIconProps(win(), props.items).name;
				},
				get iconFile() {
					return windowIconProps(win(), props.items).iconFile;
				},
				get accent() {
					return windowIconProps(win(), props.items).accent;
				},
				get size() {
					return d.icon;
				}
			}));
			const __nsh_hv6 = element("view");
			bindProp(__nsh_hv6, "style", () => ({
				position: "absolute",
				bottom: -7,
				width: d.dot,
				height: d.dot,
				borderRadius: d.dot / 2,
				backgroundColor: dt().dotColor
			}));
			append(__nsh_hv4, __nsh_hv5);
			append(__nsh_hv4, __nsh_hv6);
			return __nsh_hv4;
		})();
	};
	const minimizedTile = (win) => {
		const key = () => `min:${win().id}`;
		const label = () => win().title || win().app;
		const isHovered = () => hovered()?.key === key();
		return (() => {
			const __nsh_hv7 = element("view");
			prop(__nsh_hv7, "onLayout", (e) => {
				itemCenterX[key()] = e.bounds.origin.x + e.bounds.size.width / 2;
			});
			prop(__nsh_hv7, "onPress", () => {
				clearHover(key());
				wm.restore(win().id);
			});
			prop(__nsh_hv7, "onMouseEnter", () => setHover(key(), label()));
			prop(__nsh_hv7, "onMouseLeave", () => clearHover(key()));
			prop(__nsh_hv7, "role", "button");
			bindProp(__nsh_hv7, "accessibilityLabel", () => `Restore ${label()}`);
			prop(__nsh_hv7, "class", "active:opacity-70");
			bindProp(__nsh_hv7, "style", () => ({
				width: d.icon,
				alignItems: "center"
			}));
			const __nsh_hv8 = element("view");
			bindProp(__nsh_hv8, "style", () => ({
				width: d.icon,
				height: d.icon,
				paddingTop: 6,
				paddingBottom: 4,
				paddingHorizontal: 2,
				justifyContent: "center",
				alignItems: "center"
			}));
			const __nsh_hv9 = element("view");
			bindProp(__nsh_hv9, "style", () => ({
				width: d.icon - 4,
				height: d.icon - 12,
				borderRadius: 8,
				borderWidth: 1,
				borderColor: isHovered() ? dt().miniBorderHover : dt().miniBorder,
				backgroundColor: isHovered() ? dt().miniBgHover : dt().miniBg,
				overflow: "hidden"
			}));
			const __nsh_hv10 = element("view");
			bindProp(__nsh_hv10, "style", () => ({
				height: 11,
				flexDirection: "row",
				alignItems: "center",
				gap: 3,
				paddingHorizontal: 5,
				backgroundColor: dt().miniTitleBg,
				borderBottomWidth: 1,
				borderColor: dt().miniDivider
			}));
			const __nsh_hv11 = element("view");
			bindProp(__nsh_hv11, "style", () => ({
				width: 4,
				height: 4,
				borderRadius: 2,
				backgroundColor: dt().isPixel ? "#00FF41" : "#FF5F57"
			}));
			const __nsh_hv12 = element("view");
			bindProp(__nsh_hv12, "style", () => ({
				width: 4,
				height: 4,
				borderRadius: 2,
				backgroundColor: dt().isPixel ? "#18B844" : "#FEBC2E"
			}));
			const __nsh_hv13 = element("view");
			bindProp(__nsh_hv13, "style", () => ({
				width: 4,
				height: 4,
				borderRadius: 2,
				backgroundColor: dt().isPixel ? "#0C7A2B" : "#28C840"
			}));
			append(__nsh_hv10, __nsh_hv11);
			append(__nsh_hv10, __nsh_hv12);
			append(__nsh_hv10, __nsh_hv13);
			const __nsh_hv14 = element("view");
			prop(__nsh_hv14, "style", {
				flex: 1,
				padding: 4,
				justifyContent: "space-between"
			});
			const __nsh_hv15 = element("view");
			prop(__nsh_hv15, "style", { gap: 3 });
			const __nsh_hv16 = element("view");
			bindProp(__nsh_hv16, "style", () => ({
				width: 28,
				height: 3,
				borderRadius: 1.5,
				backgroundColor: dt().miniLine1
			}));
			const __nsh_hv17 = element("view");
			bindProp(__nsh_hv17, "style", () => ({
				width: 20,
				height: 3,
				borderRadius: 1.5,
				backgroundColor: dt().miniLine2
			}));
			append(__nsh_hv15, __nsh_hv16);
			append(__nsh_hv15, __nsh_hv17);
			const __nsh_hv18 = element("view");
			prop(__nsh_hv18, "style", { alignItems: "flex-end" });
			insert(__nsh_hv18, component(AppIconTile, {
				get icon() {
					return windowIconProps(win(), props.items).icon;
				},
				get name() {
					return windowIconProps(win(), props.items).name;
				},
				get iconFile() {
					return windowIconProps(win(), props.items).iconFile;
				},
				get accent() {
					return windowIconProps(win(), props.items).accent;
				},
				size: 26,
				borderRadius: 7
			}));
			append(__nsh_hv14, __nsh_hv15);
			append(__nsh_hv14, __nsh_hv18);
			append(__nsh_hv9, __nsh_hv10);
			append(__nsh_hv9, __nsh_hv14);
			append(__nsh_hv8, __nsh_hv9);
			append(__nsh_hv7, __nsh_hv8);
			return __nsh_hv7;
		})();
	};
	const showSeparator = () => apps.length + unpinnedRunning().length > 0 && minimizedWindows().length + end.length > 0;
	return [
		cond(() => dockMode() === "auto-hide", () => component(Window, {
			id: "dock-hotspot",
			kind: "panel",
			frame: "none",
			get defaultPosition() {
				return {
					x: hotspotBounds().x,
					y: hotspotBounds().y
				};
			},
			get defaultSize() {
				return {
					width: hotspotBounds().width,
					height: hotspotBounds().height
				};
			},
			transparent: true,
			focusable: false,
			movable: false,
			resizable: false,
			taskbar: false,
			closable: false,
			get children() {
				return (() => {
					const __nsh_hv19 = element("view");
					prop(__nsh_hv19, "onMouseEnter", () => {
						pointerInHotspot = true;
						revealDock();
					});
					prop(__nsh_hv19, "onMouseLeave", () => {
						pointerInHotspot = false;
						scheduleAutoHide();
					});
					prop(__nsh_hv19, "style", {
						flex: 1,
						backgroundColor: "#00000001"
					});
					return __nsh_hv19;
				})();
			}
		})),
		cond(() => dockMounted(), () => component(Window, {
			id: "dock",
			kind: "panel",
			frame: "none",
			get defaultPosition() {
				return dockOrigin();
			},
			get defaultSize() {
				return currentSize();
			},
			transparent: true,
			focusable: false,
			movable: false,
			resizable: false,
			taskbar: false,
			closable: false,
			get children() {
				return (() => {
					const __nsh_hv20 = element("view");
					prop(__nsh_hv20, "onMouseEnter", () => {
						pointerInDock = true;
						if (dockMode() === "auto-hide") {
							if (hideDelayTimer) {
								clearTimeout(hideDelayTimer);
								hideDelayTimer = null;
							}
							if (unmountTimer) {
								clearTimeout(unmountTimer);
								unmountTimer = null;
								setWindowTransform("dock", {
									tx: 0,
									ty: 0,
									opacity: 255,
									durationMs: SLIDE_ANIM_MS,
									ease: "out"
								});
							}
						}
					});
					prop(__nsh_hv20, "onMouseLeave", () => {
						pointerInDock = false;
						scheduleAutoHide();
					});
					bindProp(__nsh_hv20, "style", () => ({
						flex: 1,
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "center",
						gap: d.gap,
						paddingHorizontal: d.padX,
						paddingVertical: d.padY,
						borderRadius: d.radius,
						borderWidth: 1,
						borderColor: dt().border,
						backgroundColor: dt().bg
					}));
					insert(__nsh_hv20, [
						each(() => apps, (item) => pinnedIcon(item())),
						each(() => unpinnedRunning(), (win) => unpinnedTile(win)),
						cond(() => showSeparator(), () => (() => {
							const __nsh_hv21 = element("view");
							bindProp(__nsh_hv21, "style", () => ({
								width: 1,
								alignSelf: "stretch",
								marginVertical: 4,
								backgroundColor: dt().separator
							}));
							return __nsh_hv21;
						})()),
						each(() => minimizedWindows(), (win) => minimizedTile(win)),
						each(() => end, (item) => pinnedIcon(item()))
					]);
					return __nsh_hv20;
				})();
			}
		})),
		cond(() => dockMounted() && hovered() !== null, () => component(Window, {
			id: "dock-tooltip",
			kind: "panel",
			frame: "none",
			get defaultPosition() {
				return {
					x: tooltipBounds().x,
					y: tooltipBounds().y
				};
			},
			get defaultSize() {
				return {
					width: tooltipBounds().width,
					height: tooltipBounds().height
				};
			},
			transparent: true,
			focusable: false,
			movable: false,
			resizable: false,
			taskbar: false,
			closable: false,
			get children() {
				return (() => {
					const __nsh_hv22 = element("view");
					bindProp(__nsh_hv22, "style", () => ({
						flex: 1,
						borderRadius: 6,
						paddingHorizontal: 8,
						alignItems: "center",
						justifyContent: "center",
						backgroundColor: dt().tooltipBg,
						borderWidth: 1,
						borderColor: dt().tooltipBorder
					}));
					const __nsh_hv23 = element("text");
					prop(__nsh_hv23, "numberOfLines", 1);
					bindProp(__nsh_hv23, "style", () => ({
						fontSize: 12,
						color: dt().tooltipText
					}));
					insert(__nsh_hv23, () => hovered()?.label ?? "");
					append(__nsh_hv22, __nsh_hv23);
					return __nsh_hv22;
				})();
			}
		}))
	];
}

//#endregion
//#region shared/keyboard.tsx
const __nsh_ht0 = template(["view", { style: {
	width: 5,
	height: 5,
	borderRadius: 3,
	backgroundColor: "#30D158"
} }]);
const VIRTUAL_KEYBOARD_WIN_ID = "virtual-keyboard";
const HID = {
	NONE: 0,
	A: 4,
	B: 5,
	C: 6,
	D: 7,
	E: 8,
	F: 9,
	G: 10,
	H: 11,
	I: 12,
	J: 13,
	K: 14,
	L: 15,
	M: 16,
	N: 17,
	O: 18,
	P: 19,
	Q: 20,
	R: 21,
	S: 22,
	T: 23,
	U: 24,
	V: 25,
	W: 26,
	X: 27,
	Y: 28,
	Z: 29,
	K1: 30,
	K2: 31,
	K3: 32,
	K4: 33,
	K5: 34,
	K6: 35,
	K7: 36,
	K8: 37,
	K9: 38,
	K0: 39,
	ENTER: 40,
	ESC: 41,
	BACKSPACE: 42,
	TAB: 43,
	SPACE: 44,
	MINUS: 45,
	EQUAL: 46,
	LEFTBRACE: 47,
	RIGHTBRACE: 48,
	BACKSLASH: 49,
	SEMICOLON: 51,
	APOSTROPHE: 52,
	GRAVE: 53,
	COMMA: 54,
	DOT: 55,
	SLASH: 56,
	RIGHT: 79,
	LEFT: 80,
	DOWN: 81,
	UP: 82
};
const MOD = {
	SHIFT: 1,
	CTRL: 2,
	ALT: 4,
	META: 8,
	CAPS: 16
};
const CHAR_TO_HID = {
	a: { code: HID.A },
	b: { code: HID.B },
	c: { code: HID.C },
	d: { code: HID.D },
	e: { code: HID.E },
	f: { code: HID.F },
	g: { code: HID.G },
	h: { code: HID.H },
	i: { code: HID.I },
	j: { code: HID.J },
	k: { code: HID.K },
	l: { code: HID.L },
	m: { code: HID.M },
	n: { code: HID.N },
	o: { code: HID.O },
	p: { code: HID.P },
	q: { code: HID.Q },
	r: { code: HID.R },
	s: { code: HID.S },
	t: { code: HID.T },
	u: { code: HID.U },
	v: { code: HID.V },
	w: { code: HID.W },
	x: { code: HID.X },
	y: { code: HID.Y },
	z: { code: HID.Z },
	"1": { code: HID.K1 },
	"!": {
		code: HID.K1,
		shifted: true
	},
	"2": { code: HID.K2 },
	"@": {
		code: HID.K2,
		shifted: true
	},
	"3": { code: HID.K3 },
	"#": {
		code: HID.K3,
		shifted: true
	},
	"4": { code: HID.K4 },
	$: {
		code: HID.K4,
		shifted: true
	},
	"5": { code: HID.K5 },
	"%": {
		code: HID.K5,
		shifted: true
	},
	"6": { code: HID.K6 },
	"^": {
		code: HID.K6,
		shifted: true
	},
	"7": { code: HID.K7 },
	"&": {
		code: HID.K7,
		shifted: true
	},
	"8": { code: HID.K8 },
	"*": {
		code: HID.K8,
		shifted: true
	},
	"9": { code: HID.K9 },
	"(": {
		code: HID.K9,
		shifted: true
	},
	"0": { code: HID.K0 },
	")": {
		code: HID.K0,
		shifted: true
	},
	"-": { code: HID.MINUS },
	_: {
		code: HID.MINUS,
		shifted: true
	},
	"=": { code: HID.EQUAL },
	"+": {
		code: HID.EQUAL,
		shifted: true
	},
	"[": { code: HID.LEFTBRACE },
	"{": {
		code: HID.LEFTBRACE,
		shifted: true
	},
	"]": { code: HID.RIGHTBRACE },
	"}": {
		code: HID.RIGHTBRACE,
		shifted: true
	},
	"\\": { code: HID.BACKSLASH },
	"|": {
		code: HID.BACKSLASH,
		shifted: true
	},
	";": { code: HID.SEMICOLON },
	":": {
		code: HID.SEMICOLON,
		shifted: true
	},
	"'": { code: HID.APOSTROPHE },
	"\"": {
		code: HID.APOSTROPHE,
		shifted: true
	},
	"`": { code: HID.GRAVE },
	"~": {
		code: HID.GRAVE,
		shifted: true
	},
	",": { code: HID.COMMA },
	"<": {
		code: HID.COMMA,
		shifted: true
	},
	".": { code: HID.DOT },
	">": {
		code: HID.DOT,
		shifted: true
	},
	"/": { code: HID.SLASH },
	"?": {
		code: HID.SLASH,
		shifted: true
	},
	" ": { code: HID.SPACE }
};
function selectKeyboardMode(displayWidth, floating) {
	if (floating && displayWidth >= 640) return "ipados-floating";
	if (displayWidth < 640) return "ios-compact";
	if (displayWidth < 900) return "ipados-regular";
	return "ipados-wide";
}
function computeKeyboardBounds(displayWidth, displayHeight, floating = false, floatOrigin) {
	const dw = Math.max(320, Math.round(displayWidth));
	const dh = Math.max(420, Math.round(displayHeight));
	const mode = selectKeyboardMode(dw, floating);
	if (mode === "ipados-floating") {
		const width = Math.min(352, dw - 24);
		const height = 282;
		const defX = Math.max(12, dw - width - 24);
		const defY = Math.max(40, dh - height - 32);
		return {
			x: Math.max(8, Math.min(dw - width - 8, Math.round(floatOrigin?.x ?? defX))),
			y: Math.max(36, Math.min(dh - height - 8, Math.round(floatOrigin?.y ?? defY))),
			width,
			height,
			cornerRadius: 22,
			mode
		};
	}
	if (mode === "ios-compact") {
		const width = dw;
		const height = Math.min(368, Math.max(276, Math.round(dh * .325)));
		return {
			x: 0,
			y: dh - height,
			width,
			height,
			cornerRadius: 0,
			mode
		};
	}
	if (mode === "ipados-regular") {
		const width = dw;
		const height = Math.min(278, Math.max(248, Math.round(dh * .32)));
		return {
			x: 0,
			y: dh - height,
			width,
			height,
			cornerRadius: 0,
			mode
		};
	}
	const width = Math.min(dw - 24, 980);
	const height = Math.min(308, Math.max(276, Math.round(dh * .38)));
	return {
		x: Math.max(12, Math.floor((dw - width) / 2)),
		y: Math.max(40, dh - height - 8),
		width,
		height,
		cornerRadius: 18,
		mode
	};
}
const DICTIONARY = [
	"the",
	"that",
	"this",
	"thanks",
	"hello",
	"help",
	"here",
	"home",
	"world",
	"with",
	"what",
	"where",
	"when",
	"ewokos",
	"terminal",
	"keyboard",
	"settings",
	"finder",
	"desktop",
	"clear",
	"echo",
	"exit",
	"cat",
	"pwd",
	"ls",
	"cd",
	"mkdir",
	"touch",
	"uname",
	"ps",
	"please",
	"good",
	"great",
	"apple",
	"ipad",
	"iphone",
	"open",
	"close",
	"music",
	"video",
	"weather"
];
function computeSuggestions(prefix) {
	const clean = prefix.trim().toLowerCase();
	if (!clean) return [
		"I",
		"The",
		"ls"
	];
	const matches = DICTIONARY.filter((w) => w.startsWith(clean) && w !== clean);
	const out = [];
	for (const w of matches) {
		if (out.length >= 3) break;
		out.push(prefix[0] && prefix[0] === prefix[0].toUpperCase() && prefix[0] !== prefix[0].toLowerCase() ? w[0].toUpperCase() + w.slice(1) : w);
	}
	const fallbacks = [
		prefix,
		`${prefix}s`,
		`${prefix}ed`
	];
	for (const fb of fallbacks) {
		if (out.length >= 3) break;
		if (!out.includes(fb)) out.push(fb);
	}
	return [
		out[0] ?? "I",
		out[1] ?? "The",
		out[2] ?? "ls"
	];
}
const svgIcon = (inner, color, viewBox = "0 0 24 24") => `data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="${viewBox}" fill="none" stroke="${color}" stroke-width="1.85" stroke-linecap="round" stroke-linejoin="round">${inner}</svg>`)}`;
const iconShiftOutline = (c) => svgIcon(`<path d="M12 4.5 4.8 12.2h4.2v6.3h6v-6.3h4.2L12 4.5Z"/>`, c);
const iconShiftFilled = (c) => svgIcon(`<path d="M12 4.5 4.8 12.2h4.2v6.3h6v-6.3h4.2L12 4.5Z" fill="${c}"/>`, c);
const iconCapsLock = (c) => svgIcon(`<path d="M12 3.8 5.2 11h4v5.2h5.6V11h4L12 3.8Z" fill="${c}"/><rect x="8.8" y="19" width="6.4" height="2" rx="1" fill="${c}" stroke="none"/>`, c);
const iconBackspace = (c) => svgIcon(`<path d="M9.4 5.5H19.5A2 2 0 0 1 21.5 7.5v9a2 2 0 0 1-2 2H9.4a2 2 0 0 1-1.5-.7L3 12l4.9-5.8a2 2 0 0 1 1.5-.7Z"/><path d="m12.2 9.5 4.6 5M16.8 9.5l-4.6 5"/>`, c);
const iconReturn = (c) => svgIcon(`<path d="M19 6.5v5a2 2 0 0 1-2 2H6.2"/><path d="m9.8 9.8-3.8 3.7 3.8 3.7"/>`, c);
const iconTab = (c) => svgIcon(`<path d="M4.5 12h12"/><path d="m12.5 8 4 4-4 4"/><path d="M19.5 7.5v9"/>`, c);
const iconGlobe = (c) => svgIcon(`<circle cx="12" cy="12" r="8.5"/><ellipse cx="12" cy="12" rx="3.8" ry="8.5"/><path d="M3.8 9.2h16.4M3.8 14.8h16.4"/>`, c);
const iconDismissKeyboard = (c) => svgIcon(`<rect x="3" y="4.5" width="18" height="10.5" rx="2"/><path d="M6.5 8h1.5M10 8h1.5M13.5 8h1.5M17 8h.5M7 11.5h10"/><path d="m9.2 18.2 2.8 2.6 2.8-2.6"/>`, c);
const iconFloatToggle = (c, floating) => floating ? svgIcon(`<rect x="3" y="10" width="18" height="9.5" rx="2"/><path d="M7 14h2M11 14h2M15 14h2M12 4.5v4M9.5 6.5 12 9l2.5-2.5"/>`, c) : svgIcon(`<rect x="6" y="6.5" width="12" height="8.5" rx="2"/><path d="M9 10.5h6M4 19h16"/>`, c);
const iconUndo = (c) => svgIcon(`<path d="M8.5 8.5 4.5 12l4 3.5"/><path d="M5 12h9.5a4.5 4.5 0 0 1 0 9H12"/>`, c);
const iconRedo = (c) => svgIcon(`<path d="m15.5 8.5 4 3.5-4 3.5"/><path d="M19 12H9.5a4.5 4.5 0 0 0 0 9H12"/>`, c);
const iconChevronLeft = (c) => svgIcon(`<path d="m14.5 6.5-5.5 5.5 5.5 5.5"/>`, c);
const iconChevronRight = (c) => svgIcon(`<path d="m9.5 6.5 5.5 5.5-5.5 5.5"/>`, c);
const iconChevronUp = (c) => svgIcon(`<path d="m6.5 14.5 5.5-5.5 5.5 5.5"/>`, c);
const iconChevronDown = (c) => svgIcon(`<path d="m6.5 9.5 5.5 5.5 5.5-5.5"/>`, c);
function sendHidKey(keycode, modifiers = 0, ascii = 0) {
	host.call("ewok.input.key", {
		keycode,
		modifiers,
		ascii,
		tap: true
	}).catch(() => {});
}
function sendTextCommit(text) {
	if (!text) return;
	host.call("ewok.input.text", { text }).catch(() => {});
}
function sendCharacter(ch, extraMods = 0) {
	if (!ch) return;
	const lower = ch.toLowerCase();
	const isUpper = ch >= "A" && ch <= "Z";
	const mapped = CHAR_TO_HID[ch] ?? CHAR_TO_HID[lower];
	const codeByte = ch.charCodeAt(0);
	const isAsciiPrintable = ch.length === 1 && codeByte >= 32 && codeByte < 127;
	if ((extraMods & (MOD.CTRL | MOD.ALT | MOD.META)) !== 0 && mapped) {
		const mods = extraMods | (isUpper || mapped.shifted ? MOD.SHIFT : 0);
		sendHidKey(mapped.code, mods, 0);
		return;
	}
	if (mapped && isAsciiPrintable) {
		const mods = extraMods | (isUpper || mapped.shifted ? MOD.SHIFT : 0);
		sendHidKey(mapped.code, mods, codeByte);
		return;
	}
	sendTextCommit(ch);
}
function resolveKeyboardPalette(tok) {
	const isLight = tok["--is-light"];
	if (tok["--is-pixel"]) return {
		shellBg: "rgba(3, 18, 7, 0.96)",
		shellBorder: "rgba(0, 255, 65, 0.36)",
		barBg: "rgba(4, 24, 9, 0.92)",
		divider: "rgba(0, 255, 65, 0.20)",
		keyBg: "rgba(8, 44, 16, 0.94)",
		keyPressedBg: "#00FF41",
		keyShadow: "rgba(0, 0, 0, 0.65)",
		modBg: "rgba(5, 30, 12, 0.94)",
		modActiveBg: "#00FF41",
		accentBg: "#00FF41",
		fg: "#00FF41",
		fgAlt: "rgba(0, 255, 65, 0.52)",
		fgActive: "#021006",
		pillBg: "rgba(0, 255, 65, 0.14)",
		accent: "#00FF41",
		grabber: "rgba(0, 255, 65, 0.48)",
		isPixel: true
	};
	if (isLight) return {
		shellBg: "rgba(209, 213, 220, 0.92)",
		shellBorder: "rgba(15, 23, 42, 0.14)",
		barBg: "rgba(218, 222, 229, 0.90)",
		divider: "rgba(15, 23, 42, 0.12)",
		keyBg: "rgba(255, 255, 255, 0.97)",
		keyPressedBg: "rgba(226, 232, 240, 0.98)",
		keyShadow: "rgba(0, 0, 0, 0.28)",
		modBg: "rgba(172, 179, 191, 0.94)",
		modActiveBg: "#FFFFFF",
		accentBg: "#007AFF",
		fg: "#0F172A",
		fgAlt: "rgba(15, 23, 42, 0.46)",
		fgActive: "#0F172A",
		pillBg: "rgba(15, 23, 42, 0.08)",
		accent: "#007AFF",
		grabber: "rgba(15, 23, 42, 0.30)",
		isPixel: false
	};
	return {
		shellBg: "rgba(28, 30, 36, 0.88)",
		shellBorder: "rgba(255, 255, 255, 0.15)",
		barBg: "rgba(38, 41, 49, 0.82)",
		divider: "rgba(255, 255, 255, 0.11)",
		keyBg: "rgba(255, 255, 255, 0.25)",
		keyPressedBg: "rgba(255, 255, 255, 0.46)",
		keyShadow: "rgba(0, 0, 0, 0.48)",
		modBg: "rgba(255, 255, 255, 0.12)",
		modActiveBg: "rgba(248, 250, 252, 0.96)",
		accentBg: "#0A84FF",
		fg: "#FFFFFF",
		fgAlt: "rgba(255, 255, 255, 0.48)",
		fgActive: "#0F172A",
		pillBg: "rgba(255, 255, 255, 0.12)",
		accent: "#0A84FF",
		grabber: "rgba(255, 255, 255, 0.36)",
		isPixel: false
	};
}
const IOS_ALPHA_ROWS = [
	[
		"q",
		"w",
		"e",
		"r",
		"t",
		"y",
		"u",
		"i",
		"o",
		"p"
	].map((c) => ({
		id: `ios-${c}`,
		kind: "char",
		label: c
	})),
	[
		"a",
		"s",
		"d",
		"f",
		"g",
		"h",
		"j",
		"k",
		"l"
	].map((c) => ({
		id: `ios-${c}`,
		kind: "char",
		label: c
	})),
	[
		{
			id: "ios-shift",
			kind: "shift",
			flex: 1.38,
			variant: "mod"
		},
		...[
			"z",
			"x",
			"c",
			"v",
			"b",
			"n",
			"m"
		].map((c) => ({
			id: `ios-${c}`,
			kind: "char",
			label: c
		})),
		{
			id: "ios-bs",
			kind: "backspace",
			flex: 1.38,
			variant: "mod"
		}
	],
	[
		{
			id: "ios-123",
			kind: "page-numbers",
			label: "123",
			flex: 1.45,
			variant: "mod"
		},
		{
			id: "ios-emoji",
			kind: "emoji",
			flex: 1.15,
			variant: "mod"
		},
		{
			id: "ios-space",
			kind: "space",
			label: "space",
			flex: 4.9,
			variant: "key"
		},
		{
			id: "ios-ret",
			kind: "return",
			label: "return",
			flex: 2.35,
			variant: "mod"
		}
	]
];
const IOS_NUM_ROWS = [
	[
		"1",
		"2",
		"3",
		"4",
		"5",
		"6",
		"7",
		"8",
		"9",
		"0"
	].map((c) => ({
		id: `num-${c}`,
		kind: "char",
		label: c
	})),
	[
		"-",
		"/",
		":",
		";",
		"(",
		")",
		"$",
		"&",
		"@",
		"\""
	].map((c, i) => ({
		id: `num-r2-${i}`,
		kind: "char",
		label: c
	})),
	[
		{
			id: "num-sym",
			kind: "page-symbols",
			label: "#+=",
			flex: 1.42,
			variant: "mod"
		},
		...[
			".",
			",",
			"?",
			"!",
			"'"
		].map((c, i) => ({
			id: `num-r3-${i}`,
			kind: "char",
			label: c,
			flex: 1.4
		})),
		{
			id: "num-bs",
			kind: "backspace",
			flex: 1.42,
			variant: "mod"
		}
	],
	[
		{
			id: "num-abc",
			kind: "page-alpha",
			label: "ABC",
			flex: 1.45,
			variant: "mod"
		},
		{
			id: "num-emoji",
			kind: "emoji",
			flex: 1.15,
			variant: "mod"
		},
		{
			id: "num-space",
			kind: "space",
			label: "space",
			flex: 4.9,
			variant: "key"
		},
		{
			id: "num-ret",
			kind: "return",
			label: "return",
			flex: 2.35,
			variant: "mod"
		}
	]
];
const IOS_SYM_ROWS = [
	[
		"[",
		"]",
		"{",
		"}",
		"#",
		"%",
		"^",
		"*",
		"+",
		"="
	].map((c, i) => ({
		id: `sym-r1-${i}`,
		kind: "char",
		label: c
	})),
	[
		"_",
		"\\",
		"|",
		"~",
		"<",
		">",
		"€",
		"£",
		"¥",
		"•"
	].map((c, i) => ({
		id: `sym-r2-${i}`,
		kind: "char",
		label: c
	})),
	[
		{
			id: "sym-num",
			kind: "page-numbers",
			label: "123",
			flex: 1.42,
			variant: "mod"
		},
		...[
			".",
			",",
			"?",
			"!",
			"'"
		].map((c, i) => ({
			id: `sym-r3-${i}`,
			kind: "char",
			label: c,
			flex: 1.4
		})),
		{
			id: "sym-bs",
			kind: "backspace",
			flex: 1.42,
			variant: "mod"
		}
	],
	[
		{
			id: "sym-abc",
			kind: "page-alpha",
			label: "ABC",
			flex: 1.45,
			variant: "mod"
		},
		{
			id: "sym-emoji",
			kind: "emoji",
			flex: 1.15,
			variant: "mod"
		},
		{
			id: "sym-space",
			kind: "space",
			label: "space",
			flex: 4.9,
			variant: "key"
		},
		{
			id: "sym-ret",
			kind: "return",
			label: "return",
			flex: 2.35,
			variant: "mod"
		}
	]
];
const IPAD_REG_ALPHA_ROWS = [
	[
		{
			id: "ir-tab",
			kind: "tab",
			label: "tab",
			flex: 1.25,
			variant: "mod"
		},
		...[
			["q", "1"],
			["w", "2"],
			["e", "3"],
			["r", "4"],
			["t", "5"],
			["y", "6"],
			["u", "7"],
			["i", "8"],
			["o", "9"],
			["p", "0"]
		].map(([c, alt]) => ({
			id: `ir-${c}`,
			kind: "char",
			label: c,
			alt
		})),
		{
			id: "ir-bs",
			kind: "backspace",
			flex: 1.45,
			variant: "mod"
		}
	],
	[
		{
			id: "ir-caps",
			kind: "caps",
			flex: 1.42,
			variant: "mod"
		},
		...[
			["a", "@"],
			["s", "#"],
			["d", "$"],
			["f", "&"],
			["g", "*"],
			["h", "("],
			["j", ")"],
			["k", "'"],
			["l", "\""]
		].map(([c, alt]) => ({
			id: `ir-${c}`,
			kind: "char",
			label: c,
			alt
		})),
		{
			id: "ir-ret",
			kind: "return",
			label: "return",
			flex: 1.78,
			variant: "mod"
		}
	],
	[
		{
			id: "ir-shl",
			kind: "shift",
			flex: 1.32,
			variant: "mod"
		},
		...[
			["z", "%"],
			["x", "-"],
			["c", "+"],
			["v", "="],
			["b", "/"],
			["n", ";"],
			["m", ":"],
			[",", "!"],
			[".", "?"]
		].map(([c, alt], i) => ({
			id: `ir-r3-${i}`,
			kind: "char",
			label: c,
			alt
		})),
		{
			id: "ir-shr",
			kind: "shift",
			flex: 1.32,
			variant: "mod"
		}
	],
	[
		{
			id: "ir-123",
			kind: "page-numbers",
			label: ".?123",
			flex: 1.35,
			variant: "mod"
		},
		{
			id: "ir-emoji",
			kind: "emoji",
			flex: .95,
			variant: "mod"
		},
		{
			id: "ir-ctrl",
			kind: "ctrl",
			label: "ctrl",
			flex: 1,
			variant: "mod"
		},
		{
			id: "ir-space",
			kind: "space",
			label: "space",
			flex: 5.5,
			variant: "key"
		},
		{
			id: "ir-left",
			kind: "left",
			flex: .85,
			variant: "mod"
		},
		{
			id: "ir-right",
			kind: "right",
			flex: .85,
			variant: "mod"
		},
		{
			id: "ir-123r",
			kind: "page-numbers",
			label: ".?123",
			flex: 1.2,
			variant: "mod"
		},
		{
			id: "ir-hide",
			kind: "dismiss",
			flex: 1.05,
			variant: "mod"
		}
	]
];
const IPAD_REG_NUM_ROWS = [
	[
		{
			id: "irn-tab",
			kind: "tab",
			label: "tab",
			flex: 1.25,
			variant: "mod"
		},
		...[
			"1",
			"2",
			"3",
			"4",
			"5",
			"6",
			"7",
			"8",
			"9",
			"0"
		].map((c) => ({
			id: `irn-${c}`,
			kind: "char",
			label: c
		})),
		{
			id: "irn-bs",
			kind: "backspace",
			flex: 1.45,
			variant: "mod"
		}
	],
	[
		{
			id: "irn-sym",
			kind: "page-symbols",
			label: "#+=",
			flex: 1.42,
			variant: "mod"
		},
		...[
			"@",
			"#",
			"$",
			"&",
			"*",
			"(",
			")",
			"'",
			"\""
		].map((c, i) => ({
			id: `irn-r2-${i}`,
			kind: "char",
			label: c
		})),
		{
			id: "irn-ret",
			kind: "return",
			label: "return",
			flex: 1.78,
			variant: "mod"
		}
	],
	[
		{
			id: "irn-syml",
			kind: "page-symbols",
			label: "#+=",
			flex: 1.32,
			variant: "mod"
		},
		...[
			"%",
			"-",
			"+",
			"=",
			"/",
			";",
			":",
			"!",
			"?"
		].map((c, i) => ({
			id: `irn-r3-${i}`,
			kind: "char",
			label: c
		})),
		{
			id: "irn-symr",
			kind: "page-symbols",
			label: "#+=",
			flex: 1.32,
			variant: "mod"
		}
	],
	[
		{
			id: "irn-abc",
			kind: "page-alpha",
			label: "ABC",
			flex: 1.35,
			variant: "mod"
		},
		{
			id: "irn-emoji",
			kind: "emoji",
			flex: .95,
			variant: "mod"
		},
		{
			id: "irn-ctrl",
			kind: "ctrl",
			label: "ctrl",
			flex: 1,
			variant: "mod"
		},
		{
			id: "irn-space",
			kind: "space",
			label: "space",
			flex: 5.5,
			variant: "key"
		},
		{
			id: "irn-left",
			kind: "left",
			flex: .85,
			variant: "mod"
		},
		{
			id: "irn-right",
			kind: "right",
			flex: .85,
			variant: "mod"
		},
		{
			id: "irn-abcr",
			kind: "page-alpha",
			label: "ABC",
			flex: 1.2,
			variant: "mod"
		},
		{
			id: "irn-hide",
			kind: "dismiss",
			flex: 1.05,
			variant: "mod"
		}
	]
];
const IPAD_REG_SYM_ROWS = [
	[
		{
			id: "irs-tab",
			kind: "tab",
			label: "tab",
			flex: 1.25,
			variant: "mod"
		},
		...[
			"[",
			"]",
			"{",
			"}",
			"#",
			"%",
			"^",
			"*",
			"+",
			"="
		].map((c, i) => ({
			id: `irs-r1-${i}`,
			kind: "char",
			label: c
		})),
		{
			id: "irs-bs",
			kind: "backspace",
			flex: 1.45,
			variant: "mod"
		}
	],
	[
		{
			id: "irs-num",
			kind: "page-numbers",
			label: "123",
			flex: 1.42,
			variant: "mod"
		},
		...[
			"_",
			"\\",
			"|",
			"~",
			"<",
			">",
			"€",
			"£",
			"¥"
		].map((c, i) => ({
			id: `irs-r2-${i}`,
			kind: "char",
			label: c
		})),
		{
			id: "irs-ret",
			kind: "return",
			label: "return",
			flex: 1.78,
			variant: "mod"
		}
	],
	[
		{
			id: "irs-numl",
			kind: "page-numbers",
			label: "123",
			flex: 1.32,
			variant: "mod"
		},
		...[
			"`",
			"•",
			"°",
			"—",
			"…",
			",",
			".",
			"!",
			"?"
		].map((c, i) => ({
			id: `irs-r3-${i}`,
			kind: "char",
			label: c
		})),
		{
			id: "irs-numr",
			kind: "page-numbers",
			label: "123",
			flex: 1.32,
			variant: "mod"
		}
	],
	[
		{
			id: "irs-abc",
			kind: "page-alpha",
			label: "ABC",
			flex: 1.35,
			variant: "mod"
		},
		{
			id: "irs-emoji",
			kind: "emoji",
			flex: .95,
			variant: "mod"
		},
		{
			id: "irs-ctrl",
			kind: "ctrl",
			label: "ctrl",
			flex: 1,
			variant: "mod"
		},
		{
			id: "irs-space",
			kind: "space",
			label: "space",
			flex: 5.5,
			variant: "key"
		},
		{
			id: "irs-left",
			kind: "left",
			flex: .85,
			variant: "mod"
		},
		{
			id: "irs-right",
			kind: "right",
			flex: .85,
			variant: "mod"
		},
		{
			id: "irs-abcr",
			kind: "page-alpha",
			label: "ABC",
			flex: 1.2,
			variant: "mod"
		},
		{
			id: "irs-hide",
			kind: "dismiss",
			flex: 1.05,
			variant: "mod"
		}
	]
];
const IPAD_WIDE_ROWS = [
	[...[
		["`", "~"],
		["1", "!"],
		["2", "@"],
		["3", "#"],
		["4", "$"],
		["5", "%"],
		["6", "^"],
		["7", "&"],
		["8", "*"],
		["9", "("],
		["0", ")"],
		["-", "_"],
		["=", "+"]
	].map(([c, alt], i) => ({
		id: `iw-r1-${i}`,
		kind: "char",
		label: c,
		alt
	})), {
		id: "iw-bs",
		kind: "backspace",
		flex: 1.65,
		variant: "mod"
	}],
	[
		{
			id: "iw-tab",
			kind: "tab",
			label: "tab",
			flex: 1.48,
			variant: "mod"
		},
		...[
			"q",
			"w",
			"e",
			"r",
			"t",
			"y",
			"u",
			"i",
			"o",
			"p"
		].map((c) => ({
			id: `iw-${c}`,
			kind: "char",
			label: c
		})),
		{
			id: "iw-lb",
			kind: "char",
			label: "[",
			alt: "{"
		},
		{
			id: "iw-rb",
			kind: "char",
			label: "]",
			alt: "}"
		},
		{
			id: "iw-bsl",
			kind: "char",
			label: "\\",
			alt: "|",
			flex: 1.18
		}
	],
	[
		{
			id: "iw-caps",
			kind: "caps",
			flex: 1.75,
			variant: "mod"
		},
		...[
			"a",
			"s",
			"d",
			"f",
			"g",
			"h",
			"j",
			"k",
			"l"
		].map((c) => ({
			id: `iw-${c}`,
			kind: "char",
			label: c
		})),
		{
			id: "iw-semi",
			kind: "char",
			label: ";",
			alt: ":"
		},
		{
			id: "iw-apos",
			kind: "char",
			label: "'",
			alt: "\""
		},
		{
			id: "iw-ret",
			kind: "return",
			label: "return",
			flex: 1.9,
			variant: "mod"
		}
	],
	[
		{
			id: "iw-shl",
			kind: "shift",
			flex: 2.25,
			variant: "mod"
		},
		...[
			"z",
			"x",
			"c",
			"v",
			"b",
			"n",
			"m"
		].map((c) => ({
			id: `iw-${c}`,
			kind: "char",
			label: c
		})),
		{
			id: "iw-comma",
			kind: "char",
			label: ",",
			alt: "<"
		},
		{
			id: "iw-dot",
			kind: "char",
			label: ".",
			alt: ">"
		},
		{
			id: "iw-slash",
			kind: "char",
			label: "/",
			alt: "?"
		},
		{
			id: "iw-shr",
			kind: "shift",
			flex: 2.25,
			variant: "mod"
		}
	],
	[
		{
			id: "iw-123",
			kind: "page-symbols",
			label: ".?123",
			flex: 1.28,
			variant: "mod"
		},
		{
			id: "iw-ctrl",
			kind: "ctrl",
			label: "ctrl",
			flex: 1.12,
			variant: "mod"
		},
		{
			id: "iw-alt",
			kind: "alt",
			label: "opt",
			flex: 1.08,
			variant: "mod"
		},
		{
			id: "iw-emoji",
			kind: "emoji",
			flex: 1.06,
			variant: "mod"
		},
		{
			id: "iw-space",
			kind: "space",
			label: "space",
			flex: 5.8,
			variant: "key"
		},
		{
			id: "iw-left",
			kind: "left",
			flex: .92,
			variant: "mod"
		},
		{
			id: "iw-up",
			kind: "up",
			flex: .88,
			variant: "mod"
		},
		{
			id: "iw-down",
			kind: "down",
			flex: .88,
			variant: "mod"
		},
		{
			id: "iw-right",
			kind: "right",
			flex: .92,
			variant: "mod"
		},
		{
			id: "iw-hide",
			kind: "dismiss",
			flex: 1.18,
			variant: "mod"
		}
	]
];
const EMOJI_ROWS = [
	[
		"😀",
		"😂",
		"😊",
		"😍",
		"🤔",
		"😎",
		"🥳",
		"😭",
		"👍",
		"🙏"
	],
	[
		"❤️",
		"🔥",
		"✨",
		"🎉",
		"🚀",
		"💡",
		"⚡",
		"✅",
		"❌",
		"⭐"
	],
	[
		"💻",
		"📱",
		"⌨️",
		"🖥️",
		"🎵",
		"🎬",
		"📷",
		"📁",
		"🔍",
		"⚙️"
	]
];
function rowsFor(mode, page) {
	if (mode === "ios-compact" || mode === "ipados-floating") {
		if (page === "numbers") return IOS_NUM_ROWS;
		if (page === "symbols") return IOS_SYM_ROWS;
		return IOS_ALPHA_ROWS;
	}
	if (mode === "ipados-regular") {
		if (page === "numbers") return IPAD_REG_NUM_ROWS;
		if (page === "symbols") return IPAD_REG_SYM_ROWS;
		return IPAD_REG_ALPHA_ROWS;
	}
	if (page === "symbols") return IPAD_REG_SYM_ROWS;
	return IPAD_WIDE_ROWS;
}
function readEventY(ev) {
	if (ev?.position && typeof ev.position.y === "number") return ev.position.y;
	const t0 = ev?.touches?.[0];
	if (t0?.position && typeof t0.position.y === "number") return t0.position.y;
	return null;
}
function KeyButton(p) {
	const k = p.keyDef;
	const compact = p.mode === "ios-compact" || p.mode === "ipados-floating";
	const isWide = p.mode === "ipados-wide";
	const iconSize = compact ? 17 : 18;
	const isPressed = () => p.pressedId() === k.id;
	const isUpper = () => p.shiftState() !== "off";
	const isModBlue = () => k.kind === "ctrl" && p.ctrlArmed() || k.kind === "alt" && p.altArmed() || k.kind === "emoji" && p.page() === "emoji";
	const isModWhite = () => k.kind === "shift" && p.shiftState() !== "off" || k.kind === "caps" && p.shiftState() === "caps";
	const bg = () => {
		const pal = p.palette();
		if (isPressed()) return pal.keyPressedBg;
		if (isModBlue()) return pal.accentBg;
		if (isModWhite()) return pal.modActiveBg;
		if (k.variant === "accent") return pal.accentBg;
		if (k.variant === "mod") return pal.modBg;
		return pal.keyBg;
	};
	const fgColor = () => {
		const pal = p.palette();
		if (isPressed() && pal.isPixel) return pal.fgActive;
		if (isModBlue()) return pal.isPixel ? pal.fgActive : "#FFFFFF";
		if (isModWhite()) return pal.fgActive;
		if (k.variant === "accent") return "#FFFFFF";
		return pal.fg;
	};
	const a11yLabel = () => {
		if (k.kind === "char") {
			const base = k.label ?? "";
			return `Key ${base.length === 1 && base >= "a" && base <= "z" ? isUpper() ? base.toUpperCase() : base : isWide && p.shiftState() === "once" && k.alt ? k.alt : base}`;
		}
		if (k.kind === "space") return "Key Space";
		if (k.kind === "return") return "Key Return";
		if (k.kind === "backspace") return "Key Backspace";
		if (k.kind === "shift") return "Key Shift";
		if (k.kind === "caps") return "Key Caps Lock";
		if (k.kind === "tab") return "Key Tab";
		if (k.kind === "ctrl") return "Key Control";
		if (k.kind === "alt") return "Key Option";
		if (k.kind === "emoji") return "Key Emoji";
		if (k.kind === "dismiss") return "Dismiss Keyboard";
		if (k.kind === "page-numbers") return "Key Numbers 123";
		if (k.kind === "page-symbols") return "Key Symbols";
		if (k.kind === "page-alpha") return "Key Letters ABC";
		return `Key ${k.kind}`;
	};
	const renderGlyph = () => {
		const c = fgColor();
		const pal = p.palette();
		if (k.kind === "shift") {
			const sh = p.shiftState();
			const src = sh === "caps" ? iconCapsLock(c) : sh === "once" ? iconShiftFilled(c) : iconShiftOutline(c);
			return (() => {
				const __nsh_hv0 = element("image");
				prop(__nsh_hv0, "src", src);
				prop(__nsh_hv0, "style", {
					width: iconSize,
					height: iconSize
				});
				return __nsh_hv0;
			})();
		}
		if (k.kind === "caps") {
			const capsOn = p.shiftState() === "caps";
			return (() => {
				const __nsh_hv1 = element("view");
				prop(__nsh_hv1, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 5
				});
				const __nsh_hv2 = element("image");
				bindProp(__nsh_hv2, "src", () => iconCapsLock(c));
				prop(__nsh_hv2, "style", {
					width: 16,
					height: 16
				});
				append(__nsh_hv1, __nsh_hv2);
				insert(__nsh_hv1, [() => isWide ? (() => {
					const __nsh_hv3 = element("text");
					prop(__nsh_hv3, "style", {
						fontSize: 12,
						fontWeight: "500",
						color: c
					});
					const __nsh_hv4 = text("caps");
					append(__nsh_hv3, __nsh_hv4);
					return __nsh_hv3;
				})() : null, () => capsOn ? clone(__nsh_ht0) : null]);
				return __nsh_hv1;
			})();
		}
		if (k.kind === "backspace") return (() => {
			const __nsh_hv5 = element("image");
			bindProp(__nsh_hv5, "src", () => iconBackspace(c));
			prop(__nsh_hv5, "style", {
				width: iconSize + 1,
				height: iconSize + 1
			});
			return __nsh_hv5;
		})();
		if (k.kind === "return") return (() => {
			const __nsh_hv6 = element("view");
			prop(__nsh_hv6, "style", {
				flexDirection: "row",
				alignItems: "center",
				gap: 4
			});
			const __nsh_hv8 = element("text");
			prop(__nsh_hv8, "style", {
				fontSize: 13,
				fontWeight: "500",
				color: c
			});
			const __nsh_hv9 = text("return");
			append(__nsh_hv8, __nsh_hv9);
			append(__nsh_hv6, __nsh_hv8);
			insert(__nsh_hv6, () => !compact ? (() => {
				const __nsh_hv7 = element("image");
				bindProp(__nsh_hv7, "src", () => iconReturn(c));
				prop(__nsh_hv7, "style", {
					width: 15,
					height: 15
				});
				return __nsh_hv7;
			})() : null, __nsh_hv8);
			return __nsh_hv6;
		})();
		if (k.kind === "tab") return (() => {
			const __nsh_hv10 = element("view");
			prop(__nsh_hv10, "style", {
				flexDirection: "row",
				alignItems: "center",
				gap: 4
			});
			const __nsh_hv11 = element("image");
			bindProp(__nsh_hv11, "src", () => iconTab(c));
			prop(__nsh_hv11, "style", {
				width: 15,
				height: 15
			});
			append(__nsh_hv10, __nsh_hv11);
			insert(__nsh_hv10, () => isWide ? (() => {
				const __nsh_hv12 = element("text");
				prop(__nsh_hv12, "style", {
					fontSize: 12,
					fontWeight: "500",
					color: c
				});
				const __nsh_hv13 = text("tab");
				append(__nsh_hv12, __nsh_hv13);
				return __nsh_hv12;
			})() : null);
			return __nsh_hv10;
		})();
		if (k.kind === "emoji") return (() => {
			const __nsh_hv14 = element("image");
			bindProp(__nsh_hv14, "src", () => iconGlobe(c));
			prop(__nsh_hv14, "style", {
				width: iconSize,
				height: iconSize
			});
			return __nsh_hv14;
		})();
		if (k.kind === "dismiss") return (() => {
			const __nsh_hv15 = element("image");
			bindProp(__nsh_hv15, "src", () => iconDismissKeyboard(c));
			prop(__nsh_hv15, "style", {
				width: iconSize + 1,
				height: iconSize + 1
			});
			return __nsh_hv15;
		})();
		if (k.kind === "left") return (() => {
			const __nsh_hv16 = element("image");
			bindProp(__nsh_hv16, "src", () => iconChevronLeft(c));
			prop(__nsh_hv16, "style", {
				width: 16,
				height: 16
			});
			return __nsh_hv16;
		})();
		if (k.kind === "right") return (() => {
			const __nsh_hv17 = element("image");
			bindProp(__nsh_hv17, "src", () => iconChevronRight(c));
			prop(__nsh_hv17, "style", {
				width: 16,
				height: 16
			});
			return __nsh_hv17;
		})();
		if (k.kind === "up") return (() => {
			const __nsh_hv18 = element("image");
			bindProp(__nsh_hv18, "src", () => iconChevronUp(c));
			prop(__nsh_hv18, "style", {
				width: 15,
				height: 15
			});
			return __nsh_hv18;
		})();
		if (k.kind === "down") return (() => {
			const __nsh_hv19 = element("image");
			bindProp(__nsh_hv19, "src", () => iconChevronDown(c));
			prop(__nsh_hv19, "style", {
				width: 15,
				height: 15
			});
			return __nsh_hv19;
		})();
		if (k.kind === "char") {
			const base = k.label ?? "";
			const mainLabel = base.length === 1 && base >= "a" && base <= "z" ? isUpper() ? base.toUpperCase() : base : isWide && p.shiftState() === "once" && k.alt ? k.alt : base;
			const showSubLegend = Boolean(k.alt) && !compact;
			const subLabel = isWide && p.shiftState() === "once" && k.alt ? base : k.alt ?? "";
			if (showSubLegend) return (() => {
				const __nsh_hv20 = element("view");
				prop(__nsh_hv20, "style", {
					flex: 1,
					width: "100%",
					alignItems: "center",
					justifyContent: "center",
					paddingTop: 2,
					paddingBottom: 2
				});
				const __nsh_hv21 = element("text");
				bindProp(__nsh_hv21, "style", () => ({
					fontSize: 9,
					fontWeight: "500",
					color: pal.fgAlt,
					lineHeight: 11
				}));
				insert(__nsh_hv21, subLabel);
				const __nsh_hv22 = element("text");
				prop(__nsh_hv22, "style", {
					fontSize: isWide ? 16 : 17,
					fontWeight: "400",
					color: c,
					lineHeight: 19
				});
				insert(__nsh_hv22, mainLabel);
				append(__nsh_hv20, __nsh_hv21);
				append(__nsh_hv20, __nsh_hv22);
				return __nsh_hv20;
			})();
			return (() => {
				const __nsh_hv23 = element("text");
				prop(__nsh_hv23, "style", {
					fontSize: compact ? 19 : 18,
					fontWeight: "400",
					color: c
				});
				insert(__nsh_hv23, mainLabel);
				return __nsh_hv23;
			})();
		}
		return (() => {
			const __nsh_hv24 = element("text");
			prop(__nsh_hv24, "style", {
				fontSize: 13,
				fontWeight: "500",
				color: c
			});
			insert(__nsh_hv24, () => k.label ?? "");
			return __nsh_hv24;
		})();
	};
	return (() => {
		const __nsh_hv25 = element("view");
		prop(__nsh_hv25, "accessible", true);
		prop(__nsh_hv25, "role", "button");
		bindProp(__nsh_hv25, "accessibilityLabel", () => a11yLabel());
		bindProp(__nsh_hv25, "style", () => ({
			flex: k.flex ?? 1,
			height: p.keyHeight,
			borderRadius: p.radius,
			backgroundColor: bg(),
			borderBottomWidth: 1,
			borderBottomColor: p.palette().keyShadow,
			alignItems: "center",
			justifyContent: "center"
		}));
		prop(__nsh_hv25, "onPressDown", (ev) => p.onKeyDown(k, readEventY(ev)));
		prop(__nsh_hv25, "onMouseMove", (ev) => p.onKeyMove(k, readEventY(ev)));
		prop(__nsh_hv25, "onPressUp", () => p.onKeyUp(k));
		prop(__nsh_hv25, "onMouseLeave", () => p.onKeyCancel(k));
		insert(__nsh_hv25, () => renderGlyph());
		return __nsh_hv25;
	})();
}
function KeyboardTopBar(p) {
	return (() => {
		const __nsh_hv26 = element("view");
		bindProp(__nsh_hv26, "style", () => ({
			height: p.mode() === "ios-compact" || p.mode() === "ipados-floating" ? 34 : 36,
			flexDirection: "row",
			alignItems: "center",
			paddingHorizontal: p.mode() === "ios-compact" ? 6 : 10,
			gap: 6,
			backgroundColor: p.palette().barBg,
			borderBottomWidth: 1,
			borderBottomColor: p.palette().divider
		}));
		const __nsh_hv35 = element("view");
		prop(__nsh_hv35, "style", {
			flex: 1,
			height: 28,
			flexDirection: "row",
			alignItems: "center",
			justifyContent: "center"
		});
		insert(__nsh_hv35, () => {
			const pal = p.palette();
			const m = p.mode();
			const prev = p.previewChar();
			if (prev && (m === "ios-compact" || m === "ipados-floating")) return (() => {
				const __nsh_hv36 = element("view");
				bindProp(__nsh_hv36, "style", () => ({
					minWidth: 40,
					height: 28,
					paddingHorizontal: 14,
					borderRadius: 9,
					backgroundColor: pal.keyBg,
					borderWidth: 1,
					borderColor: pal.shellBorder,
					alignItems: "center",
					justifyContent: "center"
				}));
				const __nsh_hv37 = element("text");
				bindProp(__nsh_hv37, "style", () => ({
					fontSize: 18,
					fontWeight: "600",
					color: pal.fg
				}));
				insert(__nsh_hv37, prev);
				append(__nsh_hv36, __nsh_hv37);
				return __nsh_hv36;
			})();
			const suggestions = computeSuggestions(p.wordPrefix());
			return (() => {
				const __nsh_hv38 = element("view");
				prop(__nsh_hv38, "style", {
					flex: 1,
					flexDirection: "row",
					alignItems: "center"
				});
				insert(__nsh_hv38, () => suggestions.map((word, idx) => (() => {
					const __nsh_hv39 = element("view");
					bindProp(__nsh_hv39, "style", () => ({
						flex: 1,
						flexDirection: "row",
						alignItems: "center",
						justifyContent: "center",
						height: 26,
						borderLeftWidth: idx === 0 ? 0 : 1,
						borderLeftColor: pal.divider
					}));
					const __nsh_hv40 = element("view");
					prop(__nsh_hv40, "accessible", true);
					prop(__nsh_hv40, "role", "button");
					prop(__nsh_hv40, "accessibilityLabel", `Suggestion ${word}`);
					prop(__nsh_hv40, "style", {
						flex: 1,
						height: 26,
						borderRadius: 6,
						alignItems: "center",
						justifyContent: "center"
					});
					prop(__nsh_hv40, "onPress", () => p.onSuggestion(word));
					const __nsh_hv41 = element("text");
					prop(__nsh_hv41, "numberOfLines", 1);
					bindProp(__nsh_hv41, "style", () => ({
						fontSize: 13,
						fontWeight: idx === 0 ? "600" : "400",
						color: pal.fg
					}));
					insert(__nsh_hv41, word);
					append(__nsh_hv40, __nsh_hv41);
					append(__nsh_hv39, __nsh_hv40);
					return __nsh_hv39;
				})()));
				return __nsh_hv38;
			})();
		});
		append(__nsh_hv26, __nsh_hv35);
		insert(__nsh_hv26, () => {
			const m = p.mode();
			const pal = p.palette();
			if (m === "ios-compact" || m === "ipados-floating") return null;
			return (() => {
				const __nsh_hv27 = element("view");
				prop(__nsh_hv27, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 4
				});
				const __nsh_hv28 = element("view");
				prop(__nsh_hv28, "accessible", true);
				prop(__nsh_hv28, "role", "button");
				prop(__nsh_hv28, "accessibilityLabel", "Key Escape");
				bindProp(__nsh_hv28, "style", () => ({
					height: 26,
					paddingHorizontal: 9,
					borderRadius: 7,
					backgroundColor: pal.pillBg,
					alignItems: "center",
					justifyContent: "center"
				}));
				prop(__nsh_hv28, "onPress", () => sendHidKey(HID.ESC, 0, 0));
				const __nsh_hv29 = element("text");
				bindProp(__nsh_hv29, "style", () => ({
					fontSize: 11,
					fontWeight: "600",
					color: pal.fg
				}));
				const __nsh_hv30 = text("esc");
				append(__nsh_hv29, __nsh_hv30);
				append(__nsh_hv28, __nsh_hv29);
				const __nsh_hv31 = element("view");
				prop(__nsh_hv31, "accessible", true);
				prop(__nsh_hv31, "role", "button");
				prop(__nsh_hv31, "accessibilityLabel", "Undo");
				bindProp(__nsh_hv31, "style", () => ({
					width: 28,
					height: 26,
					borderRadius: 7,
					backgroundColor: pal.pillBg,
					alignItems: "center",
					justifyContent: "center"
				}));
				prop(__nsh_hv31, "onPress", () => sendHidKey(HID.Z, MOD.META, 0));
				const __nsh_hv32 = element("image");
				bindProp(__nsh_hv32, "src", () => iconUndo(pal.fg));
				prop(__nsh_hv32, "style", {
					width: 14,
					height: 14
				});
				append(__nsh_hv31, __nsh_hv32);
				const __nsh_hv33 = element("view");
				prop(__nsh_hv33, "accessible", true);
				prop(__nsh_hv33, "role", "button");
				prop(__nsh_hv33, "accessibilityLabel", "Redo");
				bindProp(__nsh_hv33, "style", () => ({
					width: 28,
					height: 26,
					borderRadius: 7,
					backgroundColor: pal.pillBg,
					alignItems: "center",
					justifyContent: "center"
				}));
				prop(__nsh_hv33, "onPress", () => sendHidKey(HID.Z, MOD.META | MOD.SHIFT, 0));
				const __nsh_hv34 = element("image");
				bindProp(__nsh_hv34, "src", () => iconRedo(pal.fg));
				prop(__nsh_hv34, "style", {
					width: 14,
					height: 14
				});
				append(__nsh_hv33, __nsh_hv34);
				append(__nsh_hv27, __nsh_hv28);
				append(__nsh_hv27, __nsh_hv31);
				append(__nsh_hv27, __nsh_hv33);
				return __nsh_hv27;
			})();
		}, __nsh_hv35);
		insert(__nsh_hv26, () => {
			const m = p.mode();
			const pal = p.palette();
			if (m === "ios-compact") return null;
			return (() => {
				const __nsh_hv42 = element("view");
				prop(__nsh_hv42, "style", {
					flexDirection: "row",
					alignItems: "center",
					gap: 4
				});
				const __nsh_hv45 = element("view");
				prop(__nsh_hv45, "accessible", true);
				prop(__nsh_hv45, "role", "button");
				prop(__nsh_hv45, "accessibilityLabel", "Close Keyboard");
				bindProp(__nsh_hv45, "style", () => ({
					width: 28,
					height: 26,
					borderRadius: 7,
					backgroundColor: pal.pillBg,
					alignItems: "center",
					justifyContent: "center"
				}));
				bindProp(__nsh_hv45, "onPress", () => p.onClose);
				const __nsh_hv46 = element("image");
				bindProp(__nsh_hv46, "src", () => iconDismissKeyboard(pal.fg));
				prop(__nsh_hv46, "style", {
					width: 15,
					height: 15
				});
				append(__nsh_hv45, __nsh_hv46);
				append(__nsh_hv42, __nsh_hv45);
				insert(__nsh_hv42, () => p.canFloat() ? (() => {
					const __nsh_hv43 = element("view");
					prop(__nsh_hv43, "accessible", true);
					prop(__nsh_hv43, "role", "button");
					bindProp(__nsh_hv43, "accessibilityLabel", () => p.floating() ? "Dock Keyboard" : "Float Keyboard");
					bindProp(__nsh_hv43, "style", () => ({
						width: 28,
						height: 26,
						borderRadius: 7,
						backgroundColor: p.floating() ? pal.accentBg : pal.pillBg,
						alignItems: "center",
						justifyContent: "center"
					}));
					bindProp(__nsh_hv43, "onPress", () => p.onToggleFloat);
					const __nsh_hv44 = element("image");
					bindProp(__nsh_hv44, "src", () => iconFloatToggle(p.floating() ? "#FFFFFF" : pal.fg, p.floating()));
					prop(__nsh_hv44, "style", {
						width: 15,
						height: 15
					});
					append(__nsh_hv43, __nsh_hv44);
					return __nsh_hv43;
				})() : null, __nsh_hv45);
				return __nsh_hv42;
			})();
		});
		return __nsh_hv26;
	})();
}
function VirtualKeyboard(props) {
	const page = signal("alpha");
	const shiftState = signal("off");
	const ctrlArmed = signal(false);
	const altArmed = signal(false);
	const floating = signal(false);
	const floatPos = signal(null);
	const pressedId = signal(null);
	const previewChar = signal(null);
	const wordPrefix = signal("");
	let lastShiftTapAt = 0;
	let bsDelayTimer = null;
	let bsRepeatTimer = null;
	let flickStartY = null;
	let flickTriggered = false;
	const stopBackspaceRepeat = () => {
		if (bsDelayTimer) {
			clearTimeout(bsDelayTimer);
			bsDelayTimer = null;
		}
		if (bsRepeatTimer) {
			clearInterval(bsRepeatTimer);
			bsRepeatTimer = null;
		}
	};
	cleanup(() => {
		stopBackspaceRepeat();
	});
	host.on("ewok.window.moved", (ev) => {
		if (ev?.window !== "virtual-keyboard") return;
		if (typeof ev.x === "number" && typeof ev.y === "number") floatPos.set({
			x: ev.x,
			y: ev.y
		});
	});
	const bounds = () => computeKeyboardBounds(props.displayWidth(), props.displayHeight(), floating(), floatPos());
	const palette = () => resolveKeyboardPalette(props.tokens());
	let lastBoundsKey = "";
	let lastInsetH = -1;
	let syncTimer = null;
	const applyWindowSync = () => {
		if (!props.open()) return;
		const b = bounds();
		const key = `${b.x},${b.y},${b.width},${b.height}`;
		if (key !== lastBoundsKey) {
			lastBoundsKey = key;
			Window.get(VIRTUAL_KEYBOARD_WIN_ID)?.setBounds({
				origin: {
					x: b.x,
					y: b.y
				},
				size: {
					width: b.width,
					height: b.height
				}
			});
		}
		const tok = props.tokens();
		const isLight = tok["--is-light"];
		const isPixel = tok["--is-pixel"];
		host.call("ewok.window.setBackdrop", {
			window: VIRTUAL_KEYBOARD_WIN_ID,
			style: isPixel ? "none" : "acrylic",
			radius: 22,
			tint: isLight ? 619639287 : 773200162,
			cornerRadius: b.cornerRadius
		}).catch(() => {});
	};
	cleanup(() => {
		if (syncTimer) {
			clearTimeout(syncTimer);
			syncTimer = null;
		}
	});
	effect(() => {
		if (!props.open()) {
			stopBackspaceRepeat();
			pressedId.set(null);
			previewChar.set(null);
			lastBoundsKey = "";
			if (syncTimer) {
				clearTimeout(syncTimer);
				syncTimer = null;
			}
			if (lastInsetH !== 0) {
				lastInsetH = 0;
				host.call("ewok.display.setInsets", {
					keyboardHeight: 0,
					keyboardAnimMs: 200
				}).catch(() => {});
			}
			return;
		}
		const b = bounds();
		const insetH = b.mode === "ipados-floating" ? 0 : b.height;
		if (insetH !== lastInsetH) {
			lastInsetH = insetH;
			host.call("ewok.display.setInsets", {
				keyboardHeight: insetH,
				keyboardAnimMs: 220
			}).catch(() => {});
		}
		applyWindowSync();
		if (syncTimer) clearTimeout(syncTimer);
		syncTimer = setTimeout(() => {
			syncTimer = null;
			lastBoundsKey = "";
			applyWindowSync();
		}, 24);
	});
	effect(() => {
		if (props.displayWidth() < 640 && floating()) floating.set(false);
	});
	const extraModsMask = () => (ctrlArmed() ? MOD.CTRL : 0) | (altArmed() ? MOD.ALT : 0);
	const consumeTransientMods = () => {
		if (shiftState() === "once") shiftState.set("off");
		if (ctrlArmed()) ctrlArmed.set(false);
		if (altArmed()) altArmed.set(false);
	};
	const fireBackspaceOnce = () => {
		sendHidKey(HID.BACKSPACE, extraModsMask(), 0);
		const cur = wordPrefix();
		if (cur.length > 0) wordPrefix.set(cur.slice(0, -1));
	};
	const commitSuggestion = (word) => {
		const cur = wordPrefix();
		let tail = word;
		if (cur && word.toLowerCase().startsWith(cur.toLowerCase())) tail = word.slice(cur.length);
		else if (cur) for (let i = 0; i < cur.length; i++) sendHidKey(HID.BACKSPACE, 0, 0);
		sendTextCommit(`${tail} `);
		wordPrefix.set("");
		if (shiftState() === "once") shiftState.set("off");
	};
	const resolveCharForKey = (k, useAlt) => {
		const base = k.label ?? "";
		if (useAlt && k.alt) return k.alt;
		if (base.length === 1 && base >= "a" && base <= "z") return shiftState() !== "off" ? base.toUpperCase() : base;
		if (bounds().mode === "ipados-wide" && shiftState() === "once" && k.alt) return k.alt;
		return base;
	};
	const triggerKey = (k, flicked = false) => {
		const mods = extraModsMask();
		switch (k.kind) {
			case "char": {
				const ch = resolveCharForKey(k, flicked);
				sendCharacter(ch, mods);
				if (mods === 0 && /^[A-Za-z]$/.test(ch)) wordPrefix.set((wordPrefix() + ch).slice(-24));
				else wordPrefix.set("");
				consumeTransientMods();
				break;
			}
			case "shift": {
				const now = Date.now();
				const cur = shiftState();
				if (cur === "caps") shiftState.set("off");
				else if (cur === "once" && now - lastShiftTapAt <= 360) shiftState.set("caps");
				else if (cur === "once") shiftState.set("off");
				else shiftState.set("once");
				lastShiftTapAt = now;
				break;
			}
			case "caps":
				shiftState.set(shiftState() === "caps" ? "off" : "caps");
				break;
			case "backspace":
				fireBackspaceOnce();
				break;
			case "return":
				sendHidKey(HID.ENTER, mods, 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "tab":
				sendHidKey(HID.TAB, mods, 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "esc":
				sendHidKey(HID.ESC, mods, 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "space":
				sendHidKey(HID.SPACE, mods, mods === 0 ? 32 : 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "ctrl":
				ctrlArmed.set(!ctrlArmed());
				break;
			case "alt":
				altArmed.set(!altArmed());
				break;
			case "left":
				sendHidKey(HID.LEFT, mods, 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "right":
				sendHidKey(HID.RIGHT, mods, 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "up":
				sendHidKey(HID.UP, mods, 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "down":
				sendHidKey(HID.DOWN, mods, 0);
				wordPrefix.set("");
				consumeTransientMods();
				break;
			case "page-numbers":
				page.set("numbers");
				break;
			case "page-symbols":
				page.set(page() === "symbols" ? "alpha" : "symbols");
				break;
			case "page-alpha":
				page.set("alpha");
				break;
			case "emoji":
				page.set(page() === "emoji" ? "alpha" : "emoji");
				break;
			case "dismiss": props.onClose();
		}
	};
	const handleKeyDown = (k, y) => {
		pressedId.set(k.id);
		flickTriggered = false;
		flickStartY = y;
		if (k.kind === "char") previewChar.set(resolveCharForKey(k, false));
		if (k.kind === "backspace") {
			stopBackspaceRepeat();
			fireBackspaceOnce();
			bsDelayTimer = setTimeout(() => {
				bsRepeatTimer = setInterval(() => {
					fireBackspaceOnce();
				}, 75);
			}, 420);
		}
	};
	const handleKeyMove = (k, y) => {
		if (pressedId() === k.id && k.kind === "char" && k.alt && bounds().mode === "ipados-regular" && flickStartY !== null && y !== null && y - flickStartY >= 12) {
			flickTriggered = true;
			previewChar.set(k.alt);
		}
	};
	const handleKeyUp = (k) => {
		const wasPressed = pressedId() === k.id;
		pressedId.set(null);
		previewChar.set(null);
		flickStartY = null;
		if (k.kind === "backspace") {
			stopBackspaceRepeat();
			return;
		}
		if (wasPressed) triggerKey(k, flickTriggered);
		flickTriggered = false;
	};
	const handleKeyCancel = (k) => {
		if (pressedId() === k.id) {
			pressedId.set(null);
			previewChar.set(null);
			flickStartY = null;
			flickTriggered = false;
			if (k.kind === "backspace") stopBackspaceRepeat();
		}
	};
	return component(Window, {
		id: VIRTUAL_KEYBOARD_WIN_ID,
		get open() {
			return props.open();
		},
		kind: "overlay",
		level: "screenSaver",
		frame: "none",
		pointerEvents: "auto",
		get defaultPosition() {
			return {
				x: bounds().x,
				y: bounds().y
			};
		},
		get defaultSize() {
			return {
				width: bounds().width,
				height: bounds().height
			};
		},
		transparent: true,
		focusable: false,
		movable: false,
		resizable: false,
		minimizable: false,
		maximizable: false,
		closable: false,
		taskbar: false,
		shadow: false,
		get children() {
			return cond(() => props.open(), () => (() => {
				const __nsh_hv47 = element("view");
				prop(__nsh_hv47, "accessible", true);
				bindProp(__nsh_hv47, "accessibilityLabel", () => `Virtual Keyboard (${bounds().mode})`);
				bindProp(__nsh_hv47, "style", () => ({
					width: bounds().width,
					height: bounds().height,
					borderRadius: bounds().cornerRadius,
					backgroundColor: palette().shellBg,
					borderWidth: bounds().cornerRadius > 0 ? 1 : 0,
					borderTopWidth: 1,
					borderColor: palette().shellBorder,
					overflow: "hidden",
					flexDirection: "column"
				}));
				insert(__nsh_hv47, [
					component(KeyboardTopBar, {
						mode: () => bounds().mode,
						canFloat: () => props.displayWidth() >= 640,
						floating,
						palette,
						previewChar,
						wordPrefix,
						onSuggestion: commitSuggestion,
						onToggleFloat: () => floating.set(!floating()),
						get onClose() {
							return props.onClose;
						}
					}),
					() => {
						const b = bounds();
						const m = b.mode;
						const p = page();
						const isIos = m === "ios-compact";
						const isFloating = m === "ipados-floating";
						const isWide = m === "ipados-wide";
						if (p === "emoji") {
							const compact = isIos || isFloating;
							return (() => {
								const __nsh_hv48 = element("view");
								prop(__nsh_hv48, "style", {
									flex: 1,
									paddingHorizontal: compact ? 6 : 12,
									paddingVertical: 8,
									justifyContent: "space-between",
									gap: 6
								});
								const __nsh_hv52 = element("view");
								prop(__nsh_hv52, "style", {
									flexDirection: "row",
									gap: 6,
									height: compact ? 38 : 40
								});
								const __nsh_hv53 = element("view");
								prop(__nsh_hv53, "accessible", true);
								prop(__nsh_hv53, "role", "button");
								prop(__nsh_hv53, "accessibilityLabel", "Back to ABC");
								bindProp(__nsh_hv53, "style", () => ({
									flex: 1.5,
									borderRadius: 7,
									backgroundColor: palette().modBg,
									alignItems: "center",
									justifyContent: "center"
								}));
								prop(__nsh_hv53, "onPress", () => page.set("alpha"));
								const __nsh_hv54 = element("text");
								bindProp(__nsh_hv54, "style", () => ({
									fontSize: 13,
									fontWeight: "600",
									color: palette().fg
								}));
								const __nsh_hv55 = text("ABC");
								append(__nsh_hv54, __nsh_hv55);
								append(__nsh_hv53, __nsh_hv54);
								const __nsh_hv56 = element("view");
								prop(__nsh_hv56, "accessible", true);
								prop(__nsh_hv56, "role", "button");
								prop(__nsh_hv56, "accessibilityLabel", "Key Space");
								bindProp(__nsh_hv56, "style", () => ({
									flex: 4.5,
									borderRadius: 7,
									backgroundColor: palette().keyBg,
									alignItems: "center",
									justifyContent: "center"
								}));
								prop(__nsh_hv56, "onPress", () => sendHidKey(HID.SPACE, 0, 32));
								const __nsh_hv57 = element("text");
								bindProp(__nsh_hv57, "style", () => ({
									fontSize: 13,
									fontWeight: "500",
									color: palette().fg
								}));
								const __nsh_hv58 = text("space");
								append(__nsh_hv57, __nsh_hv58);
								append(__nsh_hv56, __nsh_hv57);
								const __nsh_hv59 = element("view");
								prop(__nsh_hv59, "accessible", true);
								prop(__nsh_hv59, "role", "button");
								prop(__nsh_hv59, "accessibilityLabel", "Key Backspace");
								bindProp(__nsh_hv59, "style", () => ({
									flex: 1.4,
									borderRadius: 7,
									backgroundColor: palette().modBg,
									alignItems: "center",
									justifyContent: "center"
								}));
								prop(__nsh_hv59, "onPress", fireBackspaceOnce);
								const __nsh_hv60 = element("image");
								bindProp(__nsh_hv60, "src", () => iconBackspace(palette().fg));
								prop(__nsh_hv60, "style", {
									width: 18,
									height: 18
								});
								append(__nsh_hv59, __nsh_hv60);
								append(__nsh_hv52, __nsh_hv53);
								append(__nsh_hv52, __nsh_hv56);
								append(__nsh_hv52, __nsh_hv59);
								append(__nsh_hv48, __nsh_hv52);
								insert(__nsh_hv48, () => EMOJI_ROWS.map((row) => (() => {
									const __nsh_hv49 = element("view");
									prop(__nsh_hv49, "style", {
										flexDirection: "row",
										gap: 6,
										flex: 1
									});
									insert(__nsh_hv49, () => row.map((em) => (() => {
										const __nsh_hv50 = element("view");
										prop(__nsh_hv50, "accessible", true);
										prop(__nsh_hv50, "role", "button");
										prop(__nsh_hv50, "accessibilityLabel", `Emoji ${em}`);
										bindProp(__nsh_hv50, "style", () => ({
											flex: 1,
											borderRadius: 8,
											backgroundColor: palette().keyBg,
											alignItems: "center",
											justifyContent: "center"
										}));
										prop(__nsh_hv50, "onPress", () => sendTextCommit(em));
										const __nsh_hv51 = element("text");
										prop(__nsh_hv51, "style", { fontSize: compact ? 18 : 20 });
										insert(__nsh_hv51, em);
										append(__nsh_hv50, __nsh_hv51);
										return __nsh_hv50;
									})()));
									return __nsh_hv49;
								})()), __nsh_hv52);
								return __nsh_hv48;
							})();
						}
						const rows = rowsFor(m, p);
						const rowCount = rows.length;
						const bigPhone = isIos && b.width >= 500;
						const padX = isIos ? bigPhone ? 8 : 4 : isFloating ? 6 : 10;
						const padY = isIos ? bigPhone ? 10 : 6 : 8;
						const rowGap = isIos ? bigPhone ? 11 : 7 : isWide ? 6 : 7;
						const keyGap = isIos ? bigPhone ? 7 : 5 : isFloating ? 4 : 6;
						const radius = isIos ? bigPhone ? 7 : 5 : isFloating ? 6 : 7;
						const topH = isIos || isFloating ? 34 : 36;
						const chinH = isIos ? bigPhone ? 42 : 30 : isFloating ? 22 : 0;
						const gridAvailH = Math.max(140, b.height - topH - chinH - padY * 2);
						const keyH = Math.max(32, Math.floor((gridAvailH - rowGap * (rowCount - 1)) / rowCount));
						return (() => {
							const __nsh_hv61 = element("view");
							prop(__nsh_hv61, "style", {
								flex: 1,
								paddingHorizontal: padX,
								paddingVertical: padY,
								gap: rowGap,
								justifyContent: "center"
							});
							insert(__nsh_hv61, () => rows.map((row, rowIdx) => {
								const indentX = (isIos || isFloating) && p === "alpha" && rowIdx === 1 ? Math.max(10, Math.round(b.width * .045)) : 0;
								return (() => {
									const __nsh_hv62 = element("view");
									prop(__nsh_hv62, "style", {
										flexDirection: "row",
										gap: keyGap,
										paddingHorizontal: indentX,
										height: keyH,
										alignItems: "center"
									});
									insert(__nsh_hv62, () => row.map((k) => component(KeyButton, {
										keyDef: k,
										mode: m,
										keyHeight: keyH,
										radius,
										palette,
										shiftState,
										ctrlArmed,
										altArmed,
										page,
										pressedId,
										onKeyDown: handleKeyDown,
										onKeyMove: handleKeyMove,
										onKeyUp: handleKeyUp,
										onKeyCancel: handleKeyCancel
									})));
									return __nsh_hv62;
								})();
							}));
							return __nsh_hv61;
						})();
					},
					() => {
						const b = bounds();
						const m = b.mode;
						const pal = palette();
						if (m === "ios-compact") {
							const bigPhone = b.width >= 500;
							return (() => {
								const __nsh_hv63 = element("view");
								prop(__nsh_hv63, "style", {
									height: bigPhone ? 42 : 30,
									flexDirection: "row",
									alignItems: "center",
									justifyContent: "space-between",
									paddingHorizontal: bigPhone ? 24 : 18,
									paddingBottom: bigPhone ? 6 : 4
								});
								const __nsh_hv64 = element("view");
								prop(__nsh_hv64, "accessible", true);
								prop(__nsh_hv64, "role", "button");
								prop(__nsh_hv64, "accessibilityLabel", "Switch Emoji");
								prop(__nsh_hv64, "style", {
									width: bigPhone ? 38 : 32,
									height: bigPhone ? 30 : 24,
									alignItems: "center",
									justifyContent: "center"
								});
								prop(__nsh_hv64, "onPress", () => page.set(page() === "emoji" ? "alpha" : "emoji"));
								const __nsh_hv65 = element("image");
								bindProp(__nsh_hv65, "src", () => iconGlobe(pal.fgAlt));
								prop(__nsh_hv65, "style", {
									width: bigPhone ? 22 : 18,
									height: bigPhone ? 22 : 18
								});
								append(__nsh_hv64, __nsh_hv65);
								const __nsh_hv66 = element("view");
								bindProp(__nsh_hv66, "style", () => ({
									width: bigPhone ? 134 : 96,
									height: 4,
									borderRadius: 2,
									backgroundColor: pal.grabber
								}));
								const __nsh_hv67 = element("view");
								prop(__nsh_hv67, "accessible", true);
								prop(__nsh_hv67, "role", "button");
								prop(__nsh_hv67, "accessibilityLabel", "Dismiss Keyboard");
								prop(__nsh_hv67, "style", {
									width: bigPhone ? 38 : 32,
									height: bigPhone ? 30 : 24,
									alignItems: "center",
									justifyContent: "center"
								});
								bindProp(__nsh_hv67, "onPress", () => props.onClose);
								const __nsh_hv68 = element("image");
								bindProp(__nsh_hv68, "src", () => iconDismissKeyboard(pal.fgAlt));
								prop(__nsh_hv68, "style", {
									width: bigPhone ? 23 : 19,
									height: bigPhone ? 23 : 19
								});
								append(__nsh_hv67, __nsh_hv68);
								append(__nsh_hv63, __nsh_hv64);
								append(__nsh_hv63, __nsh_hv66);
								append(__nsh_hv63, __nsh_hv67);
								return __nsh_hv63;
							})();
						}
						if (m === "ipados-floating") return (() => {
							const __nsh_hv69 = element("view");
							prop(__nsh_hv69, "accessible", true);
							prop(__nsh_hv69, "role", "button");
							prop(__nsh_hv69, "accessibilityLabel", "Drag Floating Keyboard");
							prop(__nsh_hv69, "style", {
								height: 22,
								alignItems: "center",
								justifyContent: "center"
							});
							prop(__nsh_hv69, "onPressDown", () => {
								host.call("ewok.window.startMove", { window: VIRTUAL_KEYBOARD_WIN_ID }).catch(() => {});
							});
							const __nsh_hv70 = element("view");
							bindProp(__nsh_hv70, "style", () => ({
								width: 68,
								height: 4,
								borderRadius: 2,
								backgroundColor: pal.grabber
							}));
							append(__nsh_hv69, __nsh_hv70);
							return __nsh_hv69;
						})();
						return null;
					}
				]);
				return __nsh_hv47;
			})());
		}
	});
}

//#endregion
//#region App.tsx
connect();
setDisplayInsets({
	top: 0,
	bottom: 0,
	left: 0,
	right: 0
});
wm.setPolicy({
	mode: "desktop",
	stripDecorations: false,
	noImplicitMenubar: false,
	autoMaximize: false
});
const config = signal(null);
const about = signal(false);
const controlCenterOpen = signal(false);
const keyboardOpen = signal(false);
let controlCenterDismissedAt = 0;
let loading = false;
effect(() => {
	if (display() === null || config() !== null || loading) return;
	loading = true;
	Promise.all([
		loadConfig(),
		readText("/etc/desk/settings.json").catch(() => null),
		readText("/tmp/desk-settings.json").catch(() => null),
		readText("/etc/desk/theme.json").catch(() => null),
		readText("/tmp/desk-theme.txt").catch(() => null)
	]).then(([c, saved, liveSaved, themeFile, themeTxt]) => {
		const base = {
			desktopTitle: c.desktop.title,
			desktopSubtitle: c.desktop.subtitle,
			wallpaperFit: c.wallpaper?.fit ?? "cover",
			wallpaperPreset: c.wallpaper ? wallpaperIdForPath(c.wallpaper.image) ?? "starwars" : "deep-space"
		};
		if (themeFile?.ok && themeFile.text) try {
			const tj = JSON.parse(themeFile.text);
			if (typeof tj.theme === "string" && tj.theme) base.theme = tj.theme;
		} catch {}
		if (saved?.ok && saved.text) try {
			Object.assign(base, JSON.parse(saved.text));
		} catch {}
		if (liveSaved?.ok && liveSaved.text) try {
			Object.assign(base, JSON.parse(liveSaved.text));
		} catch {}
		if (themeTxt?.ok && themeTxt.text?.trim()) base.theme = themeTxt.text.trim();
		mergePrefs(base);
		config.set(c);
	});
});
let lastBgKey = null;
effect(() => {
	const c = config();
	if (!c) return;
	const p = prefs();
	const img = wallpaperImageFor(p.wallpaperPreset, c.wallpaper?.image);
	const key = `${img ?? ""}::${p.wallpaperFit}`;
	if (key === lastBgKey) return;
	lastBgKey = key;
	setBackground(DESKTOP_WINDOW, img, p.wallpaperFit);
});
function launchItem(item) {
	return launch(item.app, item.args).catch((error) => {
		console.warn(`shell: launching ${item.app}: ${error.message}`);
		throw error;
	});
}
function openItem(item) {
	const existing = windowOf(item, windows());
	if (existing !== null) {
		(existing.state === "minimized" ? wm.restore(existing.id) : wm.activate(existing.id)).then((ok) => {
			if (!ok && !windows().some((w) => matches(item, w))) launchItem(item);
		});
		return;
	}
	launchItem(item);
}
function openAbout() {
	if (about()) Window.get("about")?.focus();
	else about.set(true);
}
/** The display minus what nothing should cover (a cutout, a round edge). */
const area = () => display().safe;
function toggleControlCenter() {
	if (Date.now() - controlCenterDismissedAt < 350) {
		controlCenterDismissedAt = 0;
		return;
	}
	controlCenterOpen.set(!controlCenterOpen());
}
function closeControlCenter(byDismiss = false) {
	if (!controlCenterOpen()) return;
	if (byDismiss) controlCenterDismissedAt = Date.now();
	controlCenterOpen.set(false);
}
function Shell() {
	return [
		component(About, {
			get open() {
				return about();
			},
			get onOpenChange() {
				return about.set;
			}
		}),
		component(ControlCenter, {
			open: controlCenterOpen,
			area: () => display()?.safe ?? {
				x: 0,
				y: 0,
				width: 1024,
				height: 768
			},
			get dock() {
				return config()?.dock ?? [];
			},
			keyboardOpen,
			onToggleKeyboard: () => keyboardOpen.set(!keyboardOpen()),
			onLaunch: openItem,
			onClose: closeControlCenter
		}),
		component(VirtualKeyboard, {
			open: keyboardOpen,
			displayWidth: () => display()?.width ?? 1024,
			displayHeight: () => display()?.height ?? 768,
			tokens,
			onClose: () => keyboardOpen.set(false)
		}),
		cond(() => display() !== null && config() !== null, () => [
			component(Desktop, {
				get display() {
					return display();
				},
				get config() {
					return config();
				}
			}),
			component(MenuBar, {
				get area() {
					return area();
				},
				get dock() {
					return config().dock;
				},
				onLaunch: openItem,
				onAbout: openAbout,
				controlCenterOpen,
				onToggleControlCenter: toggleControlCenter
			}),
			component(Dock, {
				get area() {
					return area();
				},
				get items() {
					return config().dock;
				},
				onLaunch: launchItem
			})
		])
	];
}
mount(Shell);

//#endregion