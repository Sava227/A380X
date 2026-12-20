/* SPDX-License-Identifier: GPL-3.0-or-later
 * The tablet page: the MSFS stand-in first, then FlyByWire's A380X flyPad (its own entry point), then what uses its
 * components and its store. template.html runs this with the first frame from the aircraft (window.__a380First),
 * because the flyPad reads its saved settings while it starts and the frame carries them. */
import './globals';
import '@a380/instruments/src/EFB/index';
import './notes';
import './shared-ofp';
import './checklists-sync';
import { reportError, watchPage } from './bridge';

window.addEventListener('error', (e) => reportError(`${e.message} (${e.lineno}:${e.colno})`));
window.addEventListener('unhandledrejection', (e) => console.warn(`flyPad: ${e.reason}`));
watchPage();
