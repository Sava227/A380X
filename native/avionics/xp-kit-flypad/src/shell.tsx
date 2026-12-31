/* SPDX-License-Identifier: GPL-3.0-or-later
 * What this aircraft adds around FlyByWire's pages: the pages for its own functions with their toolbar buttons, and
 * the commands a380x/xp12/efb/page/... that open a page. patches/shell.mjs puts them into FlyByWire's Efb and ToolBar. */
import React, { useEffect } from 'react';
import { useHistory } from 'react-router-dom';
import { DoorOpen, FileEarmarkBarGraph, MegaphoneFill } from 'react-bootstrap-icons';
import { getFrame, onFrame } from './bridge';
import { Announcements } from './pages/Announcements';
import { Doors } from './pages/Doors';
import { FlightReport } from './pages/FlightReport';

export interface OwnPage { path: string; title: string; Icon: typeof DoorOpen; component: React.FC }
/** The titles are texts of src/pages (patches/pages.mjs). */
export const ownPages: OwnPage[] = [
  { path: '/doors', title: 'XP.Doors.Title', Icon: DoorOpen, component: Doors },
  { path: '/announcements', title: 'XP.Announcements.Title', Icon: MegaphoneFill, component: Announcements },
  { path: '/report', title: 'XP.Report.Title', Icon: FileEarmarkBarGraph, component: FlightReport },
];

/* frame.fp.nav = [count, page] of the last page command, in the order of its page names */
const PAGES = ['dashboard', 'dispatch', 'ground', 'performance', 'navigation', 'atc', 'failures', 'checklists', 'presets', 'settings'];
export const PageCommands: React.FC = () => {
  const history = useHistory();
  useEffect(() => {
    let seen = getFrame()?.fp?.nav?.[0] ?? 0;
    return onFrame(() => {
      const nav = getFrame()?.fp?.nav;
      if (!nav || nav[0] === seen) return;
      seen = nav[0];
      if (PAGES[nav[1]]) history.push(`/${PAGES[nav[1]]}`);
    });
  }, [history]);
  return null;
};
