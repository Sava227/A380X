/* SPDX-License-Identifier: GPL-3.0-or-later
 * Stands in for the "axios" package under FlyByWire's API client (weather, ATIS, controllers): its GETs take the
 * page's only way out, the aircraft plugin (network.ts). */
import { xpFetch } from './network';

const fail = (message: string, status?: number, data?: unknown): Error =>
  Object.assign(new Error(message), { isAxiosError: true, response: status ? { status, data } : undefined });

const get = async (url: string): Promise<{ data: any; status: number }> => {
  const res = await xpFetch(url);
  const text = await res.text();
  let data: unknown = text;
  try { data = JSON.parse(text); } catch { /* plain text */ }
  if (!res.ok) throw fail(`Request failed with status code ${res.status}`, res.status, data);
  return { data, status: res.status };
};
const refuse = async (): Promise<never> => { throw fail('This service is not available in X-Plane'); };

export default { get, delete: refuse, post: refuse, put: refuse };
