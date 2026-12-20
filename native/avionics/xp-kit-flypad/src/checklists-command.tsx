/* SPDX-License-Identifier: GPL-3.0-or-later
 * A key or button for the checklists: the X-Plane command a380x/xp12/efb/action_3. The plugin counts its presses for the
 * tablet they are meant for (frame.fp.check). On the Checklists page a press is FlyByWire's own input event: the next
 * item, the complete list, then the next list. On any other page the press opens the Checklists page at the list that is
 * due, and ticks nothing the pilot has not seen. patches/checklists.mjs puts this into Efb.tsx. */
import React, { useEffect } from 'react';
import { useHistory, useLocation } from 'react-router-dom';
import { RootState, store, useAppDispatch } from '@efb/Store/store';
import { setSelectedChecklistIndex } from '@efb/Store/features/checklists';
import { getFrame, onFrame, post } from './bridge';
import { getVar, setVar } from './vars';

const COMPLETE_ITEM = 'L:A32NX_EFB_CHECKLIST_COMPLETE_ITEM';   /* CompletionButton.tsx acts on it and sets it back */
const OPTIONAL = '<< DEPARTURE CHANGE >>';                     /* CompletionButton.tsx leaves it out as well */

/* Of the lists after the last completed one, those of the latest flight phase so far: the selected one, or else the
 * first. So the lists come in order, and a pilot who left some out or began in the air gets the one for now. */
const dueList = (): number => {
  const { aircraftChecklists, checklists, selectedChecklistIndex } = (store.getState() as RootState).trackingChecklists;
  const phase = getVar('L:A32NX_FWC_FLIGHT_PHASE', 'Enum');
  const lastCompleted = checklists.map((list) => list.markedCompleted).lastIndexOf(true);
  const open = aircraftChecklists
    .map(({ name, flightphase }, index) => ({ index, name, flightphase }))
    .filter((list) => list.index > lastCompleted && list.flightphase <= phase && list.name !== OPTIONAL);
  const latest = open.filter((list) => list.flightphase === open[open.length - 1].flightphase);
  return (latest.find((list) => list.index === selectedChecklistIndex) ?? latest[0])?.index ?? selectedChecklistIndex;
};

export const ChecklistCommand: React.FC = () => {
  const dispatch = useAppDispatch();
  const history = useHistory();
  const shown = useLocation().pathname.startsWith('/checklists');

  useEffect(() => {
    if (!shown) return undefined;
    post('fp checklists 1', 'checklists');
    return () => post('fp checklists 0', 'checklists');
  }, [shown]);

  useEffect(() => {
    let seen = getFrame()?.fp?.check ?? 0;
    let presses = 0;
    return onFrame(() => {
      const count = getFrame()?.fp?.check ?? seen;
      if (count > seen) presses += count - seen;
      seen = count;
      if (presses === 0) return;
      if (!shown) {
        presses = 0;
        dispatch(setSelectedChecklistIndex(dueList()));
        history.push('/checklists');
      } else if (!getVar(COMPLETE_ITEM, 'bool')) {   /* one at a time */
        presses -= 1;
        setVar(COMPLETE_ITEM, 'bool', 1);
      }
    });
  }, [dispatch, history, shown]);

  return null;
};
