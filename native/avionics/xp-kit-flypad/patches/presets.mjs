/* SPDX-License-Identifier: GPL-3.0-or-later
 * Presets: a page that is opened while a preset runs, and lighting preset names that were changed on the other tablet. */
const WIDGETS = 'fbw-common/src/systems/instruments/src/EFB/Presets/Widgets';

export default {
  patches: {
    [`${WIDGETS}/AircraftPresets.tsx`]: [
      /* a running preset sends its progress when the page opens: it stays */
      ['    setLoadPresetProgress(0.0);\n    if (loadPresetVar === 0) {\n', "    if (loadPresetVar === 0) {\n      setLoadPresetProgress(0.0);\n      setCurrentStepDescription('');\n"],
    ],
    [`${WIDGETS}/LightPresets.tsx`]: [
      ['      setNamesMap(new Map());\n    }\n  }, []);\n', '      setNamesMap(new Map());\n    }\n  }, [storedNames]);\n'],
      /* "No Name" is what a preset without a name shows, in every language: it is not saved as a name */
      ['    namesMap.set(presetID, name);\n', "    if (name !== t('Presets.InteriorLighting.NoName')) namesMap.set(presetID, name);\n    else namesMap.delete(presetID);\n"],
      ['changePresetName(presetName, value)', "changePresetName(presetName, value.trim() || t('Presets.InteriorLighting.NoName'))"],
      ['      options.push({ value: key, displayValue: value });\n    });\n',
        '      options.push({ value: key, displayValue: value });\n    });\n'
        + '    /* a chosen preset that has no name any more */\n'
        + '    [autoLoadDayPresetID, autoLoadDawnDuskPresetID, autoLoadNightPresetID].forEach((id) => {\n'
        + '      if (options.every((option) => option.value !== id)) {\n'
        + "        options.push({ value: id, displayValue: `${id}: ${t('Presets.InteriorLighting.NoName')}` });\n"
        + '      }\n    });\n'],
    ],
    [`${WIDGETS}/PresetsHelp.tsx`]: [
      ['using the MCDU and the FCU', 'using the MFD and the FCU'],
    ],
  },
};
