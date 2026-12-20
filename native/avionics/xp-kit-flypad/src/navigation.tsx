/* SPDX-License-Identifier: GPL-3.0-or-later
 * What this aircraft adds to FlyByWire's Navigation & Charts page (patches/navigation.mjs): the pilot's chart folder
 * (refresh, what an empty list means), a chart that opens as a whole page, and X-Plane's own map. */
import React, { useState } from 'react';
import { ArrowClockwise } from 'react-bootstrap-icons';
import { t } from '@efb/Localization/translation';
import { TooltipWrapper } from '@efb/UtilComponents/TooltipWrapper';
import { post } from './bridge';
import { knownCharts, refreshCharts } from './charts';

const BUTTON = 'flex h-11 items-center justify-center rounded-md bg-theme-accent transition duration-100 hover:bg-theme-highlight hover:text-theme-body';

export const RefreshButton: React.FC<{ onRefreshed: () => void }> = ({ onRefreshed }) => {
  const [busy, setBusy] = useState(false);
  const refresh = (): void => {
    setBusy(true);
    refreshCharts().catch(() => undefined).then(() => { setBusy(false); onRefreshed(); });
  };
  return (
    <TooltipWrapper text={t('XP.Charts.Refresh')}>
      <button type="button" className={`w-11 shrink-0 ${BUTTON} ${busy && 'pointer-events-none opacity-50'}`} onClick={refresh}>
        <ArrowClockwise size={26} />
      </button>
    </TooltipWrapper>
  );
};

/** Pictures and PDF files in the order of the folder, so that the charts of one airport stay together. */
export const inFolderOrder = <T extends { fileName: string }>(charts: T[]): T[] => {
  const place = new Map(knownCharts().folder?.files.map((file, index) => [file.name, index]));
  return charts.sort((a, b) => (place.get(a.fileName) ?? 0) - (place.get(b.fileName) ?? 0));
};

/** Why the list is empty. */
export const NoCharts: React.FC = () => {
  const { folder, problem } = knownCharts();
  let text = t('NavigationAndCharts.ThereAreNoChartsToDisplay');
  if (problem) text = problem;
  else if (!folder) text = t('NavigationAndCharts.PleaseWait');
  else if (!folder.files.length) text = t('XP.Charts.Empty');
  return <p className="px-8 text-center">{text}</p>;
};

/** Instead of "Showing All Items" when the folder holds more files than the list can. */
export const listStatus = (): string => {
  const { folder } = knownCharts();
  if (!folder?.more) return t('NavigationAndCharts.ShowingAllItems');
  return `Showing ${folder.files.length} of ${folder.files.length + folder.more} Files`;
};

const MAPS = [['current', 'XP.Charts.MapCurrent'], ['low', 'XP.Charts.MapLow'], ['high', 'XP.Charts.MapHigh']];
export const MapButtons: React.FC = () => (
  <div className="mt-5 rounded-md border-2 border-theme-accent px-4 pb-3 pt-2">
    <p>{t('XP.Charts.Map')}</p>
    <div className="mt-2 flex flex-row space-x-3">
      {MAPS.map(([map, text]) => (
        <button key={map} type="button" className={`w-full ${BUTTON}`} onClick={() => post(`map ${map}`)}>
          {t(text)}
        </button>
      ))}
    </div>
    <p className="mt-2 text-base text-theme-unselected">{t('XP.Charts.MapHint')}</p>
  </div>
);

let fitted = '';
/** Whether a page is new in the viewer (another file, page size or viewer size): it then opens as a whole page. */
export const isNewView = (view: string): boolean => {
  if (view === fitted) return false;
  fitted = view;
  return true;
};
/** The position that shows the whole page. It is turned about its centre, which is why the middle stays. */
export const wholePage = (viewer: HTMLElement, width: number, height: number, rotation: number) => {
  const turned = rotation % 180 !== 0;
  const scale = Math.min(viewer.clientWidth / (turned ? height : width), viewer.clientHeight / (turned ? width : height));
  return { positionX: (viewer.clientWidth - width * scale) / 2, positionY: (viewer.clientHeight - height * scale) / 2, scale };
};
