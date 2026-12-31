/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings > ATSU / AOC: the datalink service for CPDLC and the pilot's own code for it (frame.acars and 'acars ...' in
 * a380x_cpdlc_adapter.inc). The code goes to the plugin once, when the field is left; the page never gets it back. */
import React, { useEffect, useState } from 'react';
import { t } from '@efb/Localization/translation';
import { SettingItem } from '@efb/Settings/Settings';
import { SelectGroup, SelectItem } from '@efb/UtilComponents/Form/Select';
import { SimpleInput } from '@efb/UtilComponents/Form/SimpleInput/SimpleInput';
import { TooltipWrapper } from '@efb/UtilComponents/TooltipWrapper';
import { getFrame, onFrame, post } from '../bridge';

type Acars = { provider: string; datis: string; hoppie: boolean; sai: boolean; ok: boolean; text: string; flight: string };

const PROVIDERS: [string, string][] = [
  ['none', 'Settings.AtsuAoc.AcarsProviderNone'], ['hoppie', 'Settings.AtsuAoc.AcarsProviderHoppie'], ['sai', 'Settings.AtsuAoc.AcarsProviderSai'],
  ['batc', 'Settings.AtsuAoc.AcarsProviderBatc'], ['demo', 'XP.Settings.Acars.Training'],
];
const DATIS: [string, string][] = [['xplane', 'X-Plane'], ['vatsim', 'VATSIM'], ['ivao', 'IVAO'], ['pilotedge', 'PilotEdge'], ['faa', 'FAA (US)']];
const BUTTON = 'rounded-md border-2 border-theme-highlight bg-theme-highlight px-5 py-2.5 text-theme-body transition duration-100 hover:bg-theme-body hover:text-theme-highlight';

/* Drawn again only when something of it changed, not with every frame */
const useAcars = (): Acars | undefined => {
  const read = () => JSON.stringify(getFrame()?.acars);
  const [text, setText] = useState(read);
  useEffect(() => onFrame(() => setText(read())), []);
  return text ? JSON.parse(text) : undefined;
};

export const AcarsSettings: React.FC = () => {
  const acars = useAcars();
  const [field, setField] = useState(0);   /* a new field after every entry: the code does not stay on the screen */
  if (!acars) return null;
  const { provider } = acars;
  const saved = provider === 'hoppie' ? acars.hoppie : acars.sai;

  const save = (typed: string): void => {
    const code = typed.replace(/\s/g, '');
    if (!code) return;
    post(`acars code ${provider} ${code.slice(0, 39)} ${code.slice(39)}`.trim(), 'acars code');
    setField((n) => n + 1);
  };

  return (
    <>
      <SettingItem name={t('Settings.AtsuAoc.HoppieProvider')}>
        <SelectGroup>
          {PROVIDERS.map(([id, name]) => (
            <SelectItem key={id} selected={provider === id} onSelect={() => post(`acars provider ${id}`, 'acars provider')}>
              {t(name)}
            </SelectItem>
          ))}
        </SelectGroup>
      </SettingItem>

      {(provider === 'hoppie' || provider === 'sai') && (
        <SettingItem name={t(provider === 'sai' ? 'Settings.AtsuAoc.SAIApiKey' : 'Settings.AtsuAoc.HoppieUserId')}>
          <TooltipWrapper text={t('XP.Settings.Acars.TT.Code')}>{/* around an element: a SettingItem takes no mouse events */}
            <div className="flex flex-row items-center space-x-6">
              {saved && (
                <button type="button" className={BUTTON} onClick={() => post(`acars code ${provider}`, 'acars code')}>
                  {t('XP.Settings.Acars.Forget')}
                </button>
              )}
              <SimpleInput
                key={`${provider}${field}`}
                className="w-64 text-center"
                placeholder={t(saved ? 'XP.Settings.Acars.Saved' : 'XP.Settings.Acars.Enter')}
                maxLength={78}
                onBlur={save}
              />
            </div>
          </TooltipWrapper>
        </SettingItem>
      )}

      {provider !== 'none' && (
        <SettingItem name={t('XP.Settings.Acars.Connection')}>
          <div className="flex flex-row items-center space-x-6">
            <span className={acars.ok ? 'text-utility-green' : ''}>{acars.text || t(acars.ok ? 'Settings.AtsuAoc.AcarsConnected' : 'XP.Settings.Acars.Ready')}</span>
            <button type="button" className={BUTTON} onClick={() => post('acars test', 'acars test')}>
              {t('XP.Settings.Acars.Test')}
            </button>
          </div>
        </SettingItem>
      )}

      <SettingItem name={t('XP.Settings.Acars.Datis')}>
        <TooltipWrapper text={t('XP.Settings.Acars.TT.Datis')}>
          <div>
            <SelectGroup>
              {DATIS.map(([id, name]) => (
                <SelectItem key={id} selected={acars.datis === id} onSelect={() => post(`acars datis ${id}`, 'acars datis')}>
                  {name}
                </SelectItem>
              ))}
            </SelectGroup>
          </div>
        </TooltipWrapper>
      </SettingItem>
    </>
  );
};
