/* SPDX-License-Identifier: GPL-3.0-or-later
 * Presets > Situations (src/pages/Situations.tsx): the tab before FlyByWire's help, its part of that help, and its texts. */
const PRESETS = 'fbw-common/src/systems/instruments/src/EFB/Presets';

export default {
  patches: {
    [`${PRESETS}/Presets.tsx`]: [
      ["import { PresetsHelp } from './Widgets/PresetsHelp';\n", "import { PresetsHelp } from './Widgets/PresetsHelp';\nimport { Situations } from '@xp/pages/Situations';\n"],
      ["    { name: '?', component: <PresetsHelp /> },\n", "    { name: 'Situations', alias: t('XP.Situations.Title'), component: <Situations /> },\n    { name: '?', component: <PresetsHelp /> },\n"],
    ],
    [`${PRESETS}/Widgets/PresetsHelp.tsx`]: [
      ['incomplete preset state. You can repeat loading the preset in this case.\n            </li>\n          </ul>\n        </p>\n',
        'incomplete preset state. You can repeat loading the preset in this case.\n            </li>\n          </ul>\n        </p>\n\n'
        + '        <h1 className="font-bold">Situations</h1>\n'
        + '        <ul className="list-disc text-2xl leading-9">\n'
        + '          <li>\n            A situation is the whole flight in a file: place, speed, fuel, time, weather, every switch, the flight plan and\n'
        + '            the autopilot. Save it whenever you like. It is also saved by itself every few minutes.\n          </li>\n'
        + '          <li>\n            &quot;Load&quot; goes on with that flight at any later time. X-Plane starts it anew, which can take a minute\n'
        + '            or more. The present flight is saved first as BEFORE LOADING, if it has a flight plan or has been in the\n'
        + '            air: that is the way back.\n          </li>\n'
        + '          <li>\n            Your own throttle does not move by itself. After a load in the air a message says where the thrust levers are:\n'
        + '            put your throttle there. The levers follow it from its first movement. If the autothrust goes off on the way,\n'
        + '            switch it on again.\n          </li>\n'
        + '          <li>\n            &quot;Cockpit Only&quot; takes the switches, the systems, the flight plan and the autopilot of a file. The aircraft\n'
        + '            stays where it is, with its fuel and time. The aircraft and the file must both be on the ground.\n          </li>\n'
        + '        </ul>\n'],
    ],
  },
  texts: {
    'XP.Situations.Title': 'Situations',
    'XP.Situations.None': 'Nothing saved yet',
    'XP.Situations.NoneAutomatic': 'No automatic file yet',
    'XP.Situations.Folder': 'Files: X-Plane 12/Output/A380X situations',
    'XP.Situations.Newest': 'the newest {shown} of {all}',
    'XP.Situations.Continue': 'Continue the Last Flight',
    'XP.Situations.This': 'This Flight',
    'XP.Situations.Name': 'Name (optional)',
    'XP.Situations.Save': 'Save',
    'XP.Situations.Choose': 'Select a file',
    'XP.Situations.load.Title': 'Load',
    'XP.Situations.load.Short': 'The whole flight goes on',
    'XP.Situations.load.Text': 'X-Plane starts this flight where it was saved. That can take a minute or more. The present flight is saved first as BEFORE LOADING, if it has a flight plan or has been in the air.',
    'XP.Situations.load.Throttle': 'Your own throttle does not move by itself: afterwards put it where the message says.',
    'XP.Situations.cockpit.Title': 'Cockpit Only',
    'XP.Situations.cockpit.Short': 'The aircraft stays where it is',
    'XP.Situations.cockpit.Air': 'Only for a file saved on the ground',
    'XP.Situations.cockpit.Text': 'Switches, systems, flight plan and autopilot as in this file. The aircraft stays where it is, with its fuel and time. It must stand on the ground.',
    'XP.Situations.delete.Title': 'Delete',
    'XP.Situations.delete.Text': 'This file will be deleted.',
    'XP.Situations.delete.Again': 'It is an automatic one and will be written again.',
    'XP.Situations.replace.Title': 'Replace',
    'XP.Situations.replace.Text': 'You have a file with this name. The present flight takes its place.',
    'XP.Situations.Automatic': 'Save Automatically',
    'XP.Situations.Off': 'Off',
    'XP.Situations.Kept': 'The last three files are kept',
    'XP.Situations.Ready': 'Ready',
  },
};
