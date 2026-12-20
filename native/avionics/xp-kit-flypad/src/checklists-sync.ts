/* SPDX-License-Identifier: GPL-3.0-or-later
 * One checklist progress for both tablets. FlyByWire keeps it in the page; the plugin holds a copy for the flight
 * ("lv XP_CL_<list>": bit 0 the list is marked complete, bit n + 1 its item n), which both pages follow and which a
 * page that starts again takes over. Only changed bits are sent, so that neither tablet undoes what the other one
 * ticked at the same moment. A new flight sets all of them to 0. */
import { batch } from 'react-redux';
import { RootState, store } from '@efb/Store/store';
import { setChecklistCompletion, setChecklistItemCompletion, TrackingChecklist } from '@efb/Store/features/checklists';
import { getFrame, onFrame, post } from './bridge';

const COMPLETE = 1;
const item = (n: number): number => 2 << n;
const name = (list: number): string => `XP_CL_${list}`;

const progress = (): TrackingChecklist[] => (store.getState() as RootState).trackingChecklists.checklists;
const bitsOf = ({ items, markedCompleted }: TrackingChecklist): number =>
  items.reduce((bits, { completed }, n) => (completed ? bits | item(n) : bits), markedCompleted ? COMPLETE : 0);

/* Per list: what this page shows, and the bits of it that the plugin has not handled yet */
interface Change { bits: number; id: number; until: number }
let known: number[] = [];
const changes: Change[][] = [];

const follow = (): void => {
  const frame = getFrame();
  const now = Date.now();
  const lists = progress();
  if (lists.length !== known.length) return;   /* the tablet was just switched on or off: send() is first */
  batch(() => known.forEach((shown, i) => {
    const shared = frame?.fp?.lv?.[name(i)];
    if (typeof shared !== 'number') return;   /* nothing ticked yet, or no room in the plugin: this page keeps its own */
    changes[i] = (changes[i] ?? []).filter((c) => !(c.id > 0 && frame.ack >= c.id) && now < c.until);
    const mine = changes[i].reduce((bits, c) => bits | c.bits, 0);
    const bits = (shared & ~mine) | (shown & mine);
    const changed = bits ^ shown;
    if (!changed) return;
    known[i] = bits;
    lists[i].items.forEach((_, n) => {
      if (changed & item(n)) {
        store.dispatch(setChecklistItemCompletion({ checklistIndex: i, itemIndex: n, completionValue: (bits & item(n)) !== 0 }));
      }
    });
    if (changed & COMPLETE) store.dispatch(setChecklistCompletion({ checklistIndex: i, completion: (bits & COMPLETE) !== 0 }));
  }));
};

const send = (): void => {
  const lists = progress();
  if (lists.length !== known.length) {   /* the tablet was switched on (new lists, nothing ticked) or off (no lists) */
    known = lists.map(bitsOf);
    follow();
    return;
  }
  lists.forEach((list, i) => {
    const bits = bitsOf(list);
    const changed = bits ^ known[i];
    if (!changed) return;
    known[i] = bits;
    const change: Change = { bits: changed, id: 0, until: Date.now() + 2500 };
    (changes[i] ??= []).push(change);
    post(`lv ${name(i)} ${bits & changed} ${changed & ~bits}`, '', (id) => { change.id = id; });
  });
};

/* A reset is many changes of the store in a row: they are looked at together, after the last one. */
let last = progress();
let waiting = false;
store.subscribe(() => {
  if (waiting || progress() === last) return;
  waiting = true;
  queueMicrotask(() => {
    waiting = false;
    last = progress();
    send();
  });
});
onFrame(follow);
