/* SPDX-License-Identifier: GPL-3.0-or-later
 * The checklists: an X-Plane command completes the next item (src/checklists-command.tsx), the dashboard shows every
 * change at once, and the titles within a list ("T.O", "LDG") are not items: they were a tick nobody can see, for which
 * the button needed one press more, and with the automatic ticks they marked the item above as left out.
 * Both tablets share the progress: src/checklists-sync.ts. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
export default {
  patches: {
    [`${EFB}/Efb.tsx`]: [
      ["import { Checklists, setAutomaticItemStates } from './Checklists/Checklists';", "import { Checklists, setAutomaticItemStates } from './Checklists/Checklists';\nimport { ChecklistCommand } from '@xp/checklists-command';"],
      ['                <div className="h-screen w-screen pr-6 pt-14">\n', '                <ChecklistCommand />\n                <div className="h-screen w-screen pr-6 pt-14">\n'],
    ],
    [`${EFB}/Store/features/checklists.ts`]: [
      ['  const checklists = (store.getState() as RootState).trackingChecklists.checklists[checklistIndex];\n  const numCompletedItems = checklists.items.filter((item) => item.completed).length;\n  return numCompletedItems / checklists.items.length;\n',
        "  const { checklists, aircraftChecklists } = (store.getState() as RootState).trackingChecklists;\n  const items = checklists[checklistIndex].items.filter((_, index) => aircraftChecklists[checklistIndex].items[index].type !== 'SUBLISTHEADER');\n  return items.filter((item) => item.completed).length / items.length;\n"],
    ],
    [`${EFB}/Checklists/CompletionButton.tsx`]: [
      ["    // skip line items\n    if (checklistItem.type !== undefined && checklistItem.type === 'LINE') return false;", "    // skip line items and titles\n    if (checklistItem.type === 'LINE' || checklistItem.type === 'SUBLISTHEADER') return false;"],
    ],
    [`${EFB}/Checklists/ChecklistItemComponent.tsx`]: [
      ['  const { selectedChecklistIndex, checklists } = useAppSelector((state) => state.trackingChecklists);\n',
        "  const { selectedChecklistIndex, checklists, aircraftChecklists } = useAppSelector((state) => state.trackingChecklists);\n  const isTitle = (itemIdx: number) => aircraftChecklists[selectedChecklistIndex].items[itemIdx]?.type === 'SUBLISTHEADER';\n"],
      ['.items.findIndex((item) => {\n', '.items.findIndex((item, itemIdx) => {\n    if (isTitle(itemIdx)) return false;\n'],
      ['    .some((item) => item.completed && (', '    .some((item, n) => item.completed && !isTitle(firstIncompleteIdx + n) && ('],
      ['    if (isLine) return; // lines are not clickable\n', '    if (isLine || isSubListHeader) return; // lines and titles are not clickable\n'],
    ],
    /* the widget kept the checklists as they were when the flight phase last changed, and its colors did not exist:
     * now those of the checklist's button */
    [`${EFB}/Dashboard/Widgets/Reminders/ChecklistsReminder.tsx`]: [
      ["import React, { useEffect, useState } from 'react';", "import React from 'react';"],
      ["color = 'text-colors-lime-400';", "color = 'text-utility-green';"],
      ["color = 'text-colors-orange-400';", "color = 'text-utility-amber';"],
      ['<Check className="text-colors-lime-400 ', '<Check className="text-utility-green '],
      ['  const [relevantChecklists, setRelevantChecklists] = useState(\n    [...checklists].filter((_, clIndex) => relevantChecklistIndices.includes(clIndex)),\n  );\n\n  const [flightPhase] = useSimVar(',
        '  const relevantChecklists = checklists.filter((_, clIndex) => relevantChecklistIndices.includes(clIndex));\n\n  useSimVar('],
      ['  useEffect(() => {\n    setRelevantChecklists([...checklists].filter((_, clIndex) => relevantChecklistIndices.includes(clIndex)));\n  }, [flightPhase]);\n\n', ''],
    ],
  },
};
