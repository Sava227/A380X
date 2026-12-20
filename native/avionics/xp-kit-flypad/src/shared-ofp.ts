/* SPDX-License-Identifier: GPL-3.0-or-later
 * A SimBrief flight plan imported on one tablet (or before the page was loaded again) shows on this one too.
 * The plugin still has SimBrief's text, so nothing is downloaded a second time. The fuel and payload of the plan
 * were taken over by the tablet that imported it: this one only shows the plan. */
import { store } from '@efb/Store/store';
import { fetchSimbriefDataAction, setFuelImported, setPayloadImported, setToastPresented } from '@efb/Store/features/simBrief';
import { getFrame, onFrame } from './bridge';
import { lastPlanRead, readPlanAgain } from './network';

let busy = false;
onFrame(() => {
  const serial = getFrame()?.ofp?.serial ?? 0;
  if (busy || serial <= lastPlanRead()) return;
  busy = true;
  readPlanAgain(serial, async () => {
    const action = await fetchSimbriefDataAction('', '0');
    /* first the flag that FlyByWire has told about the plan: each of these draws the Dashboard again, and without the
     * flag it would take the missing aircraft type for a wrong one */
    store.dispatch(setToastPresented(true));
    store.dispatch(setFuelImported(true));
    store.dispatch(setPayloadImported(true));
    store.dispatch(action);
  }).catch((e) => console.warn(`flyPad: flight plan ${e}`)).finally(() => { busy = false; });
});
