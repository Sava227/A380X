/* SPDX-License-Identifier: GPL-3.0-or-later
 * One more page of Ground: Turnaround (src/turnaround.tsx, docs/TURNAROUND.md). */
const GROUND = 'fbw-common/src/systems/instruments/src/EFB/Ground/Ground.tsx';

export default {
  patches: {
    [GROUND]: [
      ["import { Fuel } from './Pages/Fuel/Fuel';", "import { Fuel } from './Pages/Fuel/Fuel';\nimport { TurnaroundPage } from '@xp/turnaround';"],
      ["    { name: 'Pushback', alias: t('Ground.Pushback.Title'), component: <PushbackPage /> },\n",
        "    { name: 'Turnaround', alias: t('XP.Turn.Title'), component: <TurnaroundPage /> },\n    { name: 'Pushback', alias: t('Ground.Pushback.Title'), component: <PushbackPage /> },\n"],
    ],
  },
  texts: {
    'XP.Turn.About': 'about {time}',
    'XP.Turn.Arrival': 'Arrival',
    'XP.Turn.ArrivalDoes': 'Bridges or stairs, power, air and the loaders come as soon as the aircraft stands, engines and beacon are off and the parking brake is set. Passengers and cargo leave. It may be pressed while taxiing in: it waits.',
    'XP.Turn.At': 'Ready at {ready} UTC, 5 minutes before the plan’s off-block time',
    'XP.Turn.Boarding': 'Boarding',
    'XP.Turn.Cargo': 'Cargo and baggage',
    'XP.Turn.Cut': 'The plan has more passengers or cargo than there is room for: what fits is loaded',
    'XP.Turn.Departure': 'Departure',
    'XP.Turn.DepartureDoes': 'Bridges or stairs, power and air first, then loaders, catering, fuel and water. Passengers board when the cabin is clean and the catering is done. At the end ground staff and vehicles leave, the doors close, and the aircraft is ready for pushback. The EXT buttons overhead and the tug stay yours.',
    'XP.Turn.Flight': 'SimBrief plan',
    'XP.Turn.Fuel': 'Fuel',
    'XP.Turn.InFlight': 'The turnaround works on the ground only',
    'XP.Turn.LeftArrival': 'done in',
    'XP.Turn.LeftDeparture': 'ready in',
    'XP.Turn.LoadPlan': 'Load a SimBrief plan on the Dashboard to use its numbers.',
    'XP.Turn.None': 'none',
    'XP.Turn.Numbers': 'Numbers for the departure',
    'XP.Turn.OnePress': 'One press for all the work at the stand',
    'XP.Turn.Passengers': 'Passengers',
    'XP.Turn.Refuelling': 'Refuelling',
    'XP.Turn.Stop': 'Stop',
    'XP.Turn.StopDoes': 'Nothing new begins and loading halts. What is outside stays there. What you call or send away on the other pages always counts.',
    'XP.Turn.Takes': 'takes',
    'XP.Turn.Targets': 'My targets',
    'XP.Turn.TargetsFrom': 'From the targets of the Fuel and Payload pages.',
    'XP.Turn.Title': 'Turnaround',
  },
};
