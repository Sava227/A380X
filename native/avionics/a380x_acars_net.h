/* SPDX-License-Identifier: GPL-3.0-or-later
 * ACARS link (Hoppie's protocol) on one worker thread: libcurl on macOS / Linux, WinHTTP on Windows. No XPLM.
 * Nothing is sent before the first acn_send / acn_ping. The logon code is never logged and never part of an error text. */
#ifndef A380X_ACARS_NET_H
#define A380X_ACARS_NET_H

typedef enum { ACN_NONE, ACN_HOPPIE, ACN_SAI, ACN_BATC, ACN_PROVIDERS } AcnProvider;
typedef enum { ACN_OFF, ACN_READY, ACN_ONLINE, ACN_LOST, ACN_BAD_CODE, ACN_CALLSIGN } AcnState;   /* CALLSIGN: in use by someone else */
typedef struct { AcnState state; int busy; unsigned revision; char text[96]; } AcnStatus;
typedef struct { char from[12], type[8], text[2048]; } AcnMessage;
typedef struct { unsigned ticket; int ok; char text[96]; } AcnResult;     /* a ping: ok = on line, text = the stations found */

int  acn_init(void);
void acn_shutdown(void);                                   /* a call that hangs is ended: within one second, on Windows two */
/* Another provider, code or callsign = a new session: what waits fails, what arrives for the old one is dropped. */
void acn_configure(AcnProvider p, const char *code, const char *callsign);
void acn_enable(int on);                                   /* VHF 3 in data mode and powered; off = no traffic at all */
unsigned acn_send(const char *to, const char *type, const char *packet);   /* ticket; 0 = not possible now */
unsigned acn_ping(const char *station);                    /* "" checks only the code; needs no callsign */
void acn_expect_answer(double seconds);                    /* polls every 20 s for this long */
int  acn_result(AcnResult *r);                             /* main thread: 1 = one taken; every ticket gives exactly one */
int  acn_receive(AcnMessage *m);
void acn_status(AcnStatus *s);
int  acn_code_ok(const char *code);

/* pure, for the tests */
char *acn_form(const char *code, const char *from, const char *to, const char *type, const char *packet);   /* malloc */
double acn_poll_interval(unsigned *seed, int fast);
#endif
