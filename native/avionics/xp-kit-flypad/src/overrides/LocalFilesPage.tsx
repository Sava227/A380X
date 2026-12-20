/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire's LocalFilesPage for files the aircraft plugin reads: there is no connection to SimBridge to wait for, a
 * failure shows its reason, and a chart or page the pilot opens replaces one that is still loading. */
import React from 'react';
import { toast } from 'react-toastify';
import { Viewer } from '@flybywiresim/fbw-sdk-react';
import { chartAt, releaseCharts } from '@xp/charts';
import { t } from '../../../Localization/translation';
import { RootState, store } from '../../../Store/store';
import { LocalFileChartUI } from './LocalFileChartUI';

const LOADING = 'loading-file';
let loading = 0;
let opening: AbortController | null = null;

const navigation = () => (store.getState() as RootState).navigationTab;

const load = async (text: string, pin: boolean, picture: (signal: AbortSignal) => Promise<string>): Promise<string> => {
  const request = new AbortController();
  if (!pin) {
    opening?.abort();
    opening = request;
  }
  loading += 1;
  /* a picture that is still in memory needs no message */
  const message = setTimeout(() => toast.loading(text, { toastId: LOADING, pauseOnFocusLoss: false }), 300);
  try {
    const url = await picture(request.signal);
    if (!request.signal.aborted) {
      const used = JSON.stringify(navigation());
      releaseCharts((address) => used.includes(address));
      return url;
    }
  } catch (error) {
    if (!request.signal.aborted) {
      toast.error(error.message, { autoClose: 7000 });
      throw error;
    }
  } finally {
    clearTimeout(message);
    loading -= 1;
    if (!loading) toast.dismiss(LOADING);
  }
  /* FlyByWire's callers would undo what the newer request has changed: they get no answer */
  return new Promise(() => {});
};

export const getPdfUrl = (fileName: string, pageNumber: number, pin = false): Promise<string> =>
  load(t('NavigationAndCharts.LoadingPdf'), pin, (signal) => Viewer.getPDFPageUrl(fileName, pageNumber, signal));

export const getImageUrl = (fileName: string, pin = false): Promise<string> =>
  load(t('NavigationAndCharts.LoadingImage'), pin, (signal) => Viewer.getImageUrl(fileName, signal));

/** The file the viewer shows: not the one the pilot asked for when that could not be loaded. */
export const shownChart = (): string => chartAt(navigation().LOCAL_FILES.chartName.light);

export const LocalFilesPage = () => <LocalFileChartUI />;
