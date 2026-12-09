/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Bink (RAD Game Tools, proprietary) is not available. Until the FFmpeg-based player is in,
** every movie completes immediately, so cinematics and menus that wait on them move on.
*/
#include "BINKMovie.h"
#include "wwdebug.h"

void BINKMovie::Play(const char *filename, const char *, FontCharsClass *) {
  WWDEBUG_SAY(("BINKMovie: skipping %s (no movie player in this build)\n", filename ? filename : "(null)"));
}
void BINKMovie::Stop() {}
void BINKMovie::Update() {}
void BINKMovie::Render() {}
void BINKMovie::Init() {}
void BINKMovie::Shutdown() {}
bool BINKMovie::Is_Complete() { return true; }
