/* SPDX-License-Identifier: GPL-3.0-or-later
 * Presets > Situations: the whole flight in a file, to go on with it later. The files and all the work are the plugin's
 * (native/avionics/a380x_situation_ui.inc). Its list comes after every change, until this page has said that it has it. */
import React, { useEffect, useState } from 'react';
import { BookmarkFill, ClockHistory } from 'react-bootstrap-icons';
import { t } from '@efb/Localization/translation';
import { SelectGroup, SelectItem } from '@efb/UtilComponents/Form/Select';
import { SimpleInput } from '@efb/UtilComponents/Form/SimpleInput/SimpleInput';
import { PromptModal, useModals } from '@efb/UtilComponents/Modals/Modals';
import { ScrollableContainer } from '@efb/UtilComponents/ScrollableContainer';
import { getFrame, onFrame, post } from '@xp/bridge';
import { useFrame } from './useFrame';

type File = { id: string; name: string; from: string; to: string; where: string; when: string; auto: boolean };
const MINUTES = [0, 2, 5, 10, 20];

let list: File[] = [];
let lists = 0;
post('sit rev 0', 'sit-rev');                       /* the page has just started: whatever it said before, it has no list */
onFrame(() => {
  const sit = getFrame()?.sit;
  if (!sit?.list) return;
  list = sit.list;
  lists += 1;
  post(`sit rev ${sit.rev}`, 'sit-rev');
});

const LOOKS = {
  plain: 'border-theme-accent bg-theme-accent text-theme-text hover:border-theme-highlight',
  main: 'border-theme-highlight bg-theme-highlight text-theme-body hover:bg-theme-body hover:text-theme-highlight',
  danger: 'border-utility-red bg-utility-red text-theme-body hover:bg-theme-body hover:text-utility-red',
};
interface ButtonProps { look?: keyof typeof LOOKS; className?: string; disabled: boolean; onClick: () => void }
const Button: React.FC<ButtonProps> = ({ look = 'plain', className = '', disabled, onClick, children }) => (
  <div
    className={`flex flex-col items-center justify-center rounded-md border-2 transition duration-100 ${disabled ? `pointer-events-none opacity-50 ${LOOKS.plain}` : LOOKS[look]} ${className}`}
    onClick={onClick}
  >
    {children}
  </div>
);

const route = ({ from, to }: File) => (from && to ? `${from} - ${to}` : '');
const inAir = (e?: File) => !!e && e.where !== 'GND';

