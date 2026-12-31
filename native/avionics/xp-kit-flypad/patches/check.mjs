/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > About: the aircraft's version, and the Aircraft Check where FlyByWire has the troubleshooting of MSFS
 * (src/settings/Check.tsx). The status bar turns red for files that do not belong together and leads there, as FlyByWire's does. */
const ABOUT = 'fbw-common/src/systems/instruments/src/EFB/Settings/Pages/AboutPage.tsx';
const BAR = 'fbw-common/src/systems/instruments/src/EFB/StatusBar/StatusBar.tsx';
export default {
  patches: {
    [ABOUT]: [
      ["import { TroubleshootingPage } from './TroubleshootingPage';\n", "import { AircraftCheckPage, useAircraftVersion } from '@xp/settings/Check';\n"],
      ["{ alias: t('Settings.Troubleshooting.Title'), name: 'Troubleshooting', component: <TroubleshootingPage /> },\n  ];\n",
        "{ alias: t('XP.Check.Title'), name: 'Aircraft Check', component: <AircraftCheckPage /> },\n  ];\n  const aircraftVersion = useAircraftVersion();\n"],
      ['                <BuildInfoEntry title="Sim Version" value={version} />\n',
        '                <BuildInfoEntry title="Sim Version" value={version} />\n                <BuildInfoEntry title="Aircraft Version" value={aircraftVersion} />\n'],
      ["pathify('Troubleshooting')", "pathify('Aircraft Check')"],
      ["                {t('Settings.Troubleshooting.Title')}\n", "                {t('XP.Check.Title')}\n"],
    ],
    [BAR]: [
      ["import { QuickControls } from './QuickControls';\n", "import { QuickControls } from './QuickControls';\nimport { useAircraftMixed } from '@xp/settings/Check';\n"],
      ['  const hasTroubleshootingIssue = fileHashMismatches.length > 0 || troubleshootingLog.length > 0;\n', '  const hasTroubleshootingIssue = useAircraftMixed();\n'],
      ["pathify('Troubleshooting')", "pathify('Aircraft Check')"],
      ['      {outdatedVersionFlag ? (\n', "      {hasTroubleshootingIssue && <p className=\"absolute left-48\">{t('XP.Check.Mixed')}</p>}\n      {outdatedVersionFlag ? (\n"],
      /* a touch in the Quick Controls is not one on the bar */
      ['        <QuickControls />\n', '        <div onClick={(event) => hasTroubleshootingIssue && event.stopPropagation()}><QuickControls /></div>\n'],
    ],
  },
  texts: {
    'XP.Check.Title': 'Aircraft Check',
    'XP.Check.Checking': 'The aircraft is being checked',
    'XP.Check.Older': 'The aircraft\'s plugin is older than this page. Close X-Plane and press Repair in the A380X Installer.',
    'XP.Check.Mixed': 'Different versions: touch here',
    'XP.Check.AllWell': 'Everything is in order.',
    'XP.Check.NothingWrong': 'Nothing is wrong. Not known: {n} of {all}.',
    'XP.Check.SomeLook': '{n} of {all} need a look.',
    'XP.Check.OneLooks': '1 of {all} needs a look.',
    'XP.Check.NotKnown': 'Not known',
    'XP.Check.Ok': 'OK',
    'XP.Check.Look': 'Look here',
    'XP.Check.Write': 'Write Report',
    'XP.Check.What': 'Something is wrong? The report is a text file with this page, the switches and the last messages of the aircraft. It holds no names, codes or folders.',
    'XP.Check.Writing': 'The report is being written',
    'XP.Check.Written': 'Written at {when}, in X-Plane\'s folder: Output/A380X-XP12_report.txt',
    'XP.Check.Send': 'Send it together with Log.txt from X-Plane\'s folder, before X-Plane is started again. Log.txt names folders of this computer.',
    'XP.Check.NotWritten': 'The report could not be written. Is there a folder Output in X-Plane\'s folder, and is the disk full?',
  },
};
