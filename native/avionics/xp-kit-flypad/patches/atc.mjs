/* SPDX-License-Identifier: GPL-3.0-or-later
 * Air Traffic Control: FlyByWire's controller list and COM 1, this aircraft's radio section (src/radios.tsx), and the
 * reason when there is no list. */
const EFB = 'fbw-common/src/systems/instruments/src/EFB';
export default {
  patches: {
    [`${EFB}/ATC/ATC.tsx`]: [
      ["import { TooltipWrapper } from '../UtilComponents/TooltipWrapper';\n",
        "import { TooltipWrapper } from '../UtilComponents/TooltipWrapper';\nimport { Com1Buttons, NoControllers, Radios } from '@xp/radios';\n"],
      ['  const [atcDataPending, setAtcDataPending] = useState(true);\n',
        "  const [atcDataPending, setAtcDataPending] = useState(true);\n  const [problem, setProblem] = useState('');\n"],
      [`      setControllers(allAtc.filter((a) => a.distance <= a.visualRange));
    } catch (e) {
      toast.error(e.message);
    }
`, `      setControllers(allAtc.filter((a) => a.distance <= a.visualRange));
      setProblem('');
    } catch (e) {
      setProblem(e.message);
    }
`],
      /* the page opens with the information of the station COM 1 is tuned to */
      ['    const currentControllerFrequency = currentAtc?.frequency;\n', '    const currentControllerFrequency = currentAtc?.frequency ?? displayedActiveFrequency;\n'],
      ["(atisSource === ConfigWeatherMap.IVAO || atisSource === ConfigWeatherMap.VATSIM) && ` (${atisSource})`}\n        </h1>\n",
        "(atisSource === ConfigWeatherMap.IVAO || atisSource === ConfigWeatherMap.VATSIM) && ` (${atisSource.toUpperCase()})`}\n        </h1>\n        {problem && controllers && <p className=\"text-utility-amber\">{`${t('XP.Radios.OldList')} ${problem}`}</p>}\n"],
      ['            <ScrollableContainer innerClassName="grid grid-cols-2" height={34}>\n',
        '            <ScrollableContainer innerClassName="grid grid-cols-2" height={26}>\n              {problem && !controllers && <NoControllers reason={problem} />}\n'],
      [`                </h1>
              </div>
            )}
          </div>
`, `                </h1>
              </div>
            )}
          </div>

          <Radios />
`],
      ["                <p>{t('AirTrafficControl.Active')}</p>\n", "                <p>COM 1 {t('AirTrafficControl.Active')}</p>\n"],
      [`                  {displayedStandbyFrequency && displayedStandbyFrequency}
                </div>
              </div>
            </div>
`, `                  {displayedStandbyFrequency && displayedStandbyFrequency}
                </div>
              </div>
            </div>
            <Com1Buttons />
`],
    ],
  },
  texts: {
    'XP.Radios.Swap': 'Swap active and standby',
    'XP.Radios.Guard': 'Set 121.500 as COM 1 standby',
    'XP.Radios.Transponder': 'Transponder',
    'XP.Radios.Ident': 'Squawk ident',
    'XP.Radios.NoList': 'The controller list is not available',
    'XP.Radios.NextList': 'The flyPad asks for it again every minute.',
    'XP.Radios.OldList': 'Not up to date.',
  },
};