export const Situations: React.FC = () => {
  const sit = useFrame((f) => ({ ...f.sit, list: undefined, lists }));   /* lists: the same revision may come twice */
  const [chosen, setChosen] = useState('');
  const [name, setName] = useState('');
  const [sent, setSent] = useState('');
  const { showModal } = useModals();
  useEffect(() => {                                     /* a name that was refused, or a full disk: it stays in the field */
    if (!sent || sit.text !== `Saved: ${sent}`) return;
    setName('');
    setSent('');
  }, [sit.lists]);

  const file = list.find((e) => e.id === chosen);
  const last = list.find((e) => e.name === sit.last);
  const none = !sit.rev ? '' : t(list.length ? 'XP.Situations.NoneAutomatic' : 'XP.Situations.None');   /* 0: the folder has not been read yet */
  const minutes = MINUTES.includes(sit.minutes) ? MINUTES : [...MINUTES, sit.minutes ?? 0].sort((a, b) => a - b);

  const ask = (e: File, what: 'load' | 'cockpit' | 'delete' | 'replace', action = () => post(`sit ${what} ${e.id}`, 'sit-do')) => showModal(
    <div className="flex w-full justify-center break-words">
      <PromptModal
        title={`${t(`XP.Situations.${what}.Title`)}: ${e.name}`}
        bodyText={t(`XP.Situations.${what}.Text`)
          + (what === 'load' && inAir(e) ? ` ${t('XP.Situations.load.Throttle')}` : '')
          + (what === 'delete' && e.auto ? ` ${t('XP.Situations.delete.Again')}` : '')}
        confirmText={t(`XP.Situations.${what}.Title`)}
        onConfirm={action}
      />
    </div>,
  );
  const save = () => {
    const typed = name.trim();
    const write = () => {
      post(`sit save ${typed.replace(/ /g, '+')}`.trim(), 'sit-save');
      setSent(typed);
    };
    const there = list.find((e) => !e.auto && e.name.toLowerCase() === typed.toLowerCase());   /* a and A are the same file */
    if (there) ask(there, 'replace', write); else write();
  };

  /* w-0 min-w-full: as wide as the screen, whatever is in it. A long name would push the page out of the screen. */
  return (
    <div className="flex h-content-section-reduced w-0 min-w-full flex-row space-x-6 rounded-lg border-2 border-theme-accent p-4">
      <div className="flex w-3/5 min-w-0 flex-col justify-between">
        <ScrollableContainer height={48.5} innerClassName="space-y-3">
          {!list.length && <p className="pt-2">{none}</p>}
          {list.map((e) => (
            <div
              key={e.id}
              className={`flex h-20 flex-row items-center justify-between rounded-md border-2 px-6 transition duration-100 ${e.id === chosen ? 'border-theme-highlight bg-theme-highlight text-theme-body' : LOOKS.plain}`}
              onClick={() => setChosen(e.id)}
            >
              <div className="flex min-w-0 flex-row items-center space-x-6 text-current">
                {e.auto ? <ClockHistory className="shrink-0" size={28} /> : <BookmarkFill className="shrink-0" size={28} />}
                <div className="min-w-0 text-current">
                  <h2 className="truncate font-bold text-current">{e.name}</h2>
                  <p className="text-current">{route(e)}</p>
                </div>
              </div>
              <div className="shrink-0 pl-6 text-right text-current">
                <h2 className="text-current">{e.where}</h2>
                <p className="text-current">{e.when}</p>
              </div>
            </div>
          ))}
        </ScrollableContainer>
        <p className="text-lg text-theme-unselected">
          {t('XP.Situations.Folder')}
          {(sit.files ?? 0) > list.length && ` (${t('XP.Situations.Newest').replace('{shown}', `${list.length}`).replace('{all}', `${sit.files}`)})`}
        </p>
      </div>

      <div className="flex w-2/5 min-w-0 flex-col justify-between">
        <div className="space-y-8">
          <Button look="main" className="h-20" disabled={!last || sit.loading} onClick={() => last && ask(last, 'load', () => post('sit continue', 'sit-do'))}>
            <span className="text-2xl font-bold text-current">{t('XP.Situations.Continue')}</span>
            <span className="text-lg text-current">{last ? `${route(last)} ${last.where}, ${last.when}` : none}</span>
          </Button>

          <div>
            <h2 className="mb-2 font-medium">{t('XP.Situations.This')}</h2>
            <div className="flex flex-row space-x-3">
              <SimpleInput className="w-full" placeholder={t('XP.Situations.Name')} value={name} maxLength={36} onChange={(v) => { setName(v); setSent(''); }} />
              <Button className="shrink-0 px-8" disabled={sit.loading} onClick={save}>{t('XP.Situations.Save')}</Button>
            </div>
          </div>

          <div>
            <h2 className="mb-2 truncate font-medium">{file ? file.name : t('XP.Situations.Choose')}</h2>
            <div className="space-y-3">
              <Button className="h-20" disabled={!file || sit.loading} onClick={() => file && ask(file, 'load')}>
                <span className="text-2xl font-bold text-current">{t('XP.Situations.load.Title')}</span>
                <span className="text-lg text-current">{t('XP.Situations.load.Short')}</span>
              </Button>
              <Button className="h-20" disabled={!file || inAir(file) || sit.loading} onClick={() => file && ask(file, 'cockpit')}>
                <span className="text-2xl font-bold text-current">{t('XP.Situations.cockpit.Title')}</span>
                <span className="text-lg text-current">{t(`XP.Situations.cockpit.${inAir(file) ? 'Air' : 'Short'}`)}</span>
              </Button>
              <Button look="danger" className="py-2" disabled={!file || sit.loading} onClick={() => file && ask(file, 'delete')}>
                {t('XP.Situations.delete.Title')}
              </Button>
            </div>
          </div>

          <div>
            <h2 className="mb-2 font-medium">{t('XP.Situations.Automatic')}</h2>
            <SelectGroup>
              {minutes.map((m) => (
                <SelectItem key={m} className="grow whitespace-nowrap" selected={sit.minutes === m} onSelect={() => post(`sit every ${m}`, 'sit-every')}>
                  {m ? `${m} min` : t('XP.Situations.Off')}
                </SelectItem>
              ))}
            </SelectGroup>
            <p className="mt-2 text-lg">{t('XP.Situations.Kept')}</p>
          </div>
        </div>
        <div
          className={`flex items-center justify-center rounded-md border-2 px-4 py-2 text-center ${sit.loading ? 'border-theme-highlight' : 'border-theme-accent'}`}
          style={{ minHeight: '5rem' }}
        >
          <span className="min-w-0 break-words">{sit.text || t('XP.Situations.Ready')}</span>
        </div>
      </div>
    </div>
  );
};
