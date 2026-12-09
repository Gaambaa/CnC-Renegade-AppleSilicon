/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** BandTest measures upstream bandwidth with raw ICMP/TTL sockets (BandTest.dll). Raw sockets
** need root on macOS and are unavailable on iOS, so the test reports "no raw socket" and the
** game falls back to its default bandwidth setting, exactly as it does on Windows when the
** test fails.
*/
#define BANDTEST_EXPORTS
#include "BandTest.h"

unsigned long Detect_Bandwidth(unsigned long, unsigned long, int, int &failure_code, unsigned long &downstream,
                               unsigned long api_version, BandtestSettingsStruct *, char *) {
  downstream = 0;
  failure_code = api_version == BANDTEST_API_VERSION ? BANDTEST_NO_RAW_SOCKET_PERMISSION : BANDTEST_WRONG_API_VERSION;
  return 0;
}
