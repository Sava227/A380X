/* SPDX-License-Identifier: GPL-3.0-or-later
 * Messages of the aircraft for the pilot (a refused request and its reason, "SimBrief: ...") as the flyPad's own
 * toasts. frame.fp.note: n counts, `mine` = the request came from this tablet (or from no tablet). */
import { toast } from 'react-toastify';
import { getFrame, onFrame } from './bridge';

let seen = getFrame()?.fp?.note?.n ?? 0;
onFrame(() => {
  const note = getFrame()?.fp?.note;
  if (!note || note.n === seen) return;
  seen = note.n;
  if (!note.mine || !note.text || !document.querySelector('.Toastify')) return;   /* the tablet is off */
  if (note.refused) toast.error(note.text, { autoClose: 7000 }); else toast.info(note.text, { autoClose: 5000 });
});
