/* SPDX-License-Identifier: GPL-3.0-or-later
 * The checks of test_part_engine_faults.c where FMOD's own functions are not to be found (another FMOD, one without names): the
 * engines have XPLMSound.h alone, so no place, no filters, no ranking, and must be just as whole.
 * Run: test_part_engine_faults_plain <scratch folder> [<name of one check>] */
#define SOUND_MOCK_NO_FMOD 1
#include "test_part_engine_faults.c"
