/* SPDX-License-Identifier: GPL-3.0-or-later
 * What another add-on may do to X-Plane's process: it sets a locale that writes 2,345. build.py puts this little library into
 * every test program (DYLD_INSERT_LIBRARIES), so a number that goes around a380x_portable.h fails its test.
 */
#include <locale.h>

static __attribute__((constructor)) void comma(void)
{
    setlocale(LC_ALL, "de_DE.UTF-8");
}
