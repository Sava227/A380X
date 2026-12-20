/* SPDX-License-Identifier: GPL-3.0-or-later
 * The Failures page shows and sets the failures of this aircraft, X-Plane's and those of its own systems
 * (src/overrides/a380-failures.ts, the same rows as native/avionics/a380x_failures_table.h), can let them come at random and
 * repair all of them at once (src/failures.tsx). */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
export default {
  overrides: {
    'fbw-common/src/systems/shared/src/failures/failures-orchestrator.ts': 'overrides/failures-orchestrator.ts',
    'fbw-a380x/src/systems/failures/src/a380.ts': 'overrides/a380-failures.ts',
  },
  patches: {
    [`${EFB}/failures-orchestrator-provider.tsx`]: [   /* X-Plane may offer a failure later than the first frame */
      ['const [allFailures] = useState', 'const [allFailures, setAllFailures] = useState'],
      ['    orchestrator.update();\n', '    orchestrator.update();\n\n    const offered = orchestrator.getAllFailures();\n    if (offered !== allFailures) setAllFailures(offered);\n'],
    ],
    [`${EFB}/Failures/Failures.tsx`]: [
      ["import { setSearchQuery } from '../Store/features/failuresPage';\n", "import { setSearchQuery } from '../Store/features/failuresPage';\nimport { ActiveFailures, RandomFailures, RepairAll } from '@xp/failures';\n"],
      ["        <h1 className=\"font-bold\">{t('Failures.Title')}</h1>\n",
        "        <div className=\"flex flex-row items-center space-x-4\">\n          <h1 className=\"font-bold\">{t('Failures.Title')}</h1>\n          <ActiveFailures />\n        </div>\n"],
      ['          <Navbar basePath="/failures" tabs={tabs} />\n', '          <RandomFailures />\n          <RepairAll />\n          <Navbar basePath="/failures" tabs={tabs} />\n'],
    ],
    [`${EFB}/Failures/Pages/Comfort/index.tsx`]: [   /* "No Items Found" took its place below the empty list, off the screen */
      ['      <ScrollableContainer height={48}>\n', '      {filteredChapters.length > 0 && <ScrollableContainer height={48}>\n'],
      ['      </ScrollableContainer>\n', '      </ScrollableContainer>}\n'],
    ],
    'fbw-common/src/systems/shared/src/ata.ts': [
      ['export const AtaChaptersDescription = Object.freeze({\n',
        'export const AtaChaptersDescription = Object.freeze({\n'
        + "  28: 'The fuel system feeds the engines and the APU from the feed tanks. Two pumps in each feed tank supply one engine; without them fuel only flows by gravity.',\n"
        + "  30: 'Ice protection heats the engine air intakes, the wing leading edges, the probes and the windows.',\n"
        + "  36: 'The pneumatic system takes hot air from the engines or the APU for air conditioning, pressurisation, engine start and wing anti-ice.',\n"
        + "  49: 'The auxiliary power unit supplies electrical power and bleed air on the ground and as a backup in flight.',\n"
        + "  72: 'The four engines provide the thrust and drive the generators and the hydraulic pumps. A failed engine takes its generators and pumps with it.',\n"
        + "  73: 'The FADEC of each engine controls its fuel flow and protects its limits.',\n"
        + "  74: 'Each engine has two igniters for the start and for continuous ignition in heavy rain or icing.',\n"
        + "  77: 'Sensors measure the speeds, temperatures and vibration of the engines. The ECAM warns when a limit is exceeded.',\n"
        + "  78: 'Only the inner engines 2 and 3 have thrust reversers.',\n"
        + "  79: 'Each engine has its own oil system with pressure, temperature and chip detection.',\n"
        + "  80: 'An air turbine starter turns each engine during the start.',\n"],
    ],
  },
  texts: {
    'Failures.FullSimulationOfTheFailuresBelowIsntYetGuaranteed': 'They act at once. The ECAM keeps some of them for the ground.',
    'Failures.NoItemsFound': 'No Items Found',
    'XP.Failures.Active': '$count Active',
    'XP.Failures.RepairAll': 'Repair All',
    'XP.Failures.RandomOff': 'Random: Off',
    'XP.Failures.RandomOn': 'Random: 1 in $hours h',
    'XP.Failures.TT.Random': 'Lets one failure of this list happen at random, on average once in that many flight hours',
    'XP.Failures.TT.RepairAll': 'Also repairs failures set in X-Plane that are not in this list',
  },
};
