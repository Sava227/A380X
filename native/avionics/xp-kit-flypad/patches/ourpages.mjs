/* SPDX-License-Identifier: GPL-3.0-or-later
 * Our additions to FlyByWire's Dashboard and Dispatch: the ADIRS and door reminders (src/pages/Reminders.tsx) and the
 * button "Load into FMS" (src/pages/LoadIntoFms.tsx); and the toolbar, with room for the buttons of our two pages. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
export default {
  patches: {
    /* with two more buttons it would be higher than the screen, and the page would scroll when Settings is tapped */
    [`${EFB}/ToolBar/ToolBar.tsx`]: [
      ['flex-col justify-between py-6"', 'flex-col justify-between pb-2 pt-6"'],
      ['items-center space-y-4"', 'items-center space-y-3.5"'],
      ['<div className="my-4 h-1.5', '<div className="my-3 h-1.5'],
    ],
    [`${EFB}/Dashboard/Widgets/RemindersWidget.tsx`]: [
      ["import { ChecklistsReminder } from './Reminders/ChecklistsReminder';", "import { ChecklistsReminder } from './Reminders/ChecklistsReminder';\nimport { AdirsReminder, DoorsReminder } from '@xp/pages/Reminders';"],
      ["type ReminderKey = 'Weather'", "type ReminderKey = 'Doors' | 'ADIRS' | 'Weather'"],
      ["  ['Weather', <WeatherReminder key=\"weather\" />],\n", "  ['Doors', <DoorsReminder key=\"doors\" />],\n  ['Weather', <WeatherReminder key=\"weather\" />],\n  ['ADIRS', <AdirsReminder key=\"adirs\" />],\n"],
      ["  ['Weather', 'Dashboard.ImportantInformation.Weather.Title'],\n", "  ['Doors', 'XP.Doors.Title'],\n  ['Weather', 'Dashboard.ImportantInformation.Weather.Title'],\n  ['ADIRS', 'XP.Adirs.Title'],\n"],
      /* a saved order without both new keys: each step would start again from the old order and lose the first */
      ["    [...REMINDERS.keys()].forEach((key) => {\n      if (!reminderKeyArr.includes(key)) {\n        setOrderedReminderKeys(`${orderedReminderKeys},${key}`);\n      }\n    });\n",
        '    const missing = [...REMINDERS.keys()].filter((key) => !reminderKeyArr.includes(key));\n    if (missing.length) setOrderedReminderKeys([...reminderKeyArr, ...missing].toString());\n'],
    ],
    [`${EFB}/Dashboard/Widgets/FlightWidget.tsx`]: [
      ["import { toast } from 'react-toastify';", "import { toast } from 'react-toastify';\nimport { LoadIntoFms } from '@xp/pages/LoadIntoFms';"],
      ['                </button>\n              </>\n', '                </button>\n                <LoadIntoFms className="mt-4 w-full" />\n              </>\n'],
    ],
    [`${EFB}/Dispatch/Pages/LoadsheetPage.tsx`]: [
      ["import { ZoomIn, ZoomOut } from 'react-bootstrap-icons';", "import { ZoomIn, ZoomOut } from 'react-bootstrap-icons';\nimport { LoadIntoFms } from '@xp/pages/LoadIntoFms';"],
      ['          <div className="absolute right-16 top-6 overflow-hidden', '          <LoadIntoFms className="absolute right-52 top-6 px-6" />\n          <div className="absolute right-16 top-6 overflow-hidden'],
    ],
  },
};
