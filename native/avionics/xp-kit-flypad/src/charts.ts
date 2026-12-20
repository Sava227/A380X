/* SPDX-License-Identifier: GPL-3.0-or-later
 * The pilot's own charts: the PDF, PNG and JPG files in X-Plane 12/Output/A380X charts. The plugin lists the folder and
 * sends one page at a time as a picture (a380x_efb_charts.h); FlyByWire's Navigation page shows them as "Local Files"
 * (overrides/Viewer.ts). */
import { chartList, chartPicture } from './network';

export interface ChartFile { name: string; kind: 'PDF' | 'IMAGE'; pages: number }
export interface ChartFolder { files: ChartFile[]; more: number }   /* more: files too many for the list */

/* One request after the other, each when the answer of the one before has been read: the plugin knows a file by its
 * place in the last list. */
let last: Promise<unknown> = Promise.resolve();
const inTurn = <T>(job: () => Promise<T>): Promise<T> => {
  const result = last.then(job, job);
  last = result;
  return result;
};

let folder: ChartFolder | null = null;
let listing: Promise<ChartFolder> | null = null;
let problem = '';
/** The files in the folder: read once, and again after refreshCharts(). */
export const chartFolder = (): Promise<ChartFolder> => {
  if (listing) return listing;
  const asked = inTurn(async () => {
    const { files, more } = JSON.parse(await chartList()) as { files: [string, ChartFile['kind'], number][]; more: number };
    /* macOS may keep an accent apart from its letter; the search compares letters as they are typed */
    folder = { files: files.map(([name, kind, pages]) => ({ name: name.normalize('NFC'), kind, pages })), more };
    problem = '';
    return folder;
  });
  listing = asked;
  asked.catch((e) => {
    problem = e.message;
    if (listing === asked) listing = null;   /* the next one tries again */
  });
  return asked;
};
/** The last list, null before the first one; why the last attempt failed, '' if it did not. */
export const knownCharts = (): { folder: ChartFolder | null; problem: string } => ({ folder, problem });

const KEPT = 12;
const pictures = new Map<string, Blob>();        /* the last pages, the newest at the end */
const addresses = new Map<string, string>();     /* address of a picture -> name of its file */

export const refreshCharts = (): Promise<ChartFolder> => {
  listing = null;
  pictures.clear();
  return chartFolder();
};

const read = (name: string, page: number, signal?: AbortSignal): Promise<Blob> => inTurn(async () => {
  if (signal?.aborted) throw new Error('No longer needed');
  const key = `${page} ${name}`;
  let picture = pictures.get(key);
  if (!picture) {
    const index = folder?.files.findIndex((file) => file.name === name) ?? -1;
    if (index < 0) throw new Error('This file is no longer there. Refresh the list.');
    const bytes = await chartPicture(index, page, signal);
    picture = new Blob([bytes], { type: bytes[0] === 0x89 ? 'image/png' : 'image/jpeg' });
  }
  pictures.delete(key);
  pictures.set(key, picture);
  if (pictures.size > KEPT) pictures.delete(pictures.keys().next().value!);
  return picture;
});
/** One page of a file as the address of a picture that can be shown at once. */
export const chartAddress = async (name: string, page: number, signal?: AbortSignal): Promise<string> => {
  const address = URL.createObjectURL(await read(name, page, signal));
  addresses.set(address, name);
  await new Promise<void>((resolve, reject) => {
    const picture = new Image();
    picture.onload = () => resolve();
    picture.onerror = () => reject(new Error('This picture cannot be shown.'));
    picture.src = address;
  });
  return address;
};
export const chartAt = (address: string): string => addresses.get(address) ?? '';
/** Gives back the addresses of earlier charts. `inUse`: the viewer or a pinned chart still has this one. */
export const releaseCharts = (inUse: (address: string) => boolean): void => {
  for (const address of [...addresses.keys()].slice(0, -KEPT)) {
    if (!inUse(address)) { URL.revokeObjectURL(address); addresses.delete(address); }
  }
};
